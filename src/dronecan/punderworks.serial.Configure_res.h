#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_SERIAL_CONFIGURE_RESPONSE_MAX_SIZE 5
#define PUNDERWORKS_SERIAL_CONFIGURE_RESPONSE_SIGNATURE (0xB50B1A20DAA6CC1BULL)
#define PUNDERWORKS_SERIAL_CONFIGURE_RESPONSE_ID 228

#define PUNDERWORKS_SERIAL_CONFIGURE_RESPONSE_RESULT_OK 0
#define PUNDERWORKS_SERIAL_CONFIGURE_RESPONSE_RESULT_NO_PORT 1
#define PUNDERWORKS_SERIAL_CONFIGURE_RESPONSE_RESULT_BAD_BAUD 2
#define PUNDERWORKS_SERIAL_CONFIGURE_RESPONSE_RESULT_BAD_FORMAT 3

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_serial_Configure_cxx_iface;
#endif

struct punderworks_serial_ConfigureResponse {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_serial_Configure_cxx_iface;
#endif
    uint8_t result;
    uint32_t baud;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_serial_ConfigureResponse_encode(struct punderworks_serial_ConfigureResponse* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_serial_ConfigureResponse_decode(const CanardRxTransfer* transfer, struct punderworks_serial_ConfigureResponse* msg);

static inline uint32_t punderworks_serial_ConfigureResponse_encode(struct punderworks_serial_ConfigureResponse* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_serial_ConfigureResponse_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_serial_ConfigureResponse_decode(const CanardRxTransfer* transfer, struct punderworks_serial_ConfigureResponse* msg) {

    return _punderworks_serial_ConfigureResponse_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_serial_ConfigureResponse_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_serial_ConfigureResponse* msg, bool tao);
static inline bool __punderworks_serial_ConfigureResponse_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_serial_ConfigureResponse* msg, bool tao);
void __punderworks_serial_ConfigureResponse_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_serial_ConfigureResponse* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->result);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 32, &msg->baud);
    *bit_ofs += 32;
}

/*
 decode punderworks_serial_ConfigureResponse, return true on failure, false on success
*/
bool __punderworks_serial_ConfigureResponse_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_serial_ConfigureResponse* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->result);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 32, false, &msg->baud);
    *bit_ofs += 32;

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_serial_ConfigureResponse sample_punderworks_serial_ConfigureResponse_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
#endif
#endif
