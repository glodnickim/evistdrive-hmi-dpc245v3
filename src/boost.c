/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "boost.h"
#include <stddef.h>
static boost_settings_t settings;
static bool available, cue, have_status;
static uint8_t pulses, wait_level;
static bool waiting, in_flight, taken, was_running, was_refused, sent_valid, sent_up;
static uint8_t sent_level, sent_light;
static uint32_t wait_since, sent_ms, stable_since, edge_ms, taken_ms;
static boost_status_t status_value;
static uint32_t status_ms, read_ms;
static bool refresh=true;
static uint8_t crc8(const uint8_t *p) {
    uint8_t crc=0u;
    for (unsigned i=0;i<7u;i++) { crc^=p[i]; for(unsigned j=0;j<8u;j++) crc=(uint8_t)((crc&0x80u)?(crc<<1)^7u:crc<<1); }
    return crc;
}
static bool decode(const uint8_t *d,uint8_t len,uint8_t version,boost_settings_t *s) {
    if (!d || !s || len!=8u || d[0]!=version || (d[1]&0xf8u) || d[2]<10u || d[2]>60u || d[2]%10u || d[3]<5u || d[3]>30u || (version==1u ? d[4] && (d[4]<10u || d[4]>160u) : d[4]>BOOST_EXTRA_MAX) || d[5] || (d[6]&0xfeu) || crc8(d)!=d[7]) return false;
    s->flags=d[1];s->seconds=d[2];s->strength=d[3];s->current=d[4];s->persisted=d[6];return true;
}
bool boost_decode(const uint8_t *d,uint8_t len,boost_settings_t *s) { return decode(d,len,1u,s); }
bool boost_decode_extra(const uint8_t *d,uint8_t len,boost_settings_t *s) { return decode(d,len,2u,s); }
static void encode(const boost_settings_t *s,uint8_t version,uint8_t d[8]) {
    if (!s || !d) return;
    d[0]=version;d[1]=s->flags;d[2]=s->seconds;d[3]=s->strength;d[4]=s->current;d[5]=0u;d[6]=0u;d[7]=crc8(d);
}
void boost_encode(const boost_settings_t *s,uint8_t d[8]) { encode(s,1u,d); }
void boost_encode_extra(const boost_settings_t *s,uint8_t d[8]) { encode(s,2u,d); }
static bool tool_seen;
static uint32_t tool_ms, tool_frames;
void boost_tool_seen(uint32_t now_ms) { tool_seen = true; tool_ms = now_ms; tool_frames++; }
uint32_t boost_tool_frames(void) { return tool_frames; }
bool boost_tool_active(uint32_t now_ms) {
    if (tool_seen && (uint32_t)(now_ms - tool_ms) >= BOOST_TOOL_QUIET_MS) tool_seen = false;
    return tool_seen;
}
bool boost_available(void) { return available; }
const boost_settings_t *boost_settings(void) { return &settings; }
void boost_set_settings(const boost_settings_t *s) { if(s){settings=*s;available=true;} }
void boost_reset(void) { available=false;have_status=false;refresh=true;boost_stop(); }
void boost_refresh(void) { refresh=true; }
bool boost_read_due(uint32_t now) {
    /* A missing status means the controller restarted; "not stored yet" is followed until it is.
     * The slow repeat picks up changes made by another tool. */
    bool settled=available && settings.persisted && boost_status(now).fresh;
    return refresh || (uint32_t)(now-read_ms)>=(settled?30000u:5000u);
}
void boost_read_started(uint32_t now) { refresh=false;read_ms=now; }
void boost_receive_status(const uint8_t *d,uint8_t len,uint32_t now) {
    if(!d || len<3u || len>8u){have_status=false;return;}
    status_value.state=d[1]&15u;status_value.reason=d[1]>>4;status_value.seconds=d[2];status_ms=now;have_status=true;
}
boost_status_t boost_status(uint32_t now) {
    boost_status_t s=status_value;/* Another controller may send more status bytes with another meaning. */
    s.fresh=available && have_status && (uint32_t)(now-status_ms)<=1000u;
    if(!s.fresh){s.state=0u;s.reason=0u;s.seconds=0u;} return s;
}
boost_decision_t boost_decide(dpc245_key_event_t e,uint8_t level,bool dashboard,bool walk,bool pending,bool avail,const boost_settings_t *s) {
    bool eligible=dashboard && !walk && !pending && avail && s && (s->flags&1u) && level>=1u && level<=5u && (level==5u || (s->flags&2u));
    if(e==DPC245_KEY_EVENT_UP_MID_REACHED) return eligible?BOOST_CUE:BOOST_NONE;
    if(e==DPC245_KEY_EVENT_UP_MID) return eligible?BOOST_REQUEST:BOOST_AS_UP_SHORT;
    return BOOST_NONE;
}
void boost_set_cue(bool value){cue=value;}
bool boost_request_cue(void){return cue;}
void boost_request(uint8_t level,uint32_t now){
    cue=false;
    /* One request at a time. The motor needs 0.5 s after the edge as well, and a new edge in that
     * time would replace the first one; the display does not show Boost yet, so it is impatience. */
    if(waiting || pulses || in_flight)return;
    waiting=true;taken=false;wait_level=level;wait_since=now;
    boost_status_t s=boost_status(now);was_running=s.state==1u || s.state==2u;was_refused=s.state==3u;
}
void boost_request_tick(uint8_t level,bool dashboard,uint32_t now){
    if(!waiting)return;
    if(level!=wait_level || !dashboard || !available || (int32_t)(now-wait_since)>(int32_t)BOOST_REQUEST_AGE_MS){waiting=false;return;}
    /* A request made right after a level change must not use the stable time of the old level:
     * the first heartbeat with the new level restarts it, so wait at least for that one. */
    if(sent_valid && !sent_up && (int32_t)(sent_ms-wait_since)>=0 && (uint32_t)(now-sent_ms)<1000u &&
       (uint32_t)(now-stable_since)>=BOOST_STABLE_MS){waiting=false;pulses=2u;}
}
uint8_t boost_pulse_bits(void){return pulses?2u:0u;}
void boost_heartbeat_sent(const uint8_t d[4],uint32_t now){
    uint8_t light=d[2]&1u;
    /* The motor restarts its stable time after a gap of 1 s, too. */
    bool same_level=sent_valid && d[1]==sent_level;
    bool changed=!same_level || light!=sent_light || (uint32_t)(now-sent_ms)>=1000u;
    bool up=(d[2]&2u)!=0u, edge=up && !sent_up;
    sent_valid=true;sent_level=d[1];sent_light=light;sent_ms=now;sent_up=up;
    if(up && pulses)--pulses;
    if(changed){
        stable_since=now;
        /* The motor has just dropped this request. A light change is not the rider's: ask again,
         * within the age of the same gesture. */
        if(up || in_flight)waiting=same_level;
        pulses=0u;in_flight=false;
    } else if(edge){in_flight=true;edge_ms=now;}
    else if(in_flight && (uint32_t)(now-edge_ms)>=BOOST_CONFIRM_MS){in_flight=false;taken=true;taken_ms=now;}
}
void boost_stop(void){pulses=0u;cue=false;waiting=in_flight=taken=false;}

