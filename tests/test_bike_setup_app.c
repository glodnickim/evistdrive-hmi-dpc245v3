/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "dpc245_app.h"
#include "dpc245_ble_app.h"
#include "assist_profile.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void test_profiles(void) {
    for(unsigned profile=0;profile<3u;profile++) {
        dpc245_app_t c={0};dpc245_settings_t st;dpc245_settings_defaults(&st);dpc245_app_init(&c,&st);
        c.preferences.firmware_profile=(evist_firmware_profile_t)profile;
        bafang_telemetry_t motor={.have_speed=true,.have_cadence=true};
        dpc245_app_setup_inputs(&c,&motor,0u,0u);
        c.screen=DPC245_APP_SCREEN_SETUP_MENU;
        bool evd=profile==EVIST_PROFILE_EVISTDRIVE;
        assert(dpc245_app_menu_count_for(&c)==(evd?5u:3u));
        assert(!strcmp(dpc245_app_menu_label_for(&c,0u),evd?"BIKE SETUP":"MOTOR CALIBRATION"));
        assert(!strcmp(dpc245_app_menu_label_for(&c,evd?3u:1u),"ALL SETTINGS"));
        assert(!strcmp(dpc245_app_menu_label_for(&c,evd?4u:2u),"BACK"));
        evist_ctrl_txn_t t;evist_ctrl_txn_init(&t);
        assert(dpc245_app_setup_start_txn(&c,&t,true,0u)==evd);
        if(evd)continue;
        assert(!c.setup_notice_pending);
        c.selection=0u;dpc245_app_key(&c,DPC245_APP_KEY_POWER);
        assert(c.screen==DPC245_APP_SCREEN_CAL_MENU);dpc245_app_key(&c,DPC245_APP_KEY_POWER);
        assert(c.setup.step==BIKE_CAL_INFO && c.setup.basic_calibration);
        c.setup.step=BIKE_CAL_RUNNING;c.setup.request=BIKE_REQ_CAL_START;c.setup.safe=true;
        assert(dpc245_app_setup_start_txn(&c,&t,true,0u) && t.kind==EVIST_TXN_CAL_START);
        dpc245_app_setup_result(&c,EVIST_TXN_OK,0,1u);evist_ctrl_txn_init(&t);
        assert(!strcmp(c.setup.status,"START ACCEPTED"));
        motor.cadence_rpm=10u;dpc245_app_setup_inputs(&c,&motor,0u,2u);
        assert(!strcmp(c.setup.status,"WAIT UNTIL MOTOR STOPS"));
        assert(!dpc245_app_setup_start_txn(&c,&t,true,2u));
        motor.cadence_rpm=0;
        for(unsigned now=3u;now<=20003u;now++) {
            motor.controller_fast0_rx_ms=motor.controller_fast1_rx_ms=now;
            dpc245_app_setup_inputs(&c,&motor,0u,now);
            if(now==2003u) assert(c.setup.step!=BIKE_CAL_RESULT); /* a still motor is not a finished one */
        }
        assert(c.setup.step==BIKE_CAL_RESULT && !strcmp(c.setup.status,"MOTOR STOPPED"));
        /* A rejected START ends directly; it never schedules a report. */
        c.setup.step=BIKE_CAL_RUNNING;c.setup.active=BIKE_REQ_CAL_START;
        dpc245_app_setup_result(&c,EVIST_TXN_REJECTED,0,2100u);
        assert(c.setup.step==BIKE_CAL_RESULT && !strcmp(c.setup.status,"START REJECTED"));
        bike_setup_request_t forbidden[]={BIKE_REQ_READ_P1,BIKE_REQ_WRITE_P1,BIKE_REQ_WRITE_WHEEL,BIKE_REQ_CAL_REPORT};
        for(unsigned i=0;i<4;i++) {
            c.setup.request=forbidden[i];
            assert(!dpc245_app_setup_start_txn(&c,&t,true,2200u));
            assert(t.step==EVIST_TXN_STEP_IDLE);
        }
        c.setup.request=BIKE_REQ_NONE;c.setup.step=BIKE_CAL_RUNNING;
        c.setup.run_ms=0u;
        dpc245_app_setup_inputs(&c,&motor,0u,120000u);
        assert(c.setup.cancel_pending && c.setup_cancel_tx);
        bike_setup_cancel_sent(&c.setup);c.setup_cancel_tx=false;
        assert(c.setup.cancel_pending && !strcmp(c.setup.status,"STOPPING"));
        c.setup.step=BIKE_CAL_RUNNING;
        c.preferences.firmware_profile=EVIST_PROFILE_EVISTDRIVE;
        dpc245_app_setup_inputs(&c,&motor,0u,2300u);
        assert(c.setup.cancel_pending && c.setup_cancel_tx && c.screen==DPC245_APP_SCREEN_SETUP);
    }
    puts("profile integration: 3 menus, basic calibration ACK/reject/stop, no P1/report, profile cancellation PASS");
}
static void assert_setup_repeats_ignored(dpc245_app_t *c) {
    const unsigned events[]={DPC245_KEY_EVENT_UP_REPEAT,DPC245_KEY_EVENT_DOWN_REPEAT,
                             DPC245_KEY_EVENT_UP_REPEAT_FAST,DPC245_KEY_EVENT_DOWN_REPEAT_FAST};
    uint8_t cursor=c->setup.cursor, preset=c->setup.preset, current=c->setup.current_a;
    uint16_t capacity=c->setup.capacity_mah;
    assert(!c->setup.edit);
    for(unsigned i=0;i<sizeof(events)/sizeof(events[0]);i++) {
        dpc245_app_event(c,events[i],400u+i);
        assert(c->setup.cursor==cursor && c->setup.preset==preset &&
               c->setup.capacity_mah==capacity && c->setup.current_a==current && !c->setup.edit);
    }
}
static void test_battery_page_keys(void) {
    dpc245_app_t c; dpc245_settings_t settings;
    dpc245_settings_defaults(&settings);
    dpc245_app_init(&c,&settings);
    c.preferences.firmware_profile=EVIST_PROFILE_EVISTDRIVE;
    c.setup_profile=EVIST_PROFILE_EVISTDRIVE;
    c.setup_boot_checked=true;
    bafang_telemetry_t motor={.have_speed=true,.have_cadence=true};
    uint8_t p1[64]={0};
    p1[1]=15; p1[7]=0x10; p1[8]=0x27; p1[63]=evist_assist_checksum(p1);
    /* Battery setup is one list page. */
    c.screen=DPC245_APP_SCREEN_SETUP_MENU; c.selection=2;
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.screen==DPC245_APP_SCREEN_SETUP && c.setup.step==BIKE_BATTERY_TYPE && c.setup.battery_only);
    assert(c.setup.request==BIKE_REQ_READ_P1);
    evist_ctrl_txn_t t; evist_ctrl_txn_init(&t);
    assert(dpc245_app_setup_start_txn(&c,&t,true,0));
    dpc245_app_setup_result(&c,EVIST_TXN_OK,p1,1);
    assert(c.setup.p1_valid && c.setup.capacity_mah==10000 && c.setup.current_a==15);
    evist_ctrl_txn_init(&t);assert(dpc245_app_setup_start_txn(&c,&t,true,2) && t.kind==EVIST_TXN_READ_BOOST_EXTRA);
    dpc245_app_setup_result(&c,EVIST_TXN_NACK,p1,3);assert(c.setup.boost_state==BIKE_BOOST_NO_REPLY);
    /* Cursor moves without changing values; POWER edit changes and leaves. */
    dpc245_app_key(&c,DPC245_APP_KEY_DOWN);
    assert(c.setup.cursor==BIKE_BATTERY_ROW_CAPACITY && c.setup.capacity_mah==10000 && c.setup.current_a==15);
    dpc245_app_key(&c,DPC245_APP_KEY_UP);
    assert(c.setup.cursor==BIKE_BATTERY_ROW_TYPE && c.setup.preset==BIKE_BATTERY_CUSTOM);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(c.setup.edit);
    dpc245_app_key(&c,DPC245_APP_KEY_UP);assert(c.setup.preset==BIKE_BATTERY_36);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(!c.setup.edit && c.setup.step==BIKE_BATTERY_TYPE && c.setup.preset==BIKE_BATTERY_36);
    /* Capacity with key repeat reaches 14.0 Ah. */
    dpc245_app_key(&c,DPC245_APP_KEY_DOWN);
    assert(c.setup.cursor==BIKE_BATTERY_ROW_CAPACITY);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(c.setup.edit);
    c.setup.capacity_mah=1000;
    for(unsigned i=0;i<130;i++)dpc245_app_event(&c,DPC245_KEY_EVENT_UP_REPEAT,100u+i);
    assert(c.setup.capacity_mah==14000);
    dpc245_app_event(&c,DPC245_KEY_EVENT_DOWN_REPEAT_FAST,300u);
    assert(c.setup.capacity_mah==13900);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(!c.setup.edit);
    assert_setup_repeats_ignored(&c);
    /* NEXT -> SUMMARY; SUMMARY BACK keeps the values. */
    for(unsigned i=0;i<3;i++)dpc245_app_key(&c,DPC245_APP_KEY_DOWN);
    assert(c.setup.cursor==BIKE_BATTERY_ROW_NEXT);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.setup.step==BIKE_SUMMARY && c.setup.cursor==0);
    assert_setup_repeats_ignored(&c);
    dpc245_app_key(&c,DPC245_APP_KEY_UP);
    assert(c.setup.cursor==5); /* BACK on a 4-value summary */
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.setup.step==BIKE_BATTERY_TYPE && c.setup.cursor==0);
    assert(c.setup.preset==BIKE_BATTERY_36 && c.setup.capacity_mah==13900 && c.setup.current_a==15);
    assert(c.setup.request==BIKE_REQ_NONE);
    /* BACK on the battery page returns to the setup menu with no write request. */
    dpc245_app_key(&c,DPC245_APP_KEY_UP);
    assert(c.setup.cursor==BIKE_BATTERY_ROW_BACK);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.screen==DPC245_APP_SCREEN_SETUP_MENU && c.setup.step==BIKE_IDLE);
    assert(c.setup.request==BIKE_REQ_NONE);
    /* Full bike setup: battery BACK goes back to the wheel page. */
    dpc245_app_init(&c,&settings);
    c.preferences.firmware_profile=EVIST_PROFILE_EVISTDRIVE;
    c.setup_profile=EVIST_PROFILE_EVISTDRIVE;
    c.setup_boot_checked=true;
    c.screen=DPC245_APP_SCREEN_SETUP_MENU; c.selection=0;
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.screen==DPC245_APP_SCREEN_ADVANCED && c.setup.step==BIKE_WHEEL);
    c.setup.request=BIKE_REQ_NONE; c.setup.p1_valid=true; c.setup.capacity_mah=12000; c.setup.current_a=18;
    c.advanced.request=EVIST_ADV_REQ_NONE; c.advanced.wheel_valid=true;
    c.advanced.wheel_read=(evist_wheel_config_t){2500,0x01a0,2100};
    c.advanced.wheel_speed_centi_kph=2500; c.advanced.wheel_circumference_mm=2100;
    c.advanced.cursor=EVIST_WHEEL_ROW_CIRC;
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(c.advanced.edit);
    dpc245_app_key(&c,DPC245_APP_KEY_UP);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(!c.advanced.edit && c.advanced.wheel_dirty);
    assert(c.advanced.wheel_circumference_mm!=2100u);
    c.advanced.cursor=EVIST_WHEEL_ROW_SAVE;
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.setup.step==BIKE_BATTERY_TYPE && c.screen==DPC245_APP_SCREEN_SETUP);
    uint16_t staged_speed=c.advanced.wheel_speed_centi_kph;
    uint16_t staged_circ=c.advanced.wheel_circumference_mm;
    uint8_t staged_diameter=c.advanced.wheel_diameter_index;
    assert(staged_circ!=2100u);
    dpc245_app_key(&c,DPC245_APP_KEY_UP);
    assert(c.setup.cursor==BIKE_BATTERY_ROW_BACK);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.screen==DPC245_APP_SCREEN_ADVANCED && c.setup.step==BIKE_WHEEL);
    assert(c.advanced.wheel_speed_centi_kph==staged_speed &&
           c.advanced.wheel_circumference_mm==staged_circ &&
           c.advanced.wheel_diameter_index==staged_diameter && c.advanced.wheel_dirty);
    assert(!c.advanced.edit && !c.advanced.busy && c.advanced.cursor==EVIST_WHEEL_ROW_SAVE &&
           c.advanced.request==EVIST_ADV_REQ_NONE && c.advanced.active_request==EVIST_ADV_REQ_NONE);
    assert(c.setup.request==BIKE_REQ_NONE);
    evist_ctrl_txn_init(&t);
    assert(!dpc245_app_setup_start_txn(&c,&t,true,500u) && t.step==EVIST_TXN_STEP_IDLE);
    /* CAL INFO: SKIP is a row, not a hidden DOWN key; START keeps the safe check. */
    dpc245_app_init(&c,&settings);
    c.preferences.firmware_profile=EVIST_PROFILE_EVISTDRIVE;
    c.setup_profile=EVIST_PROFILE_EVISTDRIVE;
    c.setup_boot_checked=true;
    c.screen=DPC245_APP_SCREEN_SETUP_MENU; c.selection=1;
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.screen==DPC245_APP_SCREEN_CAL_MENU);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.screen==DPC245_APP_SCREEN_SETUP && c.setup.step==BIKE_CAL_INFO && c.setup.cursor==BIKE_CAL_ROW_START);
    assert_setup_repeats_ignored(&c);
    dpc245_app_key(&c,DPC245_APP_KEY_DOWN);
    assert(c.setup.cursor==BIKE_CAL_ROW_SKIP && c.setup.step==BIKE_CAL_INFO);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.setup.step==BIKE_DONE && c.setup.request==BIKE_REQ_NONE);
    dpc245_app_init(&c,&settings);
    c.preferences.firmware_profile=EVIST_PROFILE_EVISTDRIVE;
    c.setup_profile=EVIST_PROFILE_EVISTDRIVE;
    c.setup_boot_checked=true;
    c.screen=DPC245_APP_SCREEN_SETUP_MENU; c.selection=1;
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    motor.speed_centi_kph=1; motor.controller_fast0_rx_ms=motor.controller_fast1_rx_ms=10;
    dpc245_app_setup_inputs(&c,&motor,0,10);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.setup.step==BIKE_CAL_INFO && !strcmp(c.setup.status,"STOP / WALK OFF"));
    motor.speed_centi_kph=0; motor.controller_fast0_rx_ms=motor.controller_fast1_rx_ms=20;
    dpc245_app_setup_inputs(&c,&motor,0,20);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.setup.step==BIKE_CAL_WARNING);
    puts("battery page keys: cursor, edit, repeat 14.0 Ah, BACK, SUMMARY BACK, CAL INFO SKIP/START PASS");
}
static void test_confirm_other_keys(void) {
    const uint8_t keys[]={DPC245_KEYS_RAW_DOWN, DPC245_KEYS_RAW_POWER,
        DPC245_KEYS_RAW_UP | DPC245_KEYS_RAW_DOWN};
    for (unsigned i=0;i<sizeof(keys)/sizeof(keys[0]);++i) {
        dpc245_app_t c={0}; dpc245_settings_t settings;
        dpc245_settings_defaults(&settings); dpc245_app_init(&c,&settings);
        c.setup.step=BIKE_CAL_WARNING;
        bafang_telemetry_t motor={.have_speed=true,.have_cadence=true};
        for (uint32_t now=0;now<=2500;now+=100) {
            motor.controller_fast0_rx_ms=motor.controller_fast1_rx_ms=now;
            dpc245_app_setup_inputs(&c,&motor,keys[i],now);
        }
        assert(c.setup.step==BIKE_CAL_WARNING && !c.setup.holding && !c.setup.request);
    }
}

