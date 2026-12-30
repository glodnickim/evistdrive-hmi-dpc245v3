/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Included by test_bike_setup_safety.py after the real driver and service. */
static dpc245_app_t app;
static evist_ctrl_txn_t txn;
static evist_can_router_t router;
static evist_ride_apply_t ride;
static dpc245_ble_app_t ble;
static bool ride_owner;

static void init(unsigned profile) {
    memset(model_regs,0,sizeof(model_regs)); CAN_TSR=7u<<26;
    start_state=DPC245_START_NONE; model_abort_completes=true; model_aborts=0;
    dpc245_settings_t st; dpc245_settings_defaults(&st); dpc245_app_init(&app,&st);
    app.preferences.firmware_profile=(evist_firmware_profile_t)profile;
    app.setup_profile=app.preferences.firmware_profile; app.setup_boot_checked=true;
    evist_ctrl_txn_init(&txn); evist_can_router_init(&router);
    evist_ride_apply_init(&ride); dpc245_ble_app_init(&ble); ride_owner=false;
    bike_setup_open(&app.setup,false,true);
    app.screen=DPC245_APP_SCREEN_SETUP;
    app.setup.basic_calibration=profile!=EVIST_PROFILE_EVISTDRIVE;
    app.setup.step=BIKE_CAL_RUNNING; app.setup.request=BIKE_REQ_CAL_START;
    app.setup.safe=true;
}
static void service(uint32_t now) {
    controller_config_service(&txn,&app,&router,&ride,&ride_owner,&ble,true,now);
}
static void motion(uint32_t now, unsigned cadence, uint8_t key) {
    bafang_telemetry_t t={.have_speed=true,.have_cadence=true,.cadence_rpm=(uint16_t)cadence,
        .controller_fast0_rx_ms=now,.controller_fast1_rx_ms=now};
    dpc245_app_setup_inputs(&app,&t,key,now);
}
static void complete(unsigned mb, bool success) {
    CAN_TSR |= (1u<<(26+mb)) | (1u<<(8*mb));
    if(success)CAN_TSR |= 2u<<(8*mb);
    CAN_TX(mb)->TIR &= ~1u;
}
static void report(uint32_t now, uint8_t active) {
    bike_setup_tick(&app.setup,now,false,true,true,true,false);
    bike_setup_request_t req;
    assert(bike_setup_take_request(&app.setup,&req) && req==BIKE_REQ_CAL_REPORT);
    uint8_t d[64]={0};d[39]=active;
    bike_setup_result(&app.setup,true,d,now+1);
}
static void mailbox_loss_return(void) {
    for(unsigned cancel=0;cancel<2;cancel++) {
        const unsigned mb=0;
        init(EVIST_PROFILE_BAFANG);
        service(0); assert(start_mb==mb);
        CAN_TSR &= ~(1u<<(26+mb)); /* CAN disappeared after TXRQ. */
        uint32_t id=CAN_TX(mb)->TIR>>3;
        assert(id==0x05106200u);
        if(cancel) {motion(50,0,DPC245_KEYS_RAW_UP);service(50);}
        else {service(199);assert(model_aborts==0);service(200);}
        assert(model_aborts>0);
        service(201);
        assert(start_state==DPC245_START_ABORTED && !app.setup.start_pending);
        if(!cancel)assert(!strcmp(app.setup.status,"START NOT SENT"));
        /* CAN returns at 700 ms: there is no queued START left to transmit. */
        for(unsigned i=0;i<3;i++)assert(!(CAN_TX(i)->TIR&1u));
        assert((CAN_TSR&(1u<<(26+mb)))!=0);
    }
    for(unsigned mb=0;mb<3;mb++) {
        init(EVIST_PROFILE_BAFANG);CAN_TSR=1u<<(26+mb);
        bafang_can_frame_t f={.id=0x05106200u,.dlc=5};
        assert(dpc245_can_transmit_start(&f,0));CAN_TSR &= ~(1u<<(26+mb));
        assert(start_mb==mb);
        assert(dpc245_can_start_service(199,false)==DPC245_START_PENDING);
        dpc245_can_start_service(200,false);
        assert(dpc245_can_start_service(201,false)==DPC245_START_ABORTED);
    }
    /* An unrelated TX may reuse the completed slot before the next service pass. */
    init(EVIST_PROFILE_BAFANG);service(0);CAN_TSR &= ~(1u<<26);complete(0,true);
    bafang_can_frame_t ordinary={.id=0x03106300u};
    assert(dpc245_can_transmit(&ordinary));
    assert(dpc245_can_start_service(1,false)==DPC245_START_SENT);
    /* Abort is asynchronous; without RQCP/TME, keep UNKNOWN and keep STOP live. */
    init(EVIST_PROFILE_EVISTDRIVE);service(0);CAN_TSR &= ~(1u<<26);
    model_abort_completes=false;
    service(200);service(600);
    assert(start_state==DPC245_START_UNKNOWN && app.setup.start_pending);
    assert(app.setup.step==BIKE_CAL_RUNNING_UNCONFIRMED);
    motion(601,25,DPC245_KEYS_RAW_POWER);service(601);
    bike_setup_cancel_sent(&app.setup);
    report(700,0);assert(app.setup.cancel_pending); /* Pending START invalidates evidence. */
    complete(0,true);service(701); /* TX wins race with ABRQ on return of CAN. */
    assert(start_state==DPC245_START_SENT && !app.setup.start_pending);
    report(1202,1);assert(app.setup.cancel_pending);
    report(1803,0);assert(!app.setup.cancel_pending && app.setup.step==BIKE_CAL_RESULT);
    /* ABRQ selects only matching extended IDs, including mailboxes 1 and 2. */
    init(EVIST_PROFILE_EVISTDRIVE);
    for(unsigned i=0;i<3;i++)CAN_TX(i)->TIR=((i==1?0x03106300u:0x03106200u)<<3)|5u;
    CAN_TSR=0;
    assert(!dpc245_can_abort_id(0x03106200u));
    assert(!(CAN_TX(0)->TIR&1u) && (CAN_TX(1)->TIR&1u) && !(CAN_TX(2)->TIR&1u));
    assert(dpc245_can_abort_id(0x03106200u));
    puts("register model + main service: 3 mailboxes, 200 ms, cancel, CAN return, abort/TX race PASS");
}
static void lost_ack_stop(void) {
    for(unsigned profile=0;profile<3;profile++)for(unsigned key=0;key<4;key++) {
        init(profile);service(0);CAN_TSR &= ~(1u<<26);complete(0,true);
        service(1);service(600);
        assert(app.setup.step==BIKE_CAL_RUNNING_UNCONFIRMED);
        assert(!strcmp(app.setup.status,"NO REPLY - PRESS ANY KEY TO STOP"));
        motion(601,25,0);
        assert(app.setup.step==BIKE_CAL_RUNNING_UNCONFIRMED);
        bike_setup_key(&app.setup,(bike_setup_key_t)key,602);motion(602,25,0);
        assert(app.setup.cancel_pending && app.setup_cancel_tx);
        uint8_t level=app.assist_level;
        for(unsigned n=0;n<8;n++) {
            bafang_can_frame_t f;
            assert(dpc245_build_periodic_frame(0x03106300u,&app,false,0,1,&f));
            assert(f.data[1]==bafang_assist_code(app.assist_level_count,level,false));
            bike_setup_cancel_sent(&app.setup);motion(603+n,25,0);
            assert(app.setup.cancel_pending && app.assist_level==level);
        }
        motion(5602,25,0);
        assert(app.setup.step==BIKE_CAL_STOPPING && app.setup_cancel_tx);
        assert(!strcmp(app.setup.status,"STOP NOT CONFIRMED / SWITCH OFF BIKE"));
        bike_setup_key(&app.setup,BIKE_KEY_BACK,5603);
        assert(app.setup.step==BIKE_CAL_STOPPING); /* Warning cannot be dismissed. */
        if(profile==EVIST_PROFILE_EVISTDRIVE) {
            app.setup.request=BIKE_REQ_NONE;
            report(5604,1);assert(app.setup.cancel_pending);
            report(6200,0);assert(app.setup.step==BIKE_CAL_RESULT);
        } else {
            motion(5604,0,0);motion(6603,0,0);
            /* Stale samples interrupt the continuous two-second proof. */
            bafang_telemetry_t stale={.have_speed=true,.have_cadence=true};
            dpc245_app_setup_inputs(&app,&stale,0,7604);
            assert(app.setup.cancel_pending);
            motion(7605,0,0);motion(8605,0,0);motion(9604,0,0);
            assert(app.setup.cancel_pending);
            motion(9605,0,0);assert(app.setup.step==BIKE_CAL_RESULT);
        }
        motion(10000,0,0);assert(!app.setup_cancel_tx);
    }
    init(EVIST_PROFILE_BAFANG);app.setup.active=BIKE_REQ_CAL_START;app.setup.request=BIKE_REQ_NONE;
    bike_setup_result(&app.setup,false,0,600);
    motion(120000,30,0);assert(app.setup.cancel_pending); /* Unknown also has a timeout. */
    puts("lost ACK + rising cadence: 3 profiles, all keys, sustained level, 5 s warning, late STOP proof PASS");
}
static void p1_fresh_and_lock(void) {
    for(unsigned preset=0;preset<=BIKE_BATTERY_CUSTOM;preset++) {
        init(EVIST_PROFILE_EVISTDRIVE);bike_setup_open(&app.setup,true,false);
        uint8_t old[64]={0};old[0]=48;old[1]=15;old[7]=0x10;old[8]=0x27;
        old[63]=evist_assist_checksum(old);
        bike_setup_request_t req;assert(bike_setup_take_request(&app.setup,&req));
        bike_setup_result(&app.setup,true,old,0);
        app.setup.preset=(bike_battery_preset_t)preset;
        app.setup.step=BIKE_SUMMARY;app.setup.current_a=20;app.setup.capacity_mah=12000;
        app.setup.cursor=bike_setup_summary_values(&app.setup); /* SAVE row on the battery-only summary */
        bike_setup_key(&app.setup,BIKE_KEY_NEXT,1);
        assert(app.setup.request==BIKE_REQ_REFRESH_P1 && dpc245_app_motor_write_locked(&app));
        dpc245_ble_frame_t q={.class_id=0x11,.command_id=0xA3,.operation=2,.selector=226,.length=1};
        dpc245_ble_app_result_t result;
        ble.download_status[5]=ble.download_status[6]=3;
        assert(!dpc245_ble_app_handle(&ble,&q,&app,&router,0,false,0,&result));
        assert(ble.rejected_reason==DPC245_BLE_REJECT_BUSY && !ble.pending_write && !result.have_tx);
        /* Even a request queued immediately before SAVE is refused, never replayed. */
        ble.pending_write=1;app.advanced.request=EVIST_ADV_REQ_WRITE_ASSIST;
        app.ride_apply_requested=true;
        service(2);
        assert(!ble.pending_write && app.advanced.request==EVIST_ADV_REQ_NONE);
        assert(!app.ride_apply_requested && app.ride_last_error==EVIST_TXN_REJECTED);
        assert(txn.kind==EVIST_TXN_READ_ASSIST && app.setup.active==BIKE_REQ_REFRESH_P1);
        uint8_t fresh[64];memset(fresh,50,sizeof(fresh));fresh[63]=evist_assist_checksum(fresh);
        dpc245_app_setup_result(&app,EVIST_TXN_OK,fresh,3);evist_ctrl_txn_init(&txn);
        service(4);assert(txn.kind==EVIST_TXN_WRITE_APP_P1);
        for(unsigned i=0;i<63;i++) {
            bool edited=i==1 || i==7 || i==8 || (preset!=BIKE_BATTERY_CUSTOM && (i==0 || (i>=2 && i<=4)));
            if(!edited)assert(txn.expected[i]==fresh[i]);
        }
        assert(txn.expected[1]==20 && txn.expected[7]==0xe0 && txn.expected[8]==0x2e);
        assert(evist_assist_block_valid(txn.expected));
    }
    puts("P1: fresh READ/merge for all presets + CUSTOM, BLE/menu busy refusal, no queued writes PASS");
}
static void boost_normal_service(void) {
    for(unsigned fail=0;fail<3u;fail++) {
        init(EVIST_PROFILE_EVISTDRIVE);app.setup.step=BIKE_IDLE;app.setup.request=BIKE_REQ_NONE;
        app.screen=DPC245_APP_SCREEN_ADVANCED;app.advanced.screen=EVIST_ADV_BOOST;
        app.advanced.boost_flags=2;app.advanced.boost_seconds=20;
        boost_settings_t old={7,60,20,0,1},fresh={4,50,30,160,1};boost_set_settings(&old);
        app.advanced.request=EVIST_ADV_REQ_WRITE_BOOST;
        service(0);assert(txn.kind==EVIST_TXN_WRITE_BOOST && txn.step==EVIST_TXN_STEP_WAIT_READ);
        assert((CAN_TX(0)->TIR>>3)==bafang_can_id_encode((bafang_can_id_t){.src=BAFANG_NODE_HMI,.dst=BAFANG_NODE_CONTROLLER,.type=BAFANG_CAN_OP_READ,.cmd=0x60,.sub=0x38}));
        bafang_can_frame_t rx={.dlc=8};rx.id=bafang_can_id_encode((bafang_can_id_t){.src=BAFANG_NODE_CONTROLLER,.dst=BAFANG_NODE_HMI,.type=BAFANG_CAN_OP_NORMAL_ACK,.cmd=0x60,.sub=0x38});
        boost_encode(&fresh,rx.data);evist_ctrl_txn_on_frame(&txn,&rx,1);service(2);
        assert(txn.step==EVIST_TXN_STEP_WAIT_ACK && txn.expected[1]==6 && txn.expected[3]==30 && txn.expected[4]==160);
        complete(0,true); /* the write left the mailbox; its answer is lost or comes below */
        if(fail==1u){service(602);assert(!strcmp(app.advanced.status,evist_txn_result_text(EVIST_TXN_NO_ACK)));}
        else{
            rx.dlc=0;evist_ctrl_txn_on_frame(&txn,&rx,3);service(4);assert(txn.step==EVIST_TXN_STEP_WAIT_READ);
            fresh.flags=6;fresh.seconds=fail==2u?30:20;boost_encode(&fresh,rx.data);rx.dlc=8;
            evist_ctrl_txn_on_frame(&txn,&rx,5);service(6);
            /* Verified in RAM; the reply says the controller has not stored it yet. */
            assert(!strcmp(app.advanced.status,fail==2u?evist_txn_result_text(EVIST_TXN_MISMATCH):"OK, STORED AT STOP"));
        }
        assert(!app.advanced.busy && app.advanced.boost_flags==2 && app.advanced.boost_seconds==20);
        assert(boost_settings()->strength==(fail?20:30) && boost_settings()->current==(fail?0:160));
    }
    for(unsigned locked=0;locked<3u;locked++) {
        init(EVIST_PROFILE_EVISTDRIVE);boost_settings_t s={7,60,20,0,1};boost_set_settings(&s);
        app.setup.request=BIKE_REQ_NONE;
        if(locked==0)app.setup.step=BIKE_SAVING;
        if(locked==1)app.setup.step=BIKE_CAL_RUNNING;
        if(locked==2){app.setup.step=BIKE_IDLE;app.walk=true;}
        app.advanced.boost_flags=3;app.advanced.boost_seconds=60;app.advanced.request=EVIST_ADV_REQ_WRITE_BOOST;
        service(0);assert(app.advanced.request==EVIST_ADV_REQ_NONE && !app.advanced.busy);
        assert(!(CAN_TX(0)->TIR&1u));
    }
    boost_reset();puts("BOOST normal main service: fresh merge, ACK/readback, failure retention, setup/cal/Walk locks PASS");
}
static unsigned pending_frames(void) {
    unsigned n=0;for(unsigned i=0;i<3;i++)n+=CAN_TX(i)->TIR&1u;return n;
}
/* Motor gone while a write waits in the mailbox: it must not leave when the motor returns. */
static void late_writes(void) {
    for(unsigned kind=0;kind<5u;kind++) {
        init(kind<2u?EVIST_PROFILE_BAFANG:EVIST_PROFILE_EVISTDRIVE);service(0);init(kind<2u?EVIST_PROFILE_BAFANG:EVIST_PROFILE_EVISTDRIVE);
        app.setup.request=BIKE_REQ_NONE;app.setup.step=BIKE_IDLE;
        uint8_t p1[64]={0};p1[63]=evist_assist_checksum(p1);evist_wheel_config_t wheel={2500,0x1a0,2100};
        uint32_t sent=1;
        if(kind<2u){app.setup.step=BIKE_TORQUE_WAIT;app.setup.request=BIKE_REQ_TORQUE_ZERO;motion(1,0,0);
            service(1);assert(txn.step==EVIST_TXN_STEP_WAIT_READ);complete(0,true);
            bafang_service_message_t m={.src=2,.dst=3,.cmd=0x60,.sub=1,.len=9};memcpy(m.data,"FAKE TAXI",9);
            bafang_can_frame_t st={.dlc=1,.data={9},.id=bafang_can_id_encode((bafang_can_id_t){.src=2,.dst=3,.type=BAFANG_CAN_OP_MULTIFRAME_START,.cmd=0x60,.sub=1})};
            evist_ctrl_txn_on_frame(&txn,&st,2);
            evist_ctrl_txn_on_service(&txn,&m,2);assert(txn.step==EVIST_TXN_STEP_SEND_WRITE);sent=3;}
        else if(kind==2u)assert(evist_ctrl_txn_write_wheel(&txn,&wheel,1));
        else if(kind==3u)assert(evist_ctrl_txn_write_app_p1(&txn,p1,EVIST_PROFILE_EVISTDRIVE,1));
        else {
            boost_settings_t old={7,60,20,0,1};boost_set_settings(&old);
            app.screen=DPC245_APP_SCREEN_ADVANCED;app.advanced.screen=EVIST_ADV_BOOST;app.advanced.boost_flags=2;app.advanced.boost_seconds=20;app.advanced.request=EVIST_ADV_REQ_WRITE_BOOST;
            service(1);assert(txn.step==EVIST_TXN_STEP_WAIT_READ);complete(0,true);
            bafang_can_frame_t rx={.dlc=8,.id=bafang_can_id_encode((bafang_can_id_t){.src=2,.dst=3,.type=BAFANG_CAN_OP_NORMAL_ACK,.cmd=0x60,.sub=0x38})};
            boost_encode(&old,rx.data);evist_ctrl_txn_on_frame(&txn,&rx,2);sent=3;
        }
        service(sent);assert(pending_frames()==1u);const uint32_t written=CAN_TX(0)->TIR>>3;
        CAN_TSR &= ~(1u<<26);
        assert(!app.setup.start_pending); /* that flag belongs to calibration START only */
        if(kind==1u) {                    /* the rider starts pedalling before the frame left */
            motion(50,20,0);service(50);assert(pending_frames()==0u);service(51);
        } else {
            if(kind==0u)motion(sent+199u,0,0);
            service(sent+199u);assert(pending_frames()==1u && evist_ctrl_txn_busy(&txn));
            if(kind==0u)motion(sent+200u,0,0);
            service(sent+200u);assert(pending_frames()==0u);service(sent+201u);
        }
        assert(txn.step==EVIST_TXN_STEP_IDLE);
        if(kind<2u)assert(app.setup.step==BIKE_TORQUE_RESULT && !strcmp(app.setup.status,"NOT SENT"));
        if(kind==4u)assert(!strcmp(app.advanced.status,"NOT SENT"));
        /* Reads of the background download may follow, the write may not. */
        for(uint32_t now=300;now<6000u;now+=100u) {
            service(now);
            for(unsigned i=0;i<3;i++)assert(!(CAN_TX(i)->TIR&1u) || (CAN_TX(i)->TIR>>3)!=written);
        }
    }
    /* The operation ends while its frame still waits: the frame goes with it. */
    init(EVIST_PROFILE_EVISTDRIVE);app.setup.request=BIKE_REQ_NONE;app.setup.step=BIKE_IDLE;
    evist_wheel_config_t wheel={2500,0x1a0,2100};assert(evist_ctrl_txn_write_wheel(&txn,&wheel,0));
    service(0);assert(pending_frames()==1u);CAN_TSR &= ~(1u<<26);
    evist_ctrl_txn_init(&txn);service(30);assert(pending_frames()==0u);
    /* Mailbox empty without TXOK and without our abort: later writes are not blocked. */
    init(EVIST_PROFILE_EVISTDRIVE);app.setup.request=BIKE_REQ_NONE;app.setup.step=BIKE_IDLE;
    assert(evist_ctrl_txn_write_wheel(&txn,&wheel,0));service(0);CAN_TSR &= ~(1u<<26);complete(0,false);
    service(1);assert(start_state==DPC245_START_LOST && txn.result==EVIST_TXN_NOT_SENT);service(600);
    evist_ctrl_txn_init(&txn);assert(evist_ctrl_txn_write_wheel(&txn,&wheel,700));service(700);
    assert(pending_frames()==1u && start_state==DPC245_START_PENDING);
    /* A nine-frame block on a working bus: each frame resolved, none withdrawn or lost. */
    init(EVIST_PROFILE_EVISTDRIVE);app.setup.request=BIKE_REQ_NONE;app.setup.step=BIKE_IDLE;
    uint8_t p1[64]={0};p1[63]=evist_assist_checksum(p1);unsigned frames=0;
    assert(evist_ctrl_txn_write_app_p1(&txn,p1,EVIST_PROFILE_EVISTDRIVE,0));
    for(uint32_t now=0;now<200u && txn.step==EVIST_TXN_STEP_SEND_WRITE;now++) {
        service(now);
        if(CAN_TX(0)->TIR&1u){CAN_TSR&=~(1u<<26);frames++;complete(0,true);}
    }
    assert(frames>=9u && txn.step==EVIST_TXN_STEP_SETTLE && model_aborts==0u);
    boost_reset();
    puts("late writes: torque zero, wheel, P1, Boost withdrawn; full block unharmed PASS");
}
/* Calibration START waits in the mailbox while the bike stops being safe: it leaves with nothing. */
static void start_withdrawn_when_unsafe(void) {
    for(unsigned profile=0;profile<3u;profile++)for(unsigned why=0;why<4u;why++) {
        init(profile);motion(1,0,0);assert(app.setup.safe);service(1);
        assert(pending_frames()==1u && app.setup.start_pending);
        const uint32_t start=CAN_TX(0)->TIR>>3;CAN_TSR &= ~(1u<<26);
        motion(30,0,0);service(30);assert(pending_frames()==1u); /* still safe: it may wait */
        bafang_telemetry_t t={.have_speed=true,.have_cadence=true,.controller_fast0_rx_ms=40,.controller_fast1_rx_ms=40};
        if(why==0)t.speed_centi_kph=150u;
        if(why==1)t.cadence_rpm=20u;
        if(why==2)app.walk=true;
        if(why==3)t.have_speed=t.have_cadence=false;
        dpc245_app_setup_inputs(&app,&t,0,40);assert(!app.setup.safe);
        service(40);assert(pending_frames()==0u);service(41);
        assert(start_state==DPC245_START_ABORTED && !app.setup.start_pending);
        app.walk=false;
        for(uint32_t now=100;now<3000u;now+=100u) {
            motion(now,0,0);service(now);
            for(unsigned i=0;i<3;i++)assert(!(CAN_TX(i)->TIR&1u) || (CAN_TX(i)->TIR>>3)!=start);
        }
    }
    /* START already on the bus when the motor begins to turn the crank: it counts as sent. */
    init(EVIST_PROFILE_EVISTDRIVE);motion(1,0,0);service(1);CAN_TSR &= ~(1u<<26);complete(0,true);
    motion(40,20,0);service(40);
    assert(start_state==DPC245_START_SENT && model_aborts==0u && app.setup.step==BIKE_CAL_RUNNING);
    puts("calibration START: withdrawn at once on wheel, crank, Walk, old data; 3 profiles PASS");
}
int main(void) {
    start_withdrawn_when_unsafe();late_writes();mailbox_loss_return();lost_ack_stop();p1_fresh_and_lock();boost_normal_service();return 0;
}