/* From the gesture to the motor's answer the mode stays yellow; its status follows within 0.4 s. */
static bool request_shown(const boost_status_t *s,uint32_t now){
    if(s->state!=3u)was_refused=false; /* the refusal of an earlier gesture has ended */
    bool running=s->state==1u || s->state==2u;
    return available && (s->state!=3u || was_refused) && running==was_running &&
        (waiting || pulses || in_flight || (taken && (int32_t)(now-taken_ms)<400));
}

boost_view_t boost_view(const dpc245_app_t *app,uint32_t now) {
    static const char *const reasons[]={"BOOST: ERROR","BOOST: HOT","BOOST: BATTERY","BOOST: LOW VOLT","BOOST: ERROR","BOOST: WALK","BOOST: MODE"};
    boost_view_t v={BOOST_VIEW_NONE,0u,false,""};
    if (!app || app->walk) return v;
    boost_status_t s=boost_status(now);
    /* "Release now" also while Boost runs: the mode letter returns, as it will after the release. */
    if (boost_available() && boost_request_cue()) {
        v.mode=BOOST_VIEW_CUE; v.frame_yellow=true;
    } else if (request_shown(&s,now)) {
        v.mode=BOOST_VIEW_CUE; v.frame_yellow=true;
    } else if (s.fresh && (s.state==1u || s.state==2u)) {
        v.mode=BOOST_VIEW_RUN; v.seconds=s.seconds;
        v.frame_yellow=s.seconds>3u || ((now/250u)&1u)==0u;
    } else if (s.fresh && s.state==3u) {
        /* The controller itself ends a refusal 2 s after the last request. */
        v.mode=BOOST_VIEW_REFUSED; v.text=reasons[s.reason<=6u?s.reason:0u];
    }
    return v;
}
