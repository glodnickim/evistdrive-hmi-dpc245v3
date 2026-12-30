/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "bike_setup.h"
#include "assist_profile.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>

static void confirm_ux(void) {
    bike_setup_t s;
    for (unsigned mask=0; mask<16u; ++mask) {
        bool wheel=(mask&1u)!=0, crank=(mask&2u)!=0, walk=(mask&4u)!=0, fresh=(mask&8u)!=0;
        bike_setup_open(&s,false,true); s.step=BIKE_CAL_WARNING;
        bike_setup_tick(&s,100,wheel,crank,walk,fresh,true);
        assert(s.safe == (wheel && crank && walk && fresh));
        bike_cal_block_t reason=!fresh ? BIKE_CAL_BLOCK_NO_DATA : !wheel ? BIKE_CAL_BLOCK_WHEEL :
            !crank ? BIKE_CAL_BLOCK_CRANK : !walk ? BIKE_CAL_BLOCK_WALK : BIKE_CAL_BLOCK_NONE;
        assert(s.cal_block==reason);
        bike_setup_tick(&s,2100,wheel,crank,walk,fresh,true);
        assert((s.step==BIKE_CAL_COUNTDOWN)==(wheel && crank && walk && fresh));
    }
    bike_setup_open(&s,false,true); s.step=BIKE_CAL_WARNING;
    bike_setup_tick(&s,100,true,true,true,true,true);
    assert(bike_setup_hold_progress(&s,100)==0u);
    assert(bike_setup_hold_progress(&s,1100)==50u);
    assert(bike_setup_hold_progress(&s,2100)==100u);
    bike_setup_tick(&s,1100,true,true,true,true,false);
    assert(bike_setup_hold_progress(&s,2000)==0u);
    bike_setup_tick(&s,4000,true,true,true,true,false);
    assert(s.step==BIKE_CAL_WARNING && !s.request);
}

