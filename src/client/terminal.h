#pragma once
#include "net/channel.h"

namespace poker::client {
// Returns false when stdin or stdout is redirected or VT is unavailable.
bool RunTerminal(net::Channel& channel, int& sequence);
common::Json Command(const std::string& input, const std::string& turn, int sequence);
} // namespace poker::client
