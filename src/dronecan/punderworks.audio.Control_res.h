#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_AUDIO_CONTROL_RESPONSE_MAX_SIZE 1
#define PUNDERWORKS_AUDIO_CONTROL_RESPONSE_SIGNATURE (0x6CE173E7B4A83053ULL)
#define PUNDERWORKS_AUDIO_CONTROL_RESPONSE_ID 239

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_audio_Control_cxx_iface;
#endif

struct punderworks_audio_ControlResponse {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_audio_Control_cxx_iface;
#endif
    bool ok;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_audio_ControlResponse_encode(struct punderworks_audio_ControlResponse* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_audio_ControlResponse_decode(const CanardRxTransfer* transfer, struct punderworks_audio_ControlResponse* msg);

static inline uint32_t punderworks_audio_ControlResponse_encode(struct punderworks_audio_ControlResponse* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_audio_ControlResponse_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_audio_ControlResponse_decode(const CanardRxTransfer* transfer, struct punderworks_audio_ControlResponse* msg) {

    return _punderworks_audio_ControlResponse_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_audio_ControlResponse_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_audio_ControlResponse* msg, bool tao);
static inline bool __punderworks_audio_ControlResponse_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_audio_ControlResponse* msg, bool tao);
void __punderworks_audio_ControlResponse_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_audio_ControlResponse* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 1, &msg->ok);
    *bit_ofs += 1;
}

/*
 decode punderworks_audio_ControlResponse, return true on failure, false on success
*/
bool __punderworks_audio_ControlResponse_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_audio_ControlResponse* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 1, false, &msg->ok);
    *bit_ofs += 1;

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_audio_ControlResponse sample_punderworks_audio_ControlResponse_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
#endif
#endif
