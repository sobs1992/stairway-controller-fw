#define FILE_ID "SW02"

#include "global.h"
#include "api/stairway_sensors.h"
#include "api/modbus_master_api.h"
#include "api/settings_api.h"
#include <string.h>

#define MAX_RANGE        4000
#define SIGNAL_THRESHOLD 15

#define SENSOR_PAYLOAD_LEN 12 /* 6 registers */

#define POLL_INTERVAL_MS 40

/* Registers of the newer sensor firmware (ROI and scan), see stairway-sensor-fw README */
#define REG_ROI_SIZE        6 /* 6, 7: width << 8 | height of rangefinder #0, #1 */
#define REG_ROI_CENTER      8 /* 8, 9: cx << 8 | cy */
#define REG_MODE            10
#define EXT_REGS_ROI        6  /* 6..11: ROI, mode, scan info */
#define EXT_REGS_SCAN       22 /* 6..27: the same and the scan distances */
#define MODE_NORMAL         0
#define MODE_SCAN_FIRST     1 /* 1 / 2: scan rangefinder #0 / #1 */
#define ROI_WANTED_MS       10000 /* ROI registers are polled this long after the last request */
#define ROI_READ_PERIOD_MS  1000
#define EXT_VALID_MS        5000 /* cached ROI is reported as valid this long after a read */
#define SCAN_IDLE_MS        5000 /* scan stops when nobody asked for it this long */
#define SCAN_KEEPALIVE_MS   10000 /* the board itself gives up after 30 s */

typedef enum { DEV_ID_MIN = 0, DEV_ID_UP = DEV_ID_MIN, DEV_ID_DOWN, DEV_ID_MAX } DevId;

/* ROI and scan state of one board, indexed by physical rangefinder (before swap) */
typedef struct {
    uint16_t roi_size[2];
    uint16_t roi_center[2];
    uint16_t mode;
    uint16_t scan_info;
    uint16_t scan_dist[STAIRWAY_SCAN_ZONES_MAX];
    uint64_t read_ts; /* last successful read of the ROI registers, 0 = never */
    uint64_t roi_read_ts;
    bool roi_write;            /* registers 6..9 are waiting to be written */
    uint8_t roi_write_data[8]; /* big endian, as sent */
    bool mode_write;
    uint16_t mode_wanted;
    uint64_t mode_write_ts;
} DevExt;

// Raw values indexed by physical sensor (before swap)
static StairwaySensorsGet sensors_values = {0};
static bool dev_error[DEV_ID_MAX] = {false};
static Settings *settings = NULL;

static DevExt dev_ext[DEV_ID_MAX] = {0};
static uint64_t roi_wanted_ts = 0;
static int8_t scan_dev = -1; /* board being scanned, -1 = none */
static uint8_t scan_phys = 0;
static uint64_t scan_wanted_ts = 0;

static const StairwaySensorType dev_first_sensor[DEV_ID_MAX] = {
    [DEV_ID_UP] = STAIRWAY_SENS_UP_FIRST,
    [DEV_ID_DOWN] = STAIRWAY_SENS_DOWN_FIRST,
};

#if !EMULATE_SENSORS
static ErrCode sensor_parse(DevId dev, ModbusError status, uint8_t *raw_answer, uint8_t *payload, uint8_t payload_len) {
    ErrCode err = ERR_SUCCESS;
    if (status != MODBUS_ERR_SUCCESS) {
        dev_error[dev] = true;
        RETURN_IF_ERROR(ERR_FAIL);
    }

    switch (raw_answer[1]) {
        case 3:
        case 4: {
            RETURN_IF_COND(payload_len < SENSOR_PAYLOAD_LEN, ERR_FAIL);
            dev_error[dev] = false;
            uint32_t first = dev_first_sensor[dev];
            uint32_t second = first + 1;
            uint16_t error = (payload[10] << 8) | payload[11];
            sensors_values.dist[first] = (payload[2] << 8) | payload[3];
            sensors_values.dist[second] = (payload[4] << 8) | payload[5];
            sensors_values.signal[first] = (payload[6] << 8) | payload[7];
            sensors_values.signal[second] = (payload[8] << 8) | payload[9];
            sensors_values.error[first] = (error & 0x01) == 0x01;
            sensors_values.error[second] = (error & 0x02) == 0x02;
        } break;
        default: {
        } break;
    }

    return err;
}

static ErrCode sensor_up_cb(ModbusError status, uint8_t *raw_answer, uint16_t raw_len, uint8_t *payload,
                            uint8_t payload_len) {
    return sensor_parse(DEV_ID_UP, status, raw_answer, payload, payload_len);
}

