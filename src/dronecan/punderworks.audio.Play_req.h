#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_AUDIO_PLAY_REQUEST_MAX_SIZE 51
#define PUNDERWORKS_AUDIO_PLAY_REQUEST_SIGNATURE (0xB06E55E88BB7A66AULL)
#define PUNDERWORKS_AUDIO_PLAY_REQUEST_ID 238

#define PUNDERWORKS_AUDIO_PLAY_REQUEST_FLAG_QUEUE 1

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_audio_Play_cxx_iface;
#endif

struct punderworks_audio_PlayRequest {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_audio_Play_cxx_iface;
#endif
    uint8_t flags;
    uint8_t token;
    struct { uint8_t len; uint8_t data[48]; }name;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_audio_PlayRequest_encode(struct punderworks_audio_PlayRequest* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_audio_PlayRequest_decode(const CanardRxTransfer* transfer, struct punderworks_audio_PlayRequest* msg);

static inline uint32_t punderworks_audio_PlayRequest_encode(struct punderworks_audio_PlayRequest* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_audio_PlayRequest_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_audio_PlayRequest_decode(const CanardRxTransfer* transfer, struct punderworks_audio_PlayRequest* msg) {

    return _punderworks_audio_PlayRequest_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_audio_PlayRequest_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_audio_PlayRequest* msg, bool tao);
static inline bool __punderworks_audio_PlayRequest_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_audio_PlayRequest* msg, bool tao);
void __punderworks_audio_PlayRequest_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_audio_PlayRequest* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->flags);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->token);
    *bit_ofs += 8;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtype-limits"
    const uint8_t name_len = msg->name.len > 48 ? 48 : msg->name.len;
#pragma GCC diagnostic pop
    if (!tao) {
        canardEncodeScalar(buffer, *bit_ofs, 6, &name_len);
        *bit_ofs += 6;
    }
    for (size_t i=0; i < name_len; i++) {
        canardEncodeScalar(buffer, *bit_ofs, 8, &msg->name.data[i]);
        *bit_ofs += 8;
    }
}

/*
 decode punderworks_audio_PlayRequest, return true on failure, false on success
*/
bool __punderworks_audio_PlayRequest_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_audio_PlayRequest* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->flags);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->token);
    *bit_ofs += 8;

    if (!tao) {
        canardDecodeScalar(transfer, *bit_ofs, 6, false, &msg->name.len);
        *bit_ofs += 6;
    } else {
        msg->name.len = ((transfer->payload_len*8)-*bit_ofs)/8;
    }

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtype-limits"
    if (msg->name.len > 48) {
        return true; /* invalid value */
    }
#pragma GCC diagnostic pop
    for (size_t i=0; i < msg->name.len; i++) {
        canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->name.data[i]);
        *bit_ofs += 8;
    }

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_audio_PlayRequest sample_punderworks_audio_PlayRequest_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
#endif
#endif
