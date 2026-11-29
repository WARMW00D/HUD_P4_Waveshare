#pragma once
#include <stdint.h>
#include <stddef.h>

bool trofeoBegin();
bool trofeoPoll();
bool trofeoSendJpeg(const uint8_t *jpeg, uint32_t size);