/* Real controller timing (ride log): 0x3201 every 247 ms, 0x3200 every
 * 1982 ms. The 2 s hold must finish for every phase between the hold and 0x3200. */
static void test_confirm_real_frame_periods(void) {
    for (unsigned profile=0;profile<3u;++profile)
    for (uint32_t phase=0;phase<1982u;phase+=61u) {
        dpc245_app_t c={0}; dpc245_settings_t settings;
        dpc245_settings_defaults(&settings); dpc245_app_init(&c,&settings);
        c.preferences.firmware_profile=(evist_firmware_profile_t)profile;
        c.setup_profile=c.preferences.firmware_profile;
        c.setup_boot_checked=true;c.setup.step=BIKE_CAL_WARNING;
        const uint32_t start=10000u+phase;
        bafang_telemetry_t motor={.have_speed=true,.have_cadence=true};
        uint32_t running=0;
        for (uint32_t now=start;now<=start+5100u;now+=10u) {
            motor.controller_fast0_rx_ms=now-now%1982u;
            motor.controller_fast1_rx_ms=now-now%247u;
            uint8_t keys=c.setup.step==BIKE_CAL_WARNING?DPC245_KEYS_RAW_UP:0u;
            dpc245_app_setup_inputs(&c,&motor,keys,now);
            if(c.setup.step!=BIKE_CAL_RUNNING)assert(c.setup.cal_block==BIKE_CAL_BLOCK_NONE);
            else if(!running)running=now-start;
        }
        assert(running>=5000u && running<=5020u);
    }
}
/* Either frame really lost must still block, and must not start the motor. */
static void test_confirm_lost_frames(void) {
    for (unsigned lost=0;lost<2u;++lost) {
        dpc245_app_t c={0}; dpc245_settings_t settings;
        dpc245_settings_defaults(&settings); dpc245_app_init(&c,&settings);
        c.setup.step=BIKE_CAL_WARNING;
        bafang_telemetry_t motor={.have_speed=true,.have_cadence=true,
            .controller_fast0_rx_ms=10000u,.controller_fast1_rx_ms=10000u};
        const uint32_t limit=lost?1000u:3000u;
        uint32_t *live=lost?&motor.controller_fast0_rx_ms:&motor.controller_fast1_rx_ms;
        *live=10000u+limit;dpc245_app_setup_inputs(&c,&motor,0u,10000u+limit);
        assert(c.setup.cal_block==BIKE_CAL_BLOCK_NONE);
        *live=10001u+limit;dpc245_app_setup_inputs(&c,&motor,0u,10001u+limit);
        assert(c.setup.cal_block==BIKE_CAL_BLOCK_NO_DATA && !c.setup.safe);
        c.setup.step=BIKE_CAL_COUNTDOWN;c.setup.due_ms=20000u;
        dpc245_app_setup_inputs(&c,&motor,0u,10002u+limit);
        assert(c.setup.step!=BIKE_CAL_COUNTDOWN && c.setup.request!=BIKE_REQ_CAL_START);
    }
}

