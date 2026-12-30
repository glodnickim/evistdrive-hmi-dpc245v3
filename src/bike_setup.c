/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "bike_setup.h"
#include "assist_profile.h"

/* 10S/11S/12S/13S/14S: 3.0 V/cell cutoff; 4.2 V/cell plus headroom,
 * capped at the existing 59 V default. P1 representation and 17 mV
 * quantization: motor src/parser.c parse_DPparams/parse_MOparams and
 * inc/config.h CAL_BAT_V. Whole-volt maxima round upward. 12S is 43 V:
 * the motor counts the cells from the nominal voltage. */
static const struct { uint8_t nominal, maximum; uint16_t cutoff_mv; } presets[] = {
    {36u, 44u, 30000u}, {40u, 48u, 33000u}, {43u, 52u, 36000u}, {48u, 56u, 39000u}, {52u, 59u, 42000u}
};
static uint16_t preset_cutoff(unsigned preset) {
    return (uint16_t)((presets[preset].cutoff_mv / 17u) * 17u);
}
/* The type whose voltages the motor holds now; anything else is CUSTOM. */
static bike_battery_preset_t preset_of(const uint8_t p1[64]) {
    for (unsigned i = 0u; i < sizeof(presets) / sizeof(presets[0]); ++i) {
        uint16_t cutoff = preset_cutoff(i);
        if (p1[0] == presets[i].nominal && p1[2] == presets[i].maximum &&
            p1[3] == (uint8_t)cutoff && p1[4] == (uint8_t)(cutoff >> 8)) return (bike_battery_preset_t)i;
    }
    return BIKE_BATTERY_CUSTOM;
}

bool bike_setup_battery_p1(uint8_t p1[64], bike_battery_preset_t preset,
                           uint16_t capacity_mah, uint8_t current_a) {
    if (!p1 || preset < BIKE_BATTERY_36 || preset > BIKE_BATTERY_CUSTOM ||
        capacity_mah < 1000u || capacity_mah > 60000u || current_a < 1u || current_a > 40u)
        return false;
    if (preset != BIKE_BATTERY_CUSTOM) {
        uint16_t cutoff = preset_cutoff(preset);
        p1[0] = presets[preset].nominal;
        p1[2] = presets[preset].maximum;
        p1[3] = (uint8_t)cutoff;
        p1[4] = (uint8_t)(cutoff >> 8);
    }
    p1[1] = current_a;
    p1[7] = (uint8_t)capacity_mah;
    p1[8] = (uint8_t)(capacity_mah >> 8);
    p1[63] = evist_assist_checksum(p1);
    return true;
}

static const char cal_ok[] = "CAL OK", cal_cancelled[] = "CANCELLED", cal_error[] = "CAL ERROR";

void bike_setup_init(bike_setup_t *s) {
    *s = (bike_setup_t){.status = ""};
}
void bike_setup_open(bike_setup_t *s, bool battery, bool cal) {
    bike_setup_init(s);
    s->battery_only = battery; s->calibration_only = cal;
    s->step = cal ? BIKE_CAL_INFO : battery ? BIKE_BATTERY_TYPE : BIKE_WHEEL;
    s->preset = BIKE_BATTERY_CUSTOM;
    if (!cal) s->request = BIKE_REQ_READ_P1;
}
bool bike_setup_cal_live(const bike_setup_t *s) {
    return s->step == BIKE_CAL_RUNNING || s->step == BIKE_CAL_RUNNING_UNCONFIRMED ||
           s->step == BIKE_CAL_STOPPING;
}
static void cal_cancel(bike_setup_t *s, uint32_t now) {
    if (s->cancel_pending) return;
    s->holding = false;
    s->cancel_status = cal_cancelled;
    if (bike_setup_cal_live(s)) {
        /* An in-flight report/start must finish, but cancellation has priority. */
        s->cancel_pending = true;
        s->request = BIKE_REQ_CANCEL_LEVEL;
        s->stop_sent = s->stop_report = false;
        s->step = BIKE_CAL_STOPPING; s->stop_ms = now; s->stopped = false;
        s->status = "STOPPING";
    } else {
        s->request = BIKE_REQ_NONE; s->step = BIKE_CAL_RESULT;
        s->status = cal_cancelled;
    }
}
static uint8_t setup_wrap_up(uint8_t v, uint8_t n) {
    return n == 0u ? 0u : (v == 0u ? (uint8_t)(n - 1u) : (uint8_t)(v - 1u));
}
static uint8_t setup_wrap_down(uint8_t v, uint8_t n) {
    return n == 0u ? 0u : (uint8_t)(((unsigned)v + 1u) % n);
}
static void setup_cycle_u8(uint8_t *v, uint8_t lo, uint8_t hi, bool up, bool repeat) {
    if (up) { if (*v < hi) ++*v; else if (!repeat) *v = lo; }
    else { if (*v > lo) --*v; else if (!repeat) *v = hi; }
}
static void setup_cycle_u16(uint16_t *v, uint16_t lo, uint16_t hi, uint16_t step, bool up, bool repeat) {
    if (up) { if (*v <= hi - step) *v = (uint16_t)(*v + step); else if (!repeat) *v = lo; }
    else { if (*v >= lo + step) *v = (uint16_t)(*v - step); else if (!repeat) *v = hi; }
}
uint8_t bike_setup_summary_values(const bike_setup_t *s) {
    return s->battery_only ? 4u : 6u;
}
static void save_failed(bike_setup_t *s, const char *status) {
    s->step = BIKE_SUMMARY; s->cursor = bike_setup_summary_values(s); s->edit = false;
    s->status = status;
}
static void save_done(bike_setup_t *s) {
    s->step = s->battery_only ? BIKE_DONE : BIKE_CAL_INFO;
    s->cursor = 0u; s->edit = false; s->status = "VERIFIED";
}
/* About 5 s in all; a question without an answer takes longer and counts as five. A motor at rest
 * normally stores at once. */
