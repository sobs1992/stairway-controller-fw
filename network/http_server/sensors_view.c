#define FILE_ID "NN05"

#include "sensors_view.h"
#include "settings.h"
#include "api/stairway_sensors.h"
#include <inttypes.h>
#include <stdarg.h>

static ErrCode append(char *buf, uint32_t buf_size, uint32_t *pos, const char *fmt, ...) {
    ErrCode err = ERR_SUCCESS;

    va_list args;
    va_start(args, fmt);
    int len = vsnprintf(buf + *pos, buf_size - *pos, fmt, args);
    va_end(args);
    RETURN_IF_COND((len < 0) || (*pos + len >= buf_size), ERR_OVERFLOW);
    *pos += len;

    return err;
}

static ErrCode append_roi(char *buf, uint32_t buf_size, uint32_t *pos, const StairwaySensorRoi *roi) {
    return append(buf, buf_size, pos, "{\"valid\":%s,\"w\":%u,\"h\":%u,\"cx\":%u,\"cy\":%u}",
                  roi->valid ? "true" : "false", roi->w, roi->h, roi->cx, roi->cy);
}

ErrCode get_roi_json(char *buf, uint32_t buf_size) {
    ErrCode err = ERR_SUCCESS;
    RETURN_IF_COND(buf == NULL, ERR_PARAM_IS_NULL);
    uint32_t pos = 0;

    RETURN_IF_ERROR(append(buf, buf_size, &pos, "{\"roi\":["));
    for (uint32_t i = STAIRWAY_SENS_MIN; i < STAIRWAY_SENS_MAX; i++) {
        StairwaySensorRoi roi = {0};
        RETURN_IF_ERROR(stairway_sensors_get_roi(i, &roi));
        RETURN_IF_ERROR(append_roi(buf, buf_size, &pos, &roi));
        RETURN_IF_ERROR(append(buf, buf_size, &pos, (i < STAIRWAY_SENS_MAX - 1) ? "," : "]}"));
    }

    return err;
}

ErrCode set_roi_json(const char *json) {
    ErrCode err = ERR_SUCCESS;
    RETURN_IF_COND(json == NULL, ERR_PARAM_IS_NULL);
    uint32_t sensor, w, h, cx, cy;

    RETURN_IF_ERROR(json_get_uint(json, "sensor", STAIRWAY_SENS_MAX - 1, &sensor));
    /* The board itself corrects the window to a valid one; here only keep the numbers in its range */
    RETURN_IF_ERROR(json_get_uint(json, "w", 16, &w));
    RETURN_IF_ERROR(json_get_uint(json, "h", 16, &h));
    RETURN_IF_ERROR(json_get_uint(json, "cx", 15, &cx));
    RETURN_IF_ERROR(json_get_uint(json, "cy", 15, &cy));
    StairwaySensorRoi roi = {.valid = true, .w = w, .h = h, .cx = cx, .cy = cy};
    RETURN_IF_ERROR(stairway_sensors_set_roi(sensor, &roi));

    return err;
}

ErrCode get_scan_json(uint32_t sensor, char *buf, uint32_t buf_size) {
    ErrCode err = ERR_SUCCESS;
    RETURN_IF_COND(buf == NULL, ERR_PARAM_IS_NULL);
    RETURN_IF_COND(sensor >= STAIRWAY_SENS_MAX, ERR_PARAM_INVALID);
    uint32_t pos = 0;

    StairwaySensorScan scan;
    StairwaySensorRoi roi = {0};
    RETURN_IF_ERROR(stairway_sensors_scan(sensor, &scan));
    RETURN_IF_ERROR(stairway_sensors_get_roi(sensor, &roi));

    RETURN_IF_ERROR(append(buf, buf_size, &pos,
                           "{\"sensor\":%" PRIu32 ",\"active\":%s,\"cols\":%u,\"rows\":%u,\"frame\":%u,\"roi\":", sensor,
                           scan.active ? "true" : "false", scan.cols, scan.rows, scan.frame));
    RETURN_IF_ERROR(append_roi(buf, buf_size, &pos, &roi));
    RETURN_IF_ERROR(append(buf, buf_size, &pos, ",\"dist\":["));
    uint32_t n = scan.cols * scan.rows;
    for (uint32_t i = 0; i < n; i++) {
        RETURN_IF_ERROR(append(buf, buf_size, &pos, "%s%u", (i == 0) ? "" : ",", scan.dist[i]));
    }
    RETURN_IF_ERROR(append(buf, buf_size, &pos, "]}"));

    return err;
}
