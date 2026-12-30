/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "app_config.h"
#include "boost.h"
#include "assist_profile.h"
#include "dpc245_ble_app.h"
#include "dpc245_settings.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Sample P1 block. */
static const uint8_t p1_log[64] = {
    0x28,0x0F,0x3B,0xA8,0x57,0x00,0x00,0xB0,
    0x36,0x42,0xFF,0xFF,0x0A,0x00,0x01,0x00,
    0x00,0x00,0x00,0x50,0x01,0xFF,0x00,0x00,
    0xCA,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x08,0x17,0x19,0x64,0x01,0x09,
    0x0F,0x14,0x1E,0x28,0x3C,0x3C,0x46,0x50,
    0x64,0x00,0x64,0x00,0x64,0x00,0x64,0x00,
    0x64,0x64,0x00,0x00,0x1E,0x00,0x00,0x4F
};

static bafang_can_frame_t motor_frame(uint8_t op, uint8_t cmd, uint8_t sub) {
    bafang_can_frame_t f = {0};
    f.id = bafang_can_id_encode((bafang_can_id_t){
        .src = BAFANG_NODE_CONTROLLER, .dst = BAFANG_NODE_HMI,
        .type = op, .cmd = cmd, .sub = sub});
    return f;
}

static void stage_result(dpc245_ble_app_t *b, evist_ctrl_txn_t *t,
                         evist_txn_kind_t kind, evist_txn_result_t result,
                         const uint8_t data[64]) {
    dpc245_ble_app_on_controller_result(b, kind, result, data);
    evist_ctrl_txn_init(t); /* main consumes the finished transaction */
}

static void test_download(void) {
    dpc245_ble_app_t b; dpc245_ble_app_init(&b);
    evist_ctrl_txn_t t; evist_ctrl_txn_init(&t);
    b.controller_seen = true;
    assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 0u));
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 2000u));
    bafang_can_frame_t f;
    assert(evist_ctrl_txn_next_tx(&t, 2000u, &f));
    assert(bafang_can_id_decode(f.id).cmd == 0xF2u);
    stage_result(&b, &t, EVIST_TXN_DISCOVER_ACCEL, EVIST_TXN_NO_READBACK, NULL);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 2700u));
    stage_result(&b, &t, EVIST_TXN_DISCOVER_ACCEL, EVIST_TXN_NO_READBACK, NULL);
    assert(b.download_stage == 1u && !b.per_level);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 3400u));
    assert(b.download_status[5] == 1u);
    assert(evist_ctrl_txn_next_tx(&t, 3400u, &f));
    assert(bafang_can_id_decode(f.id).sub == 0x11u);
    stage_result(&b, &t, EVIST_TXN_READ_ASSIST, EVIST_TXN_OK, p1_log);
    assert(b.download_status[5] == 3u && b.p1[40] == 0x0Fu);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 3500u));
    assert(evist_ctrl_txn_next_tx(&t, 3500u, &f));
    assert(bafang_can_id_decode(f.id).sub == 0x12u);
    stage_result(&b, &t, EVIST_TXN_READ_ACCEL_P2, EVIST_TXN_NO_READBACK, NULL);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 4600u));
    stage_result(&b, &t, EVIST_TXN_READ_ACCEL_P2, EVIST_TXN_NO_READBACK, NULL);
    assert(b.download_status[6] == 4u && b.download_stage == 3u);
    assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 5700u));
    assert(b.download_stage == 4u && b.download_status[4] == 0u);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 5800u));
    assert(b.download_status[7] == 1u);
    bafang_can_frame_t angle_reply = motor_frame(BAFANG_CAN_OP_NORMAL_ACK, 0x62u, 0xD9u);
    angle_reply.dlc = 2u; angle_reply.data[0] = 4u; angle_reply.data[1] = 0u;
    evist_ctrl_txn_on_frame(&t, &angle_reply, 5800u); /* reply before our READ is ignored */
    assert(evist_ctrl_txn_busy(&t));
    assert(evist_ctrl_txn_next_tx(&t, 5800u, &f));
    bafang_can_id_t angle_read = bafang_can_id_decode(f.id);
    assert(angle_read.src == BAFANG_NODE_HMI && angle_read.dst == BAFANG_NODE_CONTROLLER &&
           angle_read.type == BAFANG_CAN_OP_READ && angle_read.cmd == 0x62u && angle_read.sub == 0xD9u);
    evist_ctrl_txn_on_frame(&t, &angle_reply, 5802u);
    evist_txn_kind_t angle_kind; evist_txn_result_t angle_result; uint8_t angle_data[64] = {0};
    assert(evist_ctrl_txn_take_result(&t, &angle_kind, &angle_result, angle_data));
    assert(angle_kind == EVIST_TXN_READ_START_ANGLE && angle_result == EVIST_TXN_OK);
    dpc245_ble_app_on_controller_result(&b, angle_kind, angle_result, angle_data);
    assert(b.download_status[7] == 3u && b.start_angle[0] == 4u && b.start_angle[1] == 0u);
    assert(b.download_stage == 5u);

    dpc245_ble_app_init(&b); evist_ctrl_txn_init(&t); b.controller_seen = true;
    assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 0u));
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 2000u));
    stage_result(&b, &t, EVIST_TXN_DISCOVER_ACCEL, EVIST_TXN_OK, NULL);
    assert(b.per_level && b.download_stage == 1u);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 2001u));
    stage_result(&b, &t, EVIST_TXN_READ_ASSIST, EVIST_TXN_OK, p1_log);
    uint8_t p2[64] = {0}; p2[54] = 7u; p2[63] = evist_assist_checksum(p2);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 2002u));
    stage_result(&b, &t, EVIST_TXN_READ_ACCEL_P2, EVIST_TXN_OK, p2);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 2003u));
    assert(evist_ctrl_txn_next_tx(&t, 2003u, &f));
    assert(bafang_can_id_decode(f.id).sub == 0x10u);
    uint8_t p0[64] = {0};
    for (uint8_t i = 1u; i <= 9u; ++i) p0[i] = i < 8u ? i : 8u;
    stage_result(&b, &t, EVIST_TXN_READ_ACCEL_P0, EVIST_TXN_OK, p0);
    assert(b.download_stage == 4u && b.download_status[4] == 3u);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 2004u));
    assert(evist_ctrl_txn_next_tx(&t, 2004u, &f));
    angle_read = bafang_can_id_decode(f.id);
    assert(angle_read.cmd == 0x62u && angle_read.sub == 0xD9u);
    angle_reply = motor_frame(BAFANG_CAN_OP_NORMAL_ACK, 0x62u, 0xD9u);
    angle_reply.dlc = 2u; angle_reply.data[0] = 4u; angle_reply.data[1] = 0u;
    evist_ctrl_txn_on_frame(&t, &angle_reply, 2005u);
    assert(evist_ctrl_txn_take_result(&t, &angle_kind, &angle_result, angle_data));
    assert(angle_result == EVIST_TXN_OK);
    dpc245_ble_app_on_controller_result(&b, angle_kind, angle_result, angle_data);

    dpc245_settings_t settings; dpc245_settings_defaults(&settings);
    dpc245_app_t app; dpc245_app_init(&app, &settings);
    app.advanced.committed.firmware_profile = EVIST_PROFILE_FAKE_TAXI;
    evist_can_router_t router; evist_can_router_init(&router);
    dpc245_hmi_identity_records_t id; dpc245_hmi_identity_records_init(&id);
    dpc245_update_t update; dpc245_update_init(&update);
    dpc245_ble_app_result_t result;
    dpc245_ble_frame_t q = {0};
    q.class_id = 0x11u; q.command_id = 0xA3u; q.operation = 1u;
    q.selector = 215u; q.length = 1u; q.payload[0] = 19u;
    assert(dpc245_ble_app_handle(&b, &q, &app, &router, &id, false, &update, &result));
    assert(b.a3[211] == 4u && b.a3[212] == 0u);
    assert(b.a3[213] == 7u && b.a3[215] == p1_log[49] && b.a3[225] == p1_log[40]);
    q.command_id = 0xA9u; q.selector = 64u; q.payload[0] = 51u;
    assert(dpc245_ble_app_handle(&b, &q, &app, &router, &id, false, &update, &result));
    assert(b.a9[64] == 1u && b.a9[65] == 4u && b.a9[66] == 0u &&
           b.a9[83] == 4u && b.a9[84] == 0u && b.a9[85] == 7u && b.a9[86] == 1u);
    assert(b.a9[96] == p1_log[49] && b.a9[106] == p1_log[40]);
    puts("download order/status and A3/A9 fixture PASS");
}