static ErrCode sensor_down_cb(ModbusError status, uint8_t *raw_answer, uint16_t raw_len, uint8_t *payload,
                              uint8_t payload_len) {
    return sensor_parse(DEV_ID_DOWN, status, raw_answer, payload, payload_len);
}

static uint16_t be16(const uint8_t *p) {
    return (p[0] << 8) | p[1];
}

/* Answer to a read of registers 6..11 or 6..27. An older board answers with an exception,
 * which ends as a timeout here: that only leaves the cache stale, it is not a sensor error. */
static ErrCode ext_parse(DevId dev, ModbusError status, uint8_t *raw_answer, uint8_t *payload, uint8_t payload_len) {
    ErrCode err = ERR_SUCCESS;
    RETURN_IF_COND_((status != MODBUS_ERR_SUCCESS) || (raw_answer == NULL), ERR_FAIL);
    RETURN_IF_COND_((raw_answer[1] != 3) || (payload_len < EXT_REGS_ROI * 2), ERR_FAIL);

    DevExt *e = &dev_ext[dev];
    for (uint32_t i = 0; i < 2; i++) {
        e->roi_size[i] = be16(&payload[(REG_ROI_SIZE - REG_ROI_SIZE + i) * 2]);
        e->roi_center[i] = be16(&payload[(REG_ROI_CENTER - REG_ROI_SIZE + i) * 2]);
    }
    e->mode = be16(&payload[(REG_MODE - REG_ROI_SIZE) * 2]);
    e->scan_info = be16(&payload[(REG_MODE + 1 - REG_ROI_SIZE) * 2]);
    if (payload_len >= EXT_REGS_SCAN * 2) {
        for (uint32_t i = 0; i < STAIRWAY_SCAN_ZONES_MAX; i++) {
            e->scan_dist[i] = be16(&payload[(EXT_REGS_ROI + i) * 2]);
        }
    }
    e->read_ts = get_time_ms();

    return err;
}

static ErrCode ext_up_cb(ModbusError status, uint8_t *raw_answer, uint16_t raw_len, uint8_t *payload,
                         uint8_t payload_len) {
    return ext_parse(DEV_ID_UP, status, raw_answer, payload, payload_len);
}

static ErrCode ext_down_cb(ModbusError status, uint8_t *raw_answer, uint16_t raw_len, uint8_t *payload,
                           uint8_t payload_len) {
    return ext_parse(DEV_ID_DOWN, status, raw_answer, payload, payload_len);
}

/* Write answers carry nothing to parse; a lost write is repeated by the keepalive or the user */
static ErrCode write_cb(ModbusError status, uint8_t *raw_answer, uint16_t raw_len, uint8_t *payload,
                        uint8_t payload_len) {
    return ERR_SUCCESS;
}

static ErrCode (*const ext_cb[DEV_ID_MAX])(ModbusError, uint8_t *, uint16_t, uint8_t *, uint8_t) = {
    [DEV_ID_UP] = ext_up_cb,
    [DEV_ID_DOWN] = ext_down_cb,
};

static const ModbusMasterRequest request[DEV_ID_MAX] = {
    [DEV_ID_UP] =
        {
            .id = 2,
            .func = 3,
            .reg_addr = 0,
            .reg_length = 6,
            .timeout = 100,
            .cb = sensor_up_cb,
        },
    [DEV_ID_DOWN] =
        {
            .id = 1,
            .func = 3,
            .reg_addr = 0,
            .reg_length = 6,
            .timeout = 100,
            .cb = sensor_down_cb,
        },
};
#endif

ErrCode stairway_sensors_init(void) {
    ErrCode err = ERR_SUCCESS;

    settings = settings_get();
#if !EMULATE_SENSORS
    RETURN_IF_ERROR(modbus_master_init());
#endif

    return err;
}

#if !EMULATE_SENSORS
/* Keeps the board's mode register in line with what is wanted: scan while someone looks at it,
 * normal otherwise. The write is repeated now and then because the board drops scanning by itself. */
static void scan_supervise(uint64_t ts) {
    if ((scan_dev >= 0) && (ts - scan_wanted_ts > SCAN_IDLE_MS)) {
        stairway_sensors_scan_stop();
    }
    for (uint32_t dev = 0; dev < DEV_ID_MAX; dev++) {
        DevExt *e = &dev_ext[dev];
        uint16_t wanted = ((int32_t)dev == scan_dev) ? (MODE_SCAN_FIRST + scan_phys) : MODE_NORMAL;
        if (e->mode_write) {
            continue;
        }
        bool fresh = (e->read_ts != 0) && (ts - e->read_ts < EXT_VALID_MS);
        /* compare only with a read made after our last write, or the stale value would make it write again
         * on every poll */
        bool differs = fresh && (e->read_ts > e->mode_write_ts) && (e->mode != wanted);
        bool keepalive = (wanted != MODE_NORMAL) && (ts - e->mode_write_ts > SCAN_KEEPALIVE_MS);
        if (differs || keepalive || (wanted != e->mode_wanted)) {
            e->mode_wanted = wanted;
            e->mode_write = true;
        }
    }
}

