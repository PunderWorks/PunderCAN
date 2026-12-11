#define CANARD_DSDLC_INTERNAL
#include <punderworks.serial.Configure_req.h>
#include <punderworks.serial.Configure_res.h>
#include <string.h>

#ifdef CANARD_DSDLC_TEST_BUILD
#include <test_helpers.h>
#endif

uint32_t _punderworks_serial_ConfigureRequest_encode(struct punderworks_serial_ConfigureRequest* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {
    uint32_t bit_ofs = 0;
    memset(buffer, 0, PUNDERWORKS_SERIAL_CONFIGURE_REQUEST_MAX_SIZE);
    __punderworks_serial_ConfigureRequest_encode(buffer, &bit_ofs, msg,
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
bool _punderworks_serial_ConfigureRequest_decode(const CanardRxTransfer* transfer, struct punderworks_serial_ConfigureRequest* msg) {
#if CANARD_ENABLE_TAO_OPTION
    if (transfer->tao && (transfer->payload_len > PUNDERWORKS_SERIAL_CONFIGURE_REQUEST_MAX_SIZE)) {
        return true; /* invalid payload length */
    }
#endif
    uint32_t bit_ofs = 0;
    if (__punderworks_serial_ConfigureRequest_decode(transfer, &bit_ofs, msg,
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
struct punderworks_serial_ConfigureRequest sample_punderworks_serial_ConfigureRequest_msg(void) {
    struct punderworks_serial_ConfigureRequest msg;

    msg.port = (uint8_t)random_bitlen_unsigned_val(8);
    msg.baud = (uint32_t)random_bitlen_unsigned_val(32);
    msg.format = (uint8_t)random_bitlen_unsigned_val(8);
    return msg;
}
#endif
