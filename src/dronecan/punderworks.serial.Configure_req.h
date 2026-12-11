#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_SERIAL_CONFIGURE_REQUEST_MAX_SIZE 6
#define PUNDERWORKS_SERIAL_CONFIGURE_REQUEST_SIGNATURE (0xB50B1A20DAA6CC1BULL)
#define PUNDERWORKS_SERIAL_CONFIGURE_REQUEST_ID 228

#define PUNDERWORKS_SERIAL_CONFIGURE_REQUEST_FORMAT_8N1 0
#define PUNDERWORKS_SERIAL_CONFIGURE_REQUEST_FORMAT_8E1 1
#define PUNDERWORKS_SERIAL_CONFIGURE_REQUEST_FORMAT_8O1 2
#define PUNDERWORKS_SERIAL_CONFIGURE_REQUEST_FORMAT_8N2 3

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_serial_Configure_cxx_iface;
#endif

struct punderworks_serial_ConfigureRequest {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_serial_Configure_cxx_iface;
#endif
    uint8_t port;
    uint32_t baud;
    uint8_t format;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_serial_ConfigureRequest_encode(struct punderworks_serial_ConfigureRequest* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_serial_ConfigureRequest_decode(const CanardRxTransfer* transfer, struct punderworks_serial_ConfigureRequest* msg);

static inline uint32_t punderworks_serial_ConfigureRequest_encode(struct punderworks_serial_ConfigureRequest* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_serial_ConfigureRequest_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_serial_ConfigureRequest_decode(const CanardRxTransfer* transfer, struct punderworks_serial_ConfigureRequest* msg) {

    return _punderworks_serial_ConfigureRequest_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_serial_ConfigureRequest_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_serial_ConfigureRequest* msg, bool tao);
static inline bool __punderworks_serial_ConfigureRequest_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_serial_ConfigureRequest* msg, bool tao);
void __punderworks_serial_ConfigureRequest_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_serial_ConfigureRequest* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->port);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 32, &msg->baud);
    *bit_ofs += 32;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->format);
    *bit_ofs += 8;
}

/*
 decode punderworks_serial_ConfigureRequest, return true on failure, false on success
*/
bool __punderworks_serial_ConfigureRequest_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_serial_ConfigureRequest* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->port);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 32, false, &msg->baud);
    *bit_ofs += 32;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->format);
    *bit_ofs += 8;

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_serial_ConfigureRequest sample_punderworks_serial_ConfigureRequest_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
#endif
#endif
