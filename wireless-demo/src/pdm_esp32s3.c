/* SPDX-License-Identifier: Apache-2.0
 * ESP32-S3 PDM adapter: Zephyr owns I2S DMA, state, slab and interrupts.
 * Only slot/clock configuration uses the Espressif HAL because Zephyr's
 * I2S format API currently has no PDM selector. Reapply after each configure.
 * Clocking follows Espressif's PDM RX hardware requirements (64x fs, /8 DSR).
 */
#include "pdm_esp32s3.h"
#include <zephyr/device.h>
#include <zephyr/drivers/i2s.h>
#include <zephyr/kernel.h>
#include <hal/i2s_hal.h>
#include <hal/i2s_ll.h>
#include <esp_clk_tree.h>

/* 20ms blocks, internal SRAM suitable for DMA. Never DMA into PSRAM here. */
static uint8_t pdm_memory[640 * 20] __aligned(4);
static struct k_mem_slab pdm_slab;
static const struct device *const microphone = DEVICE_DT_GET(DT_NODELABEL(i2s0));

int lablens_pdm_start(void)
{
 if (!device_is_ready(microphone)) return -ENODEV;
 /* Only the microphone thread owns this slab. Every restart follows STOP/DROP
  * with DMA disabled and queues drained; rebuilding the slab also recovers a
  * block abandoned by the upstream driver's RX error path. */
 int err = k_mem_slab_init(&pdm_slab, pdm_memory, 640, 20);
 if (err) return err;
 struct i2s_config cfg = {
  /* The upstream configure API insists on stereo; the HAL switches the
   * hardware to one PDM slot below. DMA blocks remain raw byte buffers. */
  .word_size = 16, .channels = 2, .format = I2S_FMT_DATA_FORMAT_I2S,
  .options = I2S_OPT_BIT_CLK_CONTROLLER | I2S_OPT_FRAME_CLK_CONTROLLER,
  .frame_clk_freq = 16000, .mem_slab = &pdm_slab, .block_size = 640, .timeout = 500,
 };
 err = i2s_configure(microphone, I2S_DIR_RX, &cfg);
 if (err) return err;
 i2s_hal_context_t hal;
 i2s_hal_init(&hal, 0);
 i2s_hal_slot_config_t slot = {
  .data_bit_width = 16, .slot_bit_width = 16, .slot_mode = I2S_SLOT_MODE_MONO,
  .pdm_rx = {
   .slot_mask = IS_ENABLED(CONFIG_LABLENS_MIC_RIGHT_SLOT) ? I2S_PDM_SLOT_RIGHT : I2S_PDM_SLOT_LEFT,
   .data_fmt = I2S_PDM_DATA_FMT_PCM,
#if SOC_I2S_SUPPORTS_PDM_RX_HP_FILTER
   .hp_en = true, .hp_cut_off_freq_hzx10 = 355, .amplify_num = 1,
#endif
  },
 };
 uint32_t source_hz;
 err = esp_clk_tree_src_get_freq_hz(I2S_CLK_SRC_DEFAULT, ESP_CLK_TREE_SRC_FREQ_PRECISION_CACHED, &source_hz);
 if (err) return -EIO;
 i2s_hal_clock_info_t clock = {
  .sclk = source_hz, .bclk = 16000 * 64, .bclk_div = 8, .mclk = 16000 * 64 * 8,
 };
 clock.mclk_div = source_hz / clock.mclk;
 unsigned int key = irq_lock();
 i2s_hal_pdm_set_rx_slot(&hal, false, &slot);
 i2s_ll_rx_set_pdm_dsr(hal.dev, I2S_PDM_DSR_8S);
 i2s_hal_set_rx_clock(&hal, &clock, I2S_CLK_SRC_DEFAULT, NULL);
 i2s_hal_pdm_enable_rx_channel(&hal, true);
 irq_unlock(key);
 return i2s_trigger(microphone, I2S_DIR_RX, I2S_TRIGGER_START);
}

void lablens_pdm_stop(void)
{
 /* Let the DMA callback hand ownership of the last block to the RX queue,
  * then release queued blocks before DROP. This avoids discarding a live slab
  * block on the normal stop path in the installed upstream driver. */
 if (!i2s_trigger(microphone, I2S_DIR_RX, I2S_TRIGGER_STOP)) {
  void *buffer;
  size_t size;
  while (!i2s_read(microphone, &buffer, &size)) k_mem_slab_free(&pdm_slab, buffer);
 }
 i2s_hal_context_t hal;
 i2s_hal_init(&hal, 0);
 i2s_hal_rx_stop(&hal);
 (void)i2s_trigger(microphone, I2S_DIR_RX, I2S_TRIGGER_DROP);
}

int lablens_pdm_read(void **buffer, size_t *size)
{
 return i2s_read(microphone, buffer, size);
}

void lablens_pdm_free(void *buffer)
{
 k_mem_slab_free(&pdm_slab, buffer);
}
