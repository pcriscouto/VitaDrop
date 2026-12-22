#pragma once
#include <stdint.h>
enum { SCE_CTRL_START=8, SCE_CTRL_UP=16, SCE_CTRL_RTRIGGER=0x800, SCE_CTRL_DOWN=64, SCE_CTRL_LTRIGGER=0x400,
 SCE_CTRL_CIRCLE=0x2000, SCE_CTRL_CROSS=0x4000, SCE_CTRL_SQUARE=0x8000, SCE_CTRL_TRIANGLE=0x1000, SCE_CTRL_MODE_DIGITAL=0 };
typedef struct { uint32_t buttons; } SceCtrlData;
int sceCtrlSetSamplingMode(int); int sceCtrlPeekBufferPositive(int, SceCtrlData*, int);
