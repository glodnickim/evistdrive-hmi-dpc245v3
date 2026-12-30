/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Battery page against a motor that answers like the real one: a captured 0x6011 block whose unused
 * SPEED slots are 0 and whose unused POWER slots it overwrites. An all-zero block hid that every
 * battery save was refused before a frame left. */
#include "dpc245_app.h"
#include "assist_profile.h"
#include "boost.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const uint8_t captured[64] = {
    0x28,0x0F,0x3B,0xA8,0x57,0x00,0x00,0xB0, 0x36,0x42,0xFF,0xFF,0x0A,0x00,0x01,0x00,
    0x00,0x00,0x00,0x50,0x01,0xFF,0x00,0x00, 0xCA,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x08,0x17,0x19,0x64,0x01,0x09, 0x0F,0x14,0x1E,0x28,0x3C,0x3C,0x46,0x50,
    0x64,0x00,0x64,0x00,0x64,0x00,0x64,0x00, 0x64,0x64,0x00,0x00,0x1E,0x00,0x00,0x4F };
enum { MOTOR_NO_BOOST, MOTOR_BOOST_V1, MOTOR_BOOST_V2, MOTOR_BOOST_REFUSES };
/* flash_ms: how long after a Boost write the motor stores it; short_ack: answers a write without data. */
static struct { uint8_t p1[64], rx[64], boost[8], flash[8]; unsigned at, writes, p1_writes; int kind; uint32_t flash_ms, written; bool short_ack; unsigned silent_from; } motor; /* silent_from: Boost frame number after which no answer comes */
static bool bus_blocked;
static unsigned boost_frames, tool_at; /* a service tool sends a frame just before this Boost frame */
static dpc245_app_t app; static evist_ctrl_txn_t txn; static uint32_t now;

