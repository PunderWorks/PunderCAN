#pragma once
#include <punderworks.audio.Control_req.h>
#include <punderworks.audio.Control_res.h>

#define PUNDERWORKS_AUDIO_CONTROL_ID 239
#define PUNDERWORKS_AUDIO_CONTROL_SIGNATURE (0x6CE173E7B4A83053ULL)

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
#include <canard/cxx_wrappers.h>
SERVICE_MESSAGE_CXX_IFACE(punderworks_audio_Control, PUNDERWORKS_AUDIO_CONTROL_ID, PUNDERWORKS_AUDIO_CONTROL_SIGNATURE, PUNDERWORKS_AUDIO_CONTROL_REQUEST_MAX_SIZE, PUNDERWORKS_AUDIO_CONTROL_RESPONSE_MAX_SIZE);
#endif