/* Picks the next request: pending writes first, then ROI / scan reads, then the normal round robin */
static void poll_next(uint64_t ts) {
    static DevId next_dev = DEV_ID_MIN;
    static bool scan_turn = false;
    static uint8_t write_data[2];

    for (uint32_t dev = 0; dev < DEV_ID_MAX; dev++) {
        DevExt *e = &dev_ext[dev];
        if (e->mode_write) {
            e->mode_write = false;
            e->mode_write_ts = ts;
            write_data[0] = e->mode_wanted >> 8;
            write_data[1] = e->mode_wanted;
            ModbusMasterRequest req = {
                .id = request[dev].id, .func = 6, .reg_addr = REG_MODE, .data = write_data, .timeout = 100,
                .cb = write_cb};
            modbus_master_send(&req);
            return;
        }
        if (e->roi_write) {
            e->roi_write = false;
            ModbusMasterRequest req = {.id = request[dev].id,
                                       .func = 16,
                                       .reg_addr = REG_ROI_SIZE,
                                       .reg_length = 4,
                                       .data = e->roi_write_data,
                                       .timeout = 100,
                                       .cb = write_cb};
            modbus_master_send(&req);
            e->roi_read_ts = 0; /* read the corrected values back soon */
            return;
        }
    }

    DevId dev = next_dev;
    next_dev = (next_dev + 1) % DEV_ID_MAX;
    DevExt *e = &dev_ext[dev];
    bool scanning = ((int32_t)dev == scan_dev);
    bool roi_due = (ts - roi_wanted_ts < ROI_WANTED_MS) && (ts - e->roi_read_ts >= ROI_READ_PERIOD_MS);
    if (scanning) {
        /* every other turn of the scanned board reads the picture; the normal read keeps errors up to date */
        scan_turn = !scan_turn;
    }
    if ((scanning && scan_turn) || roi_due) {
        e->roi_read_ts = ts;
        ModbusMasterRequest req = {.id = request[dev].id,
                                   .func = 3,
                                   .reg_addr = REG_ROI_SIZE,
                                   .reg_length = scanning ? EXT_REGS_SCAN : EXT_REGS_ROI,
                                   .timeout = 150,
                                   .cb = ext_cb[dev]};
        modbus_master_send(&req);
        return;
    }
    modbus_master_send(&request[dev]);
}
#endif

ErrCode stairway_sensors_routine(void) {
    ErrCode err = ERR_SUCCESS;

#if !EMULATE_SENSORS
    static uint64_t request_ts = 0;

    modbus_master_routine();
    uint64_t ts = get_time_ms();
    if ((!modbus_master_get_busy()) && ((ts - request_ts) >= POLL_INTERVAL_MS)) {
        request_ts = ts;
        scan_supervise(ts);
        poll_next(ts);
    }
#endif

    return err;
}

/* Logical sensor (after swap) -> board and rangefinder index on it */
static ErrCode map_sensor(StairwaySensorType sensor, DevId *dev, uint8_t *phys) {
    ErrCode err = ERR_SUCCESS;
    RETURN_IF_COND((sensor < STAIRWAY_SENS_MIN) || (sensor >= STAIRWAY_SENS_MAX), ERR_PARAM_INVALID);
    *dev = (sensor < dev_first_sensor[DEV_ID_DOWN]) ? DEV_ID_UP : DEV_ID_DOWN;
    uint8_t i = sensor - dev_first_sensor[*dev];
    bool swap = (*dev == DEV_ID_UP) ? settings->sensor_up_swap : settings->sensor_down_swap;
    *phys = swap ? (1 - i) : i;
    return err;
}

static bool ext_fresh(DevId dev) {
    return (dev_ext[dev].read_ts != 0) && (get_time_ms() - dev_ext[dev].read_ts < EXT_VALID_MS);
}

