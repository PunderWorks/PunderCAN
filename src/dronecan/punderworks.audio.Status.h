#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_AUDIO_STATUS_MAX_SIZE 7
#define PUNDERWORKS_AUDIO_STATUS_SIGNATURE (0x5A782DB617B8875EULL)
#define PUNDERWORKS_AUDIO_STATUS_ID 20720

#define PUNDERWORKS_AUDIO_STATUS_STATE_IDLE 0
#define PUNDERWORKS_AUDIO_STATUS_STATE_PLAYING 1
#define PUNDERWORKS_AUDIO_STATUS_REASON_NONE 0
#define PUNDERWORKS_AUDIO_STATUS_REASON_COMPLETED 1
#define PUNDERWORKS_AUDIO_STATUS_REASON_STOPPED 2
#define PUNDERWORKS_AUDIO_STATUS_REASON_INTERRUPTED 3
#define PUNDERWORKS_AUDIO_STATUS_REASON_ERROR 4

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_audio_Status_cxx_iface;
#endif

struct punderworks_audio_Status {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_audio_Status_cxx_iface;
#endif
    uint8_t state;
    bool muted;
    uint8_t finished_reason;
    uint8_t volume;
    uint8_t queued;
    uint8_t playing_node;
    uint8_t playing_token;
    uint8_t finished_node;
    uint8_t finished_token;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_audio_Status_encode(struct punderworks_audio_Status* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_audio_Status_decode(const CanardRxTransfer* transfer, struct punderworks_audio_Status* msg);

static inline uint32_t punderworks_audio_Status_encode(struct punderworks_audio_Status* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_audio_Status_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_audio_Status_decode(const CanardRxTransfer* transfer, struct punderworks_audio_Status* msg) {

    return _punderworks_audio_Status_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_audio_Status_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_audio_Status* msg, bool tao);
static inline bool __punderworks_audio_Status_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_audio_Status* msg, bool tao);
void __punderworks_audio_Status_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_audio_Status* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 2, &msg->state);
    *bit_ofs += 2;
    canardEncodeScalar(buffer, *bit_ofs, 1, &msg->muted);
    *bit_ofs += 1;
    canardEncodeScalar(buffer, *bit_ofs, 3, &msg->finished_reason);
    *bit_ofs += 3;
    *bit_ofs += 2;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->volume);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->queued);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->playing_node);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->playing_token);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->finished_node);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->finished_token);
    *bit_ofs += 8;
}

/*
 decode punderworks_audio_Status, return true on failure, false on success
*/
bool __punderworks_audio_Status_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_audio_Status* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 2, false, &msg->state);
    *bit_ofs += 2;

    canardDecodeScalar(transfer, *bit_ofs, 1, false, &msg->muted);
    *bit_ofs += 1;

    canardDecodeScalar(transfer, *bit_ofs, 3, false, &msg->finished_reason);
    *bit_ofs += 3;

    *bit_ofs += 2;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->volume);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->queued);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->playing_node);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->playing_token);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->finished_node);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->finished_token);
    *bit_ofs += 8;

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_audio_Status sample_punderworks_audio_Status_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
BROADCAST_MESSAGE_CXX_IFACE(punderworks_audio_Status, PUNDERWORKS_AUDIO_STATUS_ID, PUNDERWORKS_AUDIO_STATUS_SIGNATURE, PUNDERWORKS_AUDIO_STATUS_MAX_SIZE);
#endif
#endif
