#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>
#include <punderworks.wireless.Peer.h>


#define PUNDERWORKS_WIRELESS_LINKSTATUS_MAX_SIZE 122
#define PUNDERWORKS_WIRELESS_LINKSTATUS_SIGNATURE (0x93741448FD1375F5ULL)
#define PUNDERWORKS_WIRELESS_LINKSTATUS_ID 20700

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_wireless_LinkStatus_cxx_iface;
#endif

struct punderworks_wireless_LinkStatus {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_wireless_LinkStatus_cxx_iface;
#endif
    uint32_t frames_to_air;
    uint32_t frames_from_air;
    uint32_t wire_tx_dropped;
    uint32_t air_tx_failed;
    uint16_t loop_suspect;
    uint8_t channel;
    struct { uint8_t len; struct punderworks_wireless_Peer data[6]; }peers;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_wireless_LinkStatus_encode(struct punderworks_wireless_LinkStatus* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_wireless_LinkStatus_decode(const CanardRxTransfer* transfer, struct punderworks_wireless_LinkStatus* msg);

static inline uint32_t punderworks_wireless_LinkStatus_encode(struct punderworks_wireless_LinkStatus* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_wireless_LinkStatus_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_wireless_LinkStatus_decode(const CanardRxTransfer* transfer, struct punderworks_wireless_LinkStatus* msg) {

    return _punderworks_wireless_LinkStatus_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_wireless_LinkStatus_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_wireless_LinkStatus* msg, bool tao);
static inline bool __punderworks_wireless_LinkStatus_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_wireless_LinkStatus* msg, bool tao);
void __punderworks_wireless_LinkStatus_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_wireless_LinkStatus* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 32, &msg->frames_to_air);
    *bit_ofs += 32;
    canardEncodeScalar(buffer, *bit_ofs, 32, &msg->frames_from_air);
    *bit_ofs += 32;
    canardEncodeScalar(buffer, *bit_ofs, 32, &msg->wire_tx_dropped);
    *bit_ofs += 32;
    canardEncodeScalar(buffer, *bit_ofs, 32, &msg->air_tx_failed);
    *bit_ofs += 32;
    canardEncodeScalar(buffer, *bit_ofs, 16, &msg->loop_suspect);
    *bit_ofs += 16;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->channel);
    *bit_ofs += 8;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtype-limits"
    const uint8_t peers_len = msg->peers.len > 6 ? 6 : msg->peers.len;
#pragma GCC diagnostic pop
    if (!tao) {
        canardEncodeScalar(buffer, *bit_ofs, 3, &peers_len);
        *bit_ofs += 3;
    }
    for (size_t i=0; i < peers_len; i++) {
        __punderworks_wireless_Peer_encode(buffer, bit_ofs, &msg->peers.data[i], false);
    }
}

/*
 decode punderworks_wireless_LinkStatus, return true on failure, false on success
*/
bool __punderworks_wireless_LinkStatus_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_wireless_LinkStatus* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 32, false, &msg->frames_to_air);
    *bit_ofs += 32;

    canardDecodeScalar(transfer, *bit_ofs, 32, false, &msg->frames_from_air);
    *bit_ofs += 32;

    canardDecodeScalar(transfer, *bit_ofs, 32, false, &msg->wire_tx_dropped);
    *bit_ofs += 32;

    canardDecodeScalar(transfer, *bit_ofs, 32, false, &msg->air_tx_failed);
    *bit_ofs += 32;

    canardDecodeScalar(transfer, *bit_ofs, 16, false, &msg->loop_suspect);
    *bit_ofs += 16;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->channel);
    *bit_ofs += 8;

    if (!tao) {
        canardDecodeScalar(transfer, *bit_ofs, 3, false, &msg->peers.len);
        *bit_ofs += 3;
    }


    if (tao) {
        msg->peers.len = 0;
        size_t max_len = 6;
        uint32_t max_bits = (transfer->payload_len*8)-7; // TAO elements must be >= 8 bits
        while (max_bits > *bit_ofs) {
            if (!max_len-- || __punderworks_wireless_Peer_decode(transfer, bit_ofs, &msg->peers.data[msg->peers.len], false)) {return true;}
            msg->peers.len++;
        }
    } else {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtype-limits"
        if (msg->peers.len > 6) {
            return true; /* invalid value */
        }
#pragma GCC diagnostic pop
        for (size_t i=0; i < msg->peers.len; i++) {
            if (__punderworks_wireless_Peer_decode(transfer, bit_ofs, &msg->peers.data[i], false)) {return true;}
        }
    }

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_wireless_LinkStatus sample_punderworks_wireless_LinkStatus_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
BROADCAST_MESSAGE_CXX_IFACE(punderworks_wireless_LinkStatus, PUNDERWORKS_WIRELESS_LINKSTATUS_ID, PUNDERWORKS_WIRELESS_LINKSTATUS_SIGNATURE, PUNDERWORKS_WIRELESS_LINKSTATUS_MAX_SIZE);
#endif
#endif
