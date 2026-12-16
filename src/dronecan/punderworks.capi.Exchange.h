#pragma once
#include <punderworks.capi.Exchange_req.h>
#include <punderworks.capi.Exchange_res.h>

#define PUNDERWORKS_CAPI_EXCHANGE_ID 243
#define PUNDERWORKS_CAPI_EXCHANGE_SIGNATURE (0x9E325B64DB7F950ULL)

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
#include <canard/cxx_wrappers.h>
SERVICE_MESSAGE_CXX_IFACE(punderworks_capi_Exchange, PUNDERWORKS_CAPI_EXCHANGE_ID, PUNDERWORKS_CAPI_EXCHANGE_SIGNATURE, PUNDERWORKS_CAPI_EXCHANGE_REQUEST_MAX_SIZE, PUNDERWORKS_CAPI_EXCHANGE_RESPONSE_MAX_SIZE);
#endif
