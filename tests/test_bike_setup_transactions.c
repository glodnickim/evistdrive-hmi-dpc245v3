/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "controller_write.h"
#include <assert.h>
#include <stdio.h>
/* All mailboxes wait for an ACK (motor off): no operation may wait for them without an end. */
static void unsent_frames_end(void) {
    static uint8_t block[64];evist_wheel_config_t wheel={2500,0x1a0,2100};
    for(unsigned kind=0;kind<8u;kind++)for(unsigned base=0;base<2u;base++) {
        evist_ctrl_txn_t t;evist_ctrl_txn_init(&t);bafang_can_frame_t f;evist_txn_result_t r;
        const uint32_t now=base?0xfffffc00u:1000u;bool ok=false;
        switch(kind) {
        case 0:ok=evist_ctrl_txn_read_wheel(&t,now);break;
        case 1:ok=evist_ctrl_txn_read_assist(&t,now);break;
        case 2:ok=evist_ctrl_txn_read_accel_p0(&t,now);break;
        case 3:ok=evist_ctrl_txn_read_accel_p2(&t,now);break;
        case 4:ok=evist_ctrl_txn_discover_accel(&t,now);break;
        case 5:ok=evist_ctrl_txn_cal_report(&t,now);break;
        case 6:ok=evist_ctrl_txn_read_boost(&t,EVIST_PROFILE_EVISTDRIVE,now);break;
        case 7:ok=evist_ctrl_txn_write_wheel(&t,&wheel,now);break;
        }
        assert(ok);
        evist_ctrl_txn_tick(&t,now+1999u);assert(evist_ctrl_txn_busy(&t));
        evist_ctrl_txn_tick(&t,now+2000u);
        assert(evist_ctrl_txn_take_result(&t,0,&r,block) && r==EVIST_TXN_TX_TIMEOUT);
        if(kind!=1u && kind!=5u)continue;
        /* The same after the first READ went out and its answer was lost. */
        ok=kind==1u?evist_ctrl_txn_read_assist(&t,now):evist_ctrl_txn_cal_report(&t,now);
        assert(ok && evist_ctrl_txn_next_tx(&t,now,&f));
        for(uint32_t ms=0;ms<=450u+150u+1999u;ms+=1u)evist_ctrl_txn_tick(&t,now+ms);
        assert(evist_ctrl_txn_busy(&t));
        evist_ctrl_txn_tick(&t,now+450u+150u+2000u);
        assert(evist_ctrl_txn_take_result(&t,0,&r,block) && r==EVIST_TXN_TX_TIMEOUT);
    }
    /* Readback after an accepted wheel write. */
    evist_ctrl_txn_t t;evist_ctrl_txn_init(&t);bafang_can_frame_t f;evist_txn_result_t r;
    assert(evist_ctrl_txn_write_wheel(&t,&wheel,0) && evist_ctrl_txn_next_tx(&t,0,&f));
    f=(bafang_can_frame_t){.id=bafang_can_id_encode((bafang_can_id_t){.src=2,.dst=3,.type=BAFANG_CAN_OP_NORMAL_ACK,.cmd=0x32,.sub=3})};
    evist_ctrl_txn_on_frame(&t,&f,5);
    for(uint32_t ms=6;ms<2300u;ms++)evist_ctrl_txn_tick(&t,ms);
    assert(evist_ctrl_txn_busy(&t));
    for(uint32_t ms=2300u;ms<2500u;ms++)evist_ctrl_txn_tick(&t,ms);
    assert(evist_ctrl_txn_take_result(&t,0,&r,0) && r==EVIST_TXN_TX_TIMEOUT);
}
int main(void) {
    unsent_frames_end();
    evist_ctrl_txn_t t; bafang_can_frame_t f; evist_ctrl_txn_init(&t);
    for (unsigned profile=0;profile<3;profile++) {
        assert(evist_ctrl_txn_cal_start_profile(&t,(evist_firmware_profile_t)profile,0));
        assert(evist_ctrl_txn_next_tx(&t,0,&f));
        bool evd=profile==EVIST_PROFILE_EVISTDRIVE;
        bafang_can_id_t wire=bafang_can_id_decode(f.id);
        assert(f.id==(evd?0x03106200u:0x05106200u));
        assert(wire.src==(evd?3:5) && f.dlc==(evd?0:5));
        for(unsigned i=0;i<8;i++)assert(f.data[i]==0);
        f.id=bafang_can_id_encode((bafang_can_id_t){.src=2,.dst=evd?5:3,
            .type=BAFANG_CAN_OP_NORMAL_ACK,.cmd=0x62});f.dlc=0;
        evist_ctrl_txn_on_frame(&t,&f,1);assert(evist_ctrl_txn_busy(&t));
        f.id=bafang_can_id_encode((bafang_can_id_t){.src=2,.dst=evd?3:5,
            .type=BAFANG_CAN_OP_NORMAL_ACK,.cmd=0x62});
        evist_ctrl_txn_on_frame(&t,&f,2);
        evist_txn_result_t ack;
        assert(evist_ctrl_txn_take_result(&t,0,&ack,0) && ack==EVIST_TXN_OK);
        assert(!evist_ctrl_txn_next_tx(&t,3,&f));
    }
    assert(evist_ctrl_txn_cal_start(&t,0));
    assert(!evist_ctrl_txn_cal_report(&t,0));
    assert(evist_ctrl_txn_next_tx(&t,1,&f));
    bafang_can_id_t id=bafang_can_id_decode(f.id);
    assert(id.src==3 && id.dst==2 && id.type==BAFANG_CAN_OP_WRITE && id.cmd==0x62 && id.sub==0);
    f.id=bafang_can_id_encode((bafang_can_id_t){.src=2,.dst=3,.type=BAFANG_CAN_OP_NORMAL_ACK,.cmd=0x62});
    f.dlc=0; evist_ctrl_txn_on_frame(&t,&f,2);
    evist_txn_result_t result;
    assert(evist_ctrl_txn_take_result(&t,0,&result,0) && result==EVIST_TXN_OK);
    assert(evist_ctrl_txn_cal_start(&t,10)); assert(evist_ctrl_txn_next_tx(&t,10,&f));
    f.id=bafang_can_id_encode((bafang_can_id_t){.src=2,.dst=3,.type=BAFANG_CAN_OP_ERROR_ACK,.cmd=0x62});
    evist_ctrl_txn_on_frame(&t,&f,11);
    assert(evist_ctrl_txn_take_result(&t,0,&result,0) && result==EVIST_TXN_REJECTED);
    assert(evist_ctrl_txn_cal_start(&t,20)); assert(evist_ctrl_txn_next_tx(&t,20,&f));
    evist_ctrl_txn_tick(&t,620);
    assert(evist_ctrl_txn_take_result(&t,0,&result,0) && result==EVIST_TXN_NO_ACK);
    assert(evist_ctrl_txn_cal_report(&t,1000)); assert(evist_ctrl_txn_next_tx(&t,1000,&f));
    id=bafang_can_id_decode(f.id); assert(id.src==3 && id.type==1 && id.cmd==0x60 && id.sub==0x17);
    bafang_service_message_t m={.src=2,.dst=3,.cmd=0x60,.sub=0x17,.len=40};
    m.data[0]='H';m.data[1]='C';m.data[2]=3;m.data[36]=1;
    evist_ctrl_txn_on_service(&t,&m,1001); assert(evist_ctrl_txn_busy(&t)); /* no fresh START */
    f.id=bafang_can_id_encode((bafang_can_id_t){.src=2,.dst=3,.type=4,.cmd=0x60,.sub=0x17});
    f.dlc=1;f.data[0]=40;evist_ctrl_txn_on_frame(&t,&f,1001);
    m.dst=5;evist_ctrl_txn_on_service(&t,&m,1002);assert(evist_ctrl_txn_busy(&t));
    m.dst=3;m.len=39;evist_ctrl_txn_on_service(&t,&m,1002);assert(evist_ctrl_txn_busy(&t));
    m.len=40;m.data[2]=2;evist_ctrl_txn_on_service(&t,&m,1002);assert(evist_ctrl_txn_busy(&t));
    m.data[2]=3;evist_ctrl_txn_on_service(&t,&m,1002);
    uint8_t data[64]={0}; assert(evist_ctrl_txn_take_result(&t,0,&result,data));
    assert(result==EVIST_TXN_OK && data[36]==1);
    puts("bike setup transactions: PASS (start ACK/NACK/timeout, fresh 40-byte report)");
    return 0;
}
