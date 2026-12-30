#include "functions/ota_operations.h"
#include "helper.h"
#include <HTTPClient.h>
#include <Update.h>
#include <WiFiClientSecure.h>
#include <mbedtls/x509_crt.h>
#include <array>
#include <algorithm>
#include <cstring>
#include <ctime>

namespace
{
    constexpr char OTA_GITHUB_CA_REFRESH_URL[] =
        "https://letsencrypt.org/certs/isrg-root-x2.pem";
    constexpr size_t OTA_REFRESHED_CA_BUFFER_SIZE = 2048;
    constexpr uint8_t OTA_TLS_CONNECT_MAX_ATTEMPTS = 10;

    /*
    I really think that this is not that necessary if the root CA can be downloaded
    and stored in the flash memory. And this is not safe, it's just... too... explicit
    */
    constexpr char OTA_GITHUB_CA_CERT[] = R"PEM(-----BEGIN CERTIFICATE-----
MIICGzCCAaGgAwIBAgIQQdKd0XLq7qeAwSxs6S+HUjAKBggqhkjOPQQDAzBPMQsw
CQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJuZXQgU2VjdXJpdHkgUmVzZWFyY2gg
R3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBYMjAeFw0yMDA5MDQwMDAwMDBaFw00
MDA5MTcxNjAwMDBaME8xCzAJBgNVBAYTAlVTMSkwJwYDVQQKEyBJbnRlcm5ldCBT
ZWN1cml0eSBSZXNlYXJjaCBHcm91cDEVMBMGA1UEAxMMSVNSRyBSb290IFgyMHYw
EAYHKoZIzj0CAQYFK4EEACIDYgAEzZvVn4CDCuwJSvMWSj5cz3es3mcFDR0HttwW
+1qLFNvicWDEukWVEYmO6gbf9yoWHKS5xcUy4APgHoIYOIvXRdgKam7mAHf7AlF9
ItgKbppbd9/w+kHsOdx1ymgHDB/qo0IwQDAOBgNVHQ8BAf8EBAMCAQYwDwYDVR0T
AQH/BAUwAwEB/zAdBgNVHQ4EFgQUfEKWrt5LSDv6kviejM9ti6lyN5UwCgYIKoZI
zj0EAwMDaAAwZQIwe3lORlCEwkSHRhtFcP9Ymd70/aTSVaYgLXTWNLxBo1BfASdW
tL4ndQavEi51mI38AjEAi/V3bNTIZargCyzuFJ0nN6T5U6VR5CmD1/iQMVtCnwr1
/q4AaOeMSQ+2b1tbFfLn
-----END CERTIFICATE-----
)PEM";

    constexpr char OTA_ROOT_CA_CERT[] = R"PEM(-----BEGIN CERTIFICATE-----
