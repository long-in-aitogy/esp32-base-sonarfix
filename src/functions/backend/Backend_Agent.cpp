#include "functions/backend/Backend_Agent.h"
#include "functions/backend/Backend_Agent_Internal.h"
#include "functions/backend/Backend_Agent_Websocket.h"

#include "Prog_Config.h"
#include "functions/mqtt/MQTT_Manager.h"
#include "functions/ntrip/ntrip_base.h"
#include "functions/ntrip/RTCM_Receiver.h"
#include "functions/backend/Device_Token.h"
#include "functions/gnss/Unicore_Identification.h"
#include "functions/gnss/Ubx_Reply.h"
#include "hardware/Connection_type.h"
#include "hardware/Sim_handler.h"
#include "hardware/Wifi_handler.h"

#include <ArduinoJson.h>
#include <Preferences.h>
#include <time.h>
#include <array>
#include <cstddef>
#include <vector>
#include <ctype.h>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <cmath>

#if !defined(NATIVE_BUILD)
#include <esp_random.h>
#include <esp_system.h>

using namespace BackendAgentInternal;
#endif


namespace BackendAgentInternal
{

    String epochString()
    {
        if (const time_t now = time(nullptr); now > 1700000000)
        {
            return String(static_cast<unsigned long>(now));
        }
        // Before clock synchronization, report uptime seconds rather than Unix time.
        return String(millis() / 1000UL);
    }

    bool jsonBool(JsonObjectConst object, const String &key, bool fallback)
    {
        const JsonVariantConst value = object[key.c_str()];
        if (value.isNull())
        {
            return fallback;
        }
        if (value.is<bool>())
        {
            return value.as<bool>();
        }
        if (value.is<const char *>())
        {
            const String text = value.as<String>();
            if (text.equalsIgnoreCase("true") || text == "1" || text.equalsIgnoreCase("on"))
            {
                return true;
            }
            if (text.equalsIgnoreCase("false") || text == "0" || text.equalsIgnoreCase("off"))
            {
                return false;
            }
        }
        return value.as<int>() != 0;
    }

    String jsonString(JsonObjectConst object, const String &key, const String &fallback)
    {
        const JsonVariantConst value = object[key.c_str()];
        if (value.isNull())
        {
            return fallback;
        }
        return value.as<String>();
    }

    bool copyJsonObject(JsonDocument &target, const char *key, const String &serialized)
    {
        const size_t maxCapacity = std::strcmp(key, "auto_base_progress") == 0 ? PROGRESS_DOCUMENT_SIZE : CONFIG_DOCUMENT_SIZE;
        const size_t neededCapacity = serialized.length() * 2 + 128;
        const size_t capacity = std::min(neededCapacity < 256 ? 256 : neededCapacity, maxCapacity);
        DynamicJsonDocument source(capacity);
        if (deserializeJson(source, serialized) != DeserializationError::Ok || !source.is<JsonObject>())
        {
            return false;
        }
        JsonObject destination = target.createNestedObject(key);
        return destination.set(source.as<JsonObjectConst>()) && !target.overflowed();
    }

} // namespace BackendAgentInternal

BackendAgent::BackendAgent() : commandHandler_(*this), statusBuilder_(*this), transport_(*this) {}
BackendAgent::~BackendAgent() = default;

BackendAgentCommandHandler::BackendAgentCommandHandler(BackendAgent &owner) : owner_(owner) {}

bool BackendAgent::executeAutoBaseCommand(JsonObject payload, String &error, String &detail)
{
    return commandHandler_.executeAutoBaseCommand(payload, error, detail);
}

void BackendAgent::publishConfigState(const char *kind) const
{
    commandHandler_.publishConfigState(kind);
}

BackendAgent &backendAgent()
{
    static BackendAgent instance;
    return instance;
}

void BackendAgent::begin()
{
    // Image verification uses shared bootloader mappings; do it once before tasks.
    firmwareSize_ = ESP.getSketchSize();
    loadPreferences();
    ensureDefaultServiceConfig();

    if (!autoBaseLocationQueue_)
        autoBaseLocationQueue_ = xQueueCreate(1, sizeof(AutoBaseLocationReply));
    // Initialize the WebSocket endpoint with the restored device identity and token.
    transport_.begin();
    status_.lastPublishedMs = 0;
    status_.dirty = true;
    workflowCancelRequested_ = false;
    workflowTask_ = nullptr;
}

