"""Verify OTA version URL construction and ATG ESP UPDT command behavior."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
ota_source = (root / "src/functions/ota_operations.cpp").read_text(encoding="utf-8")
command_source = (root / "src/functions/backend/cmd_handler.cpp").read_text(encoding="utf-8")
shim = (root / "test/host/Arduino.h").read_text(encoding="utf-8").replace("#pragma once", "")
shim = shim.replace("    bool isEmpty()", "    size_t length() const { return size(); }\n    bool isEmpty()")


def extract_function(source: str, signature: str) -> str:
    start = source.index(signature)
    body_start = source.index("{", start)
    depth = 0
    for index in range(body_start, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[start:index + 1]
    raise AssertionError(f"Unclosed function: {signature}")


builder = extract_function(ota_source, "bool buildFirmwareUrl(")
update_command = extract_function(command_source, "cmd_action_t handleEspUpdateCommand(")
shim = shim.replace("struct HostSerial", "struct HostSerial")
harness = r'''
#include "Arduino.h"
#include <cassert>
#include <cstring>
#include <vector>
enum class cmd_action_t { CMD_ACTION_NONE, CMD_ACTION_ESP_RESTART };
constexpr char OTA_RELEASE_URL[] =
    "https://github.com/long-in-aitogy/esp32-base-sonarfix/releases/";
constexpr char OTA_FIRMWARE_FILE[] = "/firmware.bin";
String requestedVersion;
bool updateSucceeds = true;
bool requestedNetworkMutexHeld = false;
namespace ota_operations {
bool updateFirmware(const String &version, bool networkMutexHeld) {
    requestedVersion = version;
    requestedNetworkMutexHeld = networkMutexHeld;
    return updateSucceeds;
}
}
'''
checks = r'''
int main() {
    using A = cmd_action_t;
    String url;
    assert(ota_operations::buildFirmwareUrl("", url));
    assert(url == "https://github.com/long-in-aitogy/esp32-base-sonarfix/releases/latest/download/firmware.bin");
    assert(ota_operations::buildFirmwareUrl("latest", url));
    assert(url == "https://github.com/long-in-aitogy/esp32-base-sonarfix/releases/latest/download/firmware.bin");
    assert(ota_operations::buildFirmwareUrl("1.1.1", url));
    assert(url == "https://github.com/long-in-aitogy/esp32-base-sonarfix/releases/download/v1.1.1/firmware.bin");
    assert(ota_operations::buildFirmwareUrl("v1.1.1", url));
    assert(url == "https://github.com/long-in-aitogy/esp32-base-sonarfix/releases/download/v1.1.1/firmware.bin");
    assert(!ota_operations::buildFirmwareUrl("v1.1/1", url));
    assert(url.isEmpty());

    assert(handleEspUpdateCommand({"UPDT"}, true) == A::CMD_ACTION_ESP_RESTART);
    assert(requestedVersion.isEmpty() && requestedNetworkMutexHeld);
    assert(handleEspUpdateCommand({"UPDT", "1.1.1"}, false) == A::CMD_ACTION_ESP_RESTART);
    assert(requestedVersion == "1.1.1" && !requestedNetworkMutexHeld);
    updateSucceeds = false;
    assert(handleEspUpdateCommand({"UPDT", "v1.1.1"}, false) == A::CMD_ACTION_NONE);
    assert(handleEspUpdateCommand({"UPDT", "v1.1.1", "extra"}, false) == A::CMD_ACTION_NONE);
    assert(handleEspUpdateCommand({"RESTART"}, false) == A::CMD_ACTION_NONE);
}
'''

with tempfile.TemporaryDirectory(prefix="ota-command-") as directory:
    path = Path(directory)
    (path / "Arduino.h").write_text("#pragma once\n" + shim, encoding="utf-8")
    (path / "check.cpp").write_text(
        harness + "namespace ota_operations {\n" + builder + "\n}\n" + update_command + checks,
        encoding="utf-8",
    )
    subprocess.run(
        [
            "c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
            "-I" + str(path), str(path / "check.cpp"), "-o", str(path / "check"),
        ],
        check=True,
    )
    subprocess.run([str(path / "check")], check=True)
print("PASS: OTA command versions, latest URL, invalid tags and failure handling")
