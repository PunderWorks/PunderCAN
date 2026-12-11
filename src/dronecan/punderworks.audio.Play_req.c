#define CANARD_DSDLC_INTERNAL
#include <punderworks.audio.Play_req.h>
#include <punderworks.audio.Play_res.h>
#include <string.h>

#ifdef CANARD_DSDLC_TEST_BUILD
#include <test_helpers.h>
#endif

uint32_t _punderworks_audio_PlayRequest_encode(struct punderworks_audio_PlayRequest* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {
    uint32_t bit_ofs = 0;
    memset(buffer, 0, PUNDERWORKS_AUDIO_PLAY_REQUEST_MAX_SIZE);
    __punderworks_audio_PlayRequest_encode(buffer, &bit_ofs, msg,
#if CANARD_ENABLE_TAO_OPTION
    tao
#else
    true
#endif
    );
    return ((bit_ofs+7)/8);
}

/*
  return true if the decode is invalid
 */
bool _punderworks_audio_PlayRequest_decode(const CanardRxTransfer* transfer, struct punderworks_audio_PlayRequest* msg) {
#if CANARD_ENABLE_TAO_OPTION
    if (transfer->tao && (transfer->payload_len > PUNDERWORKS_AUDIO_PLAY_REQUEST_MAX_SIZE)) {
        return true; /* invalid payload length */
    }
#endif
    uint32_t bit_ofs = 0;
    if (__punderworks_audio_PlayRequest_decode(transfer, &bit_ofs, msg,
#if CANARD_ENABLE_TAO_OPTION
    transfer->tao
#else
    true
#endif
    )) {
        return true; /* invalid payload */
    }

    const uint32_t byte_len = (bit_ofs+7U)/8U;
#if CANARD_ENABLE_TAO_OPTION
    // if this could be CANFD then the dlc could indicating more bytes than
    // we actually have
    if (!transfer->tao) {
        return byte_len > transfer->payload_len;
    }
#endif
    return byte_len != transfer->payload_len;
}

#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_audio_PlayRequest sample_punderworks_audio_PlayRequest_msg(void) {
    struct punderworks_audio_PlayRequest msg;

    msg.flags = (uint8_t)random_bitlen_unsigned_val(8);
    msg.token = (uint8_t)random_bitlen_unsigned_val(8);
    msg.name.len = (uint8_t)random_range_unsigned_val(0, 48);
    for (size_t i=0; i < msg.name.len; i++) {
        msg.name.data[i] = (uint8_t)random_bitlen_unsigned_val(8);
    }
    return msg;
}
#endif