static void phone_read(dpc245_ble_app_t *b, uint8_t command) {
    dpc245_settings_t settings; dpc245_settings_defaults(&settings);
    dpc245_app_t app; dpc245_app_init(&app, &settings);
    evist_can_router_t router; evist_can_router_init(&router);
    dpc245_ble_app_result_t result;
    dpc245_ble_frame_t q = {0};
    q.class_id = 0x11u; q.command_id = command; q.operation = 1u;
    assert(dpc245_ble_app_handle(b, &q, &app, &router, NULL, false, NULL, &result));
    assert(result.have_tx);
}

static void test_download_retry(void) {
    dpc245_ble_app_t b; dpc245_ble_app_init(&b);
    evist_ctrl_txn_t t; evist_ctrl_txn_init(&t);
    bafang_can_frame_t f;
    uint8_t block[64] = {0};
    b.controller_seen = true;
    assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 100u));
    assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 2099u));
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 2100u));
    stage_result(&b, &t, EVIST_TXN_DISCOVER_ACCEL, EVIST_TXN_OK, NULL);
    for (unsigned i = 0; i < 2; ++i) {
        assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 2101u + i));
        stage_result(&b, &t, EVIST_TXN_READ_ASSIST, EVIST_TXN_NO_READBACK, NULL);
    }
    assert(b.download_status[5] == 4u);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 2103u));
    stage_result(&b, &t, EVIST_TXN_READ_ACCEL_P2, EVIST_TXN_OK, block);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 2104u));
    stage_result(&b, &t, EVIST_TXN_READ_ACCEL_P0, EVIST_TXN_OK, block);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 2105u));
    stage_result(&b, &t, EVIST_TXN_READ_START_ANGLE, EVIST_TXN_OK, block);
    assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 9000u));
    assert(!evist_ctrl_txn_next_tx(&t, 9000u, &f));
    phone_read(&b, 0xA3u);
    for (unsigned i = 215u; i < 234u; ++i) assert(b.a3[i] == 0u);
    assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 5099u));
    phone_read(&b, 0xA3u);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 5100u));
    assert(evist_ctrl_txn_next_tx(&t, 5100u, &f));
    assert(bafang_can_id_decode(f.id).sub == 0x11u);
    stage_result(&b, &t, EVIST_TXN_READ_ASSIST, EVIST_TXN_OK, p1_log);
    assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 5101u));
    assert(b.download_stage == 5u && b.download_status[6] == 3u && b.download_status[7] == 3u);
    phone_read(&b, 0xA3u); phone_read(&b, 0xA9u);
    for (unsigned i = 0; i < 9; ++i) {
        assert(b.a3[215u+i] == p1_log[49u+i] && b.a3[225u+i] == p1_log[40u+i]);
        assert(b.a9[96u+i] == p1_log[49u+i] && b.a9[106u+i] == p1_log[40u+i]);
    }
    b.download_status[5] = 4u;
    for (unsigned round = 1u; round < 5u; ++round) {
        uint32_t now = 5100u + round * 3000u;
        phone_read(&b, 0xA9u);
        for (unsigned attempt = 0; attempt < 2; ++attempt) {
            assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, now + attempt));
            stage_result(&b, &t, EVIST_TXN_READ_ASSIST, EVIST_TXN_NO_READBACK, NULL);
        }
        assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, now + 2u));
    }
    assert(b.retry_rounds == 5u);
    phone_read(&b, 0xA3u);
    assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 20100u));
    assert(!evist_ctrl_txn_next_tx(&t, 20100u, &f));
    /* A page read can satisfy a pending phone request before the retry starts. */
    dpc245_ble_app_init(&b); evist_ctrl_txn_init(&t);
    b.controller_seen = true; b.download_stage = 5u; b.per_level = true;
    b.download_status[5] = 4u;
    phone_read(&b, 0xA3u);
    dpc245_ble_app_capture_adv_result(&b, EVIST_TXN_READ_ASSIST, EVIST_TXN_OK, p1_log);
    assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 6000u));
    assert(!b.retry_requested && b.retry_rounds == 0u);
    /* Global mode retries discovery and failed P2 when demanded. */
    dpc245_ble_app_init(&b); evist_ctrl_txn_init(&t);
    b.controller_seen = true; b.download_stage = 5u;
    b.download_status[5] = b.download_status[7] = 3u; b.download_status[6] = 4u;
    phone_read(&b, 0xA9u);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 3000u));
    assert(t.kind == EVIST_TXN_DISCOVER_ACCEL);
    for (unsigned i = 0; i < 2; ++i) {
        stage_result(&b, &t, EVIST_TXN_DISCOVER_ACCEL, EVIST_TXN_NO_READBACK, NULL);
        if (i == 0) assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 3001u));
    }
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 3002u));
    assert(t.kind == EVIST_TXN_READ_ACCEL_P2);
    stage_result(&b, &t, EVIST_TXN_READ_ACCEL_P2, EVIST_TXN_OK, block);
    assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 3003u));
    assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 3004u));
    assert(b.download_stage == 5u);
    puts("phone download delay and bounded retries PASS");
}