static void machine(void) {
    bike_setup_t s; bike_setup_request_t r;
    uint8_t p1[64] = {0};
    p1[1]=15; p1[7]=0x10; p1[8]=0x27; p1[63]=evist_assist_checksum(p1);
    bike_setup_open(&s,false,false);
    assert(s.step==BIKE_WHEEL);
    assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_READ_P1);
    bike_setup_result(&s,true,p1,0);
    bike_setup_key(&s,BIKE_KEY_NEXT,0);
    assert(s.step==BIKE_BATTERY_TYPE && s.cursor==BIKE_BATTERY_ROW_TYPE && s.preset==BIKE_BATTERY_CUSTOM);
    bike_setup_key(&s,BIKE_KEY_DOWN,0); assert(s.cursor==BIKE_BATTERY_ROW_CAPACITY && s.capacity_mah==10000);
    bike_setup_key(&s,BIKE_KEY_DOWN,0); assert(s.cursor==BIKE_BATTERY_ROW_CURRENT && s.current_a==15);
    bike_setup_key(&s,BIKE_KEY_DOWN,0); assert(s.cursor==BIKE_BATTERY_ROW_BOOST);
    bike_setup_key(&s,BIKE_KEY_DOWN,0); assert(s.cursor==BIKE_BATTERY_ROW_NEXT);
    bike_setup_key(&s,BIKE_KEY_NEXT,0);
    assert(s.step==BIKE_SUMMARY && s.cursor==0 && s.preset==BIKE_BATTERY_CUSTOM);
    for(unsigned i=0;i<6;i++) bike_setup_key(&s,BIKE_KEY_DOWN,0);
    assert(s.cursor==6);
    bike_setup_key(&s,BIKE_KEY_NEXT,0);
    assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_WRITE_WHEEL);
    bike_setup_result(&s,false,0,0);
    assert(s.step==BIKE_SUMMARY && s.p1_valid && s.cursor==6);
    bike_setup_key(&s,BIKE_KEY_NEXT,0);
    assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_WRITE_WHEEL);
    bike_setup_result(&s,true,0,0);
    assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_REFRESH_P1);
    bike_setup_result(&s,true,p1,0);
    assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_WRITE_P1);
    bike_setup_result(&s,true,0,0);
    assert(s.step==BIKE_CAL_INFO && s.cursor==BIKE_CAL_ROW_START);
    bike_setup_key(&s,BIKE_KEY_NEXT,0);
    assert(s.step==BIKE_CAL_INFO && !strcmp(s.status,"STOP / WALK OFF"));
    bike_setup_tick(&s,1,true,true,true,true,false);
    bike_setup_key(&s,BIKE_KEY_NEXT,1); assert(s.step==BIKE_CAL_WARNING);
    bike_setup_key(&s,BIKE_KEY_NEXT,2); assert(s.step==BIKE_CAL_WARNING);
    bike_setup_tick(&s,10,true,true,true,true,true);
    bike_setup_tick(&s,2009,true,true,true,true,true); assert(s.step==BIKE_CAL_WARNING);
    bike_setup_tick(&s,2010,true,true,true,true,false);
    bike_setup_tick(&s,3000,true,true,true,true,true);
    bike_setup_tick(&s,4999,true,true,true,true,true); assert(s.step==BIKE_CAL_WARNING);
    bike_setup_tick(&s,5000,true,true,true,true,true); assert(s.step==BIKE_CAL_COUNTDOWN);
    bike_setup_tick(&s,7999,true,true,true,true,false); assert(!s.request);
    bike_setup_tick(&s,8000,true,true,true,true,false);
    assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_CAL_START);
    bike_setup_result(&s,true,0,8001);
    bike_setup_tick(&s,8002,false,true,true,true,false); /* motor now rotates */
    assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_CAL_REPORT);
    uint8_t report[64]={0}; report[3]=1; report[38]=3;
    bike_setup_result(&s,true,report,8003);
    assert(s.step==BIKE_CAL_RESULT && !strcmp(s.status,"CAL OK"));
    for (unsigned key=0;key<4;key++) {
        bike_setup_open(&s,false,true); s.step=BIKE_CAL_RUNNING;
        bike_setup_key(&s,(bike_setup_key_t)key,0);
        assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_CANCEL_LEVEL);
        bike_setup_result(&s,true,0,0);
        assert(s.step==BIKE_CAL_STOPPING && s.cancel_pending);
        bike_setup_tick(&s,1,true,true,true,true,false);
        assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_CAL_REPORT);
        bike_setup_result(&s,true,report,2);
        assert(s.step==BIKE_CAL_RESULT && !strcmp(s.status,"CANCELLED"));
    }
    bike_setup_open(&s,false,true); s.step=BIKE_CAL_COUNTDOWN; s.due_ms=10;
    bike_setup_tick(&s,10,false,true,true,true,false);
    assert(s.step==BIKE_CAL_RESULT && !s.request);
    bike_setup_open(&s,false,true);s.step=BIKE_CAL_RUNNING;s.active=BIKE_REQ_CAL_REPORT;
    bike_setup_result(&s,false,0,1);assert(s.cancel_pending);
    bike_setup_cancel_sent(&s);assert(s.cancel_pending && !strcmp(s.status,"STOPPING"));
    bike_setup_open(&s,false,true);s.step=BIKE_CAL_RUNNING;
    bike_setup_tick(&s,120000,true,true,true,true,false);assert(s.cancel_pending);
    bike_setup_cancel_sent(&s);assert(s.cancel_pending && !strcmp(s.status,"STOPPING"));
    bike_setup_open(&s,false,true);s.step=BIKE_CAL_RUNNING;s.active=BIKE_REQ_CAL_REPORT;
    bike_setup_key(&s,BIKE_KEY_BACK,0);bike_setup_cancel_sent(&s);
    bike_setup_result(&s,true,report,1);assert(s.cancel_pending && !strcmp(s.status,"STOPPING"));
}

