#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_SERIAL_GETPORTINFO_REQUEST_MAX_SIZE 1
#define PUNDERWORKS_SERIAL_GETPORTINFO_REQUEST_SIGNATURE (0x9D0ABEB04D1E4DD4ULL)
#define PUNDERWORKS_SERIAL_GETPORTINFO_REQUEST_ID 229

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_serial_GetPortInfo_cxx_iface;
#endif

struct punderworks_serial_GetPortInfoRequest {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_serial_GetPortInfo_cxx_iface;
#endif
    uint8_t port;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_serial_GetPortInfoRequest_encode(struct punderworks_serial_GetPortInfoRequest* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_serial_GetPortInfoRequest_decode(const CanardRxTransfer* transfer, struct punderworks_serial_GetPortInfoRequest* msg);

static inline uint32_t punderworks_serial_GetPortInfoRequest_encode(struct punderworks_serial_GetPortInfoRequest* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_serial_GetPortInfoRequest_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_serial_GetPortInfoRequest_decode(const CanardRxTransfer* transfer, struct punderworks_serial_GetPortInfoRequest* msg) {

    return _punderworks_serial_GetPortInfoRequest_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_serial_GetPortInfoRequest_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_serial_GetPortInfoRequest* msg, bool tao);
static inline bool __punderworks_serial_GetPortInfoRequest_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_serial_GetPortInfoRequest* msg, bool tao);
void __punderworks_serial_GetPortInfoRequest_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_serial_GetPortInfoRequest* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->port);
    *bit_ofs += 8;
}

/*
 decode punderworks_serial_GetPortInfoRequest, return true on failure, false on success
*/
bool __punderworks_serial_GetPortInfoRequest_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_serial_GetPortInfoRequest* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->port);
    *bit_ofs += 8;

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_serial_GetPortInfoRequest sample_punderworks_serial_GetPortInfoRequest_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
#endif
#endif
