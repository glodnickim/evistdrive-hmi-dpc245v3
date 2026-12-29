/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "boost.h"
#include "controller_write.h"
#include "dpc245_tx.h"
#include "can_router.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "motor_boost_request.h"

static void view_table(void) {
    static const char *const reason_text[]={"BOOST: ERROR","BOOST: HOT","BOOST: BATTERY","BOOST: LOW VOLT","BOOST: ERROR","BOOST: WALK","BOOST: MODE"};
    unsigned cases=0;
    for(unsigned state=0;state<16u;state++)for(unsigned reason=0;reason<16u;reason++)
    for(unsigned sec=0;sec<=60u;sec++)for(unsigned phase=0;phase<2u;phase++) {
        boost_reset();boost_settings_t settings={7,60,20,0,1};boost_set_settings(&settings);
        dpc245_app_t app={0};uint8_t status[3]={0,(uint8_t)(state|(reason<<4)),(uint8_t)sec};
        boost_receive_status(status,3,2000u);boost_view_t v=boost_view(&app,2000u+phase*250u);
        assert(v.mode==((state==1u||state==2u)?BOOST_VIEW_RUN:state==3u?BOOST_VIEW_REFUSED:BOOST_VIEW_NONE));
        if(v.mode==BOOST_VIEW_RUN){assert(v.seconds==sec);assert(v.frame_yellow==(sec>3u || !phase));}
        if(v.mode==BOOST_VIEW_REFUSED)assert(!strcmp(v.text,reason_text[reason<=6u?reason:0u]));
        app.walk=true;assert(boost_view(&app,2000u).mode==BOOST_VIEW_NONE);
        app.walk=false;assert(boost_view(&app,3001u).mode==BOOST_VIEW_NONE);cases++;
    }
    boost_reset();boost_settings_t settings={7,60,20,0,1};boost_set_settings(&settings);
    dpc245_app_t app={0};uint8_t data[3]={0,0x13,0};
    /* The controller ends a refusal; repeated requests must keep it visible, a lost link must not. */
    for(unsigned now=0;now<=6000u;now+=100u){
        boost_receive_status(data,3,now);assert(boost_view(&app,now).mode==BOOST_VIEW_REFUSED);
    }
    assert(boost_view(&app,7000u).mode==BOOST_VIEW_REFUSED && boost_view(&app,7001u).mode==BOOST_VIEW_NONE);
    data[1]=0;boost_receive_status(data,3,2200u);assert(boost_view(&app,2200u).mode==BOOST_VIEW_NONE);
    boost_set_cue(true);assert(boost_view(&app,2200u).mode==BOOST_VIEW_CUE);
    /* The release cue is visible while Boost runs too: the next release ends it. */
    data[1]=1;boost_receive_status(data,3,2300u);assert(boost_view(&app,2300u).mode==BOOST_VIEW_CUE);
    boost_set_cue(false);assert(boost_view(&app,2300u).mode==BOOST_VIEW_RUN);
    boost_reset();assert(boost_view(&app,2300u).mode==BOOST_VIEW_NONE);
    printf("boost view: %u state/reason/second/phase cases, Walk/stale, refusal and cue PASS\n",cases);
}

static bafang_can_frame_t boost_reply(uint8_t type, const boost_settings_t *s) {
    bafang_can_frame_t f={0};
    f.id=bafang_can_id_encode((bafang_can_id_t){.src=BAFANG_NODE_CONTROLLER,.dst=BAFANG_NODE_HMI,.type=type,.cmd=0x60,.sub=0x38});
    if(s){f.dlc=8;boost_encode(s,f.data);}return f;
}

/* Advance through the six distinct waits without synthesizing success for the step under test. */
static void save_until(evist_ctrl_txn_t *t, unsigned step, boost_settings_t fresh) {
    evist_ctrl_txn_init(t);assert(evist_ctrl_txn_write_boost(t,EVIST_PROFILE_EVISTDRIVE,2u,20u,0));
    bafang_can_frame_t tx,rx=boost_reply(BAFANG_CAN_OP_NORMAL_ACK,&fresh);
    for(unsigned i=0;i<step;i++) {
        if(i==0u || i==2u || i==4u) {
            assert(evist_ctrl_txn_next_tx(t,i,&tx));
            bafang_can_id_t id=bafang_can_id_decode(tx.id);
            assert(id.cmd==0x60u && id.sub==0x38u && id.src==BAFANG_NODE_HMI && id.dst==BAFANG_NODE_CONTROLLER);
            if(i==2u){
                boost_settings_t sent;assert(tx.dlc==8 && tx.data[6]==0 && boost_decode(tx.data,8,&sent));
                assert(sent.flags==((fresh.flags&4u)|2u) && sent.seconds==20u);
                assert(sent.strength==fresh.strength && sent.current==fresh.current);
            }else assert(tx.dlc==0 && id.type==BAFANG_CAN_OP_READ);
        }else{
            if(i==3u)rx=boost_reply(BAFANG_CAN_OP_NORMAL_ACK,0);
            evist_ctrl_txn_on_frame(t,&rx,i);
        }
    }
}