#define BIKE_BOOST_CHECKS   20u
#define BIKE_BOOST_SILENCE  5u
#define BIKE_BOOST_CHECK_MS 250u
static void boost_failed(bike_setup_t *s) {
    s->boost_checks = 0u;
    save_failed(s, s->boost_tool ? "UNPLUG TOOL, SAVE AGAIN" : "BATTERY OK, BOOST FAILED");
}
/* The motor uses a new Boost value at once but stores it a moment later, at standstill. Only its
 * own "stored" flag makes the save complete; until then switching off would bring the old one back. */
static void boost_stored(bike_setup_t *s, bool ok, const uint8_t *d, uint32_t now) {
    if (s->boost_tool) { boost_failed(s); return; } /* the answer may be meant for the tool */
    if (ok && d && d[0] == 2u && d[4] != s->boost_extra) { s->boost_saved = d[4]; boost_failed(s); return; }
    if (ok && d && d[0] == 2u && (d[6] & 1u)) { s->boost_checks = 0u; s->boost_saved = s->boost_extra; save_done(s); return; }
    uint8_t used = ok ? 1u : BIKE_BOOST_SILENCE;
    s->boost_checks = s->boost_checks > used ? (uint8_t)(s->boost_checks - used) : 0u;
    if (s->boost_checks) { s->boost_check_ms = now + BIKE_BOOST_CHECK_MS; return; }
    save_failed(s, "BOOST NOT STORED, KEEP ON");
}
/* Read-only SUMMARY rows: battery values and, in the full wizard, wheel values. */
void bike_setup_key(bike_setup_t *s, bike_setup_key_t key, uint32_t now) {
    (void)now;
    if (s->step == BIKE_TORQUE_WAIT) return;
    if (s->step == BIKE_TORQUE_CONFIRM || s->step == BIKE_TORQUE_RESULT) {
        if (key != BIKE_KEY_NEXT || s->step == BIKE_TORQUE_RESULT) {
            s->step = BIKE_IDLE; s->request = BIKE_REQ_NONE; return;
        }
        if (!s->safe) { s->status = "STOP / WALK OFF"; return; }
        s->step = BIKE_TORQUE_WAIT; s->request = BIKE_REQ_TORQUE_ZERO;
        s->status = "WAITING FOR ACK"; return;
    }
    if (bike_setup_cal_live(s) || s->step == BIKE_CAL_COUNTDOWN) {
        cal_cancel(s, now); return;
    }
    /* An older motor lets the Boost question time out; the keys do not wait for it. */
    if (s->step == BIKE_SAVING || (s->active != BIKE_REQ_NONE && s->active != BIKE_REQ_READ_BOOST)) return;
    if (key == BIKE_KEY_BACK) { s->step = BIKE_IDLE; s->holding = false; s->edit = false; return; }
    bool up = key == BIKE_KEY_UP, down = key == BIKE_KEY_DOWN, next = key == BIKE_KEY_NEXT;
    if (s->step == BIKE_BATTERY_TYPE) {
        if (s->edit) {
            if (next) { s->edit = false; return; }
            if (up || down) {
                if (s->cursor == BIKE_BATTERY_ROW_TYPE) {
                    uint8_t preset = (uint8_t)s->preset;
                    setup_cycle_u8(&preset, BIKE_BATTERY_36, BIKE_BATTERY_CUSTOM, up, s->repeat_active);
                    s->preset = (bike_battery_preset_t)preset;
                } else if (s->cursor == BIKE_BATTERY_ROW_CAPACITY) {
                    setup_cycle_u16(&s->capacity_mah, 1000u, 60000u, 100u, up, s->repeat_active);
                } else if (s->cursor == BIKE_BATTERY_ROW_CURRENT) {
                    setup_cycle_u8(&s->current_a, 1u, 40u, up, s->repeat_active);
                } else if (s->cursor == BIKE_BATTERY_ROW_BOOST) {
                    uint16_t extra = s->boost_extra;
                    setup_cycle_u16(&extra, 0u, 200u, 5u, up, s->repeat_active);
                    s->boost_extra = (uint8_t)extra;
                }
            }
            return;
        }
        if (up) { s->cursor = setup_wrap_up(s->cursor, BIKE_BATTERY_ROWS); return; }
        if (down) { s->cursor = setup_wrap_down(s->cursor, BIKE_BATTERY_ROWS); return; }
        if (!next) return;
        if (s->cursor == BIKE_BATTERY_ROW_NEXT) {
            if (!s->p1_valid) { s->request = BIKE_REQ_READ_P1; s->status = "READ FIRST"; return; }
            s->step = BIKE_SUMMARY; s->cursor = 0u; s->edit = false; s->status = ""; return;
        }
        if (s->cursor == BIKE_BATTERY_ROW_BACK) {
            s->step = s->battery_only ? BIKE_IDLE : BIKE_WHEEL;
            s->cursor = 0u; s->edit = false; s->request = BIKE_REQ_NONE; s->status = "";
            return;
        }
        if (s->cursor == BIKE_BATTERY_ROW_BOOST && s->boost_state != BIKE_BOOST_READY) {
            /* The row says why it cannot be set; POWER asks the motor again. */
            s->request = s->p1_valid ? BIKE_REQ_READ_BOOST : BIKE_REQ_READ_P1;
            return;
        }
        s->edit = true;
        return;
    }
    if (s->step == BIKE_SUMMARY) {
        uint8_t values = bike_setup_summary_values(s), rows = (uint8_t)(values + 2u);
        if (up) { s->cursor = setup_wrap_up(s->cursor, rows); return; }
        if (down) { s->cursor = setup_wrap_down(s->cursor, rows); return; }
        if (!next) return;
        if (s->cursor == values) {
            if (!s->p1_valid || !bike_setup_battery_p1(s->p1, s->preset, s->capacity_mah, s->current_a)) {
                s->status = "BATTERY RANGE ERROR"; return;
            }
            s->step = BIKE_SAVING;
            s->request = s->battery_only ? BIKE_REQ_REFRESH_P1 : BIKE_REQ_WRITE_WHEEL;
            s->status = "SAVING"; return;
        }
        if (s->cursor == (uint8_t)(values + 1u)) {
            s->step = BIKE_BATTERY_TYPE; s->cursor = 0u; s->edit = false; s->status = "";
        }
        return;
    }
    if (s->step == BIKE_CAL_INFO) {
        if (up) { s->cursor = setup_wrap_up(s->cursor, BIKE_CAL_ROWS); return; }
        if (down) { s->cursor = setup_wrap_down(s->cursor, BIKE_CAL_ROWS); return; }
        if (!next) return;
        if (s->cursor == BIKE_CAL_ROW_START) {
            if (!s->safe) { s->status = "STOP / WALK OFF"; return; }
            s->step = BIKE_CAL_WARNING; s->holding = false; s->status = ""; return;
        }
        s->step = BIKE_DONE; s->cursor = 0u; s->status = ""; return;
    }
    if (!next) return;
    switch (s->step) {
    case BIKE_WHEEL: s->step = BIKE_BATTERY_TYPE; s->cursor = 0u; s->edit = false; break;
    case BIKE_CAL_RESULT: s->step = s->basic_calibration ? BIKE_DONE : BIKE_IDLE; break;
    case BIKE_DONE: s->step = BIKE_IDLE; break;
    default: break;
    }
}
void bike_setup_adopt_calibration(bike_setup_t *s, uint8_t stage, uint32_t now) {
    s->step = BIKE_CAL_RUNNING; s->request = s->active = BIKE_REQ_NONE;
    s->start_accepted = true; s->run_ms = s->due_ms = now;
    s->stage = stage; s->status = "RUNNING";
}
bike_cal_verdict_t bike_setup_verdict(const bike_setup_t *s) {
    return s->status == cal_ok ? BIKE_CAL_OK : s->status == cal_cancelled ? BIKE_CAL_CANCELLED : BIKE_CAL_FAULT;
}
const char *bike_setup_result_text(const bike_setup_t *s) {
    static const char *const text[] = {"", "MOTOR BUSY", "WHEEL OR CRANK MOVED", "CURRENT SENSOR", "MOTOR ERROR",
        "PEDAL PRESSED", "", "TOOK TOO LONG", "POSITION SENSOR", "POSITION SENSOR", "POSITION SENSOR",
        "POSITION SENSOR", "POSITION SENSOR", "MOTOR SETTINGS", "NO STABLE RESULT", "WRONG DIRECTION"};
    if (s->status == cal_ok) return "CALIBRATION DONE";
    if (s->status == cal_cancelled) return "CALIBRATION STOPPED";
    if (s->status == cal_error && s->reason < sizeof(text)/sizeof(text[0]) && text[s->reason][0]) return text[s->reason];
    return s->status;
}
/* A fault stays longer: there is something to read. */
static uint32_t result_time(const bike_setup_t *s) {
    return bike_setup_verdict(s) == BIKE_CAL_FAULT ? 15000u : 5000u;
}
uint8_t bike_setup_result_left(const bike_setup_t *s, uint32_t now) {
    int32_t gone = s->result_shown ? (int32_t)(now - s->result_ms) : 0;
    uint32_t all = result_time(s);
    return gone >= (int32_t)all ? 0u : (uint8_t)((all - (uint32_t)(gone > 0 ? gone : 0) + 999u) / 1000u);
}
const char *bike_setup_block_text(bike_cal_block_t block) {
    static const char *const text[] = {"", "STOP WHEEL", "STOP CRANK", "WALK OFF", "NO MOTOR DATA"};
    return (unsigned)block < sizeof(text)/sizeof(text[0]) ? text[block] : "";
}
uint8_t bike_setup_hold_progress(const bike_setup_t *s, uint32_t now) {
    if (!s->holding) return 0u;
    uint32_t elapsed = (uint32_t)(now - s->hold_ms);
    return elapsed >= 2000u ? 100u : (uint8_t)(elapsed / 20u);
}
void bike_setup_tick(bike_setup_t *s, uint32_t now, bool wheel_stopped,
                     bool crank_stopped, bool walk_off, bool fresh, bool plus) {
    bool safe = wheel_stopped && crank_stopped && walk_off && fresh;
    s->cal_block = !fresh ? BIKE_CAL_BLOCK_NO_DATA : !wheel_stopped ? BIKE_CAL_BLOCK_WHEEL :
        !crank_stopped ? BIKE_CAL_BLOCK_CRANK : !walk_off ? BIKE_CAL_BLOCK_WALK : BIKE_CAL_BLOCK_NONE;
    s->safe = safe;
    if (s->step != BIKE_CAL_RESULT) s->result_shown = false;
    else if (!s->basic_calibration) {
        if (!s->result_shown) { s->result_shown = true; s->result_ms = now; }
        else if ((uint32_t)(now - s->result_ms) >= result_time(s)) s->step = BIKE_IDLE;
        return;
    }
    if (s->step == BIKE_SAVING && s->boost_checks && !s->request && !s->active &&
        (int32_t)(now - s->boost_check_ms) >= 0) s->request = BIKE_REQ_READ_BOOST;
    if (s->step == BIKE_CAL_WARNING) {
        if (!safe) { s->holding=false;s->status=bike_setup_block_text(s->cal_block);return; }
        s->status="";
        if (!plus) { s->holding = false; return; }
        if (!s->holding) { s->holding = true; s->hold_ms = now; }
        if ((uint32_t)(now - s->hold_ms) >= 2000u) {
            s->step = BIKE_CAL_COUNTDOWN; s->due_ms = now + 3000u;
            s->holding = false;
        }
    } else if (s->step == BIKE_CAL_COUNTDOWN) {
        if (!safe) { cal_cancel(s, now); s->status = bike_setup_block_text(s->cal_block); return; }
        if ((int32_t)(now - s->due_ms) >= 0) {
            s->step = BIKE_CAL_RUNNING; s->run_ms = now;
            s->request = BIKE_REQ_CAL_START; s->status = "STARTING";
        }
    } else if (s->step == BIKE_CAL_STOPPING) {
        s->status = (uint32_t)(now - s->stop_ms) >= 5000u ?
            "STOP NOT CONFIRMED / SWITCH OFF BIKE" : "STOPPING";
        if (s->basic_calibration) {
            if (!safe || !s->stop_sent || s->start_pending) s->stopped = false;
            else if (!s->stopped) { s->stopped = true; s->stopped_ms = now; }
            /* These motors give no report: still crank/wheel for 2 s AND at least 5 s since
             * STOP, because a calibration's align phase is also still (review R2 P2-2). */
            else if ((uint32_t)(now - s->stopped_ms) >= 2000u && (uint32_t)(now - s->stop_ms) >= 5000u) {
                s->cancel_pending = false; s->request = BIKE_REQ_NONE;
                s->step = BIKE_CAL_RESULT; s->status = s->cancel_status;
            }
        } else if (s->stop_sent && !s->active && (int32_t)(now - s->due_ms) >= 0)
            s->request = BIKE_REQ_CAL_REPORT;
    } else if (bike_setup_cal_live(s) && !s->cancel_pending) {
        /* Cadence/speed may rise during calibration: only guard before START.
         * The motor owns brake/load/Walk interlocks while running. */
        if ((uint32_t)(now - s->run_ms) >= 120000u) { cal_cancel(s, now); s->cancel_status="CAL TIMEOUT"; return; }
        if (s->step == BIKE_CAL_RUNNING_UNCONFIRMED) return;
        if (s->basic_calibration) {
            if (!s->start_accepted || s->start_pending) return;
            s->status = "WAIT UNTIL MOTOR STOPS";
            if (!safe) s->stopped = false;
            else if (!s->stopped) { s->stopped = true; s->stopped_ms = now; }
            /* No report from these motors: the align/slow sweep is also still, so only
             * call it over after 20 s and say what is known (review R2 P2-2). */
            else if ((uint32_t)(now - s->stopped_ms) >= 2000u && (uint32_t)(now - s->run_ms) >= 20000u) {
                s->step = BIKE_CAL_RESULT; s->status = "MOTOR STOPPED";
            }
            return;
        }
        if (!s->request && !s->active && (int32_t)(now - s->due_ms) >= 0)
            s->request = BIKE_REQ_CAL_REPORT;
    }
}
bool bike_setup_take_request(bike_setup_t *s, bike_setup_request_t *r) {
    if (!s->request || s->active) return false;
    if (s->request == BIKE_REQ_CAL_REPORT)
        s->stop_report = s->cancel_pending && s->stop_sent && !s->start_pending;
    *r = s->active = s->request; s->request = BIKE_REQ_NONE; return true;
}
void bike_setup_cancel_sent(bike_setup_t *s) {
    /* Enqueueing STOP is not evidence that the controller has accepted it. */
    s->stop_sent = true;
    if (s->request == BIKE_REQ_CANCEL_LEVEL) s->request = BIKE_REQ_NONE;
}
void bike_setup_result(bike_setup_t *s, bool ok, const uint8_t d[64], uint32_t now) {
    bike_setup_request_t r = s->active; s->active = BIKE_REQ_NONE;
    if (r == BIKE_REQ_TORQUE_ZERO) {
        s->step = BIKE_TORQUE_RESULT;
        s->status = ok ? "ACCEPTED" : "NO RESPONSE"; return;
    }
    if (r == BIKE_REQ_READ_P1 || r == BIKE_REQ_REFRESH_P1) {
        s->p1_valid = ok && d && evist_assist_block_valid(d);
        if (!s->p1_valid) {
            if (r == BIKE_REQ_REFRESH_P1) save_failed(s, "BATTERY READ FAILED");
            s->status = "BATTERY READ FAILED"; return;
        }
        for (unsigned i = 0; i < 64u; ++i) s->p1[i] = d[i];
        if (r == BIKE_REQ_REFRESH_P1) {
            if (!bike_setup_battery_p1(s->p1, s->preset, s->capacity_mah, s->current_a)) {
                save_failed(s, "BATTERY RANGE ERROR"); return;
            }
            s->request = BIKE_REQ_WRITE_P1; return;
        }
        s->capacity_mah = (uint16_t)(d[7] | ((uint16_t)d[8] << 8)); s->current_a = d[1];
        s->preset = preset_of(d);
        s->request = BIKE_REQ_READ_BOOST;
        s->status = ""; return;
    }
    if (r == BIKE_REQ_READ_BOOST) {
        if (s->step == BIKE_SAVING && s->boost_checks) { boost_stored(s, ok, d, now); return; }
        s->boost_state = !ok || !d ? BIKE_BOOST_NO_REPLY : d[0] == 2u ? BIKE_BOOST_READY : BIKE_BOOST_OLD_MOTOR;
        s->boost_extra = s->boost_saved = s->boost_state == BIKE_BOOST_READY ? d[4] : 0u;
        return;
    }
    if (r == BIKE_REQ_WRITE_BOOST) {
        /* The battery is already saved and checked; only this value is missing. */
        if (!ok) { boost_failed(s); return; }
        s->boost_checks = BIKE_BOOST_CHECKS; boost_stored(s, true, d, now); return;
    }
    if (r == BIKE_REQ_WRITE_P1 || r == BIKE_REQ_WRITE_WHEEL) {
        if (!ok) {
            save_failed(s, "SAVE FAILED - RETRY"); return;
        }
        if (r == BIKE_REQ_WRITE_WHEEL) { s->request = BIKE_REQ_REFRESH_P1; return; }
        if (s->boost_state == BIKE_BOOST_READY && s->boost_extra != s->boost_saved) {
            s->boost_tool = false; s->request = BIKE_REQ_WRITE_BOOST; return;
        }
        save_done(s); return;
    }
    if (r == BIKE_REQ_CANCEL_LEVEL) {
        if (!ok) { s->request = BIKE_REQ_CANCEL_LEVEL; return; }
        bike_setup_cancel_sent(s); return;
    }
    if (s->cancel_pending) {
        if (r == BIKE_REQ_CAL_REPORT) {
            s->due_ms = now + 500u;
            if (ok && d && d[39] == 0u && s->stop_report && !s->start_pending) {
                s->cancel_pending = false; s->request = BIKE_REQ_NONE;
                s->step = BIKE_CAL_RESULT; s->status = s->cancel_status;
            }
        }
        return;
    }
    if (s->step==BIKE_CAL_RESULT) return;
    if (!ok) {
        if (r == BIKE_REQ_CAL_START) {
            s->step = BIKE_CAL_RUNNING_UNCONFIRMED;
            s->status = "NO REPLY - PRESS ANY KEY TO STOP"; return;
        }
        cal_cancel(s, now); s->cancel_status = "CAL COMM ERROR"; return;
    }
    if (r == BIKE_REQ_CAL_START) { s->due_ms = now; s->start_accepted = true; s->status = s->basic_calibration ? "START ACCEPTED" : "RUNNING"; return; }
    if (r == BIKE_REQ_CAL_REPORT && d) {
        s->reason = d[37]; s->stage = d[39]; s->due_ms = now + 500u;
        if (d[3] == 1u && d[39] == 0u && !s->start_pending) {
            s->step = BIKE_CAL_RESULT;
            s->status = d[37] == 6u ? cal_cancelled : d[37] ? cal_error :
                        d[38] == 3u ? cal_ok : "CAL SAVE FAILED";
        } else s->status = d[3] == 2u ? "OFFSET" : "SWEEP";
    }
}
const char *bike_setup_title(bike_setup_step_t step) {
    static const char *const titles[] = {"SETUP", "WHEEL", "BATTERY", "CAPACITY MAH",
        "CURRENT A", "SUMMARY / SAVE", "SAVING", "LIFT REAR WHEEL", "MOTOR WILL START",
        "COUNTDOWN", "CALIBRATING", "CAL RESULT", "DONE", "TORQUE ZERO", "TORQUE ZERO", "TORQUE ZERO", "CALIBRATING", "STOPPING"};
    return (unsigned)step < sizeof(titles)/sizeof(titles[0]) ? titles[step] : "SETUP";
}