static void test_app_write(void) {
    dpc245_ble_app_t b; dpc245_ble_app_init(&b);
    b.controller_seen = true; b.download_stage = 5u;
    b.download_status[5] = b.download_status[6] = 3u;
    memcpy(b.p1, p1_log, 64u);
    dpc245_settings_t settings; dpc245_settings_defaults(&settings);
    dpc245_app_t app; dpc245_app_init(&app, &settings);
    app.advanced.committed.firmware_profile = EVIST_PROFILE_FAKE_TAXI;
    evist_can_router_t router; evist_can_router_init(&router);
    dpc245_hmi_identity_records_t id; dpc245_hmi_identity_records_init(&id);
    dpc245_update_t update; dpc245_update_init(&update);
    dpc245_ble_app_result_t result;
    dpc245_ble_frame_t q = {0};
    q.class_id = 0x11u; q.command_id = 0xA3u; q.operation = 2u;
    evist_ctrl_txn_t t; evist_ctrl_txn_init(&t);
#if EVIST_ENABLE_CONFIG_WRITES
    b.download_status[5] = 4u;
    q.selector = 226u; q.length = 1u; q.payload[0] = 0x15u;
    assert(!dpc245_ble_app_handle(&b, &q, &app, &router, &id, false, &update, &result));
    assert(!b.pending_write && !result.have_tx);
    assert(b.rejected_write_frames == 1u && b.rejected_class == 0x11u &&
           b.rejected_command == 0xA3u && b.rejected_operation == 2u &&
           b.rejected_selector == 226u);
    assert(b.rejected_reason == DPC245_BLE_REJECT_READ_REQUIRED);
    q.command_id = 0xA9u;
    assert(!dpc245_ble_app_handle(&b, &q, &app, &router, &id, false, &update, &result));
    assert(b.rejected_write_frames == 2u && b.rejected_reason == DPC245_BLE_REJECT_GLOBAL_MODE);
    q.command_id = 0xA3u;
    assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_FAKE_TAXI, 0u));
    assert(!evist_ctrl_txn_next_tx(&t, 0u, &(bafang_can_frame_t){0}));
    b.download_status[5] = 3u;
    for (uint8_t i = 0u; i < 9u; ++i) {
        b.a3[215u + i] = b.p1[49u + i];
        b.a3[225u + i] = b.p1[40u + i];
    }
    b.download_status[6] = 4u;
    q.selector = 160u; q.payload[0] = 0x31u;
    assert(dpc245_ble_app_handle(&b, &q, &app, &router, &id, false, &update, &result));
    assert(result.have_tx && b.pending_write == 1u);
    assert(memcmp(b.write_candidate, b.p1, 64u) == 0);
    b.pending_write = 0u;
    b.download_status[6] = 3u;
#endif
    q.selector = 226u; q.length = 1u; q.payload[0] = 0x15u;
    assert(dpc245_ble_app_handle(&b, &q, &app, &router, &id, false, &update, &result));
    assert(result.have_tx && result.tx[5] == 0x05u);
#if EVIST_ENABLE_CONFIG_WRITES
    assert(b.pending_write == 1u);
    assert(evist_ctrl_txn_read_wheel(&t, 0u));
    assert(!dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_FAKE_TAXI, 0u));
    evist_ctrl_txn_init(&t);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_FAKE_TAXI, 0u));
    assert(!evist_ctrl_txn_read_wheel(&t, 0u));
    uint8_t expected[64]; memcpy(expected, p1_log, 64u);
    expected[41] = 0x15u; expected[63] = evist_assist_checksum(expected);
    assert(memcmp(expected, b.write_candidate, 64u) == 0);
    uint32_t now = 0u;
    bafang_can_frame_t read;
    for (uint8_t i = 0u; i < 9u; ++i) {
        bafang_can_frame_t f;
        assert(evist_ctrl_txn_next_tx(&t, now, &f));
        bafang_can_id_t cid = bafang_can_id_decode(f.id);
        assert(cid.src == BAFANG_NODE_HMI && cid.dst == BAFANG_NODE_CONTROLLER);
        assert(cid.type == (i == 0u ? BAFANG_CAN_OP_WRITE : i == 1u ?
                           BAFANG_CAN_OP_MULTIFRAME_START : i == 8u ?
                           BAFANG_CAN_OP_MULTIFRAME_END : BAFANG_CAN_OP_MULTIFRAME));
        if (i == 0u) assert(f.dlc == 1u && f.data[0] == 64u && cid.sub == 0x11u);
        else {
            assert(f.dlc == 8u && memcmp(f.data, &expected[(i - 1u) * 8u], 8u) == 0);
            assert(cid.sub == (i == 1u ? 0x11u : i == 8u ? 6u : i - 2u));
        }
        now += 1u;
    }
    evist_ctrl_txn_tick(&t, now + 499u);
    assert(evist_ctrl_txn_next_tx(&t, now + 499u, &read));
    assert(bafang_can_id_decode(read.id).type == BAFANG_CAN_OP_READ &&
           bafang_can_id_decode(read.id).sub == 0x11u);
    bafang_can_frame_t start = motor_frame(BAFANG_CAN_OP_MULTIFRAME_START, 0x60u, 0x11u);
    start.dlc = 1u; start.data[0] = 64u;
    evist_ctrl_txn_on_frame(&t, &start, now + 500u);
    bafang_service_message_t msg = {0};
    msg.src = BAFANG_NODE_CONTROLLER; msg.dst = BAFANG_NODE_HMI;
    msg.cmd = 0x60u; msg.sub = 0x11u; msg.len = 64u;
    memcpy(msg.data, p1_log, 64u);
    evist_ctrl_txn_on_service(&t, &msg, now + 501u);
    evist_txn_kind_t kind; evist_txn_result_t txres; uint8_t data[64];
    assert(evist_ctrl_txn_take_result(&t, &kind, &txres, data));
    assert(kind == EVIST_TXN_WRITE_APP_P1 && txres == EVIST_TXN_MISMATCH);
    dpc245_ble_app_on_controller_result(&b, kind, txres, data);
    assert(b.download_status[5] == 3u && memcmp(b.p1, p1_log, 64u) == 0);
    b.download_status[6] = 4u;
    q.operation = 1u; q.selector = 225u;
    assert(dpc245_ble_app_handle(&b, &q, &app, &router, &id, false, &update, &result));
    assert(b.a3[225] == p1_log[40]);
    q.operation = 2u;

    /* A controller without fragment ACKs can still apply and verify P1. */
    b.download_status[5] = 3u;
    q.selector = 226u; q.payload[0] = 0x15u;
    assert(dpc245_ble_app_handle(&b, &q, &app, &router, &id, false, &update, &result));
    assert(result.have_tx && b.pending_write == 1u);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_FAKE_TAXI, 200u));
    for (uint8_t i = 0u; i < 9u; ++i) {
        bafang_can_frame_t f;
        assert(evist_ctrl_txn_next_tx(&t, 200u + i, &f));
        bafang_can_id_t cid = bafang_can_id_decode(f.id);
        assert(cid.src == BAFANG_NODE_HMI && cid.dst == BAFANG_NODE_CONTROLLER);
        assert(cid.type == (i == 0u ? BAFANG_CAN_OP_WRITE : i == 1u ?
                           BAFANG_CAN_OP_MULTIFRAME_START : i == 8u ?
                           BAFANG_CAN_OP_MULTIFRAME_END : BAFANG_CAN_OP_MULTIFRAME));
        if (i == 0u) assert(f.id == 0x03106011u && f.dlc == 1u && f.data[0] == 64u);
        else assert(f.dlc == 8u && memcmp(f.data, &expected[(i - 1u) * 8u], 8u) == 0);
    }
    evist_ctrl_txn_tick(&t, 708u);
    assert(evist_ctrl_txn_next_tx(&t, 708u, &read));
    assert(read.id == 0x03116011u && read.dlc == 0u);
    evist_ctrl_txn_on_frame(&t, &start, 709u);
    memcpy(msg.data, expected, 64u);
    evist_ctrl_txn_on_service(&t, &msg, 710u);
    assert(evist_ctrl_txn_take_result(&t, &kind, &txres, data) && txres == EVIST_TXN_OK);
    dpc245_ble_app_on_controller_result(&b, kind, txres, data);
    assert(b.download_status[5] == 3u && memcmp(b.p1, expected, 64u) == 0);

    b.per_level = true; b.download_status[4] = 3u;
    for (uint8_t i = 1u; i <= 9u; ++i) b.p0[i] = i < 8u ? i : 8u;
    q.command_id = 0xA9u; q.operation = 1u; q.selector = 0u;
    assert(dpc245_ble_app_handle(&b, &q, &app, &router, &id, false, &update, &result));
    q.operation = 2u;
    q.command_id = 0xA9u; q.selector = 65u; q.payload[0] = 3u;
    assert(dpc245_ble_app_handle(&b, &q, &app, &router, &id, false, &update, &result));
    assert(result.have_tx && b.pending_write == 2u);
    b.pending_write = 0u;
    q.command_id = 0xA9u; q.selector = 94u; q.payload[0] = 7u;
    assert(dpc245_ble_app_handle(&b, &q, &app, &router, &id, false, &update, &result));
    assert(result.have_tx && result.tx[5] == 0x05u &&
           b.pending_write == 2u && b.write_candidate[9] == 7u);
    uint8_t expected_p0[64]; memcpy(expected_p0, b.p0, 64u);
    expected_p0[9] = 7u; /* byte 63 stays as read */
    assert(memcmp(expected_p0, b.write_candidate, 64u) == 0);
    assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_FAKE_TAXI, 1000u));
    now = 1000u;
    for (uint8_t i = 0u; i < 9u; ++i) {
        bafang_can_frame_t f;
        assert(evist_ctrl_txn_next_tx(&t, now, &f));
        bafang_can_id_t cid = bafang_can_id_decode(f.id);
        if (i == 0u) assert(cid.type == BAFANG_CAN_OP_WRITE && cid.sub == 0x10u);
        else assert(memcmp(f.data, &b.write_candidate[(i - 1u) * 8u], 8u) == 0);
        bafang_can_frame_t ack = motor_frame(BAFANG_CAN_OP_NORMAL_ACK, 0x60u, 0x10u);
        evist_ctrl_txn_on_frame(&t, &ack, now + 1u);
        now += 1u;
    }
    evist_ctrl_txn_tick(&t, now + 499u);
    assert(evist_ctrl_txn_next_tx(&t, now + 499u, &read));
    assert(bafang_can_id_decode(read.id).sub == 0x10u);
    start = motor_frame(BAFANG_CAN_OP_MULTIFRAME_START, 0x60u, 0x10u);
    start.dlc = 1u; start.data[0] = 64u;
    evist_ctrl_txn_on_frame(&t, &start, now + 500u);
    msg.sub = 0x10u; memcpy(msg.data, b.write_candidate, 64u);
    msg.data[63] = b.p0[63]; /* P0 read flag is retained by the motor. */
    evist_ctrl_txn_on_service(&t, &msg, now + 501u);
    assert(evist_ctrl_txn_take_result(&t, &kind, &txres, data));
    assert(kind == EVIST_TXN_WRITE_APP_P0 && txres == EVIST_TXN_OK);
    dpc245_ble_app_on_controller_result(&b, kind, txres, data);
    assert(b.download_status[4] == 3u && b.p0[9] == 7u);

    assert(evist_ctrl_txn_write_app_p1(&t, expected, EVIST_PROFILE_FAKE_TAXI, 3000u));
    assert(evist_ctrl_txn_next_tx(&t, 3000u, &read));
    for (uint8_t i = 1u; i < 9u; ++i)
        assert(evist_ctrl_txn_next_tx(&t, 3000u + i, &read));
    evist_ctrl_txn_tick(&t, 3508u);
    assert(evist_ctrl_txn_next_tx(&t, 3508u, &read));
    evist_ctrl_txn_tick(&t, 3958u);
    evist_ctrl_txn_tick(&t, 4108u);
    assert(evist_ctrl_txn_next_tx(&t, 4108u, &read));
    evist_ctrl_txn_tick(&t, 4558u);
    evist_ctrl_txn_tick(&t, 4708u);
    assert(evist_ctrl_txn_next_tx(&t, 4708u, &read));
    evist_ctrl_txn_tick(&t, 5158u);
    assert(evist_ctrl_txn_take_result(&t, &kind, &txres, data) && txres == EVIST_TXN_NO_ACK);
