#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include "functions/backend/Backend_Agent_Types.h"
#include "functions/gnss/gnss_cmd_builder.h"

class BackendAgent;

struct BackendAgentCommandState
{
    String lastCommandResult = "{}";
    String nvsInventory;
    uint32_t nvsInventoryMs = 0;
    String gnssVerification;
    uint32_t gnssVerificationMs = 0;
};

class BackendAgentCommandHandler
{
public:
    explicit BackendAgentCommandHandler(BackendAgent &owner);
    void handleCommand(const String &source, const String &message);

private:
    BackendAgent &owner_;

    void recordCommandResult(const String &command, const String &source,
                             const String &status, const String &detail,
                             const String &commandId);
    void publishConfigState(const char *kind) const;
    bool applyServiceStreamCommand(JsonObject payload, String &error);
    bool applyLockCommand(JsonObjectConst payload, String &error);
    bool executeRawCommands(JsonArray commands, String &error,
                            const String &sensorType = String());
    bool executeLicenseCommand(JsonObject payload, String &error, String &detail,
                               bool &restartAfterCommand);
    bool executeServiceConfigCommand(JsonObject payload, String &error, String &detail);
    bool executeRawCommand(JsonDocument &doc, JsonObject payload,
                           String &error, String &detail);
    bool prepareRawBaseConfig(JsonObject config, GnssCmdBuilder::GnssSensorType chip,
                              bool fixedBase, BackendAgentTypes::StartupPosition &expected,
                              String &updatedConfig, String &error);
    bool saveNearestAutoBaseConfig(JsonObject payload, bool pending, String &error);
    bool executeAutoBaseCommand(JsonObject payload, String &error, String &detail);
    bool executeReferenceCheckCommand(JsonObject payload, String &error, String &detail);
    bool executeProvinceCommand(JsonObject payload, String &error, String &detail) const;
    bool executeBasicCommand(const String &command, JsonObject payload,
                             String &error, String &detail);
    bool executeStreamCommand(JsonObject payload, String &error, String &detail);
    bool executeBaseStatusCommand(String &error, String &detail);
    bool executeStopWorkflowCommand(String &error, String &detail);
    bool executeVerifyGnssCommand(JsonObject payload, const String &commandId,
                                  String &error, String &detail);
    bool executeStorageStatus(JsonObject payload, const String &commandId, String &error);
    bool executeNvsCleanup(JsonObject payload, String &error, String &detail);
    void finishCommand(const String &source, const String &command,
                       const String &commandId, bool success,
                       const String &error, const String &detail,
                       bool restartAfterCommand);
    void executeCommand(const String &source, const String &command,
                        const String &commandId, JsonDocument &doc,
                        JsonObject payload);

    friend class BackendAgent;
};
