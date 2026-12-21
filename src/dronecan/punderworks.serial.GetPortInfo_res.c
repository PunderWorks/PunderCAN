#define CANARD_DSDLC_INTERNAL
#include <punderworks.serial.GetPortInfo_res.h>
#include <string.h>

#ifdef CANARD_DSDLC_TEST_BUILD
#include <test_helpers.h>
#endif

uint32_t _punderworks_serial_GetPortInfoResponse_encode(struct punderworks_serial_GetPortInfoResponse* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {
    uint32_t bit_ofs = 0;
    memset(buffer, 0, PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_MAX_SIZE);
    __punderworks_serial_GetPortInfoResponse_encode(buffer, &bit_ofs, msg,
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
bool _punderworks_serial_GetPortInfoResponse_decode(const CanardRxTransfer* transfer, struct punderworks_serial_GetPortInfoResponse* msg) {
#if CANARD_ENABLE_TAO_OPTION
    if (transfer->tao && (transfer->payload_len > PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_MAX_SIZE)) {
        return true; /* invalid payload length */
    }
#endif
    uint32_t bit_ofs = 0;
    if (__punderworks_serial_GetPortInfoResponse_decode(transfer, &bit_ofs, msg,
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
struct punderworks_serial_GetPortInfoResponse sample_punderworks_serial_GetPortInfoResponse_msg(void) {
    struct punderworks_serial_GetPortInfoResponse msg;

    msg.result = (uint8_t)random_bitlen_unsigned_val(8);
    msg.profile = (uint8_t)random_bitlen_unsigned_val(8);
    msg.baud = (uint32_t)random_bitlen_unsigned_val(32);
    msg.format = (uint8_t)random_bitlen_unsigned_val(8);
    msg.host = (uint8_t)random_bitlen_unsigned_val(8);
    msg.label.len = (uint8_t)random_range_unsigned_val(0, 32);
    for (size_t i=0; i < msg.label.len; i++) {
        msg.label.data[i] = (uint8_t)random_bitlen_unsigned_val(8);
    }
    return msg;
}
#endif