static void motor_boost(uint8_t version, uint8_t current) {
    boost_settings_t s = {7u, 30u, 20u, current, 1u};
    if (version == 2u) boost_encode_extra(&s, motor.boost); else boost_encode(&s, motor.boost);
}
static void motor_init(int kind) {
    memset(&motor, 0, sizeof motor); memcpy(motor.p1, captured, 64u); motor.kind = kind;
    motor_boost(kind == MOTOR_BOOST_V1 ? 1u : 2u, kind == MOTOR_BOOST_V1 ? 160u : 20u); memcpy(motor.flash, motor.boost, 8u);
    boost_frames = tool_at = 0u; now += BOOST_TOOL_QUIET_MS;
}
static void tool_frame(void) {
    bafang_can_frame_t f = {.id = bafang_can_id_encode((bafang_can_id_t){.src = BAFANG_NODE_BESST, .dst = BAFANG_NODE_CONTROLLER, .type = BAFANG_CAN_OP_READ, .cmd = 0x60u, .sub = 0x38u})};
    evist_ctrl_txn_on_frame(&txn, &f, now);
}
static bafang_can_frame_t from_motor(uint8_t dst, uint8_t type, uint8_t sub) {
    return (bafang_can_frame_t){.id = bafang_can_id_encode((bafang_can_id_t){.src = BAFANG_NODE_CONTROLLER, .dst = dst, .type = type, .cmd = 0x60u, .sub = sub})};
}
/* CRC-8, polynomial 0x07, as the motor calculates it (independent of the display's encoder). */
static void motor_crc(uint8_t d[8]) {
    uint8_t c = 0u; for (unsigned i = 0; i < 7u; i++) { c ^= d[i]; for (unsigned b = 0; b < 8u; b++) c = (uint8_t)(c & 0x80u ? (c << 1) ^ 7u : c << 1); } d[7] = c;
}
static void motor_rx(const bafang_can_frame_t *f) {
    static const uint8_t own_power[4] = {15u, 30u, 60u, 70u};
    bafang_can_id_t id = bafang_can_id_decode(f->id); bafang_can_frame_t a;
    if (id.cmd == 0x60u && id.sub == 0x38u) {
        if (motor.kind == MOTOR_NO_BOOST || (motor.silent_from && boost_frames >= motor.silent_from)) return;
        assert(id.src == BAFANG_NODE_BESST);
        /* The reply to the display's own periodic question must not be taken for this one. */
        a = from_motor(BAFANG_NODE_HMI, BAFANG_CAN_OP_NORMAL_ACK, 0x38u); a.dlc = 8u;
        boost_settings_t other = {0u, 10u, 5u, 0u, 1u}; boost_encode(&other, a.data); evist_ctrl_txn_on_frame(&txn, &a, now);
        if (id.type == BAFANG_CAN_OP_WRITE) {
            boost_settings_t s; motor.writes++; assert(f->dlc == 8u && f->data[6] == 0u && boost_decode_extra(f->data, 8u, &s));
            assert(motor.kind != MOTOR_BOOST_V1); /* an older motor is never written */
            if (motor.kind == MOTOR_BOOST_REFUSES) { a = from_motor(BAFANG_NODE_BESST, BAFANG_CAN_OP_ERROR_ACK, 0x38u); evist_ctrl_txn_on_frame(&txn, &a, now); return; }
            assert(s.flags == 7u && s.seconds == 30u && s.strength == 20u); /* only the current changes */
            memcpy(motor.boost, f->data, 8u); motor.written = now;
        } else assert(f->dlc == 0u);
        a = from_motor(BAFANG_NODE_BESST, BAFANG_CAN_OP_NORMAL_ACK, 0x38u); a.dlc = 8u;
        if (motor.kind == MOTOR_BOOST_V2) { /* the reply tells whether flash holds the value already */
            if (motor.boost[4] != motor.flash[4] && now - motor.written >= motor.flash_ms) memcpy(motor.flash, motor.boost, 8u);
            boost_settings_t s = {7u, 30u, 20u, motor.boost[4], motor.boost[4] == motor.flash[4]}; boost_encode_extra(&s, a.data);
            a.data[6] = s.persisted; motor_crc(a.data);
        } else memcpy(a.data, motor.boost, 8u);
        if (motor.short_ack && id.type == BAFANG_CAN_OP_WRITE) a.dlc = 0u;
        evist_ctrl_txn_on_frame(&txn, &a, now); return;
    }
    if (id.type == BAFANG_CAN_OP_READ && id.sub == 0x11u) {
        a = from_motor(BAFANG_NODE_HMI, BAFANG_CAN_OP_MULTIFRAME_START, 0x11u); a.dlc = 1u; a.data[0] = 64u; evist_ctrl_txn_on_frame(&txn, &a, now);
        bafang_service_message_t m = {0}; m.src = BAFANG_NODE_CONTROLLER; m.dst = BAFANG_NODE_HMI; m.cmd = 0x60u; m.sub = 0x11u; m.len = 64u;
        memcpy(m.data, motor.p1, 64u); evist_ctrl_txn_on_service(&txn, &m, now); return;
    }
    if (id.type == BAFANG_CAN_OP_WRITE && id.sub == 0x11u) { motor.at = 0u; return; }
    memcpy(motor.rx + motor.at, f->data, 8u); motor.at += 8u;
    if (id.type != BAFANG_CAN_OP_MULTIFRAME_END) return;
    assert(motor.at == 64u && evist_assist_block_valid(motor.rx)); motor.p1_writes++;
    memcpy(motor.p1, motor.rx, 64u); for (unsigned i = 0; i < 4u; i++) motor.p1[40u + 2u * i] = own_power[i];
    motor.p1[63] = evist_assist_checksum(motor.p1);
    a = from_motor(BAFANG_NODE_HMI, BAFANG_CAN_OP_NORMAL_ACK, 0x11u); evist_ctrl_txn_on_frame(&txn, &a, now);
}
static void run_for(unsigned ms) {
    for (unsigned i = 0; i < ms; i++, now++) {
        bafang_can_frame_t f; evist_txn_result_t r; uint8_t d[64];
        bike_setup_tick(&app.setup, now, true, true, true, true, false);
        (void)dpc245_app_setup_start_txn(&app, &txn, true, now);
        evist_ctrl_txn_tick(&txn, now);
        if (!bus_blocked && dpc245_app_setup_next_tx(&app, &txn, now, &f)) {
            bafang_can_id_t id = bafang_can_id_decode(f.id);
            if (id.sub == 0x38u && ++boost_frames == tool_at) tool_frame();
            motor_rx(&f);
        }
        if (evist_ctrl_txn_take_result(&txn, 0, &r, d)) dpc245_app_setup_result(&app, r, d, now);
    }
}
static void run(void) { run_for(9000u); }
static void open_page(void) {
    dpc245_settings_t st; dpc245_settings_defaults(&st); memset(&app, 0, sizeof app); dpc245_app_init(&app, &st);
    app.preferences.firmware_profile = app.setup_profile = EVIST_PROFILE_EVISTDRIVE; app.setup_boot_checked = true;
    evist_ctrl_txn_init(&txn); app.screen = DPC245_APP_SCREEN_SETUP_MENU; app.selection = 2u;
    dpc245_app_key(&app, DPC245_APP_KEY_POWER); run(); assert(app.setup.p1_valid);
}
static void save(void) {
    while (app.setup.cursor != BIKE_BATTERY_ROW_NEXT) dpc245_app_key(&app, DPC245_APP_KEY_DOWN);
    dpc245_app_key(&app, DPC245_APP_KEY_POWER); assert(app.setup.step == BIKE_SUMMARY);
    while (app.setup.cursor != bike_setup_summary_values(&app.setup)) dpc245_app_key(&app, DPC245_APP_KEY_DOWN);
    dpc245_app_key(&app, DPC245_APP_KEY_POWER); assert(app.setup.step == BIKE_SAVING); run();
}
static void battery(void) {
    static const uint8_t want[][2] = {{36u, 44u}, {40u, 48u}, {43u, 52u}, {48u, 56u}, {52u, 59u}, {0x28u, 0x3Bu}};
    for (unsigned preset = 0; preset <= BIKE_BATTERY_CUSTOM; preset++) for (int kind = MOTOR_NO_BOOST; kind <= MOTOR_BOOST_V2; kind++) {
        motor_init(kind); open_page(); assert(app.setup.preset == BIKE_BATTERY_CUSTOM);
        assert(app.setup.capacity_mah == 14000u && app.setup.current_a == 15u);
        app.setup.preset = (bike_battery_preset_t)preset; app.setup.capacity_mah = 17500u; app.setup.current_a = 22u; save();
        assert(app.setup.step == BIKE_DONE && !strcmp(app.setup.status, "VERIFIED") && motor.p1_writes == 1u);
        assert(motor.p1[0] == want[preset][0] && motor.p1[2] == want[preset][1] && motor.p1[1] == 22u);
        assert((motor.p1[7] | motor.p1[8] << 8) == 17500 && !memcmp(motor.p1 + 40, captured + 40, 18u));
        assert(motor.writes == 0u); /* Boost was not touched */
        open_page(); assert(app.setup.preset == (bike_battery_preset_t)preset); /* the stored type is shown, not CUSTOM */
    }
}
static void boost_extra(void) {
    motor_init(MOTOR_BOOST_V2); open_page();
    assert(app.setup.boost_state == BIKE_BOOST_READY && app.setup.boost_extra == 20u);
    for (unsigned i = 0; i < 3u; i++) dpc245_app_key(&app, DPC245_APP_KEY_DOWN);
    assert(app.setup.cursor == BIKE_BATTERY_ROW_BOOST);
    dpc245_app_key(&app, DPC245_APP_KEY_POWER); assert(app.setup.edit);
    dpc245_app_key(&app, DPC245_APP_KEY_UP); assert(app.setup.boost_extra == 25u);
    for (unsigned i = 0; i < 5u; i++) dpc245_app_key(&app, DPC245_APP_KEY_DOWN);
    assert(app.setup.boost_extra == 0u); dpc245_app_key(&app, DPC245_APP_KEY_DOWN); assert(app.setup.boost_extra == 200u);
    dpc245_app_key(&app, DPC245_APP_KEY_POWER); assert(!app.setup.edit); save();
    assert(app.setup.step == BIKE_DONE && motor.writes == 1u && motor.boost[0] == 2u && motor.boost[4] == 200u);
    /* The battery is stored and the Boost value refused: the screen says exactly that; SAVE repeats. */
    motor_init(MOTOR_BOOST_REFUSES); open_page(); app.setup.boost_extra = 50u; app.setup.current_a = 18u; save();
    assert(app.setup.step == BIKE_SUMMARY && !strcmp(app.setup.status, "BATTERY OK, BOOST FAILED") && motor.p1[1] == 18u && motor.boost[4] == 20u);
    motor.kind = MOTOR_BOOST_V2; dpc245_app_key(&app, DPC245_APP_KEY_POWER); run();
    assert(app.setup.step == BIKE_DONE && !strcmp(app.setup.status, "VERIFIED") && motor.boost[4] == 50u);
    /* Older or silent motor: locked with a reason, POWER asks again. */
    for (int kind = MOTOR_NO_BOOST; kind <= MOTOR_BOOST_V1; kind++) {
        motor_init(kind); open_page(); assert(app.setup.boost_state == (kind ? BIKE_BOOST_OLD_MOTOR : BIKE_BOOST_NO_REPLY));
        app.setup.cursor = BIKE_BATTERY_ROW_BOOST; dpc245_app_key(&app, DPC245_APP_KEY_POWER);
        assert(!app.setup.edit && app.setup.request == BIKE_REQ_READ_BOOST);
        motor.kind = MOTOR_BOOST_V2; motor_boost(2u, 35u); run(); assert(app.setup.boost_state == BIKE_BOOST_READY && app.setup.boost_extra == 35u);
    }
    /* Keys work while that question is still open. */
    motor_init(MOTOR_NO_BOOST); open_page(); app.setup.request = BIKE_REQ_READ_BOOST;
    assert(dpc245_app_setup_start_txn(&app, &txn, true, now) && app.setup.active == BIKE_REQ_READ_BOOST);
    uint8_t cursor = app.setup.cursor; dpc245_app_key(&app, DPC245_APP_KEY_DOWN); assert(app.setup.cursor == cursor + 1u); save();
    assert(app.setup.step == BIKE_DONE && !strcmp(app.setup.status, "VERIFIED"));
}
/* "VERIFIED" only when the value is in flash: the bike may be switched off right after it. */
static void boost_storage(void) {
    static const uint32_t delay[] = {0u, 100u, 1500u, 4000u, 60000u};
    for (unsigned i = 0; i < 5u; i++) {
        motor_init(MOTOR_BOOST_V2); motor.flash_ms = delay[i]; open_page(); app.setup.boost_extra = 60u; app.setup.cursor = BIKE_BATTERY_ROW_NEXT;
        dpc245_app_key(&app, DPC245_APP_KEY_POWER); app.setup.cursor = bike_setup_summary_values(&app.setup); dpc245_app_key(&app, DPC245_APP_KEY_POWER);
        for (unsigned ms = 0; ms < 12000u && app.setup.step == BIKE_SAVING; ms++) {
            run_for(1u); if (app.setup.step == BIKE_DONE) assert(motor.flash[4] == 60u);
        }
        if (i < 4u) assert(app.setup.step == BIKE_DONE && !strcmp(app.setup.status, "VERIFIED"));
        else {
            assert(app.setup.step == BIKE_SUMMARY && !strcmp(app.setup.status, "BOOST NOT STORED, KEEP ON") && motor.flash[4] == 20u);
            motor.flash_ms = 0u; dpc245_app_key(&app, DPC245_APP_KEY_POWER); run(); /* SAVE again finishes it */
            assert(app.setup.step == BIKE_DONE && motor.flash[4] == 60u);
        }
    }
    /* A write answer without the complete block proves nothing. */
    motor_init(MOTOR_BOOST_V2); motor.short_ack = true; open_page(); app.setup.boost_extra = 60u; save();
    assert(app.setup.step == BIKE_SUMMARY && !strcmp(app.setup.status, "BATTERY OK, BOOST FAILED"));
}
/* Service tools use the same node: the display never writes over their change. */
static void service_tool(void) {
    motor_init(MOTOR_BOOST_V2); open_page(); app.setup.boost_extra = 60u; tool_frame(); save();
    assert(app.setup.step == BIKE_SUMMARY && !strcmp(app.setup.status, "UNPLUG TOOL, SAVE AGAIN"));
    assert(motor.p1_writes == 1u && motor.writes == 0u); /* the battery is stored, Boost was not even asked */
    for (unsigned at = 1u; at <= 3u; at++) { /* before our read, our write and our check */
        motor_init(MOTOR_BOOST_V2); open_page(); app.setup.boost_extra = 60u; boost_frames = 0u; tool_at = at; save();
        assert(app.setup.step == BIKE_SUMMARY && !strcmp(app.setup.status, "UNPLUG TOOL, SAVE AGAIN"));
        assert(motor.p1_writes == 1u && motor.writes == (at >= 2u ? 1u : 0u));
        now += BOOST_TOOL_QUIET_MS; dpc245_app_key(&app, DPC245_APP_KEY_POWER); run();
        assert(app.setup.step == BIKE_DONE && !strcmp(app.setup.status, "VERIFIED") && motor.flash[4] == 60u);
    }
    /* While the wizard waits for the motor to store the value: before and between its questions, and
     * with an answer meant for the tool that says "stored". */
    for (unsigned c = 0; c < 6u; c++) {
        motor_init(MOTOR_BOOST_V2); open_page(); motor.flash_ms = 2000u; app.setup.boost_extra = 60u; boost_frames = 0u; tool_at = c < 3u ? 4u + 2u * c : 0u;
        app.setup.cursor = BIKE_BATTERY_ROW_NEXT; dpc245_app_key(&app, DPC245_APP_KEY_POWER); app.setup.cursor = bike_setup_summary_values(&app.setup); dpc245_app_key(&app, DPC245_APP_KEY_POWER);
        if (c >= 3u) {
            while (!app.setup.boost_checks || app.setup.active || app.setup.request) run_for(1u);
            run_for(c == 4u ? 200u : 20u); tool_frame();
            if (c == 5u) { while (app.setup.active != BIKE_REQ_READ_BOOST || txn.step != EVIST_TXN_STEP_WAIT_READ) { motor.silent_from = 1u; run_for(1u); }
                bafang_can_frame_t a = from_motor(BAFANG_NODE_BESST, BAFANG_CAN_OP_NORMAL_ACK, 0x38u); boost_settings_t v = {7u, 30u, 20u, 60u, 1u}; boost_encode_extra(&v, a.data); a.data[6] = 1u; motor_crc(a.data); a.dlc = 8u; evist_ctrl_txn_on_frame(&txn, &a, now); }
        }
        run();
        assert(app.setup.step == BIKE_SUMMARY && !strcmp(app.setup.status, "UNPLUG TOOL, SAVE AGAIN"));
        motor.silent_from = 0u; dpc245_app_key(&app, DPC245_APP_KEY_POWER); run(); assert(app.setup.step == BIKE_DONE && motor.flash[4] == 60u);
    }
    /* One tool frame, then more than its 3 s window without any result: a full mailbox and lost
     * answers delay the storage question. The "stored" answer afterwards must still not count. */
    for (unsigned c = 0; c < 2u; c++) {
        motor_init(MOTOR_BOOST_V2); open_page(); motor.flash_ms = 300u; app.setup.boost_extra = 60u; boost_frames = 0u;
        app.setup.cursor = BIKE_BATTERY_ROW_NEXT; dpc245_app_key(&app, DPC245_APP_KEY_POWER); app.setup.cursor = bike_setup_summary_values(&app.setup); dpc245_app_key(&app, DPC245_APP_KEY_POWER);
        while (!app.setup.boost_checks) run_for(1u);
        if (c) motor.silent_from = 1u;
        bus_blocked = true; while (app.setup.active != BIKE_REQ_READ_BOOST) run_for(1u);
        tool_frame(); run_for(c ? 1000u : 1900u); bus_blocked = false;
        if (c) { run_for(1000u); motor.silent_from = 0u; } else { now += BOOST_TOOL_QUIET_MS; txn.due_ms = now + 100u; }
        assert(app.setup.step == BIKE_SAVING);
        if (c) { now += BOOST_TOOL_QUIET_MS; txn.due_ms = now + 100u; }
        run(); assert(app.setup.step == BIKE_SUMMARY && !strcmp(app.setup.status, "UNPLUG TOOL, SAVE AGAIN"));
    }
    /* The motor falls silent, or restarts with the old value, before it stored the new one. */
    for (unsigned c = 0; c < 2u; c++) {
        motor_init(MOTOR_BOOST_V2); open_page(); motor.flash_ms = 60000u; app.setup.boost_extra = 60u; boost_frames = 0u;
        app.setup.cursor = BIKE_BATTERY_ROW_NEXT; dpc245_app_key(&app, DPC245_APP_KEY_POWER); app.setup.cursor = bike_setup_summary_values(&app.setup); dpc245_app_key(&app, DPC245_APP_KEY_POWER);
        while (!app.setup.boost_checks) run_for(1u);
        if (c) memcpy(motor.boost, motor.flash, 8u); else motor.silent_from = 1u;
        run(); assert(app.setup.step == BIKE_SUMMARY && !strcmp(app.setup.status, c ? "BATTERY OK, BOOST FAILED" : "BOOST NOT STORED, KEEP ON"));
        assert(!dpc245_app_motor_write_locked(&app));
    }
    motor_init(MOTOR_BOOST_V2); evist_ctrl_txn_init(&txn); tool_frame(); evist_txn_result_t r;
    assert(evist_ctrl_txn_write_boost_extra(&txn, EVIST_PROFILE_EVISTDRIVE, 60u, now + BOOST_TOOL_QUIET_MS - 1u));
    assert(evist_ctrl_txn_take_result(&txn, 0, &r, 0) && r == EVIST_TXN_TOOL_ACTIVE && motor.writes == 0u);
    assert(evist_ctrl_txn_write_boost_extra(&txn, EVIST_PROFILE_EVISTDRIVE, 60u, now + BOOST_TOOL_QUIET_MS) && evist_ctrl_txn_busy(&txn));
}
static void transactions(void) {
    for (unsigned profile = 0; profile < 3u; profile++) {
        bool evd = profile == EVIST_PROFILE_EVISTDRIVE; evist_firmware_profile_t p = (evist_firmware_profile_t)profile;
        evist_ctrl_txn_init(&txn); assert(evist_ctrl_txn_read_boost_extra(&txn, p, 0u) == evd);
        evist_ctrl_txn_init(&txn); assert(evist_ctrl_txn_write_boost_extra(&txn, p, 200u, 0u) == evd);
        evist_ctrl_txn_init(&txn); assert(evist_ctrl_txn_write_battery(&txn, captured, p, 0u) == evd);
        evist_ctrl_txn_init(&txn); assert(!evist_ctrl_txn_write_boost_extra(&txn, p, 201u, 0u));
    }
    uint8_t bad[64]; memcpy(bad, captured, 64u); bad[63] ^= 1u;
    evist_ctrl_txn_init(&txn); assert(!evist_ctrl_txn_write_battery(&txn, bad, EVIST_PROFILE_EVISTDRIVE, 0u));
    boost_settings_t s = {7u, 30u, 20u, 200u, 0u}, out; uint8_t d[8];
    boost_encode_extra(&s, d); assert(boost_decode_extra(d, 8u, &out) && out.current == 200u && !boost_decode(d, 8u, &out));
    s.current = 201u; boost_encode_extra(&s, d); assert(!boost_decode_extra(d, 8u, &out));
    s.current = 5u; boost_encode_extra(&s, d); assert(boost_decode_extra(d, 8u, &out)); boost_encode(&s, d); assert(!boost_decode(d, 8u, &out));
}
static void levels(void) {
    static const uint8_t used[5] = {1u, 3u, 5u, 7u, 8u};
    assert(evist_assist_write_allowed(captured, EVIST_PROFILE_EVISTDRIVE) && !evist_assist_write_allowed(captured, EVIST_PROFILE_BAFANG));
    for (unsigned column = 0; column < 2u; column++) for (unsigned i = 1; i < 5u; i++) { /* a level the motor uses must still not fall */
        uint8_t b[64]; memcpy(b, captured, 64u); uint8_t off = column ? EVIST_ASSIST_SPEED_OFF : EVIST_ASSIST_POWER_OFF;
        b[off + used[i]] = (uint8_t)(b[off + used[i - 1u]] - 1u); b[63] = evist_assist_checksum(b);
        assert(!evist_assist_write_allowed(b, EVIST_PROFILE_EVISTDRIVE));
    }
    uint8_t b[64]; memcpy(b, captured, 64u);
    assert(evist_assist_edit_step(b, EVIST_PROFILE_EVISTDRIVE, 5u, EVIST_ASSIST_COLUMN_POWER, 1u, true) && evist_assist_prepare_write(b, EVIST_PROFILE_EVISTDRIVE, 5u));
    for (unsigned i = 40u; i < 58u; i++) assert(b[i] == captured[i] + (i == 41u)); /* the motor's own slots stay as read */
}
static void speed(void) {
    for (unsigned profile = 0; profile < 3u; profile++) {
        dpc245_settings_t st; dpc245_settings_defaults(&st); memset(&app, 0, sizeof app); dpc245_app_init(&app, &st);
        app.preferences.firmware_profile = app.advanced.committed.firmware_profile = (evist_firmware_profile_t)profile;
        uint16_t max = profile == EVIST_PROFILE_EVISTDRIVE ? 6000u : 7000u, target = 0u;
        app.ride_cfg.mode = EVIST_RIDE_OFFROAD; app.ride_cfg.offroad_x100 = 7000u; app.ride_apply_requested = true;
        assert(dpc245_app_take_ride_apply(&app, &target) && target == max && dpc245_app_motor_speed(&app, 4500u) == 4500u);
        evist_advanced_t *a = &app.advanced; a->ride_effective_mode = EVIST_RIDE_OFFROAD; a->ride_committed.legal_x100 = 2500u;
        a->screen = EVIST_ADV_WHEEL; a->wheel_valid = true; a->edit = true; a->cursor = EVIST_WHEEL_ROW_SPEED; a->wheel_speed_centi_kph = 5000u; a->wheel_circumference_mm = 2200u;
        for (unsigned i = 0; i < 60u; i++) evist_advanced_key(a, EVIST_ADV_KEY_UP);
        assert(a->wheel_speed_centi_kph == max && evist_advanced_wheel_stage(a));
        a->wheel_speed_centi_kph = (uint16_t)(max + 50u); assert(!evist_advanced_wheel_stage(a) && strstr(a->status, max == 6000u ? "10-60" : "10-70"));
    }
}
int main(void) {
    battery(); boost_extra(); boost_storage(); service_tool(); transactions(); levels(); speed();
    puts("battery setup with a real motor block: 6 types x 3 motors, Boost extra current stored/late/tool on the bus, levels, 60 km/h PASS");
    return 0;
}
