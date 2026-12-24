#pragma once

#include <WiFiClientSecure.h>

namespace Trust
{
// Makes a connection check who it is talking to, using the same kind of list of
// trusted certificate authorities a browser has. A fake server is refused before
// anything is sent. Call it between Network::beginRequest() and endRequest(),
// because the list is shared by all connections.
void requireRealServer(WiFiClientSecure &client);
} // namespace Trust