/* When 0x6038 is read again: no dead end after lost replies, a restart or a remote change. */
static void read_schedule(void) {
    const uint32_t start=0xffffff00u;uint8_t st[3]={0,0,0};
    boost_reset();assert(boost_read_due(start));boost_read_started(start);
    assert(!boost_read_due(start+4999u) && boost_read_due(start+5000u)); /* no answer: again, across the clock wrap */
    boost_settings_t s={7,60,20,0,1};boost_set_settings(&s);boost_read_started(0);
    boost_receive_status(st,3,4990u);assert(!boost_read_due(5000u));
    boost_receive_status(st,1,5000u);assert(boost_read_due(5001u)); /* controller restarted: one-byte status */
    boost_read_started(5001u);boost_receive_status(st,3,34990u);
    assert(!boost_read_due(35000u) && boost_read_due(35001u)); /* follows changes made by another tool */
    s.persisted=0;boost_set_settings(&s);assert(boost_read_due(10001u) && !boost_read_due(10000u));
    boost_read_started(35001u);boost_refresh();assert(boost_read_due(35001u));
    boost_reset();puts("boost read schedule: retry, restart, not stored, refresh PASS");
}
/* The controller acknowledges a write with DLC 8; a late reply to the background read is not an ACK. */
static void save_ack_forms(void) {
    boost_settings_t fresh={7,50,30,160,1},sent;evist_ctrl_txn_t t;bafang_can_frame_t f;
    save_until(&t,3,fresh);f=boost_reply(BAFANG_CAN_OP_NORMAL_ACK,&fresh);
    evist_ctrl_txn_on_frame(&t,&f,10u);assert(t.step==EVIST_TXN_STEP_WAIT_ACK && !t.ack_seen);
    assert(boost_decode(t.expected,8,&sent));sent.persisted=0;f=boost_reply(BAFANG_CAN_OP_NORMAL_ACK,&sent);
    evist_ctrl_txn_on_frame(&t,&f,11u);assert(t.step==EVIST_TXN_STEP_SEND_READ && t.final_ack_seen);
    assert(evist_ctrl_txn_next_tx(&t,12u,&f));f=boost_reply(BAFANG_CAN_OP_NORMAL_ACK,&sent);
    evist_ctrl_txn_on_frame(&t,&f,13u);assert(t.result==EVIST_TXN_OK);
    puts("boost save: DLC 8 acknowledgement and late read reply PASS");
}