static void battery_list(void) {
    bike_setup_t s; bike_setup_request_t r;
    uint8_t p1[64] = {0};
    p1[1]=15; p1[7]=0x10; p1[8]=0x27; p1[63]=evist_assist_checksum(p1);

    /* READ FIRST: NEXT on the battery page queues the read again. */
    bike_setup_open(&s,true,false);
    assert(s.step==BIKE_BATTERY_TYPE && s.cursor==BIKE_BATTERY_ROW_TYPE && !s.edit);
    assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_READ_P1);
    bike_setup_result(&s,false,0,0);
    assert(s.step==BIKE_BATTERY_TYPE && !s.p1_valid);
    bike_setup_key(&s,BIKE_KEY_UP,0);
    assert(s.cursor==BIKE_BATTERY_ROW_BACK && s.preset==BIKE_BATTERY_CUSTOM);
    bike_setup_key(&s,BIKE_KEY_DOWN,0);
    assert(s.cursor==BIKE_BATTERY_ROW_TYPE);
    for(unsigned i=0;i<4u;i++) bike_setup_key(&s,BIKE_KEY_DOWN,0);
    assert(s.cursor==BIKE_BATTERY_ROW_NEXT);
    bike_setup_key(&s,BIKE_KEY_NEXT,0);
    assert(s.step==BIKE_BATTERY_TYPE && s.request==BIKE_REQ_READ_P1 && !strcmp(s.status,"READ FIRST"));
    assert(bike_setup_take_request(&s,&r)); bike_setup_result(&s,true,p1,0);
    assert(s.p1_valid && s.capacity_mah==10000 && s.current_a==15);

    /* Cursor moves without editing values; POWER enters edit and leaves it. */
    bike_setup_open(&s,true,false);
    assert(bike_setup_take_request(&s,&r)); bike_setup_result(&s,true,p1,0);
    assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_READ_BOOST); bike_setup_result(&s,false,0,0);
    assert(s.boost_state==BIKE_BOOST_NO_REPLY);
    assert(s.cursor==BIKE_BATTERY_ROW_TYPE && s.preset==BIKE_BATTERY_CUSTOM);
    bike_setup_key(&s,BIKE_KEY_DOWN,0); assert(s.cursor==BIKE_BATTERY_ROW_CAPACITY && s.capacity_mah==10000);
    bike_setup_key(&s,BIKE_KEY_NEXT,0); assert(s.edit && s.capacity_mah==10000);
    bike_setup_key(&s,BIKE_KEY_UP,0); assert(s.capacity_mah==10100);
    bike_setup_key(&s,BIKE_KEY_NEXT,0);
    assert(!s.edit && s.step==BIKE_BATTERY_TYPE && s.cursor==BIKE_BATTERY_ROW_CAPACITY && s.capacity_mah==10100);
    bike_setup_key(&s,BIKE_KEY_UP,0); assert(s.cursor==BIKE_BATTERY_ROW_TYPE);
    bike_setup_key(&s,BIKE_KEY_NEXT,0); assert(s.edit);
    bike_setup_key(&s,BIKE_KEY_UP,0); assert(s.preset==BIKE_BATTERY_36);
    bike_setup_key(&s,BIKE_KEY_UP,0); assert(s.preset==BIKE_BATTERY_40);
    bike_setup_key(&s,BIKE_KEY_NEXT,0); assert(!s.edit && s.preset==BIKE_BATTERY_40);

    /* Capacity: 0.1 Ah step, 1.0-60.0 Ah, key repeat reaches 14.0 Ah. */
    bike_setup_key(&s,BIKE_KEY_DOWN,0); assert(s.cursor==BIKE_BATTERY_ROW_CAPACITY);
    bike_setup_key(&s,BIKE_KEY_NEXT,0); assert(s.edit);
    s.capacity_mah=1000; s.repeat_active=true;
    for(unsigned i=0;i<130;i++) bike_setup_key(&s,BIKE_KEY_UP,0);
    s.repeat_active=false;
    assert(s.capacity_mah==14000);
    s.repeat_active=true;
    bike_setup_key(&s,BIKE_KEY_DOWN,0); assert(s.capacity_mah==13900);
    s.capacity_mah=60000; bike_setup_key(&s,BIKE_KEY_UP,0); assert(s.capacity_mah==60000);
    s.repeat_active=false;
    bike_setup_key(&s,BIKE_KEY_NEXT,0); assert(!s.edit);

    /* Max current: 1-40 A, repeat clamps, a single key wraps. */
    bike_setup_key(&s,BIKE_KEY_DOWN,0); assert(s.cursor==BIKE_BATTERY_ROW_CURRENT);
    bike_setup_key(&s,BIKE_KEY_NEXT,0); assert(s.edit);
    s.current_a=1; s.repeat_active=true; bike_setup_key(&s,BIKE_KEY_DOWN,0); assert(s.current_a==1);
    s.current_a=40; bike_setup_key(&s,BIKE_KEY_UP,0); assert(s.current_a==40);
    s.repeat_active=false; bike_setup_key(&s,BIKE_KEY_UP,0); assert(s.current_a==1);
    bike_setup_key(&s,BIKE_KEY_UP,0); assert(s.current_a==2);
    bike_setup_key(&s,BIKE_KEY_NEXT,0); assert(!s.edit && s.current_a==2);

    /* NEXT -> SUMMARY; SUMMARY BACK keeps the edited values. */
    s.capacity_mah=14000;
    bike_setup_key(&s,BIKE_KEY_DOWN,0); bike_setup_key(&s,BIKE_KEY_DOWN,0); assert(s.cursor==BIKE_BATTERY_ROW_NEXT);
    bike_setup_key(&s,BIKE_KEY_NEXT,0);
    assert(s.step==BIKE_SUMMARY && s.cursor==0);
    bike_setup_key(&s,BIKE_KEY_UP,0); assert(s.cursor==5); /* BACK on a 4-value summary */
    bike_setup_key(&s,BIKE_KEY_NEXT,0);
    assert(s.step==BIKE_BATTERY_TYPE && s.cursor==BIKE_BATTERY_ROW_TYPE);
    assert(s.preset==BIKE_BATTERY_40 && s.capacity_mah==14000 && s.current_a==2);
    assert(s.request==BIKE_REQ_NONE);

    /* BACK on the battery page leaves to the setup menu without a write. */
    bike_setup_key(&s,BIKE_KEY_UP,0); assert(s.cursor==BIKE_BATTERY_ROW_BACK);
    bike_setup_key(&s,BIKE_KEY_NEXT,0);
    assert(s.step==BIKE_IDLE && s.request==BIKE_REQ_NONE);

    /* CAL INFO: START needs safe, SKIP keeps the old DOWN behaviour. */
    bike_setup_open(&s,false,true);
    assert(s.step==BIKE_CAL_INFO && s.cursor==BIKE_CAL_ROW_START && s.request==BIKE_REQ_NONE);
    bike_setup_key(&s,BIKE_KEY_NEXT,0);
    assert(s.step==BIKE_CAL_INFO && !strcmp(s.status,"STOP / WALK OFF"));
    bike_setup_tick(&s,10,true,true,true,true,false);
    bike_setup_key(&s,BIKE_KEY_DOWN,0);
    assert(s.cursor==BIKE_CAL_ROW_SKIP && s.step==BIKE_CAL_INFO);
    bike_setup_key(&s,BIKE_KEY_NEXT,0);
    assert(s.step==BIKE_DONE && s.request==BIKE_REQ_NONE);
    bike_setup_open(&s,false,true);
    bike_setup_tick(&s,10,true,true,true,true,false);
    bike_setup_key(&s,BIKE_KEY_NEXT,0);
    assert(s.step==BIKE_CAL_WARNING);
    bike_setup_open(&s,false,true);
    bike_setup_key(&s,BIKE_KEY_UP,0);
    assert(s.cursor==BIKE_CAL_ROW_SKIP);
}

