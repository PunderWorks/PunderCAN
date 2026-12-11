#define CANARD_DSDLC_INTERNAL
#include <punderworks.protocol.Safety.h>
#include <string.h>

#ifdef CANARD_DSDLC_TEST_BUILD
#include <test_helpers.h>
#endif

uint32_t _punderworks_protocol_Safety_encode(struct punderworks_protocol_Safety* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {
    uint32_t bit_ofs = 0;
    memset(buffer, 0, PUNDERWORKS_PROTOCOL_SAFETY_MAX_SIZE);
    __punderworks_protocol_Safety_encode(buffer, &bit_ofs, msg,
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
bool _punderworks_protocol_Safety_decode(const CanardRxTransfer* transfer, struct punderworks_protocol_Safety* msg) {
#if CANARD_ENABLE_TAO_OPTION
    if (transfer->tao && (transfer->payload_len > PUNDERWORKS_PROTOCOL_SAFETY_MAX_SIZE)) {
        return true; /* invalid payload length */
    }
#endif
    uint32_t bit_ofs = 0;
    if (__punderworks_protocol_Safety_decode(transfer, &bit_ofs, msg,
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
struct punderworks_protocol_Safety sample_punderworks_protocol_Safety_msg(void) {
    struct punderworks_protocol_Safety msg;

    msg.stopped = (uint8_t)random_bitlen_unsigned_val(8);
    msg.reason = (uint8_t)random_bitlen_unsigned_val(8);
    msg.timeout_ms = (uint16_t)random_bitlen_unsigned_val(16);
    return msg;
}
#endif