#else
    assert(!b.pending_write && !dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, 0u));
    assert(!evist_ctrl_txn_write_app_p1(&t, p1_log, EVIST_PROFILE_FAKE_TAXI, 0u));
    assert(!evist_ctrl_txn_write_app_p0(&t, b.p0, 0u, 0u));
    assert(!evist_ctrl_txn_next_tx(&t, 0u, &(bafang_can_frame_t){0}));
#endif
    puts("app write frame sequence/readback/cache PASS");
}

static void test_start_angle_timeout(void) {
    dpc245_ble_app_t b; dpc245_ble_app_init(&b);
    evist_ctrl_txn_t t; evist_ctrl_txn_init(&t);
    b.controller_seen = true; b.download_stage = 4u;
    b.download_status[5] = 3u; b.download_status[6] = 3u;
    for (uint8_t attempt = 0u; attempt < 2u; ++attempt) {
        uint32_t now = 1000u + (uint32_t)attempt * 2000u;
        assert(dpc245_ble_app_start_controller(&b, &t, EVIST_PROFILE_BAFANG, now));
        for (uint8_t read = 0u; read < 3u; ++read) {
            bafang_can_frame_t f;
            uint32_t send_at = now + (uint32_t)read * 600u;
            if (read != 0u) evist_ctrl_txn_tick(&t, send_at);
            assert(evist_ctrl_txn_next_tx(&t, send_at, &f));
            bafang_can_id_t id = bafang_can_id_decode(f.id);
            assert(id.type == BAFANG_CAN_OP_READ && id.cmd == 0x62u && id.sub == 0xD9u);
            evist_ctrl_txn_tick(&t, send_at + 450u);
        }
        evist_txn_kind_t kind; evist_txn_result_t result; uint8_t data[64] = {0};
        assert(evist_ctrl_txn_take_result(&t, &kind, &result, data));
        assert(kind == EVIST_TXN_READ_START_ANGLE && result == EVIST_TXN_NO_READBACK);
        dpc245_ble_app_on_controller_result(&b, kind, result, data);
    }
    assert(b.download_status[7] == 4u && b.download_stage == 5u);
    assert(b.start_angle[0] == 0u && b.start_angle[1] == 0u);
    assert(b.download_status[5] == 3u && b.download_status[6] == 3u);
    puts("start-angle bounded timeout/status/zero-cache PASS");
}

