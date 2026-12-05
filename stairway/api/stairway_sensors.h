#pragma once

#include "global.h"

typedef struct {
    uint16_t dist[STAIRWAY_SENS_MAX];
    uint16_t signal[STAIRWAY_SENS_MAX];
    bool state[STAIRWAY_SENS_MAX];
    bool error[STAIRWAY_SENS_MAX];
} StairwaySensorsGet;

ErrCode stairway_sensors_init(void);
ErrCode stairway_sensors_routine(void);
ErrCode stairway_sensors_get(StairwaySensorsGet *value);

#define STAIRWAY_SCAN_ZONES_MAX 16

// Region of interest of a rangefinder: a w x h window of its 16x16 SPAD array centred at (cx, cy)
typedef struct {
    bool valid; // the board reported it recently (older sensor firmware has no ROI)
    uint8_t w;
    uint8_t h;
    uint8_t cx;
    uint8_t cy;
} StairwaySensorRoi;

typedef struct {
    bool active; // the board confirmed it is scanning this sensor
    uint8_t cols;
    uint8_t rows;
    uint8_t frame; // increments after every full pass
    uint16_t dist[STAIRWAY_SCAN_ZONES_MAX]; // row by row, cols * rows used
} StairwaySensorScan;

// ROI of a logical sensor (after swap). Calling it keeps the ROI registers polled for a while.
ErrCode stairway_sensors_get_roi(StairwaySensorType sensor, StairwaySensorRoi *roi);
// Sends a new ROI to the board, which corrects it to a valid window and saves it
ErrCode stairway_sensors_set_roi(StairwaySensorType sensor, const StairwaySensorRoi *roi);
// Starts or keeps scanning a logical sensor and returns the latest picture.
// The scan stops by itself when this is not called for a few seconds.
ErrCode stairway_sensors_scan(StairwaySensorType sensor, StairwaySensorScan *scan);
ErrCode stairway_sensors_scan_stop(void);
