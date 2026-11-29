#pragma once
#include <stdint.h>
int transcript_begin(void);
int transcript_line(const char *text);
int transcript_end(const char *result);
uint64_t transcript_elapsed_ms(void);
