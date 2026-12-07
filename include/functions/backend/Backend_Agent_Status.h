#pragma once

#include <Arduino.h>

struct BackendAgentStatus
{
    volatile bool dirty = false;
    uint32_t lastPublishedMs = 0;
    bool publishConfirmed = false;
    int32_t sequence = 0;
    String bootId;
};
