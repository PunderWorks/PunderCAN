#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_AUDIO_PLAY_RESPONSE_MAX_SIZE 1
#define PUNDERWORKS_AUDIO_PLAY_RESPONSE_SIGNATURE (0xB06E55E88BB7A66AULL)
#define PUNDERWORKS_AUDIO_PLAY_RESPONSE_ID 238

#define PUNDERWORKS_AUDIO_PLAY_RESPONSE_RESULT_OK 0
#define PUNDERWORKS_AUDIO_PLAY_RESPONSE_RESULT_NOT_FOUND 1
#define PUNDERWORKS_AUDIO_PLAY_RESPONSE_RESULT_UNSUPPORTED 2
#define PUNDERWORKS_AUDIO_PLAY_RESPONSE_RESULT_QUEUE_FULL 3
#define PUNDERWORKS_AUDIO_PLAY_RESPONSE_RESULT_NO_AUDIO 4

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_audio_Play_cxx_iface;
#endif

struct punderworks_audio_PlayResponse {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_audio_Play_cxx_iface;
#endif
    uint8_t result;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_audio_PlayResponse_encode(struct punderworks_audio_PlayResponse* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_audio_PlayResponse_decode(const CanardRxTransfer* transfer, struct punderworks_audio_PlayResponse* msg);

static inline uint32_t punderworks_audio_PlayResponse_encode(struct punderworks_audio_PlayResponse* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_audio_PlayResponse_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_audio_PlayResponse_decode(const CanardRxTransfer* transfer, struct punderworks_audio_PlayResponse* msg) {

    return _punderworks_audio_PlayResponse_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_audio_PlayResponse_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_audio_PlayResponse* msg, bool tao);
static inline bool __punderworks_audio_PlayResponse_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_audio_PlayResponse* msg, bool tao);
void __punderworks_audio_PlayResponse_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_audio_PlayResponse* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->result);
    *bit_ofs += 8;
}

/*
 decode punderworks_audio_PlayResponse, return true on failure, false on success
*/
bool __punderworks_audio_PlayResponse_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_audio_PlayResponse* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->result);
    *bit_ofs += 8;

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_audio_PlayResponse sample_punderworks_audio_PlayResponse_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
#endif
#endif
