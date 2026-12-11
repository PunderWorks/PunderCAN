#define CANARD_DSDLC_INTERNAL
#include <punderworks.audio.Status.h>
#include <string.h>

#ifdef CANARD_DSDLC_TEST_BUILD
#include <test_helpers.h>
#endif

uint32_t _punderworks_audio_Status_encode(struct punderworks_audio_Status* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {
    uint32_t bit_ofs = 0;
    memset(buffer, 0, PUNDERWORKS_AUDIO_STATUS_MAX_SIZE);
    __punderworks_audio_Status_encode(buffer, &bit_ofs, msg,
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
bool _punderworks_audio_Status_decode(const CanardRxTransfer* transfer, struct punderworks_audio_Status* msg) {
#if CANARD_ENABLE_TAO_OPTION
    if (transfer->tao && (transfer->payload_len > PUNDERWORKS_AUDIO_STATUS_MAX_SIZE)) {
        return true; /* invalid payload length */
    }
#endif
    uint32_t bit_ofs = 0;
    if (__punderworks_audio_Status_decode(transfer, &bit_ofs, msg,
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
struct punderworks_audio_Status sample_punderworks_audio_Status_msg(void) {
    struct punderworks_audio_Status msg;

    msg.state = (uint8_t)random_bitlen_unsigned_val(2);
    msg.muted = (bool)random_bitlen_unsigned_val(1);
    msg.finished_reason = (uint8_t)random_bitlen_unsigned_val(3);
    msg.volume = (uint8_t)random_bitlen_unsigned_val(8);
    msg.queued = (uint8_t)random_bitlen_unsigned_val(8);
    msg.playing_node = (uint8_t)random_bitlen_unsigned_val(8);
    msg.playing_token = (uint8_t)random_bitlen_unsigned_val(8);
    msg.finished_node = (uint8_t)random_bitlen_unsigned_val(8);
    msg.finished_token = (uint8_t)random_bitlen_unsigned_val(8);
    return msg;
}
#endif
