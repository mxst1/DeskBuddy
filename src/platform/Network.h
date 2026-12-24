#pragma once

namespace Network
{
// onWait runs again and again while a connection is being made.
void connect(void (*onWait)());
void noteSuccess();
void noteFailure();
void beginRequest();
void endRequest();
} // namespace Network