static void test_assist_startup_interleaving(void) {
    dpc245_ble_app_t b; dpc245_ble_app_init(&b);
    evist_preferences_t prefs; evist_preferences_defaults(&prefs);
    prefs.assist_level = 1u;
    prefs.assist_mode_mask = (uint8_t)((1u << 0u) | (1u << 2u) | (1u << 4u));
    evist_advanced_t a = {0}; evist_advanced_open(&a, &prefs, 5u);
    assert(evist_advanced_assist_cells(&a) == 6u);
    b.download_status[5] = 3u; memcpy(b.p1, p1_log, 64u);
    evist_advanced_key(&a, EVIST_ADV_KEY_DOWN);
    evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
    dpc245_ble_app_apply_advanced_cache(&b, &a);
    assert(a.assist_valid && a.request == EVIST_ADV_REQ_READ_ASSIST);
    evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
    assert(a.edit); /* cached values must be editable while page READ is queued */
    evist_advanced_key(&a, EVIST_ADV_KEY_UP);
    assert(a.assist_dirty);
    evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
    a.cursor = evist_advanced_assist_cells(&a);
    evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
    assert(a.request == EVIST_ADV_REQ_WRITE_ASSIST);

    evist_advanced_open(&a, &prefs, 5u);
    evist_advanced_key(&a, EVIST_ADV_KEY_DOWN);
    evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
    evist_ctrl_txn_t txn; evist_ctrl_txn_init(&txn);
    b.controller_seen = true;
    assert(!dpc245_ble_app_start_controller(&b, &txn, prefs.firmware_profile, 0u));
    assert(dpc245_ble_app_start_controller(&b, &txn, prefs.firmware_profile, 2000u));
    assert(txn.kind == EVIST_TXN_DISCOVER_ACCEL);
    /* Startup P1 has completed while the page READ is still queued. */
    evist_ctrl_txn_init(&txn);
    dpc245_ble_app_apply_advanced_cache(&b, &a);
    assert(a.assist_valid && a.request == EVIST_ADV_REQ_READ_ASSIST);
    evist_adv_request_t req;
    assert(evist_advanced_take_request(&a, &req) && req == EVIST_ADV_REQ_READ_ASSIST);
    assert(strcmp(a.status, "READING") == 0);
    assert(evist_ctrl_txn_read_assist(&txn, 10u));
    evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
    assert(a.edit); /* page READ in flight must not block POWER */
    evist_advanced_key(&a, EVIST_ADV_KEY_UP);
    evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
    a.cursor = evist_advanced_assist_cells(&a);
    evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
    assert(a.request == EVIST_ADV_REQ_WRITE_ASSIST && a.busy);
    assert(strcmp(a.status, "WAITING TO WRITE") == 0);
    evist_advanced_on_result(&a, EVIST_TXN_READ_ASSIST, EVIST_TXN_OK, p1_log);
    assert(a.assist_dirty && evist_advanced_assist_cell_value(&a, 0u) != p1_log[41]);
    assert(evist_advanced_take_request(&a, &req) && req == EVIST_ADV_REQ_WRITE_ASSIST);
    assert(strcmp(a.status, "WRITING") == 0);
    puts("ASSIST startup interleaving PASS");
}

#if EVIST_ENABLE_CONFIG_WRITES
static void test_assist_sender_without_acks(void) {
    evist_ctrl_txn_t t; evist_ctrl_txn_init(&t);
    assert(evist_ctrl_txn_write_assist(&t, p1_log, EVIST_PROFILE_FAKE_TAXI, 100u));
    for (uint8_t i = 0u; i < 9u; ++i) {
        bafang_can_frame_t f;
        assert(evist_ctrl_txn_next_tx(&t, 100u + i, &f));
        if (i == 0u) assert(f.id == 0x03106011u && f.dlc == 1u && f.data[0] == 64u);
        else assert(f.dlc == 8u && memcmp(f.data, &p1_log[(i - 1u) * 8u], 8u) == 0);
    }
    evist_ctrl_txn_tick(&t, 608u);
    bafang_can_frame_t read;
    assert(evist_ctrl_txn_next_tx(&t, 608u, &read) && read.id == 0x03116011u);
    bafang_can_frame_t start = motor_frame(BAFANG_CAN_OP_MULTIFRAME_START, 0x60u, 0x11u);
    start.dlc = 1u; start.data[0] = 64u;
    evist_ctrl_txn_on_frame(&t, &start, 609u);
    bafang_service_message_t msg = {0};
    msg.src = BAFANG_NODE_CONTROLLER; msg.dst = BAFANG_NODE_HMI;
    msg.cmd = 0x60u; msg.sub = 0x11u; msg.len = 64u;
    memcpy(msg.data, p1_log, 64u);
    evist_ctrl_txn_on_service(&t, &msg, 610u);
    evist_txn_kind_t kind; evist_txn_result_t result; uint8_t data[64];
    assert(evist_ctrl_txn_take_result(&t, &kind, &result, data));
    assert(kind == EVIST_TXN_WRITE_ASSIST && result == EVIST_TXN_OK);
    assert(memcmp(data, p1_log, 64u) == 0);

    assert(evist_ctrl_txn_write_assist(&t, p1_log, EVIST_PROFILE_FAKE_TAXI, 1000u));
    assert(evist_ctrl_txn_next_tx(&t, 1000u, &read));
    evist_ctrl_txn_tick(&t, 1333u);
    assert(evist_ctrl_txn_busy(&t));
    evist_ctrl_txn_tick(&t, 1334u);
    assert(evist_ctrl_txn_take_result(&t, &kind, &result, data));
    assert(result == EVIST_TXN_TX_TIMEOUT);

    assert(evist_ctrl_txn_write_assist(&t, p1_log, EVIST_PROFILE_FAKE_TAXI, 2000u));
    assert(evist_ctrl_txn_next_tx(&t, 2000u, &read));
    bafang_can_frame_t nack = motor_frame(BAFANG_CAN_OP_ERROR_ACK, 0x60u, 0x11u);
    nack.dlc = 4u; nack.data[0] = 1u; nack.data[2] = 2u; nack.data[3] = 6u;
    evist_ctrl_txn_on_frame(&t, &nack, 2001u);
    assert(evist_ctrl_txn_busy(&t) && t.error_seen && t.error_payload[2] == 2u);
    for (uint8_t i = 1u; i < 9u; ++i) assert(evist_ctrl_txn_next_tx(&t, 2000u + i, &read));
    evist_ctrl_txn_tick(&t, 2508u);
    assert(evist_ctrl_txn_next_tx(&t, 2508u, &read) && read.id == 0x03116011u);
    evist_ctrl_txn_on_frame(&t, &nack, 2509u);
    start = motor_frame(BAFANG_CAN_OP_MULTIFRAME_START, 0x60u, 0x11u);
    start.dlc = 1u; start.data[0] = 64u;
    evist_ctrl_txn_on_frame(&t, &start, 2510u);
    evist_ctrl_txn_on_service(&t, &msg, 2511u);
    assert(evist_ctrl_txn_take_result(&t, &kind, &result, data) && result == EVIST_TXN_OK);

    assert(evist_ctrl_txn_write_assist(&t, p1_log, EVIST_PROFILE_FAKE_TAXI, 3000u));
    assert(evist_ctrl_txn_next_tx(&t, 3000u, &read));
    assert(evist_ctrl_txn_next_tx(&t, 3001u, &read));
    assert(evist_ctrl_txn_next_tx(&t, 3002u, &read));
    nack = motor_frame(BAFANG_CAN_OP_ERROR_ACK, 0x60u, 0x11u);
    nack.dlc = 4u; nack.data[0] = 1u; nack.data[2] = 4u; nack.data[3] = 6u;
    evist_ctrl_txn_on_frame(&t, &nack, 3003u);
    assert(evist_ctrl_txn_take_result(&t, &kind, &result, data));
    assert(result == EVIST_TXN_REJECTED);
    puts("ASSIST timed sender, reason-2 verify and validator reject PASS");
}

