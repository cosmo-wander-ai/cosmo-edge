// MQTT client utility functions — parameter validation, password generation, crypto.

#include <openssl/evp.h>

#include "network/mqtt/MqttClientInternal.h"

namespace cosmo::network::mqtt {

// Validate MQTT connection parameters.
int ValidateConnectParams(const MqttConnectOptions& opts) {
    if (opts.server_uri.empty()) {
        return static_cast<int>(MqttErrorCode::kServerUriEmpty);
    }
    if (opts.client_id.empty()) {
        return static_cast<int>(MqttErrorCode::kClientIdEmpty);
    }
    if (opts.auth_type < MqttAuthType::kMvIot || opts.auth_type > MqttAuthType::kAnonymous) {
        return static_cast<int>(MqttErrorCode::kAuthTypeInvalid);
    }
    if (opts.auth_type == MqttAuthType::kMvIot || opts.auth_type == MqttAuthType::kNormal) {
        if (opts.username.empty()) {
            return static_cast<int>(MqttErrorCode::kUsernameEmpty);
        }
        if (opts.auth_type == MqttAuthType::kNormal) {
            if (opts.password.empty()) {
                return static_cast<int>(MqttErrorCode::kPasswordEmpty);
            }
        }
        if (opts.auth_type == MqttAuthType::kMvIot) {
            if (opts.auth_key.empty()) {
                return static_cast<int>(MqttErrorCode::kAuthKeyEmpty);
            }
            if (opts.device_type.empty()) {
                return static_cast<int>(MqttErrorCode::kAuthDeviceTypeEmpty);
            }
            if (opts.device_sn.empty()) {
                return static_cast<int>(MqttErrorCode::kAuthDeviceSnEmpty);
            }
        }
    }
    return static_cast<int>(MqttErrorCode::kSuccess);
}

// Initialize Paho asynchronous connection options from user-supplied parameters.
bool InitConnectOptions(MqttConnectOptions& opts, MQTTAsync_connectOptions& conn) {
    if (opts.keep_alive_interval_s > 0) {
        conn.keepAliveInterval = opts.keep_alive_interval_s;
    }

    if (opts.auth_type == MqttAuthType::kNormal || opts.auth_type == MqttAuthType::kMvIot) {
        conn.username = opts.username.c_str();
        if (opts.auth_type == MqttAuthType::kNormal) {
            conn.password = opts.password.c_str();
        }
        if (opts.auth_type == MqttAuthType::kMvIot) {
            opts.password = GeneratePasswordByMD5(opts);
            if (opts.password.empty())
                return false;
            conn.password = opts.password.c_str();
        }
    }

    if (opts.max_inflight_msgs > 0) {
        conn.maxInflight = opts.max_inflight_msgs;
    }

    if (opts.connect_timeout_s > 0) {
        conn.connectTimeout = opts.connect_timeout_s;
    }
    return true;
}

// Generate CWAI IoT authentication password (MD5-based).
std::string GeneratePasswordByMD5(const MqttConnectOptions& opts) {
    std::string result;
    std::string temp = "aibox::" + opts.device_sn + "::cwai";
    Md5Encode(temp, result);
    return result;
}

// MD5 encoding using EVP API.
void Md5Encode(const std::string& input, std::string& output) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digest_len = 0;

    if (EVP_Digest(input.data(), input.size(), digest, &digest_len, EVP_md5(), nullptr) != 1 ||
        digest_len != 16) {
        output.clear();
        return;
    }
    constexpr char hex[] = "0123456789abcdef";
    output.resize(digest_len * 2);
    for (unsigned int i = 0; i < digest_len; ++i) {
        output[2 * i]     = hex[digest[i] >> 4];
        output[2 * i + 1] = hex[digest[i] & 15];
    }
}

}  // namespace cosmo::network::mqtt
