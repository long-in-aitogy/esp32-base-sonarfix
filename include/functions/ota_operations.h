#ifndef OTA_OPERATIONS_H
#define OTA_OPERATIONS_H

#include <Arduino.h>

namespace ota_operations
{
    bool buildFirmwareUrl(const String &version, String &url);
    bool updateFirmware(const String &version, bool networkMutexHeld);
}

#endif