static void test_trace_ack_sequence(void) {
    evist_ctrl_txn_t t; evist_ctrl_txn_init(&t);
    bafang_can_frame_t error = motor_frame(BAFANG_CAN_OP_ERROR_ACK, 0x60u, 0x11u);
    error.dlc = 4u; error.data[0] = 1u; error.data[2] = 2u; error.data[3] = 6u;
    evist_ctrl_txn_on_frame(&t, &error, 90u);
    assert(!t.error_seen);
    assert(evist_ctrl_txn_write_assist(&t, p1_log, EVIST_PROFILE_FAKE_TAXI, 100u));
    bafang_can_frame_t other = motor_frame(BAFANG_CAN_OP_ERROR_ACK, 0x60u, 0x12u);
    other.dlc = 4u; other.data[0] = 1u; other.data[2] = 2u; other.data[3] = 6u;
    evist_ctrl_txn_on_frame(&t, &other, 100u);
    assert(!t.error_seen);
    bafang_can_frame_t ack = motor_frame(BAFANG_CAN_OP_NORMAL_ACK, 0x60u, 0x11u);
    for (uint8_t i = 0u; i < 9u; ++i) {
        bafang_can_frame_t tx;
        assert(evist_ctrl_txn_next_tx(&t, 100u + i, &tx));
        if (i < 8u) evist_ctrl_txn_on_frame(&t, &ack, 101u + i);
    }
    assert(t.ack_count == 8u && !t.final_ack_seen);
    evist_ctrl_txn_on_frame(&t, &ack, 139u);
    assert(t.ack_count == 9u && t.final_ack_seen);
    evist_ctrl_txn_on_frame(&t, &error, 318u);
    evist_ctrl_txn_on_frame(&t, &error, 400u);
    assert(t.error_seen && evist_ctrl_txn_busy(&t));
    evist_ctrl_txn_tick(&t, 608u);
    bafang_can_frame_t read;
    assert(evist_ctrl_txn_next_tx(&t, 608u, &read) && read.id == 0x03116011u);
    evist_ctrl_txn_on_frame(&t, &error, 609u);
    bafang_can_frame_t start = motor_frame(BAFANG_CAN_OP_MULTIFRAME_START, 0x60u, 0x11u);
    start.dlc = 1u; start.data[0] = 64u;
    evist_ctrl_txn_on_frame(&t, &start, 610u);
    evist_can_router_t router; evist_can_router_init(&router);
    evist_can_router_rx(&router, &start, 610u);
    bafang_can_frame_t reply_ack;
    assert(evist_can_router_take_service_ack(&router, &reply_ack));
    for (uint8_t i = 0u; i < 8u; ++i) {
        if (i == 4u) {
            evist_ctrl_txn_on_frame(&t, &error, 615u);
            evist_can_router_rx(&router, &error, 615u);
            assert(evist_ctrl_txn_busy(&t));
        }
        bafang_can_frame_t part = motor_frame(i == 7u ? BAFANG_CAN_OP_MULTIFRAME_END :
                                               BAFANG_CAN_OP_MULTIFRAME, 0u, i);
        part.dlc = 8u;
        memcpy(part.data, &p1_log[i * 8u], 8u);
        evist_ctrl_txn_on_frame(&t, &part, 611u + i);
        evist_can_router_rx(&router, &part, 611u + i);
        assert(evist_can_router_take_service_ack(&router, &reply_ack));
        if (router.service_event)
            evist_ctrl_txn_on_service(&t, &router.last_service, 611u + i);
    }
    evist_txn_kind_t kind; evist_txn_result_t result;
    assert(evist_ctrl_txn_take_result(&t, &kind, &result, NULL));
    assert(kind == EVIST_TXN_WRITE_ASSIST && result == EVIST_TXN_OK &&
           t.ack_count == 9u && t.final_ack_seen);

    assert(evist_ctrl_txn_write_assist(&t, p1_log, EVIST_PROFILE_FAKE_TAXI, 1000u));
    for (uint8_t i = 0u; i < 9u; ++i) {
        assert(evist_ctrl_txn_next_tx(&t, 1000u + i, &read));
        evist_ctrl_txn_on_frame(&t, &ack, 1000u + i);
    }
    evist_ctrl_txn_on_frame(&t, &ack, 1010u);
    assert(t.ack_count == 10u && t.final_ack_seen);
    puts("trace ACK sequence and final ACK PASS");
}

static void check_accel_write_frames(evist_ctrl_txn_t *t, uint8_t sub,
                                     const uint8_t expected[64], const uint8_t reply[64],
                                     uint8_t read_flag, bool ack_each) {
    uint32_t now = 100u;
    for (uint8_t i = 0u; i < 9u; ++i) {
        bafang_can_frame_t f;
        assert(evist_ctrl_txn_next_tx(t, now, &f));
        bafang_can_id_t id = bafang_can_id_decode(f.id);
        assert(id.src == BAFANG_NODE_HMI && id.dst == BAFANG_NODE_CONTROLLER);
        assert(id.type == (i == 0u ? BAFANG_CAN_OP_WRITE : i == 1u ?
                           BAFANG_CAN_OP_MULTIFRAME_START : i == 8u ?
                           BAFANG_CAN_OP_MULTIFRAME_END : BAFANG_CAN_OP_MULTIFRAME));
        if (i == 0u) assert(id.cmd == 0x60u && id.sub == sub && f.dlc == 1u && f.data[0] == 64u);
        else assert(f.dlc == 8u && memcmp(f.data, &expected[(i - 1u) * 8u], 8u) == 0);
        if (ack_each) {
            bafang_can_frame_t ack = motor_frame(BAFANG_CAN_OP_NORMAL_ACK, 0x60u, sub);
            evist_ctrl_txn_on_frame(t, &ack, now);
        }
        now += 1u;
    }
    evist_ctrl_txn_tick(t, now + 499u);
    bafang_can_frame_t read;
    assert(evist_ctrl_txn_next_tx(t, now + 499u, &read));
    bafang_can_id_t rid = bafang_can_id_decode(read.id);
    assert(rid.type == BAFANG_CAN_OP_READ && rid.cmd == 0x60u && rid.sub == sub);
    bafang_can_frame_t start = motor_frame(BAFANG_CAN_OP_MULTIFRAME_START, 0x60u, sub);
    start.dlc = 1u; start.data[0] = 64u;
    evist_ctrl_txn_on_frame(t, &start, now + 500u);
    bafang_service_message_t msg = {0};
    msg.src = BAFANG_NODE_CONTROLLER; msg.dst = BAFANG_NODE_HMI;
    msg.cmd = 0x60u; msg.sub = sub; msg.len = 64u;
    memcpy(msg.data, reply, 64u);
    if (sub == 0x10u) msg.data[63] = read_flag;
    evist_ctrl_txn_on_service(t, &msg, now + 501u);
}
#endif