static void save_presets(void) {
    uint8_t old[64]={0};
    old[1]=15; old[7]=0x10; old[8]=0x27; old[63]=evist_assist_checksum(old);
    for (unsigned i = 0; i < 6u; ++i) {
        bike_setup_t s; bike_setup_request_t r;
        bike_setup_open(&s,true,false);
        assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_READ_P1);
        bike_setup_result(&s,true,old,0);
        s.preset=(bike_battery_preset_t)i; s.capacity_mah=14000; s.current_a=20;
        s.cursor=BIKE_BATTERY_ROW_NEXT;
        bike_setup_key(&s,BIKE_KEY_NEXT,0);
        assert(s.step==BIKE_SUMMARY);
        s.cursor=4; /* SAVE */
        bike_setup_key(&s,BIKE_KEY_NEXT,0);
        assert(s.step==BIKE_SAVING);
        assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_REFRESH_P1);
        uint8_t fresh[64]; memset(fresh,0x33,sizeof(fresh));
        fresh[1]=15; fresh[7]=0x10; fresh[8]=0x27; fresh[63]=evist_assist_checksum(fresh);
        bike_setup_result(&s,true,fresh,0);
        assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_WRITE_P1);
        uint8_t expected[64]; memcpy(expected,fresh,sizeof(expected));
        assert(bike_setup_battery_p1(expected,(bike_battery_preset_t)i,14000,20));
        assert(memcmp(s.p1,expected,sizeof(expected))==0);
        assert(evist_assist_block_valid(s.p1));
        bike_setup_result(&s,true,0,0);
        assert(s.step==BIKE_DONE && !strcmp(s.status,"VERIFIED"));
    }
}

