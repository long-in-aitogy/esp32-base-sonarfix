#include "functions/backend/Backend_Agent_Transport.h"
#include "functions/backend/Backend_Agent.h"
#include "functions/backend/Backend_Agent_Internal.h"
#include "functions/backend/Backend_Agent_Websocket.h"
#include "functions/mqtt/MQTT_Manager.h"
#include "functions/ntrip/ntrip_base.h"
#include "functions/ntrip/RTCM_Receiver.h"
#include "Prog_Config.h"
#include "hardware/Connection_type.h"
#include "hardware/Sim_handler.h"
#include "hardware/Wifi_handler.h"
#include <ArduinoJson.h>
#include <Preferences.h>
#include <array>
#include <cstring>

using namespace BackendAgentInternal;
namespace
{
#if BACKEND_WEBSOCKET_ENABLED
    WiFiClient &backendWebsocketWifiClient()
    {
        static WiFiClient client;
        return client;
    }
#endif
    TinyGsmClient &backendWebsocketGsmClient()
    {
        static TinyGsmClient client(getModem(), 3);
        return client;
    }
}

BackendAgentTransport::BackendAgentTransport(BackendAgent &owner) : owner_(owner) {}
BackendAgentTransport::~BackendAgentTransport() = default;

void BackendAgentTransport::begin()
{
    if (!nmeaQueue_)
        nmeaQueue_ = xQueueCreate(NMEA_QUEUE_LENGTH, sizeof(NmeaPacket));
#if BACKEND_PUBLISH_RAW_RTCM
    if (!rtcmQueue_)
        rtcmQueue_ = xQueueCreate(RTCM_QUEUE_LENGTH, sizeof(DataPacket));
#endif
#if BACKEND_WEBSOCKET_ENABLED
    if (!websocket_)
        websocket_ = std::make_unique<BackendAgentWebsocket>(&owner_);
#endif
    lastControlCheckMs_ = millis();
    setupWebsocket();
}

void BackendAgentTransport::loop()
{
    if (!websocket_)
        setupWebsocket();
    loopWebsocket();
    drainDataQueues();
    evaluateControlPlaneFailover();
}

void initializeBackendGsmClient()
{
    (void)backendWebsocketGsmClient();
}

void BackendAgentTransport::publishStatusPayload(const String &payload)
{
    if (mqttConnected())
    {
        const auto sent = mqttClient().publish(owner_.statusTopic().c_str(), payload.c_str(), true);
        if (!sent || !owner_.status_.publishConfirmed)
        {
            Serial.printf("[BACKEND][MQTT] STATUS %s topic=%s bytes=%u\n",
                          sent ? "SENT" : "FAILED", owner_.statusTopic().c_str(),
                          payload.length());
        }
        owner_.status_.publishConfirmed = sent;
    }
    if (websocketConnected())
    {
        DynamicJsonDocument message(256);
        message["type"] = "status_update";
        message["payload"] = serialized(payload.c_str());
        String websocketPayload;
        serializeJson(message, websocketPayload);
        websocket_->sendText(websocketPayload);
    }
}

String BackendAgentTransport::rawDataTopic() const
{
    return String("pi/devices/") + owner_.serialNumber_ + "/raw_data";
}

String BackendAgentTransport::commandTopic() const
{
    return String("pi/devices/") + owner_.serialNumber_ + "/command";
}

String BackendAgentTransport::controlAckTopic() const
{
    return String("pi/devices/") + owner_.serialNumber_ + "/control_ack";
}

bool BackendAgentTransport::mqttConnected() const
{
    return mqttConnected_ && mqttClient().connected();
}

bool BackendAgentTransport::websocketConnected() const
{
    return websocketConnected_ && websocket_ && websocket_->connected();
}

void BackendAgentTransport::onMqttConnected()
{
    mqttConnected_ = true;
    owner_.status_.publishConfirmed = false;
    Serial.println("[BACKEND][MQTT] Kenh MQTT san sang nhan lenh.");
    owner_.publishStatus(true);
}

void BackendAgentTransport::onNetworkChanged()
{
    onMqttDisconnected();
    owner_.status_.dirty = true;
    refreshWebsocket();
}

void BackendAgentTransport::onMqttDisconnected()
{
    mqttConnected_ = false;
}