void BackendAgent::setDetectedChipIfUnknown(const String &chipType)
{
    if ((sensorType_ == "UNKNOWN" || sensorType_.isEmpty()) && (chipType == "Ublox" || chipType == "Unicorecomm"))
    {
        sensorType_ = chipType;
        saveStatePreferences();
        Serial.printf("[GNSS] Nhan dien chip thu dong: %s (da luu NVS)\n", sensorType_.c_str());
        markStatusDirty();
    }
}

void BackendAgent::saveDetectedChip(const char *chipType)
{
    sensorType_ = chipType;
    saveStatePreferences();
    markStatusDirty();
}

bool BackendAgent::probeUnicore(Stream &stream, String &identityLine) const
{
    stream.print("VERSIONA\r\n");
    UnicoreIdentification identity;
    const uint32_t startMs = millis();
    while (millis() - startMs < 1000)
    {
        while (stream.available())
        {
            if (identity.feed(static_cast<uint8_t>(stream.read())))
            {
                identityLine = identity.line.data();
                return true;
            }
        }
        delay(10);
    }
    return false;
}

bool BackendAgent::probeUblox(Stream &stream) const
{
    while (stream.available())
        stream.read();
    const std::array<uint8_t, 8> ubxMonVer = {0xB5, 0x62, 0x0A, 0x04, 0x00, 0x00, 0x0E, 0x34};
    stream.write(ubxMonVer.data(), ubxMonVer.size());

    const uint32_t startMs = millis();
    UbxReplyBuffer<512> reply;
    while (millis() - startMs < 1000)
    {
        while (stream.available())
        {
            if (reply.feed(static_cast<uint8_t>(stream.read())) && reply.length >= 48
                && reply.frame[2] == 0x0A && reply.frame[3] == 0x04)
                return true;
        }
        if (millis() - startMs > 150 && reply.used == 0 && !stream.available())
            return false;
        delay(10);
    }
    return false;
}

bool BackendAgent::probePassiveUblox(Stream &stream) const
{
    const uint32_t startMs = millis();
    String passiveStr;
    while (millis() - startMs < 300)
    {
        while (stream.available())
        {
            if (const auto b = static_cast<uint8_t>(stream.read()); b >= 32 && b <= 126)
                passiveStr += static_cast<char>(b);
            if (passiveStr.length() >= 512)
                break;
        }
        if (passiveStr.indexOf("$PUBX") >= 0)
            return true;
        if (millis() - startMs > 150 && passiveStr.isEmpty() && !stream.available())
            return false;
        delay(10);
    }
    return false;
}

bool BackendAgent::detectGnssChip(Stream &stream, bool force)
{
    if (!force && sensorType_ != "UNKNOWN" && !sensorType_.isEmpty())
        return true;

    while (stream.available())
        stream.read();

    if (String identityLine; probeUnicore(stream, identityLine))
    {
        saveDetectedChip("Unicorecomm");
        Serial.printf("[GNSS] => Phat hien chip: Unicorecomm (phan hoi: %s)\n",
                      identityLine.c_str());
        return true;
    }

    if (probeUblox(stream))
    {
        saveDetectedChip("Ublox");
        Serial.println("[GNSS] => Phat hien chip: Ublox (ZED-F9P qua UBX-MON-VER)");
        return true;
    }

    if (probePassiveUblox(stream))
    {
        saveDetectedChip("Ublox");
        Serial.println("[GNSS] => Phat hien chip: Ublox (qua $PUBX NMEA)");
        return true;
    }

    return false;
}

void BackendAgent::setAgentState(const String &state)
{
    agentState_ = state;
    agentState_.toLowerCase();
    markStatusDirty();
}

String BackendAgent::normalAgentState() const
{
    if (stationLock_.all)
        return "locked";
    if (!licenseValid_)
        return "awaiting_license";
    return provisioned_ ? "online" : "unprovisioned";
}

String BackendAgent::serviceConfigJson() const { return serviceConfig_; }

String BackendAgent::statusTopic() const
{
    return String("pi/devices/") + serialNumber_ + "/status";
}