/* Full wizard: wheel and battery are stored, Boost is not; SAVE repeats all of it and goes on. */
static void full_retry(void) {
    bike_setup_t s; bike_setup_request_t r; uint8_t p1[64]={0},boost[64]={2,7,30,20,20,0,1};
    p1[1]=15; p1[7]=0x10; p1[8]=0x27; p1[63]=evist_assist_checksum(p1);
    bike_setup_open(&s,false,false);
    assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_READ_P1); bike_setup_result(&s,true,p1,0);
    assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_READ_BOOST); bike_setup_result(&s,true,boost,0);
    s.step=BIKE_SUMMARY; s.cursor=bike_setup_summary_values(&s); s.boost_extra=60;
    for(unsigned round=0;round<3u;round++) {
        uint32_t now=1000u*round;
        assert(s.step==BIKE_SUMMARY && s.cursor==bike_setup_summary_values(&s)); bike_setup_key(&s,BIKE_KEY_NEXT,now);
        assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_WRITE_WHEEL); bike_setup_result(&s,true,0,now);
        assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_REFRESH_P1); bike_setup_result(&s,true,p1,now);
        assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_WRITE_P1); bike_setup_result(&s,true,0,now);
        assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_WRITE_BOOST);
        if(round==0u) { s.boost_tool=true; bike_setup_result(&s,false,0,now); assert(!strcmp(s.status,"UNPLUG TOOL, SAVE AGAIN")); continue; }
        boost[4]=60; boost[6]=0; bike_setup_result(&s,true,boost,now); assert(s.step==BIKE_SAVING);
        for(unsigned t=0;round==1u && s.step==BIKE_SAVING;t+=10u) {
            bike_setup_tick(&s,now+t,true,true,true,true,false); assert(t<20000u);
            if(bike_setup_take_request(&s,&r)) { assert(r==BIKE_REQ_READ_BOOST); bike_setup_result(&s,true,boost,now+t); }
        }
        if(round==1u) { assert(!strcmp(s.status,"BOOST NOT STORED, KEEP ON")); continue; }
        bike_setup_tick(&s,now+250u,true,true,true,true,false);
        boost[6]=1; assert(bike_setup_take_request(&s,&r) && r==BIKE_REQ_READ_BOOST); bike_setup_result(&s,true,boost,now+260u);
        assert(s.step==BIKE_CAL_INFO && !strcmp(s.status,"VERIFIED") && s.boost_saved==60);
    }
}
int main(void) {
    full_retry();
    confirm_ux();
    machine();
    battery_list();
    save_presets();
    static const uint8_t nominal[] = {36u, 40u, 43u, 48u, 52u};
    static const uint8_t maximum[] = {44u, 48u, 52u, 56u, 59u};
    static const unsigned cutoff[] = {29988u, 32997u, 35989u, 38998u, 41990u};
    uint8_t p1[64], before[64];
    for (unsigned i = 0; i < 5u; ++i) {
        memset(p1, 0x55, sizeof(p1));
        assert(bike_setup_battery_p1(p1, (bike_battery_preset_t)i, 1000u, 1u));
        assert(p1[0] == nominal[i] && p1[2] == maximum[i]);
        assert((unsigned)(p1[3] | (p1[4] << 8)) == cutoff[i]);
        assert(p1[10] == 0x55 && p1[11] == 0x55 && p1[20] == 0x55);
        assert(evist_assist_block_valid(p1));
    }
    memcpy(before, p1, sizeof(p1));
    assert(!bike_setup_battery_p1(p1, BIKE_BATTERY_36, 999u, 1u));
    assert(!bike_setup_battery_p1(p1, BIKE_BATTERY_36, 60001u, 1u));
    assert(!bike_setup_battery_p1(p1, BIKE_BATTERY_36, 1000u, 0u));
    assert(!bike_setup_battery_p1(p1, BIKE_BATTERY_36, 1000u, 41u));
    assert(!bike_setup_battery_p1(p1, (bike_battery_preset_t)6, 1000u, 1u));
    assert(memcmp(before, p1, sizeof(p1)) == 0);
    assert(bike_setup_battery_p1(p1, BIKE_BATTERY_CUSTOM, 60000u, 40u));
    assert(p1[0] == before[0] && p1[2] == before[2] && p1[3] == before[3] && p1[4] == before[4]);
    assert(p1[7] == 0x60u && p1[8] == 0xeau && p1[1] == 40u);
    assert(evist_assist_block_valid(p1));
    puts("bike setup: PASS (battery boundaries + 11S + 12S + list wizard + calibration safety)");
    return 0;
}
