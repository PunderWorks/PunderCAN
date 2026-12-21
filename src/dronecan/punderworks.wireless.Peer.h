#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_WIRELESS_PEER_MAX_SIZE 17
#define PUNDERWORKS_WIRELESS_PEER_SIGNATURE (0x67024B78EF56A7EFULL)

#define PUNDERWORKS_WIRELESS_PEER_ROLE_GATEWAY 0
#define PUNDERWORKS_WIRELESS_PEER_ROLE_AIR_NODE 1
#define PUNDERWORKS_WIRELESS_PEER_ROLE_MONITOR 2


struct punderworks_wireless_Peer {
    uint8_t node_id;
    uint8_t role;
    int8_t rssi_dbm;
    uint16_t last_heard_ms;
    uint32_t packets_rx;
    uint32_t packets_lost;
    uint32_t packets_duplicate;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_wireless_Peer_encode(struct punderworks_wireless_Peer* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_wireless_Peer_decode(const CanardRxTransfer* transfer, struct punderworks_wireless_Peer* msg);

static inline uint32_t punderworks_wireless_Peer_encode(struct punderworks_wireless_Peer* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_wireless_Peer_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_wireless_Peer_decode(const CanardRxTransfer* transfer, struct punderworks_wireless_Peer* msg) {

    return _punderworks_wireless_Peer_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_wireless_Peer_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_wireless_Peer* msg, bool tao);
static inline bool __punderworks_wireless_Peer_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_wireless_Peer* msg, bool tao);
void __punderworks_wireless_Peer_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_wireless_Peer* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->node_id);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->role);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->rssi_dbm);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 16, &msg->last_heard_ms);
    *bit_ofs += 16;
    canardEncodeScalar(buffer, *bit_ofs, 32, &msg->packets_rx);
    *bit_ofs += 32;
    canardEncodeScalar(buffer, *bit_ofs, 32, &msg->packets_lost);
    *bit_ofs += 32;
    canardEncodeScalar(buffer, *bit_ofs, 32, &msg->packets_duplicate);
    *bit_ofs += 32;
}

/*
 decode punderworks_wireless_Peer, return true on failure, false on success
*/
bool __punderworks_wireless_Peer_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_wireless_Peer* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->node_id);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->role);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, true, &msg->rssi_dbm);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 16, false, &msg->last_heard_ms);
    *bit_ofs += 16;

    canardDecodeScalar(transfer, *bit_ofs, 32, false, &msg->packets_rx);
    *bit_ofs += 32;

    canardDecodeScalar(transfer, *bit_ofs, 32, false, &msg->packets_lost);
    *bit_ofs += 32;

    canardDecodeScalar(transfer, *bit_ofs, 32, false, &msg->packets_duplicate);
    *bit_ofs += 32;

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_wireless_Peer sample_punderworks_wireless_Peer_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
#endif
#endif
