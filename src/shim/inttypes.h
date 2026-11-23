/* The Xbox 360 SDK has no inttypes.h, mbedTLS's debug.h only needs the size_t printf format from it */
#pragma once
#include <stdint.h>
#define PRIuPTR "Iu"