static void save_transactions(void) {
    boost_settings_t fresh={7,50,30,160,1};evist_ctrl_txn_t t;
    static const evist_txn_result_t lost[]={EVIST_TXN_TX_TIMEOUT,EVIST_TXN_NO_READBACK,EVIST_TXN_TX_TIMEOUT,EVIST_TXN_NO_ACK,EVIST_TXN_TX_TIMEOUT,EVIST_TXN_NO_READBACK};
    unsigned cases=0;
    for(unsigned step=0;step<6u;step++) {
        save_until(&t,step,fresh);evist_ctrl_txn_tick(&t,t.due_ms);
        assert(t.step==EVIST_TXN_STEP_DONE && t.result==lost[step]);cases++;
        if(step&1u){
            save_until(&t,step,fresh);bafang_can_frame_t nack=boost_reply(BAFANG_CAN_OP_ERROR_ACK,0);
            evist_ctrl_txn_on_frame(&t,&nack,10u);assert(t.result==EVIST_TXN_NACK && t.step==EVIST_TXN_STEP_DONE);cases++;
            save_until(&t,step,fresh);bafang_can_frame_t ack=boost_reply(BAFANG_CAN_OP_NORMAL_ACK,&fresh);
            evist_ctrl_txn_on_frame(&t,&ack,t.due_ms);assert(t.step!=EVIST_TXN_STEP_DONE);
            evist_ctrl_txn_tick(&t,t.due_ms);assert(t.step==EVIST_TXN_STEP_DONE && t.result==lost[step]);cases++;
        }
    }
    for(unsigned flags=0;flags<8u;flags++)for(unsigned strength=5;strength<=30u;strength+=5u)
    for(unsigned current=0;current<=160u;current+=10u) {
        boost_settings_t old={7,60,20,100,1};boost_set_settings(&old);
        fresh=(boost_settings_t){(uint8_t)flags,50,(uint8_t)strength,(uint8_t)current,1};save_until(&t,5,fresh);
        boost_settings_t expected;assert(boost_decode(t.expected,8,&expected));
        bafang_can_frame_t rx=boost_reply(BAFANG_CAN_OP_NORMAL_ACK,&expected);
        /* Persisted may change asynchronously; only b1..b4 are compared. */
        evist_ctrl_txn_on_frame(&t,&rx,6u);assert(t.result==EVIST_TXN_OK && t.step==EVIST_TXN_STEP_DONE);
        assert(boost_settings()->strength==20u && boost_settings()->current==100u);
        uint8_t bytes[64];evist_txn_kind_t kind;evist_txn_result_t result;
        assert(evist_ctrl_txn_take_result(&t,&kind,&result,bytes));
        evist_advanced_t a={0};a.screen=EVIST_ADV_BOOST;
        evist_advanced_on_result(&a,kind,result,bytes);
        assert(boost_settings()->strength==strength && boost_settings()->current==current && boost_settings()->flags==((flags&4u)|2u));cases++;
    }
    fresh=(boost_settings_t){7,60,30,160,1};
    for(unsigned byte=1;byte<=4u;byte++) {
        save_until(&t,5,fresh);boost_settings_t mismatch;
        assert(boost_decode(t.expected,8,&mismatch));
        if(byte==1)mismatch.flags^=1u;
        if(byte==2)mismatch.seconds=30u;
        if(byte==3)mismatch.strength=25u;
        if(byte==4)mismatch.current=150u;
        bafang_can_frame_t rx=boost_reply(BAFANG_CAN_OP_NORMAL_ACK,&mismatch);
        evist_ctrl_txn_on_frame(&t,&rx,10u);assert(t.result==EVIST_TXN_MISMATCH);cases++;
    }
    for(unsigned step=1;step<=5;step+=4)for(unsigned bad=0;bad<2;bad++) {
        save_until(&t,step,fresh);bafang_can_frame_t rx=boost_reply(BAFANG_CAN_OP_NORMAL_ACK,&fresh);
        if(bad)rx.data[7]^=1;else rx.dlc=7;
        evist_ctrl_txn_on_frame(&t,&rx,10u);assert(t.result==EVIST_TXN_REJECTED && t.step==EVIST_TXN_STEP_DONE);cases++;
    }
    for(unsigned profile=0;profile<3;profile++) {
        evist_ctrl_txn_init(&t);assert(evist_ctrl_txn_write_boost(&t,(evist_firmware_profile_t)profile,1,60,0)==(profile==EVIST_PROFILE_EVISTDRIVE));
    }
    for(unsigned block=0;block<9;block++) {
        dpc245_app_t app={0};app.preferences.firmware_profile=EVIST_PROFILE_EVISTDRIVE;
        app.advanced.boost_flags=3;app.advanced.boost_seconds=60;boost_set_settings(&fresh);
        if(block==0)app.walk=true;if(block==1)app.walk_active=true;if(block==2)app.walk_armed=true;
        if(block==3)app.setup.step=BIKE_SAVING;if(block==4)app.setup.step=BIKE_CAL_RUNNING;
        if(block==5)app.setup.cancel_pending=true;if(block==6)app.preferences.firmware_profile=EVIST_PROFILE_BAFANG;
        if(block==7)app.preferences.firmware_profile=EVIST_PROFILE_FAKE_TAXI;if(block==8)boost_reset();
        evist_ctrl_txn_init(&t);assert(!dpc245_app_boost_start_txn(&app,&t,0));
        boost_set_settings(&fresh);save_until(&t,2,fresh);
        if(block==8)boost_reset();bafang_can_frame_t tx;
        assert(!dpc245_app_setup_next_tx(&app,&t,10,&tx));assert(t.result==EVIST_TXN_REJECTED);cases++;
    }
    boost_reset();printf("boost save: %u fresh-data, loss/NACK/readback and interlock cases PASS\n",cases);
}
/* Press UP with the given profile timing; the press is recognised at 0. */
static dpc245_keys_t up_pressed(bool split) {
    dpc245_keys_t k;dpc245_keys_init(&k,0,(uint32_t)-50);dpc245_keys_set_up_split(&k,split);
    k.candidate_raw=DPC245_KEYS_RAW_UP;k.candidate_since_ms=(uint32_t)-40;k.last_sample_ms=(uint32_t)-10;
    assert(dpc245_keys_update(&k,DPC245_KEYS_RAW_UP,0)&DPC245_KEY_EVENT_UP_PRESS);return k;
}
static uint32_t release_at(bool split,uint32_t held) {
    dpc245_keys_t k=up_pressed(split);
    k.candidate_raw=0;k.candidate_since_ms=held-40u;k.last_sample_ms=held-10u;
    return dpc245_keys_update(&k,0,held);
}
static void key_boundaries(void) {
    const uint32_t up=DPC245_KEY_EVENT_UP_SHORT|DPC245_KEY_EVENT_UP_MID|DPC245_KEY_EVENT_UP_MID_REACHED|DPC245_KEY_EVENT_UP_HOLD;
    assert((release_at(true,1999u)&up)==DPC245_KEY_EVENT_UP_SHORT);
    assert((release_at(true,2000u)&up)==DPC245_KEY_EVENT_UP_MID);
    assert((release_at(true,4999u)&up)==DPC245_KEY_EVENT_UP_MID);
    assert((release_at(true,5000u)&up)==DPC245_KEY_EVENT_UP_HOLD);
    /* BAFANG and FAKE TAXI: 10.34 timing, no Boost step, light at 4.01 s. */
    assert((release_at(false,2000u)&up)==DPC245_KEY_EVENT_UP_SHORT);
    assert((release_at(false,4009u)&up)==DPC245_KEY_EVENT_UP_SHORT);
    dpc245_keys_t k=up_pressed(false);
    for(uint32_t t=10u;t<=6000u;t+=10u){
        /* A profile change during a press applies from the next press. */
        if(t==1000u)dpc245_keys_set_up_split(&k,true);
        assert((dpc245_keys_update(&k,DPC245_KEYS_RAW_UP,t)&up)==(t==4010u?(uint32_t)DPC245_KEY_EVENT_UP_HOLD:0u));
    }
    k=up_pressed(true);dpc245_keys_set_up_split(&k,false);
    for(uint32_t t=10u;t<=6000u;t+=10u)
        assert((dpc245_keys_update(&k,DPC245_KEYS_RAW_UP,t)&up)==(t==2000u?(uint32_t)DPC245_KEY_EVENT_UP_MID_REACHED:t==5000u?(uint32_t)DPC245_KEY_EVENT_UP_HOLD:0u));
    k=up_pressed(true);
    k.last_sample_ms=1990u;assert(dpc245_keys_update(&k,DPC245_KEYS_RAW_UP,2000u)&DPC245_KEY_EVENT_UP_MID_REACHED);
    k.last_sample_ms=4990u;assert(dpc245_keys_update(&k,DPC245_KEYS_RAW_UP,5000u)&DPC245_KEY_EVENT_UP_HOLD);
    uint8_t keys[]={DPC245_KEYS_RAW_DOWN,DPC245_KEYS_RAW_DOWN|DPC245_KEYS_RAW_POWER};
    uint32_t ev[]={DPC245_KEY_EVENT_DOWN_HOLD,DPC245_KEY_EVENT_POWER_DOWN_HOLD};
    for(unsigned i=0;i<2;i++){dpc245_keys_init(&k,keys[i],0);k.last_sample_ms=3990u;assert(!(dpc245_keys_update(&k,keys[i],4000u)&ev[i]));assert(dpc245_keys_update(&k,keys[i],4010u)&ev[i]);}
}
static uint8_t boost_code(uint8_t level) {return bafang_assist_code(5u,level,false);}
static void beat(uint8_t level,bool light,uint32_t now) {
    uint8_t d[4]={5u,boost_code(level),(uint8_t)((light?1u:0u)|boost_pulse_bits()),1u};
    boost_heartbeat_sent(d,now);
}
/* Settled bus: the request becomes two pulses after the next heartbeat. */
static bool pulses_after(uint8_t level,uint32_t now) {
    boost_request_tick(level,true,now);if(boost_pulse_bits())return true;
    beat(level,false,now+1u);boost_request_tick(level,true,now+2u);return boost_pulse_bits()!=0u;
}
static void settle(uint8_t level,uint32_t now) {for(uint32_t t=now-1300u;t<=now;t+=130u){boost_request_tick(level,true,t);beat(level,false,t);}}
/* Real sender and real receiver: every heartbeat phase, every gap from S+ -> B to the request. */
static void request_reaches_motor(void) {
    boost_settings_t s={7,60,20,0,1};unsigned runs=0;
    static const unsigned light_after[]={0u,60u,132u,200u,264u,400u,528u,600u};
    for(unsigned kind=0;kind<12u;kind++)for(unsigned gap=0;gap<=1500u;gap+=10u)for(unsigned phase=0;phase<132u;phase+=11u) {
        boost_reset();boost_set_settings(&s);boost_request_reset();
        const uint32_t up=5000u+phase,ask=up+gap;unsigned requests=0;uint32_t when=0;
        for(uint32_t now=0;now<=ask+3000u;now++) {
            uint8_t level=now<up?4u:5u;bool light=(kind==1u || kind>=4u) && now>=ask+(kind>=4u?light_after[kind-4u]:0u); /* the light changes with the gesture */
            if(now==ask)boost_request(level,now);
            /* an impatient second gesture: one Boost, not a start and a stop */
            if(kind==2u && now==ask+60u)boost_request(level,now);
            if(kind==3u && now==ask+(gap<500u?60u:352u))boost_request(level,now);
            boost_request_tick(level,true,now);
            if(now%132u==0u) {
                uint8_t d[4]={5u,boost_code(level),(uint8_t)((light?1u:0u)|boost_pulse_bits()),1u};
                boost_heartbeat_sent(d,now);
                if(boost_request_feed(d[1],(d[2]&1u)!=0u,(d[2]&2u)!=0u,now*4u)){requests++;when=now;}
            }
        }
        assert(requests==1u && when<=ask+2400u);runs++;
    }
    /* A light that keeps changing repeats the request only while the gesture is young: Boost
     * never starts long after the press. */
    for(unsigned period=100u;period<=1900u;period+=50u)for(unsigned phase=0;phase<132u;phase+=11u) {
        boost_reset();boost_set_settings(&s);boost_request_reset();unsigned count=0;const uint32_t ask=5000u+phase;
        for(uint32_t now=0;now<=ask+20000u;now++) {
            bool light=now>=ask && (((now-ask+period/2u)/period)&1u)!=0u;
            if(now==ask)boost_request(5u,now);
            boost_request_tick(5u,true,now);
            if(now%132u==0u) {
                uint8_t d[4]={5u,boost_code(5u),(uint8_t)((light?1u:0u)|boost_pulse_bits()),1u};
                boost_heartbeat_sent(d,now);
                if(boost_request_feed(d[1],light,(d[2]&2u)!=0u,now*4u)){count++;assert(now<=ask+BOOST_REQUEST_AGE_MS+BOOST_CONFIRM_MS+300u);}
            }
        }
        assert(count<=1u);
    }
    /* Two separate gestures are two requests. */
    boost_reset();boost_set_settings(&s);boost_request_reset();unsigned requests=0;
    for(uint32_t now=99000u;now<108000u;now++) {
        if(now==102000u || now==103500u)boost_request(5u,now);
        boost_request_tick(5u,true,now);
        if(now%132u==0u) {
            uint8_t d[4]={5u,boost_code(5u),boost_pulse_bits(),1u};boost_heartbeat_sent(d,now);
            requests+=boost_request_feed(d[1],false,(d[2]&2u)!=0u,now*4u);
        }
    }
    assert(requests==2u);
    printf("Boost request sender + motor receiver: %u phases/gaps, second press, light change PASS\n",runs);
}
/* Yellow from the gesture to the motor's answer without a gap, for the start and for the end. */
static void request_view_steady(void) {
    boost_settings_t s={7,60,20,0,1};dpc245_app_t app;memset(&app,0,sizeof app);app.assist_level=5u;
    for(unsigned stopping=0;stopping<2u;stopping++)for(unsigned phase=0;phase<132u;phase+=11u)for(unsigned lag=1;lag<200u;lag+=33u) {
        boost_reset();boost_set_settings(&s);boost_request_reset();
        boost_request_tick(4u,true,0u); /* earlier tests ran at later times */
        const uint32_t ask=5000u+phase;uint32_t took=0;bool before=stopping,was=before;
        for(uint32_t now=0;now<ask+3500u;now++) {
            if(now==ask)boost_request(5u,now);
            boost_request_tick(5u,true,now);
            if(now%132u==0u) {
                uint8_t d[4]={5u,boost_code(5u),boost_pulse_bits(),1u};boost_heartbeat_sent(d,now);
                if(boost_request_feed(d[1],false,(d[2]&2u)!=0u,now*4u))took=now;
            }
            bool running=took && now>=took+lag?!before:before;
            if(now%99u==0u){uint8_t data[3]={0,running?1u:0u,40u};boost_receive_status(data,3,now);was=running;}
            if(now<300u)continue;
            boost_view_t v=boost_view(&app,now);
            if(now<ask)assert(v.mode==(before?BOOST_VIEW_RUN:BOOST_VIEW_NONE));
            else if(was==before)assert(v.frame_yellow && v.mode==BOOST_VIEW_CUE);
            else assert(v.mode==(before?BOOST_VIEW_NONE:BOOST_VIEW_RUN));
        }
        assert(took);
    }
}
/* A second gesture while the refusal of the first is still shown: yellow at once. */
static void request_after_refusal(void) {
    boost_settings_t s={7,60,20,0,1};dpc245_app_t app;memset(&app,0,sizeof app);
    boost_reset();boost_set_settings(&s);boost_request_tick(4u,true,0u);settle(5u,5000u);
    uint8_t refused[3]={0,0x13,0},idle[3]={0,0,0};
    boost_receive_status(refused,3,5000u);assert(boost_view(&app,5000u).mode==BOOST_VIEW_REFUSED);
    boost_request(5u,5001u);assert(boost_view(&app,5001u).mode==BOOST_VIEW_CUE);
    boost_receive_status(refused,3,5099u);assert(boost_view(&app,5100u).mode==BOOST_VIEW_CUE);
    boost_receive_status(idle,3,5198u);assert(boost_view(&app,5200u).mode==BOOST_VIEW_CUE);
    boost_receive_status(refused,3,5297u);assert(boost_view(&app,5300u).mode==BOOST_VIEW_REFUSED);
}
static void request_dropped(void) {
    boost_settings_t s={7,60,20,0,1};
    for(unsigned why=0;why<6u;why++) {
        boost_reset();boost_set_settings(&s);settle(5u,5000u);boost_request(5u,5001u);
        uint8_t level=5u;bool dashboard=true;uint32_t now=5010u;
        if(why==0)level=4u;
        if(why==1)dashboard=false;
        if(why==2)boost_stop();
        if(why==3)boost_reset();
        if(why==4)now=5001u+BOOST_REQUEST_AGE_MS+1u;
        boost_request_tick(level,dashboard,now);
        boost_set_settings(&s);
        beat(5u,false,now+1u);boost_request_tick(5u,true,now+2u);
        assert((boost_pulse_bits()!=0u)==(why==5u));
    }
    /* Too old: the light kept changing, so the motor could not have accepted it. */
    boost_reset();boost_set_settings(&s);boost_request(5u,10000u);
    for(uint32_t t=10010u;t<=12400u;t+=130u){beat(5u,((t/130u)&1u)!=0u,t);boost_request_tick(5u,true,t+1u);assert(!boost_pulse_bits());}
    for(uint32_t t=12410u;t<=14000u;t+=130u){beat(5u,false,t);boost_request_tick(5u,true,t+1u);assert(!boost_pulse_bits());}
    /* A gesture between the two pulses adds nothing; one after them waits for a clear heartbeat. */
    boost_request(5u,14100u);assert(pulses_after(5u,14101u));beat(5u,false,14110u);
    boost_request(5u,14111u);beat(5u,false,14240u);boost_request_tick(5u,true,14241u);assert(!boost_pulse_bits());
    beat(5u,false,14242u);boost_request_tick(5u,true,14243u);assert(!boost_pulse_bits());
    boost_request(5u,14244u);beat(5u,false,14245u);boost_request_tick(5u,true,14246u);assert(!boost_pulse_bits());
    beat(5u,false,14760u);
    boost_request(5u,14761u);boost_request_tick(5u,true,14762u);assert(!boost_pulse_bits());
    beat(5u,false,14890u);boost_request_tick(5u,true,14891u);assert(boost_pulse_bits());
    boost_reset();
}
static void up_held_at_start(void) {
    for(unsigned split=0;split<2u;split++) {
        dpc245_keys_t k;dpc245_keys_init(&k,DPC245_KEYS_RAW_UP,0);dpc245_keys_set_up_split(&k,split!=0u);
        const uint32_t acts=DPC245_KEY_EVENT_UP_SHORT|DPC245_KEY_EVENT_UP_MID|DPC245_KEY_EVENT_UP_MID_REACHED|DPC245_KEY_EVENT_UP_HOLD;
        uint32_t seen=0;
        for(uint32_t t=10u;t<=7000u;t+=10u)seen|=dpc245_keys_update(&k,t<6500u?DPC245_KEYS_RAW_UP:0u,t);
        assert(!(seen&acts));
        seen=0; /* the next press is an ordinary one */
        for(uint32_t t=7010u;t<=7400u;t+=10u)seen|=dpc245_keys_update(&k,t<7200u?DPC245_KEYS_RAW_UP:0u,t);
        assert((seen&acts)==DPC245_KEY_EVENT_UP_SHORT);
        /* The settings chord still works when UP was already down. */
        dpc245_keys_init(&k,DPC245_KEYS_RAW_UP,0);seen=0;
        for(uint32_t t=10u;t<=1000u;t+=10u)seen|=dpc245_keys_update(&k,DPC245_KEYS_RAW_UP|DPC245_KEYS_RAW_DOWN,t);
        assert(seen&DPC245_KEY_EVENT_SETTINGS_CHORD);
    }
}
static void app_gestures(void) {
    /* 0 -> E starts the OFFROAD combo window; a 2 s hold right after it is still a Boost request. */
    dpc245_app_t a;dpc245_settings_t set={0};dpc245_app_init(&a,&set);
    boost_settings_t s={7,60,20,0,1};boost_reset();boost_set_settings(&s);
    a.screen=DPC245_APP_SCREEN_DASHBOARD;a.assist_level_count=5u;a.assist_level=0u;
    dpc245_app_event(&a,DPC245_KEY_EVENT_UP_SHORT,1000u);assert(a.assist_level==1u && a.ride_combo_step==1u);
    dpc245_app_event(&a,DPC245_KEY_EVENT_UP_MID_REACHED,3200u);assert(boost_request_cue());
    dpc245_app_event(&a,DPC245_KEY_EVENT_UP_REPEAT,3300u);assert(boost_request_cue());
    settle(1u,3390u);dpc245_app_event(&a,DPC245_KEY_EVENT_UP_MID,3400u);
    assert(a.assist_level==1u && pulses_after(1u,3401u) && !boost_request_cue() && a.last_key_event_ms==3400u);
    boost_stop();
    /* S+ -> B is a level change only. On B a short UP does nothing, however often it is pressed;
     * the 2 s hold requests as on every other mode. */
    settle(4u,4990u);a.assist_level=4u;dpc245_app_event(&a,DPC245_KEY_EVENT_UP_SHORT,5000u);assert(a.assist_level==5u && !pulses_after(5u,5001u));
    settle(5u,6490u);for(uint32_t t=6500u;t<7400u;t+=300u){dpc245_app_event(&a,DPC245_KEY_EVENT_UP_SHORT,t);assert(a.assist_level==5u && !boost_request_cue() && !pulses_after(5u,t+1u));}
    assert(a.ride_combo_step==0u && !a.ride_confirm_pending);
    /* The same while Boost runs: only the hold ends it. */
    {uint8_t run[3]={0,1,30};boost_receive_status(run,3,7400u);settle(5u,7490u);
     dpc245_app_event(&a,DPC245_KEY_EVENT_UP_SHORT,7500u);assert(!pulses_after(5u,7501u));
     settle(5u,7690u);dpc245_app_event(&a,DPC245_KEY_EVENT_UP_MID,7700u);assert(a.assist_level==5u && pulses_after(5u,7701u));boost_stop();}
    /* The light at 5 s cancels the cue and never requests. */
    dpc245_app_event(&a,DPC245_KEY_EVENT_UP_MID_REACHED,8000u);assert(boost_request_cue());
    settle(5u,10990u);dpc245_app_event(&a,DPC245_KEY_EVENT_UP_HOLD,11000u);assert(!boost_request_cue() && a.light_toggle_requested);assert(!pulses_after(5u,11001u));
    dpc245_app_event(&a,DPC245_KEY_EVENT_UP_MID_REACHED,20000u);dpc245_app_event(&a,DPC245_KEY_EVENT_SETTINGS_CHORD,20100u);assert(!boost_request_cue());
    /* Other level counts have no fixed mode B: as in 10.34. */
    a.screen=DPC245_APP_SCREEN_DASHBOARD;a.assist_level_count=9u;a.assist_level=3u;
    settle(3u,29990u);dpc245_app_event(&a,DPC245_KEY_EVENT_UP_MID,30000u);assert(a.assist_level==4u && !pulses_after(4u,30001u));
    /* Another controller: more 0x3202 bytes are not a Boost status. */
    uint8_t v[8]={1,0x11,42};boost_reset();boost_receive_status(v,8,1);assert(!boost_status(1).fresh);
}
int main(void) {
    view_table();read_schedule();save_ack_forms();save_transactions();
    key_boundaries();app_gestures();request_reaches_motor();request_view_steady();request_after_refusal();request_dropped();up_held_at_start();
    boost_settings_t s={7,60,20,0,1}, d;
    uint8_t bytes[8]; boost_encode(&s,bytes);
    assert(boost_decode(bytes,8,&d)); assert(d.flags==7 && d.seconds==60 && d.strength==20);
    assert(!boost_decode(bytes,7,&d)); bytes[7]^=1; assert(!boost_decode(bytes,8,&d)); bytes[7]^=1;
    for(unsigned i=0;i<5;i++) { boost_settings_t bad=s; if(i==0)bad.flags=8; if(i==1)bad.seconds=11; if(i==2)bad.strength=4; if(i==3)bad.current=9; if(i==4)bad.seconds=70; boost_encode(&bad,bytes);assert(!boost_decode(bytes,8,&d)); }
    boost_encode(&s,bytes);bytes[0]=2;assert(!boost_decode(bytes,8,&d));
    unsigned decisions=0;
    for(unsigned level=0;level<=5;level++)for(unsigned flags=0;flags<4;flags++)for(unsigned avail=0;avail<2;avail++)for(unsigned screen=0;screen<2;screen++)for(unsigned walk=0;walk<2;walk++)for(unsigned pending=0;pending<2;pending++) {
        s.flags=(uint8_t)flags;bool ok=screen && !walk && !pending && avail && (flags&1) && level && (level==5 || (flags&2));
        assert(boost_decide(DPC245_KEY_EVENT_UP_MID,level,screen,walk,pending,avail,&s)==(ok?BOOST_REQUEST:BOOST_AS_UP_SHORT));
        assert(boost_decide(DPC245_KEY_EVENT_UP_MID_REACHED,level,screen,walk,pending,avail,&s)==(ok?BOOST_CUE:BOOST_NONE));
        assert(boost_decide(DPC245_KEY_EVENT_UP_SHORT,level,screen,walk,pending,avail,&s)==BOOST_NONE);decisions+=3;
    }
    boost_reset();s.flags=7;boost_set_settings(&s); assert(boost_available());
    for(unsigned state=0;state<4;state++)for(unsigned reason=0;reason<=6;reason++) {
        uint8_t v[8]={1,(uint8_t)(state|(reason<<4)),42};boost_receive_status(v,3,0xfffffff0u);
        boost_status_t q=boost_status(0x3d8u); assert(q.fresh);
        if(state){assert(q.state==state && q.reason==reason && q.seconds==42);} assert(!boost_status(0x3d9u).fresh);
        boost_receive_status(v,8,1);assert(boost_status(1).fresh);
        boost_receive_status(v,2,2);assert(!boost_status(2).fresh);boost_receive_status(v,1,3);assert(!boost_status(3).fresh);
    }
    dpc245_app_t view_app={0};
    uint8_t view_status[3]={0,1,3};
    boost_receive_status(view_status,3,100);
    assert(boost_view(&view_app,100).mode==BOOST_VIEW_RUN);
    assert(boost_view(&view_app,100).frame_yellow);
    assert(!boost_view(&view_app,250).frame_yellow);
    view_app.walk=true;assert(boost_view(&view_app,250).mode==BOOST_VIEW_NONE);view_app.walk=false;
    view_status[1]=0x13;boost_receive_status(view_status,3,300);
    assert(boost_view(&view_app,300).mode==BOOST_VIEW_REFUSED);
    assert(boost_view(&view_app,300).text[7]=='H');
    boost_set_cue(true);view_status[1]=0;boost_receive_status(view_status,3,2400);
    assert(boost_view(&view_app,2400).mode==BOOST_VIEW_CUE);boost_set_cue(false);
    dpc245_app_t app={0};app.assist_level_count=5;app.assist_level=5;bafang_can_frame_t f;
    assert(dpc245_build_periodic_frame(0x03106300,&app,0,8,1,&f) && f.data[2]==8);
    boost_set_settings(&s);settle(5u,50000u);boost_request(5u,50001u);assert(pulses_after(5u,50002u));
    assert(dpc245_build_periodic_frame(0x03106300,&app,0,0,1,&f) && f.data[2]==2);boost_heartbeat_sent(f.data,50010u);
    assert(dpc245_build_periodic_frame(0x03106300,&app,0,8,1,&f) && f.data[2]==10);boost_heartbeat_sent(f.data,50140u);
    assert(dpc245_build_periodic_frame(0x03106300,&app,0,8,1,&f) && f.data[2]==8);
    boost_request(5u,51000u);boost_stop();assert(!pulses_after(5u,51001u));
    evist_ctrl_txn_t t;evist_ctrl_txn_init(&t);assert(!evist_ctrl_txn_read_boost(&t,EVIST_PROFILE_BAFANG,0));assert(!evist_ctrl_txn_read_boost(&t,EVIST_PROFILE_FAKE_TAXI,0));assert(evist_ctrl_txn_read_boost(&t,EVIST_PROFILE_EVISTDRIVE,0));
    assert(evist_ctrl_txn_next_tx(&t,0,&f));assert(bafang_can_id_decode(f.id).sub==0x38 && f.dlc==0);
    for(unsigned i=1;i<=3;i++){evist_ctrl_txn_tick(&t,i*600-150); if(i<3){evist_ctrl_txn_tick(&t,i*600);assert(evist_ctrl_txn_next_tx(&t,i*600,&f));}}
    assert(t.step==EVIST_TXN_STEP_DONE && t.result==EVIST_TXN_NO_READBACK);
    evist_ctrl_txn_init(&t);assert(evist_ctrl_txn_read_boost(&t,EVIST_PROFILE_EVISTDRIVE,0));assert(evist_ctrl_txn_next_tx(&t,0,&f));
    s=(boost_settings_t){7,60,20,0,1};boost_encode(&s,bytes);
    bafang_can_frame_t reply={0};reply.id=bafang_can_id_encode((bafang_can_id_t){.src=BAFANG_NODE_CONTROLLER,.dst=BAFANG_NODE_HMI,.type=BAFANG_CAN_OP_NORMAL_ACK,.cmd=0x60,.sub=0x38});reply.dlc=8;
    for(unsigned i=0;i<8;i++)reply.data[i]=bytes[i];evist_ctrl_txn_on_frame(&t,&reply,1);assert(t.result==EVIST_TXN_OK && t.step==EVIST_TXN_STEP_DONE);
    uint8_t readback[64];evist_txn_result_t result;assert(evist_ctrl_txn_take_result(&t,0,&result,readback));assert(boost_decode(readback,8,&d));
    evist_ctrl_txn_init(&t);assert(evist_ctrl_txn_read_boost(&t,EVIST_PROFILE_EVISTDRIVE,0));assert(evist_ctrl_txn_next_tx(&t,0,&f));reply.dlc=7;evist_ctrl_txn_on_frame(&t,&reply,1);assert(t.result==EVIST_TXN_REJECTED);
    printf("boost: PASS (%u decision cases, codec, status, pulse, profile/timeout)\n",decisions);return 0;
}
