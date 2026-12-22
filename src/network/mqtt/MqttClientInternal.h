// Internal declarations shared between CMvMQTTClient.cc, MvMQTTClientCallback.cc,
// and MvMQTTClientUtil.cc. Not part of the public API.
#pragma once

#include <MQTTAsync.h>

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <string>

#include "network/mqtt/MqttClient.h"
#include "network/mqtt/MqttTypes.h"
#include "util/Log.h"

namespace cosmo::network::mqtt {

// Constants
inline constexpr int kTimeoutZero    = 0;
inline constexpr int kTimeoutDefault = 5000;
inline constexpr int kMd5SaltRange   = 1000;

// Utility function declarations
int ValidateConnectParams(const MqttConnectOptions& opts);
bool InitConnectOptions(MqttConnectOptions& opts, MQTTAsync_connectOptions& conn);
std::string GeneratePasswordByMD5(const MqttConnectOptions& opts);
void Md5Encode(const std::string& input, std::string& output);

}  // namespace cosmo::network::mqtt
