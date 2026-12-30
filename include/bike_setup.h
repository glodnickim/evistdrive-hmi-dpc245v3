/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef EVIST_BIKE_SETUP_H
#define EVIST_BIKE_SETUP_H
#include <stdbool.h>
#include <stdint.h>

typedef enum { BIKE_BATTERY_36, BIKE_BATTERY_40, BIKE_BATTERY_43, BIKE_BATTERY_48, BIKE_BATTERY_52, BIKE_BATTERY_CUSTOM } bike_battery_preset_t;

/* Preserve all unrelated P1 fields. Custom preserves the existing voltage fields.
 * Returns false without modifying the block on invalid input. */
bool bike_setup_battery_p1(uint8_t p1[64], bike_battery_preset_t preset,
                           uint16_t capacity_mah, uint8_t current_a);

typedef enum { BIKE_IDLE, BIKE_WHEEL, BIKE_BATTERY_TYPE, BIKE_BATTERY_CAPACITY,
    BIKE_BATTERY_CURRENT, BIKE_SUMMARY, BIKE_SAVING, BIKE_CAL_INFO,
    BIKE_CAL_WARNING, BIKE_CAL_COUNTDOWN, BIKE_CAL_RUNNING, BIKE_CAL_RESULT,
    BIKE_DONE, BIKE_TORQUE_CONFIRM, BIKE_TORQUE_WAIT, BIKE_TORQUE_RESULT,
    BIKE_CAL_RUNNING_UNCONFIRMED, BIKE_CAL_STOPPING } bike_setup_step_t;
typedef enum { BIKE_CAL_BLOCK_NONE, BIKE_CAL_BLOCK_WHEEL, BIKE_CAL_BLOCK_CRANK,
    BIKE_CAL_BLOCK_WALK, BIKE_CAL_BLOCK_NO_DATA } bike_cal_block_t;
typedef enum { BIKE_KEY_NEXT, BIKE_KEY_UP, BIKE_KEY_DOWN, BIKE_KEY_BACK } bike_setup_key_t;
typedef enum { BIKE_REQ_NONE, BIKE_REQ_READ_P1, BIKE_REQ_WRITE_WHEEL,
    BIKE_REQ_WRITE_P1, BIKE_REQ_CAL_START, BIKE_REQ_CAL_REPORT,
    BIKE_REQ_CANCEL_LEVEL, BIKE_REQ_TORQUE_ZERO, BIKE_REQ_REFRESH_P1,
    BIKE_REQ_READ_BOOST, BIKE_REQ_WRITE_BOOST } bike_setup_request_t;
enum { BIKE_BATTERY_ROW_TYPE = 0, BIKE_BATTERY_ROW_CAPACITY, BIKE_BATTERY_ROW_CURRENT,
       BIKE_BATTERY_ROW_BOOST, BIKE_BATTERY_ROW_NEXT, BIKE_BATTERY_ROW_BACK, BIKE_BATTERY_ROWS };
/* Whether the extra battery current in Boost can be set on this motor. */
typedef enum { BIKE_BOOST_UNKNOWN, BIKE_BOOST_READY, BIKE_BOOST_OLD_MOTOR, BIKE_BOOST_NO_REPLY } bike_boost_state_t;
enum { BIKE_CAL_ROW_START = 0, BIKE_CAL_ROW_SKIP, BIKE_CAL_ROWS };

typedef struct {
    bike_setup_step_t step;
    bike_setup_request_t request, active;
    bike_battery_preset_t preset;
    uint8_t cursor;
    bool edit;
    bool repeat_active; /* transient: repeat steps clamp instead of wrapping */
    uint8_t p1[64], current_a, reason, stage;
    uint16_t capacity_mah;
    bike_boost_state_t boost_state;
    uint8_t boost_extra, boost_saved; /* 0.1 A above current_a while Boost runs; as edited / in the motor */
    uint8_t boost_checks;   /* questions left whether the motor has stored the new value */
    uint32_t boost_check_ms;
    uint32_t boost_tool_mark; /* boost_tool_frames() when the write started */
    bool boost_tool;        /* the value was not written: a service tool is talking */
    bool basic_calibration, start_accepted, stopped;
    uint32_t stopped_ms;
    bool stop_sent, stop_report;
    bool start_pending; /* Hardware START must be resolved before accepting STOP evidence. */
    uint32_t stop_ms;
    bool battery_only, calibration_only, p1_valid, safe, holding, cancel_pending;
    uint32_t hold_ms, due_ms, run_ms;
    bike_cal_block_t cal_block;
    const char *status;
    const char *cancel_status;
    bool result_shown; uint32_t result_ms;
} bike_setup_t;
void bike_setup_init(bike_setup_t *s);
void bike_setup_open(bike_setup_t *s, bool battery_only, bool calibration_only);
void bike_setup_key(bike_setup_t *s, bike_setup_key_t key, uint32_t now);
/* Fresh includes both telemetry samples and post-stop freshness. */
void bike_setup_tick(bike_setup_t *s, uint32_t now, bool wheel_stopped,
                     bool crank_stopped, bool walk_off, bool fresh, bool plus);
/* A calibration started before this display restarted: watch it, any key stops it. */
void bike_setup_adopt_calibration(bike_setup_t *s, uint8_t stage, uint32_t now);
const char *bike_setup_block_text(bike_cal_block_t block);
uint8_t bike_setup_hold_progress(const bike_setup_t *s, uint32_t now);
bool bike_setup_take_request(bike_setup_t *s, bike_setup_request_t *request);
void bike_setup_cancel_sent(bike_setup_t *s);
bool bike_setup_cal_live(const bike_setup_t *s);
void bike_setup_result(bike_setup_t *s, bool ok, const uint8_t data[64], uint32_t now);
typedef enum { BIKE_CAL_FAULT, BIKE_CAL_OK, BIKE_CAL_CANCELLED } bike_cal_verdict_t;
bike_cal_verdict_t bike_setup_verdict(const bike_setup_t *s);
/* One line under OK / FAULT / CANCELLED; the motor's reason (hc_reason) in plain words. */
const char *bike_setup_result_text(const bike_setup_t *s);
/* Seconds until the result screen closes by itself. */
uint8_t bike_setup_result_left(const bike_setup_t *s, uint32_t now);
/* SUMMARY: read-only value rows before SAVE and BACK. */
uint8_t bike_setup_summary_values(const bike_setup_t *s);
const char *bike_setup_title(bike_setup_step_t step);

#endif