MIIFazCCA1OgAwIBAgIRAIIQz7DSQONZRGPgu2OCiwAwDQYJKoZIhvcNAQELBQAw
TzELMAkGA1UEBhMCVVMxKTAnBgNVBAoTIEludGVybmV0IFNlY3VyaXR5IFJlc2Vh
cmNoIEdyb3VwMRUwEwYDVQQDEwxJU1JHIFJvb3QgWDEwHhcNMTUwNjA0MTEwNDM4
WhcNMzUwNjA0MTEwNDM4WjBPMQswCQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJu
ZXQgU2VjdXJpdHkgUmVzZWFyY2ggR3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBY
MTCCAiIwDQYJKoZIhvcNAQEBBQADggIPADCCAgoCggIBAK3oJHP0FDfzm54rVygc
h77ct984kIxuPOZXoHj3dcKi/vVqbvYATyjb3miGbESTtrFj/RQSa78f0uoxmyF+
0TM8ukj13Xnfs7j/EvEhmkvBioZxaUpmZmyPfjxwv60pIgbz5MDmgK7iS4+3mX6U
A5/TR5d8mUgjU+g4rk8Kb4Mu0UlXjIB0ttov0DiNewNwIRt18jA8+o+u3dpjq+sW
T8KOEUt+zwvo/7V3LvSye0rgTBIlDHCNAymg4VMk7BPZ7hm/ELNKjD+Jo2FR3qyH
B5T0Y3HsLuJvW5iB4YlcNHlsdu87kGJ55tukmi8mxdAQ4Q7e2RCOFvu396j3x+UC
B5iPNgiV5+I3lg02dZ77DnKxHZu8A/lJBdiB3QW0KtZB6awBdpUKD9jf1b0SHzUv
KBds0pjBqAlkd25HN7rOrFleaJ1/ctaJxQZBKT5ZPt0m9STJEadao0xAH0ahmbWn
OlFuhjuefXKnEgV4We0+UXgVCwOPjdAvBbI+e0ocS3MFEvzG6uBQE3xDk3SzynTn
jh8BCNAw1FtxNrQHusEwMFxIt4I7mKZ9YIqioymCzLq9gwQbooMDQaHWBfEbwrbw
qHyGO0aoSCqI3Haadr8faqU9GY/rOPNk3sgrDQoo//fb4hVC1CLQJ13hef4Y53CI
rU7m2Ys6xt0nUW7/vGT1M0NPAgMBAAGjQjBAMA4GA1UdDwEB/wQEAwIBBjAPBgNV
HRMBAf8EBTADAQH/MB0GA1UdDgQWBBR5tFnme7bl5AFzgAiIyBpY9umbbjANBgkq
hkiG9w0BAQsFAAOCAgEAVR9YqbyyqFDQDLHYGmkgJykIrGF1XIpu+ILlaS/V9lZL
ubhzEFnTIZd+50xx+7LSYK05qAvqFyFWhfFQDlnrzuBZ6brJFe+GnY+EgPbk6ZGQ
3BebYhtF8GaV0nxvwuo77x/Py9auJ/GpsMiu/X1+mvoiBOv/2X/qkSsisRcOj/KK
NFtY2PwByVS5uCbMiogziUwthDyC3+6WVwW6LLv3xLfHTjuCvjHIInNzktHCgKQ5
ORAzI4JMPJ+GslWYHb4phowim57iaztXOoJwTdwJx4nLCgdNbOhdjsnvzqvHu7Ur
TkXWStAmzOVyyghqpZXjFaH3pO3JLF+l+/+sKAIuvtd7u+Nxe5AW0wdeRlN8NwdC
jNPElpzVmbUq4JUagEiuTDkHzsxHpFKVK7q4+63SM1N95R1NbdWhscdCb+ZAJzVc
oyi3B43njTOQ5yOf+1CceWxG1bQVs5ZufpsMljq4Ui0/1lvh+wjChP4kqKOJ2qxq
4RgqsahDYVvTH9w7jXbyLeiNdd8XM2w9U/t7y0Ff/9yi0GE44Za4rF2LN9d11TPA
mRGunUHBcnWEvgJBQl9nJEiU0Zsnvgc/ubhPgXRR4Xq37Z0j4r7g1SgEEzwxA57d
emyPxgcYxn/eR44/KJ4EBs+lVDR3veyJm+kXQ99b21/+jh5Xos1AnX5iItreGCc=
-----END CERTIFICATE-----
)PEM";

    enum class OtaCaHost
    {
        None,
        Github,
        ReleaseAssets
    };

    bool setWifiOtaRootForHost(WiFiClientSecure &client, const char *host,
                               const char *githubRootCa, const char *assetRootCa)
    {
        if (std::strcmp(host, "github.com") == 0)
        {
            client.setCACert(githubRootCa);
            return true;
        }
        if (std::strcmp(host, "release-assets.githubusercontent.com") == 0)
        {
            client.setCACert(assetRootCa);
            return true;
        }
        Serial.printf("[OTA][ERROR] Refusing unexpected firmware redirect host: %s\n", host);
        return false;
    }

    class WifiOtaClient final : public WiFiClient
    {
    public:
        using WiFiClient::connect;
        using Stream::setTimeout;
        using Print::write;

        WifiOtaClient(const char *githubRootCa, const char *assetRootCa)
            : githubRootCa_(githubRootCa), assetRootCa_(assetRootCa) {}

        bool connectionFailed() const { return connectionFailed_; }
        bool caVerificationFailed() const { return caVerificationFailed_; }
        OtaCaHost failedCaHost() const { return failedCaHost_; }

        int connect(const char *host, uint16_t port) override
        {
            return clientConnect(host, port, static_cast<int32_t>(OTA_HTTP_TIMEOUT_MS));
        }

        int connect(const char *host, uint16_t port, int32_t timeoutMs) override
        {
            return clientConnect(host, port, timeoutMs);
        }

        int connect(IPAddress ip, uint16_t port) override //NOSONAR: Must match WiFiClient's by-value virtual signature.
        {
            return clientConnect(ip, port);
        }

        int connect(IPAddress ip, uint16_t port, int32_t timeoutMs) override //NOSONAR: Must match WiFiClient's by-value virtual signature.
        {
            return clientConnect(ip, port, timeoutMs);
        }

        int setTimeout(uint32_t seconds) override
        {
            return setClientTimeout(seconds);
        }

        size_t write(uint8_t data) override { return clientWrite(data); } //NOSONAR: Must match WiFiClient's by-value virtual signature.
        size_t write(const uint8_t *buffer, size_t size) override //NOSONAR: Must match WiFiClient's by-value virtual signature.
        {
            return clientWrite(buffer, size);
        }
        int available() override { return secureClient_.available(); }
        int read() override { return secureClient_.read(); }
        int read(uint8_t *buffer, size_t size) override
        {
            return secureClient_.read(buffer, size);
        }
        int peek() override { return secureClient_.peek(); }
        void flush() override { secureClient_.flush(); }
        void stop() override { secureClient_.stop(); }
        uint8_t connected() override { return secureClient_.connected(); }

    private:
        int clientConnect(const char *host, uint16_t port, int32_t timeoutMs)
        {
            connectionFailed_ = false;
            caVerificationFailed_ = false;
            failedCaHost_ = OtaCaHost::None;
            if (!setWifiOtaRootForHost(secureClient_, host, githubRootCa_, assetRootCa_))
                return 0;

            Serial.printf("[OTA] TLS heap before %s: free=%u bytes, largest block=%u bytes.\n",
                          host, ESP.getFreeHeap(), ESP.getMaxAllocHeap());
            const int connected = secureClient_.connect(host, port, timeoutMs);
            if (!connected)
            {
                connectionFailed_ = true;
                std::array<char, 128> tlsErrorMessage{};
                const int tlsError = secureClient_.lastError(
                    tlsErrorMessage.data(), tlsErrorMessage.size());
                if (tlsError == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED)
                {
                    if (std::strcmp(host, "github.com") == 0)
                        failedCaHost_ = OtaCaHost::Github;
                    else if (std::strcmp(host, "release-assets.githubusercontent.com") == 0)
                        failedCaHost_ = OtaCaHost::ReleaseAssets;
                    caVerificationFailed_ = failedCaHost_ != OtaCaHost::None;
                }
                Serial.printf("[OTA][ERROR] HTTPS connection failed to %s:%u; TLS error=%d (%s), epoch=%lld.\n",
                              host, port, tlsError, tlsErrorMessage.data(),
                              static_cast<long long>(std::time(nullptr)));
            }
            return connected;
        }

        int clientConnect(IPAddress, uint16_t) { return 0; } //NOSONAR: Must match WiFiClient's by-value virtual signature.
        int clientConnect(IPAddress, uint16_t, int32_t) { return 0; } //NOSONAR: Must match WiFiClient's by-value virtual signature.

        int setClientTimeout(uint32_t seconds)
        {
            return secureClient_.setTimeout(seconds);
        }

        size_t clientWrite(uint8_t data) { return secureClient_.write(data); }
        size_t clientWrite(const uint8_t *buffer, size_t size)
        {
            return secureClient_.write(buffer, size);
        }

        WiFiClientSecure secureClient_;
        const char *githubRootCa_;
        const char *assetRootCa_;
        bool connectionFailed_ = false;
        bool caVerificationFailed_ = false;
        OtaCaHost failedCaHost_ = OtaCaHost::None;
    };

    class GsmNetworkClientAdapter final : public WiFiClient
    {
    public:
        using WiFiClient::connect;

        GsmNetworkClientAdapter(TinyGsmClientSecure &client, TinyGsmSecureContext &secureContext)
            : client_(client), secureContext_(secureContext) {}

        bool connectionFailed() const { return connectionFailed_; }
        OtaCaHost failedCaHost() const { return failedCaHost_; }

        int connect(IPAddress ip, uint16_t port) override //NOSONAR: Must match WiFiClient's by-value virtual signature.
        {
            return clientConnect(ip, port);
        }

        int connect(IPAddress ip, uint16_t port, int32_t timeoutMs) override //NOSONAR: Must match WiFiClient's by-value virtual signature.
        {
            return clientConnect(ip, port, timeoutMs);
        }

        int connect(const char *host, uint16_t port) override
        {
            return clientConnect(host, port, static_cast<int32_t>(connectTimeoutMs_));
        }

        int connect(const char *host, uint16_t port, int32_t timeoutMs) override
        {
            return clientConnect(host, port, timeoutMs);
        }

        int setTimeout(uint32_t seconds) override //NOSONAR: Must match WiFiClient's by-value virtual signature.
        {
            client_.setTimeout(static_cast<unsigned long>(seconds) * 1000UL);
            return 1;
        }

        size_t write(uint8_t data) override { return client_.write(data); } //NOSONAR: Must match WiFiClient's name overides
        size_t write(const uint8_t *data, size_t size) override { return client_.write(data, size); } //NOSONAR: Must match WiFiClient's name overides
        int available() override { return client_.available(); }
        int read() override { return client_.read(); }
        int read(uint8_t *buffer, size_t size) override { return client_.read(buffer, size); }
        int peek() override { return client_.peek(); }
        void flush() override { client_.flush(); }
        void stop() override { client_.stop(); }
        uint8_t connected() override { return client_.connected(); }

    private:
        int clientConnect(IPAddress ip, uint16_t port) // NOSONAR: Must match WiFiClient's by-value virtual signature.
        {
            return client_.connect(ip, port);
        }

        int clientConnect(IPAddress ip, uint16_t port, int32_t) // NOSONAR: Must match WiFiClient's by-value virtual signature.
        {
            return client_.connect(ip, port);
        }

        int clientConnect(const char *host, uint16_t port, int32_t timeoutMs)
        {
            connectionFailed_ = false;
            failedCaHost_ = OtaCaHost::None;
            if (std::strcmp(host, "github.com") == 0)
                secureContext_.setCACertName(OTA_GITHUB_CA_FILE);
            else if (std::strcmp(host, "release-assets.githubusercontent.com") == 0)
                secureContext_.setCACertName(OTA_ASSET_CA_FILE);
            else if (std::strcmp(host, "letsencrypt.org") == 0)
                secureContext_.setCACertName(OTA_ASSET_CA_FILE);
            else
            {
                Serial.printf("[OTA][ERROR] Refusing unexpected firmware redirect host: %s\n", host);
                return 0;
            }

            const int32_t effectiveTimeout = timeoutMs > 0
                ? timeoutMs
                : static_cast<int32_t>(connectTimeoutMs_);
            const int timeoutSeconds = effectiveTimeout > 0
                ? (effectiveTimeout + 999) / 1000
                : 10;
            const int connected = client_.connect(host, port, timeoutSeconds);
            if (!connected)
            {
                connectionFailed_ = true;
                if (std::strcmp(host, "github.com") == 0)
                    failedCaHost_ = OtaCaHost::Github;
                else if (std::strcmp(host, "release-assets.githubusercontent.com") == 0)
                    failedCaHost_ = OtaCaHost::ReleaseAssets;
            }
            return connected;
        }

        TinyGsmClientSecure &client_;
        TinyGsmSecureContext &secureContext_;
        uint32_t connectTimeoutMs_ = 10000;
        bool connectionFailed_ = false;
        OtaCaHost failedCaHost_ = OtaCaHost::None;
    };

    bool beginFirmwareDownload(HTTPClient &http, WiFiClient &client, const String &url,
                               int &contentLength)
    {
        http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
        http.setRedirectLimit(5);
        http.setConnectTimeout(OTA_HTTP_TIMEOUT_MS);
        http.setTimeout(OTA_HTTP_TIMEOUT_MS);
        http.setReuse(false);
        http.useHTTP10(true);
        http.setUserAgent("esp32-base-sonarfix-ota");
        http.addHeader("Accept", "application/octet-stream");
        http.addHeader("Cache-Control", "no-cache");

        if (!http.begin(client, url))
        {
            Serial.println("[OTA][ERROR] Cannot initialize HTTPS request.");
            return false;
        }
        
        if (const int responseCode = http.GET();
            responseCode != HTTP_CODE_OK)
        {
            Serial.printf("[OTA][ERROR] Firmware server returned HTTP %d.\n", responseCode);
            http.end();
            return false;
        }

        contentLength = http.getSize();
        if (contentLength <= 0)
        {
            Serial.println("[OTA][ERROR] Firmware response has no valid Content-Length.");
            http.end();
            return false;
        }

        return true;
    }

    bool downloadFirmwareStream(WiFiClient &stream, size_t contentLength)
    {
        std::array<uint8_t, OTA_BUFFER_SIZE> buffer{};
        size_t receivedTotal = 0;
        uint32_t lastDataAt = millis();
        int lastReportedPercent = -10;

        while (receivedTotal < contentLength)
        {
            const int available = stream.available();
            if (available <= 0)
            {
                if (!stream.connected())
                {
                    Serial.println("[OTA][ERROR] Connection closed before the firmware download completed.");
                    return false;
                }
                if (millis() - lastDataAt >= OTA_READ_IDLE_TIMEOUT_MS)
                {
                    Serial.println("[OTA][ERROR] Firmware download timed out.");
                    return false;
                }
                delay(1);
                continue;
            }

            const size_t requested = std::min(
                std::min(static_cast<size_t>(available), buffer.size()),
                contentLength - receivedTotal);
            const int received = stream.read(buffer.data(), requested);
            if (received <= 0)
                continue;

            const auto receivedSize = static_cast<size_t>(received);
            if (Update.write(buffer.data(), receivedSize) != receivedSize)
            {
                Serial.println("[OTA][ERROR] Flash write failed.");
                return false;
            }

            receivedTotal += receivedSize;
            lastDataAt = millis();
            const auto percent = static_cast<int>(receivedTotal * 100 / contentLength);
            if (percent >= lastReportedPercent + 10 || percent == 100)
            {
                Serial.printf("[OTA] Downloaded %d%% (%u/%u bytes).\n", percent,
                              static_cast<unsigned>(receivedTotal),
                              static_cast<unsigned>(contentLength));
                lastReportedPercent = percent;
            }
        }

        return true;
    }
    
    bool downloadAndApplyFirmwareImpl(WiFiClient &client, const String &url)
    {
        // Complete TLS before HTTPClient allocates its URL and request headers.
        if (!client.connect("github.com", 443, static_cast<int32_t>(OTA_HTTP_TIMEOUT_MS)))
        {
            Serial.println("[OTA][ERROR] Cannot establish the GitHub TLS connection.");
            return false;
        }
        client.setTimeout((OTA_HTTP_TIMEOUT_MS + 500U) / 1000U);

        HTTPClient http;
        int contentLength = 0;
        if (!beginFirmwareDownload(http, client, url, contentLength))
            return false;

        if (!Update.begin(static_cast<size_t>(contentLength), U_FLASH))
        {
            Serial.print("[OTA][ERROR] Cannot start firmware update: ");
            Update.printError(Serial);
            http.end();
            return false;
        }

        const bool downloaded = downloadFirmwareStream(
            http.getStream(), static_cast<size_t>(contentLength));

        http.end();
        if (!downloaded)
        {
            Update.abort();
            return false;
        }
        if (!Update.end())
        {
            Serial.print("[OTA][ERROR] Firmware image verification failed: ");
            Update.printError(Serial);
            return false;
        }

        Serial.println("[OTA] Firmware image staged successfully.");
        return true;
    }

    bool validateAndStoreGithubRootCa(const String &certificatePem,
                                      char *certificateBuffer, size_t bufferSize)
    {
        if (certificatePem.isEmpty()
            || certificatePem.length() >= bufferSize)
        {
            Serial.println("[OTA][ERROR] Refreshed CA has an invalid or oversized length.");
            return false;
        }

        mbedtls_x509_crt certificate;
        mbedtls_x509_crt_init(&certificate);
        const int parseResult = mbedtls_x509_crt_parse(
            &certificate,
            reinterpret_cast<const unsigned char *>(certificatePem.c_str()),
            certificatePem.length() + 1);
        std::array<char, 160> subject{};
        const int subjectLength = parseResult == 0
            ? mbedtls_x509_dn_gets(subject.data(), subject.size(), &certificate.subject)
            : parseResult;
        const bool selfIssued = parseResult == 0
            && certificate.subject_raw.p != nullptr
            && certificate.issuer_raw.p != nullptr
            && certificate.subject_raw.len == certificate.issuer_raw.len
            && std::memcmp(certificate.subject_raw.p, certificate.issuer_raw.p,
                           certificate.subject_raw.len) == 0;
        const bool expectedCa = subjectLength > 0
            && std::strstr(subject.data(), "CN=ISRG Root X2") != nullptr
            && certificate.ca_istrue
            && certificate.next == nullptr;
        uint32_t verificationFlags = 0;
        const int verifyResult = parseResult == 0 && selfIssued && expectedCa
            ? mbedtls_x509_crt_verify(
                  &certificate, &certificate, nullptr, nullptr,
                  &verificationFlags, nullptr, nullptr)
            : MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
        mbedtls_x509_crt_free(&certificate);

        if (parseResult != 0 || !selfIssued || !expectedCa || verifyResult != 0)
        {
            Serial.printf("[OTA][ERROR] Refusing untrusted refreshed CA (parse=%d, verify=%d, flags=0x%08lx).\n",
                          parseResult, verifyResult,
                          static_cast<unsigned long>(verificationFlags));
            return false;
        }

        std::memcpy(certificateBuffer, certificatePem.c_str(), certificatePem.length() + 1);
        Serial.println("[OTA] Refreshed and validated the official ISRG Root X2 CA.");
        return true;
    }

    bool fetchGithubRootCa(WiFiClient &trustedClient,
                           char *certificateBuffer, size_t bufferSize)
    {
        HTTPClient http;
        http.setConnectTimeout(OTA_HTTP_TIMEOUT_MS);
        http.setTimeout(OTA_HTTP_TIMEOUT_MS);
        http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
        if (!http.begin(trustedClient, OTA_GITHUB_CA_REFRESH_URL))
        {
            Serial.println("[OTA][ERROR] Cannot initialize the trusted CA refresh request.");
            return false;
        }

        
        if (const int responseCode = http.GET();
            responseCode != HTTP_CODE_OK)
        {
            Serial.printf("[OTA][ERROR] Trusted CA server returned HTTP %d.\n", responseCode);
            http.end();
            return false;
        }

        const int contentLength = http.getSize();
        if (contentLength <= 0 || static_cast<size_t>(contentLength) >= bufferSize)
        {
            Serial.println("[OTA][ERROR] Refreshed CA has an invalid or oversized Content-Length.");
            http.end();
            return false;
        }

        const String certificatePem = http.getString();
        http.end();
        if (certificatePem.length() != static_cast<size_t>(contentLength))
        {
            Serial.println("[OTA][ERROR] Refreshed CA download was incomplete.");
            return false;
        }

        return validateAndStoreGithubRootCa(certificatePem, certificateBuffer, bufferSize);
    }

    bool refreshGithubRootCa(char *certificateBuffer, size_t bufferSize)
    {
        WiFiClientSecure trustedClient;
        trustedClient.setCACert(OTA_ROOT_CA_CERT);
        return fetchGithubRootCa(trustedClient, certificateBuffer, bufferSize);
    }

    bool refreshGithubRootCaForModem(GsmNetworkClientAdapter &client,
                                     const char *certificateName,
                                     char *certificateBuffer, size_t bufferSize)
    {
        if (!fetchGithubRootCa(client, certificateBuffer, bufferSize))
            return false;

        
        if (const size_t certificateLength = std::strlen(certificateBuffer); //NOSONAR: Safe
            !getModem().loadCertificate(
                certificateName, certificateBuffer,
                static_cast<uint16_t>(certificateLength)))
        {
            Serial.println("[OTA][ERROR] Cannot provision refreshed GitHub CA to SIM7600.");
            return false;
        }
        return true;
    }

    bool updateOverWifi(const String &url)
    {
        if (WiFiClass::status() != WL_CONNECTED)
        {
            Serial.println("[OTA][ERROR] Wi-Fi is not connected.");
            return false;
        }

        constexpr time_t OTA_MIN_VALID_EPOCH = 1730000000;
        if (std::time(nullptr) < OTA_MIN_VALID_EPOCH)
        {
            configTime(0, 0, "pool.ntp.org", "time.google.com");
            const uint32_t syncStartedAt = millis();
            while (std::time(nullptr) < OTA_MIN_VALID_EPOCH
                   && millis() - syncStartedAt < 15000)
                delay(250);
        }
        if (std::time(nullptr) < OTA_MIN_VALID_EPOCH)
        {
            Serial.println("[OTA][ERROR] System clock is not synchronized; HTTPS certificate validation requires valid time.");
            return false;
        }

        std::array<char, OTA_REFRESHED_CA_BUFFER_SIZE> refreshedRootCa{};
        const char *githubRootCa = OTA_GITHUB_CA_CERT;
        const char *assetRootCa = OTA_ROOT_CA_CERT;
        for (uint8_t attempt = 1; attempt <= OTA_TLS_CONNECT_MAX_ATTEMPTS; ++attempt)
        {
            WifiOtaClient client(githubRootCa, assetRootCa);
            if (downloadAndApplyFirmwareImpl(client, url))
                return true;
            if (!client.connectionFailed())
                return false;

            if (attempt == OTA_TLS_CONNECT_MAX_ATTEMPTS)
            {
                Serial.printf("[OTA][ERROR] HTTPS connection failed after %u attempts; cancelling OTA.\n",
                              OTA_TLS_CONNECT_MAX_ATTEMPTS);
                return false;
            }

            const OtaCaHost failedCaHost = client.failedCaHost();
            if (client.caVerificationFailed())
            {
                Serial.printf("[OTA] HTTPS CA verification failed on attempt %u/%u; refreshing its trusted CA.\n",
                              attempt, OTA_TLS_CONNECT_MAX_ATTEMPTS);
                if (!refreshGithubRootCa(refreshedRootCa.data(), refreshedRootCa.size()))
                    Serial.println("[OTA][WARN] CA refresh failed; retrying with the currently configured CA.");
                else if (failedCaHost == OtaCaHost::Github)
                    githubRootCa = refreshedRootCa.data();
                else
                    assetRootCa = refreshedRootCa.data();
            }
            else
            {
                Serial.printf("[OTA][WARN] HTTPS connection failed on attempt %u/%u; retrying.\n",
                              attempt, OTA_TLS_CONNECT_MAX_ATTEMPTS);
            }

            delay(500);
        }
        return false;
    }

    bool updateOverGsm(const String &url)
    {
        if (!getModem().isGprsConnected())
        {
            Serial.println("[OTA][ERROR] 4G data connection is not active.");
            return false;
        }

        TinyGsmSecureContext secureContext(
            getModem(), OTA_GSM_SSL_CONTEXT, SSLAuthMode::CA_VALIDATION,
            SSLVersion::TLS1_2, OTA_GITHUB_CA_FILE);
        static_assert(sizeof(OTA_ROOT_CA_CERT) - 1 <= UINT16_MAX,
                      "SIM7600 OTA root CA certificate is too large");
        if (!getModem().loadCertificate(
                OTA_GITHUB_CA_FILE, OTA_ROOT_CA_CERT,
                static_cast<uint16_t>(sizeof(OTA_ROOT_CA_CERT) - 1))
            || !getModem().loadCertificate(
                OTA_ASSET_CA_FILE, OTA_ROOT_CA_CERT,
                static_cast<uint16_t>(sizeof(OTA_ROOT_CA_CERT) - 1)))
        {
            Serial.println("[OTA][ERROR] Cannot provision trusted CA certificates to SIM7600.");
            return false;
        }

        std::array<char, OTA_REFRESHED_CA_BUFFER_SIZE> refreshedRootCa{};
        TinyGsmClientSecure modemClient(getModem(), 0, OTA_GSM_SSL_CONTEXT);
        GsmNetworkClientAdapter client(modemClient, secureContext);
        for (uint8_t attempt = 1; attempt <= OTA_TLS_CONNECT_MAX_ATTEMPTS; ++attempt)
        {
            if (downloadAndApplyFirmwareImpl(client, url))
                return true;
            if (!client.connectionFailed())
                return false;

            if (attempt == OTA_TLS_CONNECT_MAX_ATTEMPTS)
            {
                Serial.printf("[OTA][ERROR] HTTPS connection failed after %u attempts; cancelling OTA.\n",
                              OTA_TLS_CONNECT_MAX_ATTEMPTS);
                return false;
            }

            if (const OtaCaHost failedCaHost = client.failedCaHost();
                failedCaHost != OtaCaHost::None)
            {
                Serial.printf("[OTA] HTTPS connection to a GitHub host failed on attempt %u/%u; refreshing its trusted CA.\n",
                              attempt, OTA_TLS_CONNECT_MAX_ATTEMPTS);
                const char *certificateName = failedCaHost == OtaCaHost::Github
                    ? OTA_GITHUB_CA_FILE
                    : OTA_ASSET_CA_FILE;
                if (!refreshGithubRootCaForModem(
                        client, certificateName,
                        refreshedRootCa.data(), refreshedRootCa.size()))
                    Serial.println("[OTA][WARN] CA refresh failed; retrying with the currently configured CA.");
            }
            else
            {
                Serial.printf("[OTA][WARN] HTTPS connection failed on attempt %u/%u; retrying.\n",
                              attempt, OTA_TLS_CONNECT_MAX_ATTEMPTS);
            }
            delay(500);
        }
        return false;
    }
}