ErrCode stairway_sensors_get_roi(StairwaySensorType sensor, StairwaySensorRoi *roi) {
    ErrCode err = ERR_SUCCESS;
    DevId dev;
    uint8_t phys;
    RETURN_IF_COND(roi == NULL, ERR_PARAM_IS_NULL);
    RETURN_IF_ERROR(map_sensor(sensor, &dev, &phys));

    roi_wanted_ts = get_time_ms();
    DevExt *e = &dev_ext[dev];
    roi->valid = ext_fresh(dev);
    roi->w = e->roi_size[phys] >> 8;
    roi->h = e->roi_size[phys];
    roi->cx = e->roi_center[phys] >> 8;
    roi->cy = e->roi_center[phys];

    return err;
}

ErrCode stairway_sensors_set_roi(StairwaySensorType sensor, const StairwaySensorRoi *roi) {
    ErrCode err = ERR_SUCCESS;
    DevId dev;
    uint8_t phys;
    RETURN_IF_COND(roi == NULL, ERR_PARAM_IS_NULL);
    RETURN_IF_ERROR(map_sensor(sensor, &dev, &phys));
    /* registers 6..9 go in one write, so the other rangefinder's values must be known */
    RETURN_IF_COND(!ext_fresh(dev), ERR_NEED_INIT);

    DevExt *e = &dev_ext[dev];
    e->roi_size[phys] = (roi->w << 8) | roi->h;
    e->roi_center[phys] = (roi->cx << 8) | roi->cy;
    uint16_t regs[4] = {e->roi_size[0], e->roi_size[1], e->roi_center[0], e->roi_center[1]};
    for (uint32_t i = 0; i < ARRAY_SIZE(regs); i++) {
        e->roi_write_data[i * 2] = regs[i] >> 8;
        e->roi_write_data[i * 2 + 1] = regs[i];
    }
    e->roi_write = true;
    roi_wanted_ts = get_time_ms();

    return err;
}

ErrCode stairway_sensors_scan(StairwaySensorType sensor, StairwaySensorScan *scan) {
    ErrCode err = ERR_SUCCESS;
    DevId dev;
    uint8_t phys;
    RETURN_IF_COND(scan == NULL, ERR_PARAM_IS_NULL);
    RETURN_IF_ERROR(map_sensor(sensor, &dev, &phys));

    scan_dev = dev;
    scan_phys = phys;
    scan_wanted_ts = get_time_ms();
    roi_wanted_ts = scan_wanted_ts;

    DevExt *e = &dev_ext[dev];
    memset(scan, 0, sizeof(*scan));
    scan->active = ext_fresh(dev) && (e->mode == MODE_SCAN_FIRST + phys) && (e->scan_info != 0);
    if (scan->active) {
        scan->cols = (e->scan_info >> 12) & 0x0F;
        scan->rows = (e->scan_info >> 8) & 0x0F;
        scan->frame = e->scan_info;
        if (scan->cols * scan->rows > STAIRWAY_SCAN_ZONES_MAX) {
            scan->active = false;
        } else {
            memcpy(scan->dist, e->scan_dist, scan->cols * scan->rows * sizeof(scan->dist[0]));
        }
    }

    return err;
}

ErrCode stairway_sensors_scan_stop(void) {
    ErrCode err = ERR_SUCCESS;
    /* scan_supervise() sees the change and writes "normal" to the board */
    scan_dev = -1;
    return err;
}

// Fills logical sensors (after swap) of one device
static void fill_device_values(StairwaySensorsGet *value, DevId dev, bool swap) {
    uint32_t first = dev_first_sensor[dev];
    bool error = dev_error[dev];
    for (uint32_t i = 0; i < 2; i++) {
        uint32_t dst = first + i;
        uint32_t src = swap ? (first + 1 - i) : dst;
        if (error) {
            value->error[dst] = true;
            value->state[dst] = false;
            value->dist[dst] = 0;
            value->signal[dst] = 0;
            continue;
        }
        value->error[dst] = sensors_values.error[src];
        value->signal[dst] = sensors_values.signal[src];
        // Weak signal means the measurement is unreliable: treat it as "nothing in range"
        value->dist[dst] = (sensors_values.signal[src] >= SIGNAL_THRESHOLD) ? sensors_values.dist[src] : MAX_RANGE;
        // Trigger distance is configured per logical sensor (after swap)
        value->state[dst] = value->dist[dst] < settings->dist_trigger[dst];
    }
}

ErrCode stairway_sensors_get(StairwaySensorsGet *value) {
    ErrCode err = ERR_SUCCESS;
    RETURN_IF_COND(value == NULL, ERR_PARAM_IS_NULL);

    fill_device_values(value, DEV_ID_UP, settings->sensor_up_swap);
    fill_device_values(value, DEV_ID_DOWN, settings->sensor_down_swap);

    return err;
}
