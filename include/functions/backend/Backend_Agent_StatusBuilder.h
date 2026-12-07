#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

class BackendAgent;
struct GnssTelemetrySnapshot;

class BackendAgentStatusBuilder
{
public:
    explicit BackendAgentStatusBuilder(BackendAgent &owner);
    String buildStatusPayload();
    String buildLwtPayload() const;

private:
    BackendAgent &owner_;

    String statusForPayload(bool anyStream, bool onDemand) const;
    void appendStatusFields(JsonDocument &doc, const String &status,
                            const GnssTelemetrySnapshot &gnss, uint32_t nowMs,
                            const String &timestamp) const;
    void appendAutoBaseProgress(JsonDocument &doc, const GnssTelemetrySnapshot &gnss,
                                uint32_t nowMs) const;
    void appendSystemInfo(JsonDocument &doc, uint32_t nowMs,
                          const String &timestamp) const;
    void appendStartupInfo(JsonObject system) const;
    JsonObject appendSurveyInfo(JsonObject system, uint32_t nowMs) const;
    void appendReceiverReadback(JsonObject system, JsonObject survey) const;
    void appendResourceInfo(JsonObject system, const String &timestamp) const;
    void appendGnssStatus(JsonDocument &doc, const GnssTelemetrySnapshot &gnss,
                          uint32_t nowMs) const;
    void appendNtripStatus(JsonDocument &doc, const JsonObjectConst &service,
                           bool server1Active, bool server2Active) const;
    void appendTransportStatus(JsonDocument &doc, const GnssTelemetrySnapshot &gnss,
                               uint32_t nowMs, int32_t signal) const;
};