void BackendAgentTransport::enqueueNmea(const uint8_t *data, size_t length)
{
    if (!nmeaQueue_ || !data || length == 0)
        return;
    NmeaPacket packet;
    packet.length = static_cast<uint16_t>(min(length, MAX_NMEA_PACKET - 1));
    memcpy(packet.data.data(), data, packet.length);
    packet.data[packet.length] = 0;
    if (xQueueSend(nmeaQueue_, &packet, 0) != pdTRUE)
    {
        NmeaPacket discarded;
        xQueueReceive(nmeaQueue_, &discarded, 0);
        xQueueSend(nmeaQueue_, &packet, 0);
    }
}

void BackendAgentTransport::enqueueRtcm(const uint8_t *data, size_t length) const
{
#if BACKEND_PUBLISH_RAW_RTCM
    if (!rtcmQueue_ || !data || length == 0 || length > MAX_RTCM_PACKET)
        return;
    DataPacket packet;
    packet.length = static_cast<uint16_t>(length);
    memcpy(packet.data.data(), data, packet.length);
    if (xQueueSend(rtcmQueue_, &packet, 0) != pdTRUE)
    {
        DataPacket discarded;
        xQueueReceive(rtcmQueue_, &discarded, 0);
        xQueueSend(rtcmQueue_, &packet, 0);
    }
#else
    (void)data;
    (void)length;
#endif
}

void BackendAgentTransport::drainDataQueues()
{
    NmeaPacket nmea;
    while (nmeaQueue_ && xQueueReceive(nmeaQueue_, &nmea, 0) == pdTRUE)
    {
        auto delivered = false;
        if (mqttConnected())
        {
            delivered = mqttClient().publish(rawDataTopic().c_str(), nmea.data.data(), nmea.length);
        }
        if (!delivered && websocketConnected())
        {
            DynamicJsonDocument message(1024);
            message["type"] = "nmea_update";
            message["payload"] = reinterpret_cast<const char *>(nmea.data.data());
            String serialized;
            serializeJson(message, serialized);
            delivered = websocket_->sendText(serialized);
        }
        if (!delivered)
        {
            // Preserve telemetry across a short transport outage; the queue
            // has a bounded size and enqueueNmea() drops the oldest item when
            // it is full.
            xQueueSendToFront(nmeaQueue_, &nmea, 0);
            break;
        }
    }

#if BACKEND_PUBLISH_RAW_RTCM
    DataPacket rtcm;
    while (rtcmQueue_ && xQueueReceive(rtcmQueue_, &rtcm, 0) == pdTRUE)
    {
        if (!mqttConnected() || !mqttClient().publish(rawDataTopic().c_str(), rtcm.data.data(), rtcm.length))
        {
            xQueueSendToFront(rtcmQueue_, &rtcm, 0);
            break;
        }
    }
#endif
}

void BackendAgentTransport::setupWebsocket() const
{
#if BACKEND_WEBSOCKET_ENABLED
    if (!websocket_)
        return;
    const auto host = readPreference("BACKEND_HOST", BACKEND_HOST);
    appPrefs().begin("myPrefs", true);
    const uint16_t port = appPrefs().getUShort("BACKEND_PORT", BACKEND_WEBSOCKET_PORT);
    appPrefs().end();
    const auto path = String("/ws/pi/") + owner_.serialNumber_ + (owner_.licenseToken_.isEmpty() ? String() : String("?token=") + urlEncode(owner_.licenseToken_));
    if (isWifiConnection())
    {
        websocket_->begin(host, port, path, backendWebsocketWifiClient());
    }
    else
    {
        websocket_->begin(host, port, path, backendWebsocketGsmClient());
    }
#endif
}

void BackendAgentTransport::refreshWebsocket()
{
    if (!websocket_)
        return;
    websocket_->disconnect(false);
    setupWebsocket();
}

void BackendAgentTransport::loopWebsocket() const
{
#if BACKEND_WEBSOCKET_ENABLED
    if (websocket_)
        websocket_->loop();
#endif
}