static void app_with_report(dpc245_app_t *c,uint8_t state,uint8_t stage) {
    dpc245_settings_t settings;dpc245_settings_defaults(&settings);
    *c=(dpc245_app_t){0};dpc245_app_init(c,&settings);
    c->preferences.firmware_profile=EVIST_PROFILE_EVISTDRIVE;
    evist_ctrl_txn_t t;evist_ctrl_txn_init(&t);
    dpc245_app_motor_link(c,true,10u);
    assert(dpc245_app_setup_start_txn(c,&t,true,10u) && t.kind==EVIST_TXN_CAL_REPORT);
    uint8_t report[64]={0};report[36]=state;report[39]=stage;
    dpc245_app_setup_result(c,EVIST_TXN_OK,report,20u);
    bafang_telemetry_t motor={.have_speed=true,.have_cadence=true,.controller_fast0_rx_ms=20u,.controller_fast1_rx_ms=20u};
    dpc245_app_setup_inputs(c,&motor,0u,20u);
}
static void test_record_states(void) {
    for(unsigned state=0;state<5u;state++) {
        dpc245_app_t c;app_with_report(&c,(uint8_t)state,0u);
        assert(c.setup_boot_checked);
        assert((c.screen==DPC245_APP_SCREEN_SETUP_NEEDED)==(state==1u || state==2u));
        assert(c.setup_notice_halls==(state==2u));
        if(state!=1u && state!=2u)continue;
        dpc245_app_key(&c,DPC245_APP_KEY_POWER);
        assert(c.setup.step==(state==2u?BIKE_CAL_INFO:BIKE_WHEEL));
    }
}
static void test_motor_restart_rereads(void) {
    dpc245_app_t c;app_with_report(&c,0u,0u);
    evist_ctrl_txn_t t;evist_ctrl_txn_init(&t);
    dpc245_app_motor_link(&c,true,1000u);assert(!dpc245_app_setup_start_txn(&c,&t,true,1000u));
    dpc245_app_motor_link(&c,false,3100u);assert(!dpc245_app_setup_start_txn(&c,&t,true,3100u));
    /* Never during a hold, a save or a calibration. */
    dpc245_app_motor_link(&c,true,5000u);
    static const bike_setup_step_t busy[]={BIKE_CAL_WARNING,BIKE_CAL_COUNTDOWN,BIKE_SAVING,BIKE_CAL_RUNNING,BIKE_CAL_STOPPING};
    for(unsigned i=0;i<5u;i++){c.setup.step=busy[i];assert(!dpc245_app_setup_start_txn(&c,&t,true,5000u));}
    /* In the wheel editor: an idle motor changes nothing and is asked again later. */
    c.setup.step=BIKE_IDLE;c.screen=DPC245_APP_SCREEN_SETUP_MENU;c.selection=0u;
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(c.setup.step==BIKE_WHEEL);c.setup.request=BIKE_REQ_NONE;
    uint8_t report[64]={0};report[36]=1u;
    assert(dpc245_app_setup_start_txn(&c,&t,true,5001u) && t.kind==EVIST_TXN_CAL_REPORT);
    evist_ctrl_txn_init(&t);dpc245_app_setup_result(&c,EVIST_TXN_OK,report,5050u);
    assert(c.setup.step==BIKE_WHEEL && !c.setup_boot_checked && !c.setup_notice_pending);
    assert(!dpc245_app_setup_start_txn(&c,&t,true,10049u));
    assert(dpc245_app_setup_start_txn(&c,&t,true,10050u));
    /* A calibrating one is taken over from there. */
    evist_ctrl_txn_init(&t);report[39]=1u;dpc245_app_setup_result(&c,EVIST_TXN_OK,report,10100u);
    assert(c.screen==DPC245_APP_SCREEN_SETUP && c.setup.step==BIKE_CAL_RUNNING && dpc245_app_motor_write_locked(&c));
}
static void test_adopts_running_calibration(void) {
    for(unsigned stop=0;stop<2u;stop++) {
        dpc245_app_t c;app_with_report(&c,0u,1u);
        assert(c.screen==DPC245_APP_SCREEN_SETUP && c.setup.step==BIKE_CAL_RUNNING);
        assert(dpc245_app_motor_write_locked(&c) && !c.setup_cancel_tx);
        evist_ctrl_txn_t t;evist_ctrl_txn_init(&t);
        bafang_telemetry_t motor={.have_speed=true,.have_cadence=true,.cadence_rpm=20u};
        if(stop) {
            dpc245_app_setup_inputs(&c,&motor,DPC245_KEYS_RAW_DOWN,30u);
            assert(c.setup.step==BIKE_CAL_STOPPING && c.setup_cancel_tx);continue;
        }
        dpc245_app_setup_inputs(&c,&motor,0u,30u);
        assert(dpc245_app_setup_start_txn(&c,&t,true,30u) && t.kind==EVIST_TXN_CAL_REPORT);
        uint8_t done[64]={0};done[3]=1u;done[38]=3u;
        dpc245_app_setup_result(&c,EVIST_TXN_OK,done,40u);
        assert(c.setup.step==BIKE_CAL_RESULT && !strcmp(c.setup.status,"CAL OK"));
    }
}
/* The result says OK or FAULT and leaves by itself; other motors keep the old screen. */
static void test_result_closes(void) {
    static const struct { uint8_t reason,stored; bike_cal_verdict_t verdict; const char *text; uint32_t ms; } cases[]={
        {0u,3u,BIKE_CAL_OK,"CALIBRATION DONE",5000u},{0u,2u,BIKE_CAL_FAULT,"CAL SAVE FAILED",15000u},
        {2u,0u,BIKE_CAL_FAULT,"WHEEL OR CRANK MOVED",15000u},{15u,0u,BIKE_CAL_FAULT,"WRONG DIRECTION",15000u},
        {99u,0u,BIKE_CAL_FAULT,"CAL ERROR",15000u},{6u,0u,BIKE_CAL_CANCELLED,"CALIBRATION STOPPED",5000u}};
    bafang_telemetry_t motor={.have_speed=true,.have_cadence=true};
    for(unsigned i=0;i<sizeof cases/sizeof cases[0];i++)for(unsigned way=0;way<3u;way++) {
        dpc245_app_t c;app_with_report(&c,0u,1u);evist_ctrl_txn_t t;evist_ctrl_txn_init(&t);
        dpc245_app_setup_inputs(&c,&motor,0u,30u);assert(dpc245_app_setup_start_txn(&c,&t,true,30u));
        uint8_t done[64]={0};done[3]=1u;done[37]=cases[i].reason;done[38]=cases[i].stored;
        dpc245_app_setup_result(&c,EVIST_TXN_OK,done,40u);
        assert(bike_setup_verdict(&c.setup)==cases[i].verdict && !strcmp(bike_setup_result_text(&c.setup),cases[i].text));
        c.setup.basic_calibration=way==2u;
        dpc245_app_setup_inputs(&c,&motor,0u,50u);assert(bike_setup_result_left(&c.setup,50u)==cases[i].ms/1000u);
        if(way==1u){dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(c.setup.step==BIKE_IDLE && c.screen==DPC245_APP_SCREEN_DASHBOARD);continue;}
        dpc245_app_setup_inputs(&c,&motor,0u,49u+cases[i].ms);
        assert(c.setup.step==BIKE_CAL_RESULT && c.screen==DPC245_APP_SCREEN_SETUP && bike_setup_result_left(&c.setup,49u+cases[i].ms)==(way==2u?cases[i].ms/1000u:1u));
        dpc245_app_setup_inputs(&c,&motor,0u,50u+cases[i].ms);
        assert(way==2u?c.setup.step==BIKE_CAL_RESULT:c.setup.step==BIKE_IDLE && c.screen==DPC245_APP_SCREEN_DASHBOARD);
    }
    /* A key pressed around the moment of closing and released on the ride screen does nothing;
     * the next press works. "late" = the event waits in the queue; it keeps the time of the release. */
    static const struct { uint8_t raw; dpc245_key_event_t press,shrt; } keys[]={
        {DPC245_KEYS_RAW_DOWN,DPC245_KEY_EVENT_DOWN_PRESS,DPC245_KEY_EVENT_DOWN_SHORT},
        {DPC245_KEYS_RAW_UP,DPC245_KEY_EVENT_UP_PRESS,DPC245_KEY_EVENT_UP_SHORT}};
    for(unsigned k=0;k<2u;k++)for(int32_t down=-400;down<300;down+=20)for(uint32_t hold=60u;hold<=1500u;hold+=240u)for(uint32_t late=0;late<=900u;late+=150u) {
        dpc245_app_t c;app_with_report(&c,0u,1u);evist_ctrl_txn_t t;evist_ctrl_txn_init(&t);
        dpc245_app_setup_inputs(&c,&motor,0u,30u);assert(dpc245_app_setup_start_txn(&c,&t,true,30u));
        uint8_t done[64]={0};done[3]=1u;done[38]=3u;dpc245_app_setup_result(&c,EVIST_TXN_OK,done,40u);
        c.assist_level=0u;dpc245_app_setup_inputs(&c,&motor,0u,50u);
        const uint32_t press=(uint32_t)(5050+down),up=press+hold;
        if(up<=5050u)continue;
        for(uint32_t now=60u;now<=up+late+400u;now+=10u) {
            uint8_t raw=now>=press && now<up?keys[k].raw:0u;
            if(now/10u==press/10u)dpc245_app_event(&c,keys[k].press,now);
            if(now/10u==(up+late)/10u){if(k==0u)dpc245_app_event(&c,DPC245_KEY_EVENT_DOWN_RELEASE,up);dpc245_app_event(&c,keys[k].shrt,up);}
            dpc245_app_setup_inputs(&c,&motor,raw,now);
        }
        assert(c.screen==DPC245_APP_SCREEN_DASHBOARD && !c.walk && !c.walk_armed && c.assist_level==0u && !c.keys_wait_release);
        dpc245_app_event(&c,DPC245_KEY_EVENT_UP_SHORT,up+late+500u);assert(c.assist_level==1u);
    }
}
/* The text names what really stopped the countdown. One cadence frame of a real 1.98 s stream lost. */
static void test_cancel_reason(void) {
    static const char *const text[]={"NO MOTOR DATA","STOP WHEEL","STOP CRANK","WALK OFF"};
    for(unsigned why=0;why<4u;why++) {
        dpc245_app_t c={0};dpc245_settings_t settings;dpc245_settings_defaults(&settings);dpc245_app_init(&c,&settings);
        c.setup.step=BIKE_CAL_COUNTDOWN;c.setup.due_ms=99999u;
        bafang_telemetry_t motor={.have_speed=true,.have_cadence=true};
        uint32_t now=19800u;
        for(;now<19800u+3u*1980u && c.setup.step==BIKE_CAL_COUNTDOWN;now+=10u) {
            uint32_t frame=now-now%1980u;
            if(why==0u && frame>=21780u && frame<23760u)frame=19800u;
            motor.controller_fast0_rx_ms=frame;motor.controller_fast1_rx_ms=now-now%247u;
            if(why && now>=20000u){motor.speed_centi_kph=why==1u;motor.cadence_rpm=why==2u;c.walk_armed=why==3u;}
            dpc245_app_setup_inputs(&c,&motor,0u,now);
        }
        assert(c.setup.step==BIKE_CAL_RESULT && !strcmp(c.setup.status,text[why]));
        if(why==0u)assert(now>=22800u && now<=22830u);
    }
}

