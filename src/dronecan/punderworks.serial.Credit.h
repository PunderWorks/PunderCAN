#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_SERIAL_CREDIT_MAX_SIZE 5
#define PUNDERWORKS_SERIAL_CREDIT_SIGNATURE (0x7C83E040E66E3D92ULL)
#define PUNDERWORKS_SERIAL_CREDIT_ID 20641

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_serial_Credit_cxx_iface;
#endif

struct punderworks_serial_Credit {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_serial_Credit_cxx_iface;
#endif
    uint8_t peer;
    uint8_t port;
    uint8_t next_seq;
    uint16_t window;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_serial_Credit_encode(struct punderworks_serial_Credit* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_serial_Credit_decode(const CanardRxTransfer* transfer, struct punderworks_serial_Credit* msg);

static inline uint32_t punderworks_serial_Credit_encode(struct punderworks_serial_Credit* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_serial_Credit_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_serial_Credit_decode(const CanardRxTransfer* transfer, struct punderworks_serial_Credit* msg) {

    return _punderworks_serial_Credit_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_serial_Credit_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_serial_Credit* msg, bool tao);
static inline bool __punderworks_serial_Credit_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_serial_Credit* msg, bool tao);
void __punderworks_serial_Credit_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_serial_Credit* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->peer);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->port);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->next_seq);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 16, &msg->window);
    *bit_ofs += 16;
}

/*
 decode punderworks_serial_Credit, return true on failure, false on success
*/
bool __punderworks_serial_Credit_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_serial_Credit* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->peer);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->port);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->next_seq);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 16, false, &msg->window);
    *bit_ofs += 16;

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_serial_Credit sample_punderworks_serial_Credit_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
BROADCAST_MESSAGE_CXX_IFACE(punderworks_serial_Credit, PUNDERWORKS_SERIAL_CREDIT_ID, PUNDERWORKS_SERIAL_CREDIT_SIGNATURE, PUNDERWORKS_SERIAL_CREDIT_MAX_SIZE);
#endif
#endif