static void test_accel_page_edit(void) {
    evist_preferences_t prefs; evist_preferences_defaults(&prefs);
    dpc245_ble_app_t b; dpc245_ble_app_init(&b);
    evist_advanced_t a = {0}; evist_ctrl_txn_t t;
    uint8_t p0[64] = {0}, p2[64] = {0};
    for (uint8_t i = 1u; i <= 9u; ++i) p0[i] = i < 8u ? i : 8u;
    p0[63] = 0xA5u; /* P0 read flag is not the write checksum. */
    p2[54] = 7u; p2[63] = evist_assist_checksum(p2);
    for (uint8_t mode = 0u; mode < 2u; ++mode) {
        evist_advanced_open(&a, &prefs, 5u);
        evist_advanced_key(&a, EVIST_ADV_KEY_DOWN);
        evist_advanced_key(&a, EVIST_ADV_KEY_DOWN);
        evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
        dpc245_ble_app_init(&b);
        b.discovery_done = true; b.per_level = mode == 0u;
        b.download_status[mode == 0u ? 4u : 6u] = 3u;
        memcpy(mode == 0u ? b.p0 : b.p2, mode == 0u ? p0 : p2, 64u);
        dpc245_ble_app_apply_advanced_cache(&b, &a);
        assert(a.accel_valid && a.accel_mode == (mode == 0u ? EVIST_ACCEL_PER_LEVEL : EVIST_ACCEL_GLOBAL));
        evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
        assert(a.edit);
        evist_advanced_key(&a, EVIST_ADV_KEY_UP);
        evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
        assert(a.accel_dirty);
        a.cursor = (uint8_t)(evist_advanced_row_count(&a) - 2u);
        evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
#if EVIST_ENABLE_CONFIG_WRITES
        assert(a.request == (mode == 0u ? EVIST_ADV_REQ_WRITE_ACCEL_P0 : EVIST_ADV_REQ_WRITE_ACCEL_P2));
        uint8_t expected[64]; memcpy(expected, mode == 0u ? p0 : p2, 64u);
        if (mode == 0u) expected[2] = 3u; /* visible L1 maps to P0 slot 1 */
        else { expected[54] = 8u; expected[63] = evist_assist_checksum(expected); }
        assert(memcmp(a.accel_block, expected, 64u) == 0);
        evist_adv_request_t req;
        assert(evist_advanced_take_request(&a, &req));
        evist_ctrl_txn_init(&t);
        assert(mode == 0u ? evist_ctrl_txn_write_app_p0(&t, a.accel_block, p0[63], 100u) :
                            evist_ctrl_txn_write_app_p2(&t, a.accel_block, 100u));
        check_accel_write_frames(&t, mode == 0u ? 0x10u : 0x12u, expected, expected,
                                 p0[63], mode != 0u);
        evist_txn_kind_t kind; evist_txn_result_t result; uint8_t data[64] = {0};
        assert(evist_ctrl_txn_take_result(&t, &kind, &result, data) && result == EVIST_TXN_OK);
        evist_advanced_on_result(&a, kind, result, data);
        dpc245_ble_app_capture_adv_result(&b, kind, result, data);
        assert(!a.accel_dirty && strcmp(a.status, "VERIFY OK") == 0);
        assert(memcmp(mode == 0u ? b.p0 : b.p2, data, 64u) == 0);
        /* A changed readback keeps the edit for an explicit retry. */
        evist_advanced_key(&a, EVIST_ADV_KEY_UP); /* from SAVE to last value */
        a.cursor = 0u;
        evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
        evist_advanced_key(&a, EVIST_ADV_KEY_DOWN);
        evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
        a.cursor = (uint8_t)(evist_advanced_row_count(&a) - 2u);
        evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
        assert(evist_advanced_take_request(&a, &req));
        evist_ctrl_txn_init(&t);
        assert(mode == 0u ? evist_ctrl_txn_write_app_p0(&t, a.accel_block, p0[63], 100u) :
                            evist_ctrl_txn_write_app_p2(&t, a.accel_block, 100u));
        uint8_t changed[64]; memcpy(changed, a.accel_block, 64u);
        uint8_t stale[64]; memcpy(stale, changed, 64u);
        if (mode == 0u) stale[2] = 3u;
        else { stale[54] = 8u; stale[63] = evist_assist_checksum(stale); }
        check_accel_write_frames(&t, mode == 0u ? 0x10u : 0x12u, changed, stale,
                                 p0[63], mode != 0u);
        assert(evist_ctrl_txn_take_result(&t, &kind, &result, data) && result == EVIST_TXN_MISMATCH);
        evist_advanced_on_result(&a, kind, result, data);
        assert(a.accel_dirty && strcmp(a.status, "VERIFY MISMATCH") == 0);
        assert(mode == 0u ? a.accel_values[1] == changed[2] : a.accel_global == changed[54]);
#else
        assert(a.request != EVIST_ADV_REQ_WRITE_ACCEL_P0 && a.request != EVIST_ADV_REQ_WRITE_ACCEL_P2);
        assert(strcmp(a.status, "WRITES DISABLED IN THIS BUILD") == 0);
        evist_ctrl_txn_init(&t);
        assert(!evist_ctrl_txn_write_app_p2(&t, p2, 100u));
        assert(!evist_ctrl_txn_next_tx(&t, 100u, &(bafang_can_frame_t){0}));
#endif
    }
    puts("ACCEL page P0/P2 edit, timed frames and compare PASS");
}

#if EVIST_ENABLE_CONFIG_WRITES
/* The menu and the phone both write the whole P0 block. */
static void test_evistdrive_phone_assist(void) {
    for(unsigned descending=0;descending<2u;descending++) {
        dpc245_ble_app_t b;dpc245_ble_app_init(&b);
        b.download_status[5]=b.download_status[6]=3u;memcpy(b.p1,p1_log,64u);
        for(unsigned j=0;j<9u;j++) {
            b.a3[215u+j]=50u;
            b.a3[225u+j]=(uint8_t)(10u+j*10u);
        }
        if(descending)b.a3[218]=0u; /* SPEED of level 2 (byte 52) below level 1 (byte 50) */
        dpc245_app_t app={0};dpc245_settings_t st;dpc245_settings_defaults(&st);dpc245_app_init(&app,&st);
        app.advanced.committed.firmware_profile=EVIST_PROFILE_EVISTDRIVE;
        evist_can_router_t router;evist_can_router_init(&router);
        dpc245_hmi_identity_records_t id;dpc245_hmi_identity_records_init(&id);
        dpc245_update_t update;dpc245_update_init(&update);
        dpc245_ble_app_result_t result;
        dpc245_ble_frame_t q={.class_id=0x11u,.command_id=0xA3u,.operation=2u,.selector=226u,.length=1u};
        q.payload[0]=20u;
        assert(dpc245_ble_app_handle(&b,&q,&app,&router,&id,false,&update,&result)==!descending);
        assert(b.pending_write==(!descending?1u:0u));
        if(!descending)assert(evist_assist_write_allowed(b.write_candidate,EVIST_PROFILE_EVISTDRIVE));
    }
    puts("EVISTDRIVE phone SPEED ordering at queue boundary PASS");
}

