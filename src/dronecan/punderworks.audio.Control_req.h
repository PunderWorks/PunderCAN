#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_AUDIO_CONTROL_REQUEST_MAX_SIZE 2
#define PUNDERWORKS_AUDIO_CONTROL_REQUEST_SIGNATURE (0x6CE173E7B4A83053ULL)
#define PUNDERWORKS_AUDIO_CONTROL_REQUEST_ID 239

#define PUNDERWORKS_AUDIO_CONTROL_REQUEST_OP_STOP 1
#define PUNDERWORKS_AUDIO_CONTROL_REQUEST_OP_SET_VOLUME 2
#define PUNDERWORKS_AUDIO_CONTROL_REQUEST_OP_MUTE 3
#define PUNDERWORKS_AUDIO_CONTROL_REQUEST_OP_UNMUTE 4
#define PUNDERWORKS_AUDIO_CONTROL_REQUEST_OP_TOGGLE_MUTE 5

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_audio_Control_cxx_iface;
#endif

struct punderworks_audio_ControlRequest {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_audio_Control_cxx_iface;
#endif
    uint8_t op;
    uint8_t value;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_audio_ControlRequest_encode(struct punderworks_audio_ControlRequest* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_audio_ControlRequest_decode(const CanardRxTransfer* transfer, struct punderworks_audio_ControlRequest* msg);

static inline uint32_t punderworks_audio_ControlRequest_encode(struct punderworks_audio_ControlRequest* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_audio_ControlRequest_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_audio_ControlRequest_decode(const CanardRxTransfer* transfer, struct punderworks_audio_ControlRequest* msg) {

    return _punderworks_audio_ControlRequest_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_audio_ControlRequest_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_audio_ControlRequest* msg, bool tao);
static inline bool __punderworks_audio_ControlRequest_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_audio_ControlRequest* msg, bool tao);
void __punderworks_audio_ControlRequest_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_audio_ControlRequest* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->op);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->value);
    *bit_ofs += 8;
}

/*
 decode punderworks_audio_ControlRequest, return true on failure, false on success
*/
bool __punderworks_audio_ControlRequest_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_audio_ControlRequest* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->op);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->value);
    *bit_ofs += 8;

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_audio_ControlRequest sample_punderworks_audio_ControlRequest_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
#endif
#endif