void BackendAgentTransport::evaluateControlPlaneFailover()
{
    if (millis() - lastControlCheckMs_ < 2000UL)
        return;
    lastControlCheckMs_ = millis();
    if (!owner_.licenseValid_ || !owner_.provisioned_)
    {
        controlPlaneFailOpen_ = false;
        recoveryStartedMs_ = 0;
        return;
    }
    if (owner_.status_.sequence <= 0 || owner_.workflowActive())
        return;

    const uint32_t now = millis();
    const auto mqttStale = lastMqttAckMs_ == 0
                               ? now - controlPlaneArmedMs_ >= BACKEND_CONTROL_STALE_MS
                               : now - lastMqttAckMs_ >= BACKEND_CONTROL_STALE_MS;
    const auto websocketStale = lastWebsocketAckMs_ == 0
                                    ? now - controlPlaneArmedMs_ >= BACKEND_CONTROL_STALE_MS
                                    : now - lastWebsocketAckMs_ >= BACKEND_CONTROL_STALE_MS;

    if (!controlPlaneFailOpen_ && mqttStale && websocketStale)
    {
        controlPlaneFailOpen_ = true;
        failOpenEntrySequence_ = owner_.status_.sequence;
        recoveryStartedMs_ = 0;
        Serial.println("[BACKEND][FAIL-SAFE] MQTT va WebSocket ACK deu stale; mo stream RTCM.");
        setupNTRIP();
        connectNTRIP();
        return;
    }

    if (controlPlaneFailOpen_)
    {
        const auto freshAck = (lastMqttAckSequence_ > failOpenEntrySequence_) || (lastWebsocketAckSequence_ > failOpenEntrySequence_);
        if (freshAck && (!mqttStale || !websocketStale))
        {
            if (recoveryStartedMs_ == 0)
                recoveryStartedMs_ = now;
            if (now - recoveryStartedMs_ >= BACKEND_CONTROL_RECOVERY_MS)
            {
                controlPlaneFailOpen_ = false;
                recoveryStartedMs_ = 0;
                Serial.println("[BACKEND][FAIL-SAFE] Backend ACK da tro lai; phuc hoi stream config.");
                setupNTRIP();
                connectNTRIP();
            }
        }
        else
        {
            recoveryStartedMs_ = 0;
        }
    }
}

void BackendAgentTransport::handleControlAck(const String &source, const String &message, bool retained)
{
    if (retained)
        return;
    DynamicJsonDocument doc(4096);
    if (deserializeJson(doc, message) != DeserializationError::Ok)
        return;
    if (doc["type"] != "control_plane_ack")
        return;
    if (doc["status_boot_id"].as<String>() != owner_.status_.bootId)
        return;
    if (doc["serial"].as<String>() != owner_.serialNumber_)
        return;
    const int32_t sequence = doc["status_sequence"] | -1;
    if (sequence < 0)
        return;
    if (const JsonObjectConst location = doc["auto_base_location"].as<JsonObjectConst>();
        owner_.autoBaseLocationQueue_
        && owner_.workflowActive() && !location.isNull()
        && measureJson(location) < BackendAgentTypes::AutoBaseLocationReply::capacity)
    {
        BackendAgentTypes::AutoBaseLocationReply reply{};
        serializeJson(location, reply.json.data(), reply.json.size());
        xQueueOverwrite(owner_.autoBaseLocationQueue_, &reply);
    }
    if (source == "mqtt")
    {
        if (sequence > lastMqttAckSequence_)
        {
            lastMqttAckSequence_ = sequence;
            lastMqttAckMs_ = millis();
        }
    }
    else
    {
        if (sequence > lastWebsocketAckSequence_)
        {
            lastWebsocketAckSequence_ = sequence;
            lastWebsocketAckMs_ = millis();
        }
    }
}

void BackendAgentTransport::onMqttMessage(const char *topic, const uint8_t *payload, size_t length)
{
    if (!topic || !payload || length == 0)
        return;
    const String topicString(topic);
    String message;
    message.reserve(length + 1);
    for (size_t i = 0; i < length; ++i)
        message += static_cast<char>(payload[i]);

    if (topicString == controlAckTopic())
    {
        handleControlAck("mqtt", message, false);
        return;
    }
    if (topicString == commandTopic() || topicString == String("pi/devices/") + owner_.serialNumber_ + "/commands" || topicString == String("pi/device/") + owner_.serialNumber_ + "/command")
    {
        owner_.commandHandler_.handleCommand("mqtt", message);
    }
}

void BackendAgentTransport::handleWebsocketText(const String &message)
{
    DynamicJsonDocument envelope(4096);
    if (deserializeJson(envelope, message) != DeserializationError::Ok)
        return;
    if (envelope["type"] == "control_plane_ack")
    {
        handleControlAck("websocket", message, false);
        return;
    }
    owner_.commandHandler_.handleCommand("websocket", message);
}