namespace ota_operations
{
    bool buildFirmwareUrl(const String &version, String &url)
    {
        url = "";
        const char *requestedVersion = version.c_str();
        const size_t length = std::strlen(requestedVersion); // NOSONAR: This is safe
        if (length == 0 || version == "latest")
        {
            url = OTA_RELEASE_URL;
            return url.concat("latest/download") && url.concat(OTA_FIRMWARE_FILE);
        }

        if (const char *tag = requestedVersion[0] == 'v' ? requestedVersion + 1 : requestedVersion;
            *tag < '0' || *tag > '9' || length > 32 || tag[0] == '\0')
            return false;
        for (const char *character = requestedVersion; *character; ++character)
        {
            const bool valid = (*character >= '0' && *character <= '9')
                || (*character >= 'a' && *character <= 'z')
                || (*character >= 'A' && *character <= 'Z')
                || *character == '.' || *character == '-' || *character == '_';
            if (!valid)
                return false;
        }

        url = OTA_RELEASE_URL;
        if (!url.concat("download/"))
            return false;
        if (requestedVersion[0] != 'v' && !url.concat('v'))
            return false;
        if (!url.concat(version.c_str()) || !url.concat(OTA_FIRMWARE_FILE))
        {
            url = "";
            return false;
        }
        return true;
    }

    bool updateFirmware(const String &version, bool networkMutexHeld)
    {
        String url;
        if (!buildFirmwareUrl(version, url))
        {
            Serial.println("[OTA][ERROR] Invalid release version; use a version like 1.1.1 or v1.1.1.");
            return false;
        }

        SemaphoreHandle_t mutex = tcpStreamMutex();
        if (mutex == nullptr)
        {
            Serial.println("[OTA][ERROR] Network mutex is unavailable.");
            return false;
        }
        bool acquiredMutex = false;
        if (!networkMutexHeld)
        {
            if (xSemaphoreTake(mutex, pdMS_TO_TICKS(MUTEX_TIMEOUT_MS)) != pdTRUE)
            {
                Serial.println("[OTA][ERROR] Cannot acquire the network mutex.");
                return false;
            }
            acquiredMutex = true;
        }

        Serial.printf("[OTA] Downloading firmware from %s\n", url.c_str());
        const bool success = isWifiConnection()
            ? updateOverWifi(url)
            : isGsmConnection() && updateOverGsm(url);

        if (acquiredMutex)
            xSemaphoreGive(mutex);
        return success;
    }
}
