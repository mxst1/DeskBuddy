#include "Trust.h"

// Mozilla's list of certificate authorities, which comes with the ESP32 framework.
extern const uint8_t trustedAuthorities[] asm("_binary_x509_crt_bundle_start");

void Trust::requireRealServer(WiFiClientSecure &client)
{
  client.setCACertBundle(trustedAuthorities);
}