static void test_menu_phone_p0_share(evist_firmware_profile_t profile) {
    dpc245_ble_app_t b; dpc245_ble_app_init(&b);
    evist_ctrl_txn_t t; evist_ctrl_txn_init(&t);
    b.controller_seen = true; b.per_level = true; b.discovery_done = true;
    b.download_status[4] = 3u;
    for (uint8_t i = 1u; i <= 9u; ++i) b.p0[i] = 4u;
    b.p0[10] = 250u; b.p0[63] = 1u;

    /* The phone queued acceleration 7 when the ratio was 250. */
    memcpy(b.write_candidate, b.p0, 64u);
    b.write_candidate[2] = 7u;
    b.pending_write = 2u;
    /* A verified menu save then set ratio 4 and acceleration 5 elsewhere. */
    b.p0[10] = 4u; b.p0[3] = 5u;
    assert(dpc245_ble_app_start_controller(&b, &t, profile, 1000u));
    assert(b.write_candidate[10] == 4u && b.write_candidate[63] == 1u);
    assert(b.write_candidate[2] == 7u && t.expected[10] == 4u && t.expected[2] == 7u);

    /* An open page follows a phone write unless it holds unsaved edits. */
    evist_preferences_t prefs; evist_preferences_defaults(&prefs);prefs.firmware_profile=profile;
    evist_advanced_t a = {0};
    uint8_t p0[64]; memcpy(p0, b.p0, 64u);
    evist_advanced_open(&a, &prefs, 5u);
    evist_advanced_open_page(&a, EVIST_ADV_ACCEL);
    a.accel_mode = EVIST_ACCEL_PER_LEVEL;
    evist_advanced_on_result(&a, EVIST_TXN_READ_ACCEL_P0, EVIST_TXN_OK, p0);
    a.request = EVIST_ADV_REQ_NONE;
    b.p0[2] = 6u;
    dpc245_ble_app_apply_advanced_cache(&b, &a);
    assert(a.accel_block[2] == 6u && a.accel_committed[2] == 6u && a.accel_values[1] == 6u);
    a.accel_dirty = true; a.accel_block[2] = 3u;
    b.p0[2] = 8u;
    dpc245_ble_app_apply_advanced_cache(&b, &a);
    assert(a.accel_block[2] == 3u && a.accel_committed[2] == 6u);

    /* Rows that disappear on a refresh do not leave the cursor on a moved row. */
    a.accel_dirty = false;
    evist_advanced_open_page(&a, EVIST_ADV_ASSIST);
    evist_advanced_on_result(&a, EVIST_TXN_READ_ASSIST, EVIST_TXN_OK, p1_log);
    a.request = EVIST_ADV_REQ_NONE;
    evist_advanced_on_result(&a, EVIST_TXN_READ_ACCEL_P0, EVIST_TXN_OK, b.p0);
    assert(evist_advanced_ratio_available(&a));
    size_t rows_with_ratio = evist_advanced_row_count(&a);
    a.cursor = 4u;
    b.p0[10] = 0xDCu; b.p0[11] = 0x05u; /* 1500 on a hidden slot: rows stay */
    dpc245_ble_app_apply_advanced_cache(&b, &a);
    assert(a.cursor == 4u && evist_advanced_row_count(&a) == rows_with_ratio);
    b.p0[12] = 0xDCu; b.p0[13] = 0x05u; /* 1500 on visible L1: rows go */
    dpc245_ble_app_apply_advanced_cache(&b, &a);
    assert(a.cursor == 0u && !evist_advanced_ratio_available(&a));

    /* A phone write during an unsaved ratio edit survives SAVE; the edit survives too. */
    b.p0[12] = 100u; b.p0[13] = 0u;
    evist_advanced_on_result(&a, EVIST_TXN_READ_ACCEL_P0, EVIST_TXN_OK, b.p0);
    a.cursor = 2u; a.edit = true;
    evist_advanced_key(&a, EVIST_ADV_KEY_UP);
    a.edit = false;
    assert(a.accel_dirty);
    uint8_t edited = a.accel_block[12];
    b.p0[3] = 7u;
    dpc245_ble_app_apply_advanced_cache(&b, &a);
    assert(a.accel_dirty && a.accel_block[3] == 7u && a.accel_values[2] == 7u && a.accel_block[12] == edited);
    a.accel_dirty = false;

    /* A menu mismatch readback becomes the block the next phone write starts from. */
    uint8_t actual[64]; memcpy(actual, b.p0, 64u);
    actual[12] = 200u; actual[13] = 0u;
    dpc245_ble_app_capture_adv_result(&b, EVIST_TXN_WRITE_APP_P0, EVIST_TXN_MISMATCH, actual);
    assert(memcmp(b.p0, actual, 64u) == 0);
    puts("menu and phone P0 writes keep each other's fields PASS");
}

static void test_accel_ratio_write(void) {
    evist_preferences_t prefs; evist_preferences_defaults(&prefs);
    evist_advanced_t a = {0}; evist_ctrl_txn_t t;
    uint8_t p0[64] = {0};
    for (uint8_t i = 1u; i <= 9u; ++i) p0[i] = 4u;
    for (uint8_t i = 0u; i < 9u; ++i) p0[10u + 2u * i] = 250u; /* 250 % */
    p0[63] = 1u;
    prefs.assist_mode_mask = 0x1Fu;
    evist_advanced_open(&a, &prefs, 5u);
    evist_advanced_open_page(&a, EVIST_ADV_ASSIST);
    evist_advanced_on_result(&a, EVIST_TXN_READ_ASSIST, EVIST_TXN_OK, p1_log);
    a.request = EVIST_ADV_REQ_NONE;
    a.accel_mode = EVIST_ACCEL_PER_LEVEL;
    evist_advanced_on_result(&a, EVIST_TXN_READ_ACCEL_P0, EVIST_TXN_OK, p0);
    a.request = EVIST_ADV_REQ_NONE;
    a.cursor = 2u; /* first mode, RATIO% */
    evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
    for (uint8_t i = 0u; i < 2u; ++i) evist_advanced_key(&a, EVIST_ADV_KEY_UP); /* 260 */
    evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
    a.cursor = evist_advanced_assist_cells(&a);
    evist_advanced_key(&a, EVIST_ADV_KEY_POWER);
    assert(a.request == EVIST_ADV_REQ_WRITE_ACCEL_P0);

    uint8_t expected[64]; memcpy(expected, p0, 64u);
    uint8_t off = (uint8_t)(10u + 2u * evist_assist_level_slot(5u, 1u));
    expected[off] = 4u; expected[off + 1u] = 1u; /* 260 little-endian */
    assert(memcmp(a.accel_block, expected, 64u) == 0);

    evist_adv_request_t req;
    assert(evist_advanced_take_request(&a, &req));
    evist_ctrl_txn_init(&t);
    assert(evist_ctrl_txn_write_app_p0(&t, a.accel_block, a.accel_committed[63], 100u));
    check_accel_write_frames(&t, 0x10u, expected, expected, p0[63], false);
    evist_txn_kind_t kind; evist_txn_result_t result; uint8_t data[64] = {0};
    assert(evist_ctrl_txn_take_result(&t, &kind, &result, data) && result == EVIST_TXN_OK);
    evist_advanced_on_result(&a, kind, result, data);
    assert(!a.accel_dirty && evist_advanced_ratio_value(&a, 1u) == 260u);
    puts("ASSIST page ratio write frames and readback PASS");
}
#endif

int main(void) {
    boost_settings_t bs={7,60,20,0,1};boost_reset();boost_set_settings(&bs);
    evist_ctrl_txn_t boost_txn;evist_ctrl_txn_init(&boost_txn);
    assert(evist_ctrl_txn_write_boost(&boost_txn,EVIST_PROFILE_EVISTDRIVE,3,60,0)==(EVIST_ENABLE_CONFIG_WRITES!=0));
    evist_advanced_t boost_page={0};evist_advanced_open_page(&boost_page,EVIST_ADV_BOOST);
    boost_page.cursor=3;evist_advanced_key(&boost_page,EVIST_ADV_KEY_POWER);
    assert((boost_page.request==EVIST_ADV_REQ_WRITE_BOOST)==(EVIST_ENABLE_CONFIG_WRITES!=0));
#if !EVIST_ENABLE_CONFIG_WRITES
    assert(!strcmp(boost_page.status,"WRITES DISABLED IN THIS BUILD"));
#endif
    boost_reset();
    assert(evist_assist_checksum(p1_log) == p1_log[63]);
    test_download();
    test_download_retry();
    test_start_angle_timeout();
    test_app_write();
    test_assist_startup_interleaving();
#if EVIST_ENABLE_CONFIG_WRITES
    test_assist_sender_without_acks();
    test_trace_ack_sequence();
#endif
    test_accel_page_edit();
#if EVIST_ENABLE_CONFIG_WRITES
    test_accel_ratio_write();
    test_evistdrive_phone_assist();
    test_menu_phone_p0_share(EVIST_PROFILE_BAFANG);
    test_menu_phone_p0_share(EVIST_PROFILE_EVISTDRIVE);
#endif
    return 0;
}
