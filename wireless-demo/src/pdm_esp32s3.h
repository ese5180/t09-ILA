#pragma once
#include <stddef.h>
#include <stdint.h>
int lablens_pdm_start(void);
void lablens_pdm_stop(void);
int lablens_pdm_read(void **buffer, size_t *size);
void lablens_pdm_free(void *buffer);
