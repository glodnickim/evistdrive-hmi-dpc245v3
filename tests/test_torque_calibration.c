/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "dpc245_app.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static bafang_telemetry_t motor;
static void fresh(dpc245_app_t *c, uint32_t now) {
    motor.controller_fast0_rx_ms=motor.controller_fast1_rx_ms=now;
    dpc245_app_setup_inputs(c,&motor,0u,now);
}
static void init(dpc245_app_t *c, evist_firmware_profile_t profile) {
    dpc245_settings_t st; dpc245_settings_defaults(&st);
    *c=(dpc245_app_t){0}; dpc245_app_init(c,&st);
    c->preferences.firmware_profile=profile;c->setup_boot_checked=true;
    motor=(bafang_telemetry_t){.have_speed=true,.have_cadence=true};fresh(c,0u);
    c->setup_boot_checked=true;c->screen=DPC245_APP_SCREEN_SETUP_MENU;
    c->selection=profile==EVIST_PROFILE_EVISTDRIVE?1u:0u;
    dpc245_app_key(c,DPC245_APP_KEY_POWER);
    assert(c->screen==DPC245_APP_SCREEN_CAL_MENU);
}
static void open_torque(dpc245_app_t *c) {
    c->selection=1u;dpc245_app_key(c,DPC245_APP_KEY_POWER);
    assert(c->setup.step==BIKE_TORQUE_CONFIRM);fresh(c,1u);
}
static void confirm(dpc245_app_t *c, evist_ctrl_txn_t *t) {
    dpc245_app_key(c,DPC245_APP_KEY_POWER);
    assert(c->setup.step==BIKE_TORQUE_WAIT);
    evist_ctrl_txn_init(t);assert(dpc245_app_setup_start_txn(c,t,true,2u));
}
static bafang_service_message_t motor_text(const char *text) {
    bafang_service_message_t m={.src=BAFANG_NODE_CONTROLLER,.dst=BAFANG_NODE_HMI,.cmd=0x60u,.sub=1u};
    m.len=(uint8_t)strlen(text);memcpy(m.data,text,m.len);return m;
}
static void answer_starts(evist_ctrl_txn_t *t, uint8_t src, uint8_t sub, uint32_t now) {
    bafang_can_frame_t f={.dlc=1u,.data={20u},.id=bafang_can_id_encode((bafang_can_id_t){.src=src,
        .dst=BAFANG_NODE_HMI,.type=BAFANG_CAN_OP_MULTIFRAME_START,.cmd=0x60u,.sub=sub})};
    evist_ctrl_txn_on_frame(t,&f,now);
}
/* The motor is asked for its text 0x6001 first; its answer releases the write. */
static void identify(dpc245_app_t *c, evist_ctrl_txn_t *t, const char *text, uint32_t now) {
    bafang_can_frame_t f;assert(dpc245_app_setup_next_tx(c,t,now,&f));
    assert(f.id==0x03116001u && t->step==EVIST_TXN_STEP_WAIT_READ);
    bafang_service_message_t m=motor_text(text);
    /* The end of an answer that began before our question (INFO page) proves nothing. */
    evist_ctrl_txn_on_service(t,&m,now);assert(t->step==EVIST_TXN_STEP_WAIT_READ);
    answer_starts(t,BAFANG_NODE_TORQUE_SENSOR,1u,now);answer_starts(t,BAFANG_NODE_CONTROLLER,0u,now);
    evist_ctrl_txn_on_service(t,&m,now);assert(t->step==EVIST_TXN_STEP_WAIT_READ);
    answer_starts(t,BAFANG_NODE_CONTROLLER,1u,now);evist_ctrl_txn_on_service(t,&m,now);
}
/* 0x6101 resets the settings of an EVistDrive motor: it must never leave towards one. */
static void only_a_known_other_motor(void) {
    static const char *const evd[]={"eVD 0.669            ","eVD","eVD 1.000"};
    dpc245_app_t c;evist_ctrl_txn_t t;bafang_can_frame_t f;evist_txn_result_t result;
    for(unsigned profile=0;profile<2;profile++) {
        for(unsigned i=0;i<3;i++) {
            init(&c,(evist_firmware_profile_t)profile);open_torque(&c);confirm(&c,&t);
            identify(&c,&t,evd[i],2u);assert(!dpc245_app_setup_next_tx(&c,&t,3u,&f));
            assert(evist_ctrl_txn_take_result(&t,0,&result,0) && result==EVIST_TXN_MISMATCH);
            dpc245_app_setup_result(&c,result,0,3u);
            assert(c.setup.step==BIKE_TORQUE_RESULT && !strcmp(c.setup.status,"NOT FOR THIS MOTOR"));
        }
        /* Silence, foreign or error answers: two questions, nothing written. */
        init(&c,(evist_firmware_profile_t)profile);open_torque(&c);confirm(&c,&t);
        unsigned reads=0;
        for(uint32_t now=2u;now<4000u;now+=10u) {
            fresh(&c,now);evist_ctrl_txn_tick(&t,now);
            if(dpc245_app_setup_next_tx(&c,&t,now,&f)){assert((f.id&0xFFFFu)==0x6001u);reads++;}
            answer_starts(&t,BAFANG_NODE_CONTROLLER,1u,now);
            bafang_service_message_t m=motor_text("FAKE TAXI 1");
            if(now%50u==2u)m.src=BAFANG_NODE_TORQUE_SENSOR;else if(now%50u==12u)m.sub=0u;
            else if(now%50u==22u)m.error=true;else if(now%50u==32u)m.len=0u;else m.dst=BAFANG_NODE_BESST;
            evist_ctrl_txn_on_service(&t,&m,now);
        }
        assert(reads==2u && evist_ctrl_txn_take_result(&t,0,&result,0) && result==EVIST_TXN_NO_READBACK);
        dpc245_app_setup_result(&c,result,0,4000u);assert(!strcmp(c.setup.status,"NO RESPONSE"));
        /* The write leaves within 200 ms of the answer or never. */
        init(&c,(evist_firmware_profile_t)profile);open_torque(&c);confirm(&c,&t);identify(&c,&t,"CR X30P",2u);
        evist_ctrl_txn_tick(&t,201u);assert(evist_ctrl_txn_busy(&t));evist_ctrl_txn_tick(&t,202u);assert(evist_ctrl_txn_take_result(&t,0,&result,0) && result==EVIST_TXN_TX_TIMEOUT);
        /* An answer after the window does not release the write. */
        init(&c,(evist_firmware_profile_t)profile);open_torque(&c);confirm(&c,&t);
        assert(dpc245_app_setup_next_tx(&c,&t,2u,&f));
        answer_starts(&t,BAFANG_NODE_CONTROLLER,1u,3u);bafang_service_message_t late=motor_text("CR X30P");evist_ctrl_txn_on_service(&t,&late,2000u);
        assert(t.step==EVIST_TXN_STEP_WAIT_READ);
    }
    puts("torque zero: asks the motor first; EVistDrive, silence and late answers send nothing PASS");
}
int main(void) {
    only_a_known_other_motor();
    dpc245_app_t c;evist_ctrl_txn_t t;bafang_can_frame_t f;
    for(unsigned profile=0;profile<3;profile++) {
        init(&c,(evist_firmware_profile_t)profile);
        bool evd=profile==EVIST_PROFILE_EVISTDRIVE;
        assert(dpc245_app_menu_count_for(&c)==(evd?2u:3u));
        assert(!strcmp(dpc245_app_menu_label_for(&c,0u),"POSITION SENSOR"));
        assert(!strcmp(dpc245_app_menu_label_for(&c,1u),evd?"BACK":"TORQUE SENSOR"));
        if(evd) {
            /* Stale UI state and queued request even with profile sync bypassed. */
            c.setup.step=BIKE_TORQUE_WAIT;c.setup.request=BIKE_REQ_TORQUE_ZERO;c.setup.safe=true;
            evist_ctrl_txn_init(&t);assert(!dpc245_app_setup_start_txn(&c,&t,true,2u));
            assert(!evist_ctrl_txn_torque_zero(&t,EVIST_PROFILE_EVISTDRIVE,2u));
            continue;
        }
        open_torque(&c);dpc245_app_key(&c,DPC245_APP_KEY_DOWN);
        assert(c.setup.step==BIKE_IDLE && c.setup.request==BIKE_REQ_NONE);
        c.screen=DPC245_APP_SCREEN_CAL_MENU;open_torque(&c);
        /* Each movement/Walk/freshness condition independently prevents confirmation. */
        for(unsigned block=0;block<8;block++) {
            motor.speed_centi_kph=block==0?1u:0u;motor.cadence_rpm=block==1?1u:0u;
            c.walk=block==2;c.walk_active=block==3;c.walk_armed=block==4;
            motor.have_speed=block!=5;motor.have_cadence=block!=6;
            fresh(&c,10u);if(block==7)dpc245_app_setup_inputs(&c,&motor,0u,1011u);
            dpc245_app_key(&c,DPC245_APP_KEY_POWER);
            assert(c.setup.step==BIKE_TORQUE_CONFIRM && c.setup.request==BIKE_REQ_NONE);
        }
        motor.have_speed=motor.have_cadence=true;fresh(&c,1u);
        /* At dispatch: speed may be 1000 ms old, cadence 3000 ms (it is sent every 2 s). */
        for(unsigned edge=0;edge<4;edge++) {
            const uint32_t now=9000u;
            fresh(&c,1u);c.setup.step=BIKE_TORQUE_CONFIRM;confirm(&c,&t);
            identify(&c,&t,"FAKE TAXI M820",2u);
            c.setup_speed_rx_ms=edge<2?now-1000u-edge:now;
            c.setup_cadence_rx_ms=edge<2?now-3000u:now-3000u-(edge-2u);
            bool sent=dpc245_app_setup_next_tx(&c,&t,now,&f);
            assert(sent==(edge==0u||edge==2u));
            if(!sent)assert(t.result==EVIST_TXN_REJECTED);
            dpc245_app_setup_result(&c,EVIST_TXN_REJECTED,0,now);
        }
        fresh(&c,1u);
        for(unsigned outcome=0;outcome<3;outcome++) {
            c.setup.step=BIKE_TORQUE_CONFIRM;confirm(&c,&t);
            /* No unguarded sender can produce 0x6101. */
            assert(!evist_ctrl_txn_next_tx(&t,2u,&f));
            identify(&c,&t,"CR X30P.250.FC",2u);
            assert(!evist_ctrl_txn_next_tx(&t,2u,&f));
            assert(dpc245_app_setup_next_tx(&c,&t,2u,&f));
            /* Reference frame: tool 5 -> motor 2, WRITE 0, 0x6101, DLC 0. */
            assert(f.id==0x05106101u && f.dlc==0u);
            for(unsigned i=0;i<8;i++)assert(f.data[i]==0u);
            if(outcome<2) {
                f.id=bafang_can_id_encode((bafang_can_id_t){.src=2u,.dst=5u,
                    .type=outcome?BAFANG_CAN_OP_ERROR_ACK:BAFANG_CAN_OP_NORMAL_ACK,.cmd=0x61u,.sub=1u});
                bafang_can_frame_t wrong=f;
                wrong.id^=1u;evist_ctrl_txn_on_frame(&t,&wrong,3u);assert(evist_ctrl_txn_busy(&t));
                wrong=f;wrong.id=bafang_can_id_encode((bafang_can_id_t){.src=2,.dst=3,.type=2,.cmd=0x61,.sub=1});
                evist_ctrl_txn_on_frame(&t,&wrong,3u);assert(evist_ctrl_txn_busy(&t));
                evist_ctrl_txn_on_frame(&t,&f,3u);
            } else evist_ctrl_txn_tick(&t,602u);
            evist_txn_result_t result;
            assert(evist_ctrl_txn_take_result(&t,0,&result,0));
            assert(result==(outcome==0?EVIST_TXN_OK:outcome==1?EVIST_TXN_REJECTED:EVIST_TXN_NO_ACK));
            dpc245_app_setup_result(&c,result,0,603u);
            assert(c.setup.step==BIKE_TORQUE_RESULT);
            assert(!strcmp(c.setup.status,outcome==0?"ACCEPTED":outcome==1?"REJECTED":"NO RESPONSE"));
            assert(c.setup.request==BIKE_REQ_NONE);
        }
        /* A delayed mailbox must recheck the profile and every interlock. */
        for(unsigned block=0;block<6;block++) {
            init(&c,(evist_firmware_profile_t)profile);open_torque(&c);confirm(&c,&t);identify(&c,&t,"CR X30P.250.FC",2u);
            if(block==0)c.preferences.firmware_profile=EVIST_PROFILE_EVISTDRIVE;
            if(block==1){motor.speed_centi_kph=1u;fresh(&c,3u);}
            if(block==2){motor.cadence_rpm=1u;fresh(&c,3u);}
            if(block==3)c.walk_armed=true;
            if(block==4)dpc245_app_setup_inputs(&c,&motor,0u,1100u);
            if(block==5)c.setup.step=BIKE_IDLE;
            assert(!dpc245_app_setup_next_tx(&c,&t,block==4?1100u:3u,&f));
            assert(f.id==0u && f.dlc==0u);
        }
    }
    puts("torque calibration: PASS (3 profiles, reference frame, stale requests/mailbox, interlocks, ACK/NACK/timeout)");
    return 0;
}