int main(void) {
    test_record_states();
    test_motor_restart_rereads();
    test_adopts_running_calibration();
    test_cancel_reason();
    test_result_closes();
    test_confirm_real_frame_periods();
    test_confirm_lost_frames();
    test_confirm_other_keys();
    test_profiles();
    test_battery_page_keys();
    dpc245_app_t c={0}; dpc245_settings_t settings;
    dpc245_settings_defaults(&settings); dpc245_app_init(&c,&settings);
    c.preferences.firmware_profile=EVIST_PROFILE_EVISTDRIVE;
    evist_ctrl_txn_t t; evist_ctrl_txn_init(&t);
    assert(!dpc245_app_setup_start_txn(&c,&t,false,0));
    assert(dpc245_app_setup_start_txn(&c,&t,true,0));
    uint8_t report[64]={0};report[36]=1;
    dpc245_app_setup_result(&c,EVIST_TXN_OK,report,1);
    bafang_telemetry_t motor={.have_speed=true,.have_cadence=true};
    dpc245_app_setup_inputs(&c,&motor,0,1);
    assert(c.screen==DPC245_APP_SCREEN_SETUP_NEEDED);
    dpc245_app_key(&c,DPC245_APP_KEY_DOWN);
    assert(c.screen==DPC245_APP_SCREEN_DASHBOARD && c.setup_boot_checked);
    dpc245_app_setup_inputs(&c,&motor,0,2);assert(c.screen==DPC245_APP_SCREEN_DASHBOARD);
    c.screen=DPC245_APP_SCREEN_ROOT_MENU;c.selection=3;
    assert(!strcmp(dpc245_app_menu_label(c.screen,3),"SETUP"));
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(c.screen==DPC245_APP_SCREEN_SETUP_MENU);
    c.selection=1;dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.screen==DPC245_APP_SCREEN_CAL_MENU);dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.screen==DPC245_APP_SCREEN_SETUP && c.setup.step==BIKE_CAL_INFO);
    motor.speed_centi_kph=1;dpc245_app_setup_inputs(&c,&motor,0,3);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(c.setup.step==BIKE_CAL_INFO);
    motor.speed_centi_kph=0;motor.cadence_rpm=1;dpc245_app_setup_inputs(&c,&motor,0,4);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(c.setup.step==BIKE_CAL_INFO);
    motor.cadence_rpm=0;c.walk_armed=true;dpc245_app_setup_inputs(&c,&motor,0,5);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(c.setup.step==BIKE_CAL_INFO);
    c.walk_armed=false;dpc245_app_setup_inputs(&c,&motor,0,2000); /* stale */
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(c.setup.step==BIKE_CAL_INFO);
    motor.controller_fast0_rx_ms=motor.controller_fast1_rx_ms=2001;
    dpc245_app_setup_inputs(&c,&motor,0,2001);dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.setup.step==BIKE_CAL_WARNING);
    for(unsigned now=2010;now<=4010;now+=10){
        motor.controller_fast0_rx_ms=motor.controller_fast1_rx_ms=now;
        dpc245_app_setup_inputs(&c,&motor,DPC245_KEYS_RAW_UP,now);
    }
    assert(c.setup.step==BIKE_CAL_COUNTDOWN);
    motor.controller_fast0_rx_ms=motor.controller_fast1_rx_ms=7010;
    dpc245_app_setup_inputs(&c,&motor,0,7010);assert(c.setup.step==BIKE_CAL_RUNNING);
    dpc245_app_setup_inputs(&c,&motor,DPC245_KEYS_RAW_POWER,7011);
    assert(c.setup_cancel_tx && c.assist_level==1 && c.setup.cancel_pending);
    bafang_can_frame_t cancel;
    assert(bafang_build_hmi_heartbeat_v3(&cancel,c.assist_level_count,c.assist_level,false,false,0u,1u));
    assert(cancel.id==0x03106300u && cancel.data[1]==bafang_assist_code(5u,1u,false));
    bike_setup_cancel_sent(&c.setup);
    /* The staged wheel remains unmodified on the controller until SUMMARY. */
    c.setup_txn_active=false;c.setup_boot_active=false;
    c.setup.step=BIKE_IDLE;c.setup.cancel_pending=false;c.screen=DPC245_APP_SCREEN_SETUP_MENU;c.selection=0;
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.setup.step==BIKE_WHEEL && c.screen==DPC245_APP_SCREEN_ADVANCED);
    c.setup.request=BIKE_REQ_NONE;c.setup.p1_valid=true;c.setup.current_a=15;c.setup.capacity_mah=10000;
    c.advanced.request=EVIST_ADV_REQ_NONE;c.advanced.wheel_valid=true;
    c.advanced.wheel_read=(evist_wheel_config_t){2500,0x01a0,2100};
    c.advanced.wheel_speed_centi_kph=2500;c.advanced.wheel_circumference_mm=2100;
    c.advanced.cursor=EVIST_WHEEL_ROW_SAVE;
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.setup.step==BIKE_BATTERY_TYPE && c.advanced.request==EVIST_ADV_REQ_NONE);
    assert(c.setup.cursor==BIKE_BATTERY_ROW_TYPE && c.setup.preset==BIKE_BATTERY_CUSTOM);
    dpc245_app_key(&c,DPC245_APP_KEY_DOWN);
    assert(c.setup.cursor==BIKE_BATTERY_ROW_CAPACITY && c.setup.capacity_mah==10000 && c.setup.current_a==15);
    dpc245_app_key(&c,DPC245_APP_KEY_UP);
    assert(c.setup.cursor==BIKE_BATTERY_ROW_TYPE && c.setup.preset==BIKE_BATTERY_CUSTOM);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(c.setup.edit);
    dpc245_app_key(&c,DPC245_APP_KEY_UP);assert(c.setup.preset==BIKE_BATTERY_36);
    dpc245_app_key(&c,DPC245_APP_KEY_UP);assert(c.setup.preset==BIKE_BATTERY_40);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(!c.setup.edit && c.setup.preset==BIKE_BATTERY_40);
    dpc245_app_key(&c,DPC245_APP_KEY_UP);assert(c.setup.cursor==BIKE_BATTERY_ROW_BACK);
    dpc245_app_key(&c,DPC245_APP_KEY_DOWN);assert(c.setup.cursor==BIKE_BATTERY_ROW_TYPE);
    for(unsigned i=0;i<4;i++)dpc245_app_key(&c,DPC245_APP_KEY_DOWN);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.setup.step==BIKE_SUMMARY && c.setup.cursor==0);
    for(unsigned i=0;i<6;i++)dpc245_app_key(&c,DPC245_APP_KEY_DOWN);
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.setup.step==BIKE_SAVING && c.setup.request==BIKE_REQ_WRITE_WHEEL);
    evist_ctrl_txn_init(&t);assert(dpc245_app_setup_start_txn(&c,&t,true,8000));
    assert(t.kind==EVIST_TXN_WRITE_WHEEL);
    dpc245_app_setup_result(&c,EVIST_TXN_OK,report,8001);
    evist_ctrl_txn_init(&t);assert(dpc245_app_setup_start_txn(&c,&t,true,8002));
    assert(t.kind==EVIST_TXN_READ_ASSIST);
    report[63]=evist_assist_checksum(report);
    dpc245_app_setup_result(&c,EVIST_TXN_OK,report,8002);
    evist_ctrl_txn_init(&t);assert(dpc245_app_setup_start_txn(&c,&t,true,8003));
    assert(t.kind==EVIST_TXN_WRITE_APP_P1);
    dpc245_app_setup_result(&c,EVIST_TXN_MISMATCH,report,8003);
    assert(c.setup.step==BIKE_SUMMARY && c.setup.capacity_mah==10000);
    dpc245_ble_app_t ble;dpc245_ble_app_init(&ble);
    report[0]=52;report[63]=evist_assist_checksum(report);
    dpc245_ble_app_capture_adv_result(&ble,EVIST_TXN_WRITE_APP_P1,EVIST_TXN_OK,report);
    assert(ble.p1[0]==52 && ble.download_status[5]==3);
    c.setup.step=BIKE_IDLE;c.screen=DPC245_APP_SCREEN_SETUP_MENU;c.selection=3;
    dpc245_app_key(&c,DPC245_APP_KEY_POWER);assert(c.advanced.screen==EVIST_ADV_MENU);
    dpc245_app_key(&c,DPC245_APP_KEY_DOWN);assert(c.advanced.cursor==1 && c.screen==DPC245_APP_SCREEN_ADVANCED);
    c.advanced.cursor=12;dpc245_app_key(&c,DPC245_APP_KEY_POWER);
    assert(c.screen==DPC245_APP_SCREEN_SETUP_MENU && c.selection==3);
    puts("bike setup app: PASS (menu, startup, speed/cadence/Walk/stale guards, hold, physical cancel)");
    return 0;
}

