#pragma once

#include "global.h"

// {"roi":[{"valid":true,"w":16,"h":16,"cx":8,"cy":7}, ...]} for the four logical sensors
ErrCode get_roi_json(char *buf, uint32_t buf_size);
// Body: {"sensor":2,"w":8,"h":8,"cx":6,"cy":7}
ErrCode set_roi_json(const char *json);
// Starts or keeps scanning the sensor and describes the latest picture
ErrCode get_scan_json(uint32_t sensor, char *buf, uint32_t buf_size);
