#pragma once

#include <Arduino.h>
#include <array>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <memory>

class BackendAgent;
class BackendAgentWebsocket;

class BackendAgentTransport
{
public:
    explicit BackendAgentTransport(BackendAgent &owner);
    ~BackendAgentTransport();

    void begin();
    void loop();
    void onMqttConnected();
    void onMqttDisconnected();
    void onNetworkChanged();
    void onMqttMessage(const char *topic, const uint8_t *payload, size_t length);
    void enqueueNmea(const uint8_t *data, size_t length);
    void enqueueRtcm(const uint8_t *data, size_t length) const;
    void refreshWebsocket();
    void handleWebsocketText(const String &message);
    bool mqttConnected() const;
    bool websocketConnected() const;
    bool controlPlaneFailOpen() const { return controlPlaneFailOpen_; }
    int32_t lastMqttAckSequence() const { return lastMqttAckSequence_; }
    int32_t lastWebsocketAckSequence() const { return lastWebsocketAckSequence_; }
    void publishStatusPayload(const String &payload);
    void setWebsocketConnected(bool connected) { websocketConnected_ = connected; }
    void armControlPlane(uint32_t nowMs) { controlPlaneArmedMs_ = nowMs; }

private:
    static constexpr size_t MAX_NMEA_PACKET = 512;
    static constexpr size_t MAX_RTCM_PACKET = 1030;
    static constexpr size_t NMEA_QUEUE_LENGTH = 16;
    static constexpr size_t RTCM_QUEUE_LENGTH = 4;

    struct NmeaPacket
    {
        uint16_t length = 0;
        std::array<uint8_t, MAX_NMEA_PACKET> data = {};
    };

    struct DataPacket
    {
        uint16_t length = 0;
        std::array<uint8_t, MAX_RTCM_PACKET> data = {};
    };

    BackendAgent &owner_;
    bool mqttConnected_ = false;
    bool websocketConnected_ = false;
    bool controlPlaneFailOpen_ = false;
    uint32_t controlPlaneArmedMs_ = 0;
    uint32_t lastControlCheckMs_ = 0;
    uint32_t lastMqttAckMs_ = 0;
    uint32_t lastWebsocketAckMs_ = 0;
    uint32_t recoveryStartedMs_ = 0;
    int32_t lastMqttAckSequence_ = -1;
    int32_t lastWebsocketAckSequence_ = -1;
    int32_t failOpenEntrySequence_ = -1;
    QueueHandle_t nmeaQueue_ = nullptr;
    QueueHandle_t rtcmQueue_ = nullptr;
    std::unique_ptr<BackendAgentWebsocket> websocket_;

    String rawDataTopic() const;
    String commandTopic() const;
    String controlAckTopic() const;
    void loopWebsocket() const;
    void drainDataQueues();
    void setupWebsocket() const;
    void evaluateControlPlaneFailover();
    void handleControlAck(const String &source, const String &message, bool retained);
};
