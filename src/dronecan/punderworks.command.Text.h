#pragma once
#include <punderworks.command.Text_req.h>
#include <punderworks.command.Text_res.h>

#define PUNDERWORKS_COMMAND_TEXT_ID 232
#define PUNDERWORKS_COMMAND_TEXT_SIGNATURE (0x8A44332CDE1B1050ULL)

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
#include <canard/cxx_wrappers.h>
SERVICE_MESSAGE_CXX_IFACE(punderworks_command_Text, PUNDERWORKS_COMMAND_TEXT_ID, PUNDERWORKS_COMMAND_TEXT_SIGNATURE, PUNDERWORKS_COMMAND_TEXT_REQUEST_MAX_SIZE, PUNDERWORKS_COMMAND_TEXT_RESPONSE_MAX_SIZE);
#endif
