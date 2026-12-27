#pragma once
#include "gfx.h"
void  model_init(void);
void  model_draw(canvas *cv, int plat, float yaw, float pop, float alpha);
void  model_style(int holo, uint32_t line, uint32_t fill);
extern float model_dy, model_zoom;
