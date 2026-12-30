// Local precision-instrument TFT UI task and bidirectional tuner sync.
// Compiled only when CONFIG_TEF_UI_ENABLED=y.
#pragma once

#include "esp_err.h"

esp_err_t ui_app_start(void);
void ui_app_stop(void);
