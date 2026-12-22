// Stand-in for Flycast's hw/bba/bba.h: hands a frame from the gateway to the adapter (any thread).
#pragma once
#include "types.h"

int bba_recv_frame(const u8* data, u32 len);
