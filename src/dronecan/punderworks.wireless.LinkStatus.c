#define CANARD_DSDLC_INTERNAL
#include <punderworks.wireless.LinkStatus.h>
#include <string.h>

#ifdef CANARD_DSDLC_TEST_BUILD
#include <test_helpers.h>
#endif

uint32_t _punderworks_wireless_LinkStatus_encode(struct punderworks_wireless_LinkStatus* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {
    uint32_t bit_ofs = 0;
    memset(buffer, 0, PUNDERWORKS_WIRELESS_LINKSTATUS_MAX_SIZE);
    __punderworks_wireless_LinkStatus_encode(buffer, &bit_ofs, msg,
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
bool _punderworks_wireless_LinkStatus_decode(const CanardRxTransfer* transfer, struct punderworks_wireless_LinkStatus* msg) {
#if CANARD_ENABLE_TAO_OPTION
    if (transfer->tao && (transfer->payload_len > PUNDERWORKS_WIRELESS_LINKSTATUS_MAX_SIZE)) {
        return true; /* invalid payload length */
    }
#endif
    uint32_t bit_ofs = 0;
    if (__punderworks_wireless_LinkStatus_decode(transfer, &bit_ofs, msg,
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
struct punderworks_wireless_LinkStatus sample_punderworks_wireless_LinkStatus_msg(void) {
    struct punderworks_wireless_LinkStatus msg;

    msg.frames_to_air = (uint32_t)random_bitlen_unsigned_val(32);
    msg.frames_from_air = (uint32_t)random_bitlen_unsigned_val(32);
    msg.wire_tx_dropped = (uint32_t)random_bitlen_unsigned_val(32);
    msg.air_tx_failed = (uint32_t)random_bitlen_unsigned_val(32);
    msg.loop_suspect = (uint16_t)random_bitlen_unsigned_val(16);
    msg.channel = (uint8_t)random_bitlen_unsigned_val(8);
    msg.peers.len = (uint8_t)random_range_unsigned_val(0, 6);
    for (size_t i=0; i < msg.peers.len; i++) {
        msg.peers.data[i] = sample_punderworks_wireless_Peer_msg();
    }
    return msg;
}
#endif