bool BackendAgent::effectiveStreamActive(const JsonObjectConst &service,
                                         uint8_t serverId,
                                         bool failOpen)
{
    if (serverId < 1 || serverId > 2)
        return false;
    const auto prefix = String("server") + String(serverId);
    if (const auto enabled = jsonBool(service, prefix + "_enabled", false); !enabled)
        return false;
    const auto globalOnDemand = jsonBool(service, "stream_on_demand", false);
    const auto onDemand = jsonBool(service, prefix + "_stream_on_demand", globalOnDemand);
    const auto active = jsonBool(service, prefix + "_stream_active",
                                 jsonBool(service, "stream_active", !onDemand));
    return failOpen || !onDemand || active;
}

bool BackendAgent::mqttConnected() const { return transport_.mqttConnected(); }

bool BackendAgent::websocketConnected() const { return transport_.websocketConnected(); }

void BackendAgent::publishStatus(bool force)
{
    if (serialNumber_.isEmpty())
        return;
    if (status_.dirty)
        force = true;
    if (!force && millis() - status_.lastPublishedMs < BACKEND_STATUS_INTERVAL_MS)
    {
        return;
    }
    status_.dirty = false;
    if (status_.sequence == 0)
        transport_.armControlPlane(millis());
    status_.lastPublishedMs = millis();
    ++status_.sequence;
    const auto payload = statusBuilder_.buildStatusPayload();
    if (payload.isEmpty())
    {
        Serial.println("[BACKEND][ERROR] Cannot build complete status payload");
        return;
    }
    transport_.publishStatusPayload(payload);
}

String BackendAgent::lwtPayload() const
{
    return statusBuilder_.buildLwtPayload();
}

void BackendAgent::onMqttConnected() { transport_.onMqttConnected(); }

void BackendAgent::onNetworkChanged() { transport_.onNetworkChanged(); }

void BackendAgent::onMqttDisconnected() { transport_.onMqttDisconnected(); }

void BackendAgent::enqueueNmea(const uint8_t *data, size_t length) { transport_.enqueueNmea(data, length); }

void BackendAgent::enqueueRtcm(const uint8_t *data, size_t length) const { transport_.enqueueRtcm(data, length); }

void BackendAgent::refreshWebsocket() { transport_.refreshWebsocket(); }

void BackendAgent::loop()
{
    transport_.loop();

    retryUnknownChipProbe();

    if (!baseStartupAttempted_ && sensorType_ != "UNKNOWN" && !sensorType_.isEmpty())
        initializeBaseAtBoot(GnssCmdBuilder::sensorTypeFromString(sensorType_));

    startBootAutoBaseWhenReady();
    pollGnssStatus();
    publishStatus(false);
}

void BackendAgent::retryUnknownChipProbe()
{
    // Retry an unidentified receiver every 8 seconds while no base workflow is running.
    if (sensorType_ != "UNKNOWN" && !sensorType_.isEmpty())
        return;

    const uint32_t now = millis();
    if (now - lastChipProbeMs_ < 8000UL || workflowActive())
        return;

    lastChipProbeMs_ = now;
    if (!rtcmBufferMutex() || xSemaphoreTake(rtcmBufferMutex(), pdMS_TO_TICKS(MUTEX_TIMEOUT_MS)) != pdTRUE)
    {
        return;
    }

    if (!gnssSerialMutex() || xSemaphoreTake(gnssSerialMutex(), pdMS_TO_TICKS(MUTEX_TIMEOUT_MS)) != pdTRUE)
    {
        xSemaphoreGive(rtcmBufferMutex());
        return;
    }

    detectGnssChip(Serial1);
    xSemaphoreGive(gnssSerialMutex());
    xSemaphoreGive(rtcmBufferMutex());
}

void BackendAgent::onMqttMessage(const char *topic, const uint8_t *payload, size_t length) { transport_.onMqttMessage(topic, payload, length); }

void BackendAgent::handleWebsocketText(const String &message) { transport_.handleWebsocketText(message); }

bool backendDeviceLocked(uint8_t serverId) { return serverId == 0 ? backendAgent().isLocked() : backendAgent().isServerLocked(serverId); }
bool backendControlPlaneFailOpen() { return backendAgent().controlPlaneFailOpen(); }
bool backendDeviceProvisioned() { return backendAgent().isProvisioned(); }
bool backendLicenseValid() { return backendAgent().licenseValid(); }
bool backendBaseStartupConfigured() { return backendAgent().baseStartupConfigured(); }
