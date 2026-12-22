// MQTT transport and synchronous business-acknowledgment API.
#include <limits>
#include <list>
#include <optional>

#include "network/mqtt/MqttClientInternal.h"
#include "nlohmann/json.hpp"

using nlohmann::json;

namespace cosmo::network::mqtt {
namespace {
    using namespace std::chrono_literals;
    // Paho's synchronous SUBACK/UNSUBACK command timeout was ten seconds.
    constexpr auto kCommandTimeout = 10s;

    struct CommandReply {
        std::mutex mutex;
        std::condition_variable changed;
        std::optional<int> result;

        void Complete(int code) {
            std::lock_guard<std::mutex> lock(mutex);
            result = code;
            changed.notify_one();
        }
        bool Done() {
            std::lock_guard<std::mutex> lock(mutex);
            return result.has_value();
        }
    };
}  // namespace

struct CMvMQTTClient::Transport {
    MQTTAsync handle{nullptr};
    // A timed-out command can still receive a Paho callback. Its context lives until completion or destroy.
    std::list<CommandReply> replies;

    ~Transport() {
        if (handle)
            MQTTAsync_destroy(&handle);
    }

    template <typename Options, typename Submit>
    int Run(Options& options, std::chrono::milliseconds timeout, Submit submit) {
        replies.remove_if([](CommandReply& reply) { return reply.Done(); });
        auto reply        = replies.emplace(replies.end());
        options.context   = &*reply;
        options.onSuccess = [](void* context, MQTTAsync_successData*) {
            static_cast<CommandReply*>(context)->Complete(MQTTASYNC_SUCCESS);
        };
        options.onFailure = [](void* context, MQTTAsync_failureData* data) {
            static_cast<CommandReply*>(context)->Complete(data && data->code ? data->code
                                                                             : MQTTASYNC_FAILURE);
        };
        int result = submit(&options);
        if (result == MQTTASYNC_SUCCESS) {
            std::unique_lock<std::mutex> lock(reply->mutex);
            if (!reply->changed.wait_for(lock, timeout, [&] { return reply->result.has_value(); }))
                return MQTTASYNC_FAILURE;
            result = *reply->result;
        }
        replies.erase(reply);
        return result;
    }
};

CMvMQTTClient::CMvMQTTClient(const std::string& sync_prefix) : sync_prefix_(sync_prefix) {}

CMvMQTTClient::~CMvMQTTClient() {
    MQTTClientDestroy();
    {
        std::lock_guard<std::mutex> lock(receive_mutex_);
        terminating_ = true;
    }
    receive_cv_.notify_all();
    if (receiver_.joinable())
        receiver_.join();
}

int CMvMQTTClient::MQTTClientCreate(const MqttConnectOptions& opts) {
    std::lock_guard<std::mutex> lock(handle_mutex_);
    CloseLocked(0);
    int result = ValidateConnectParams(opts);
    if (result != MQTTASYNC_SUCCESS)
        return result;

    MqttConnectOptions credentials      = opts;
    MQTTAsync_connectOptions connection = MQTTAsync_connectOptions_initializer;
    MQTTAsync_SSLOptions tls            = MQTTAsync_SSLOptions_initializer;
    connection.ssl                      = &tls;
    connection.maxInflight              = 10;
    if (!InitConnectOptions(credentials, connection))
        return MQTTASYNC_FAILURE;

    if (!receiver_.joinable())
        receiver_ = std::thread(&CMvMQTTClient::ReceiveLoop, this);
    auto next = std::make_unique<Transport>();
    result    = MQTTAsync_create(&next->handle, opts.server_uri.c_str(), opts.client_id.c_str(),
                                 MQTTCLIENT_PERSISTENCE_NONE, nullptr);
    if (result == MQTTASYNC_SUCCESS)
        result = InstallReceiveCallbacks(next->handle);
    if (result != MQTTASYNC_SUCCESS)
        return result;

    transport_ = std::move(next);
    {
        std::lock_guard<std::mutex> events(receive_mutex_);
        receive_enabled_ = true;
    }
    result =
        transport_->Run(connection, std::chrono::seconds(connection.connectTimeout),
                        [this](auto* options) { return MQTTAsync_connect(transport_->handle, options); });
    if (result != MQTTASYNC_SUCCESS) {
        CloseLocked(0);
        LOG_WARN("MQTT connection failed: {}", result);
    }
    return result;
}

int CMvMQTTClient::MQTTClientSetCallbacks(void* user_context, MessageArrivedCallback on_message,
                                          ConnectionLostCallback on_connect_lost,
                                          ReconnectSuccessCallback on_reconnect) {
    std::lock_guard<std::mutex> lock(mutex_);
    user_context_    = user_context;
    on_message_      = std::move(on_message);
    on_connect_lost_ = std::move(on_connect_lost);
    on_reconnect_    = std::move(on_reconnect);
    return static_cast<int>(MqttErrorCode::kSuccess);
}

int CMvMQTTClient::MQTTClientSubscribe(const std::string& topic, int qos) {
    std::lock_guard<std::mutex> lock(handle_mutex_);
    if (!transport_)
        return static_cast<int>(MqttErrorCode::kClientNotCreated);
    MQTTAsync_responseOptions options = MQTTAsync_responseOptions_initializer;
    return transport_->Run(options, kCommandTimeout, [&](auto* reply) {
        return MQTTAsync_subscribe(transport_->handle, topic.c_str(), qos, reply);
    });
}

int CMvMQTTClient::MQTTClientUnSubscribe(const std::string& topic) {
    std::lock_guard<std::mutex> lock(handle_mutex_);
    if (!transport_)
        return static_cast<int>(MqttErrorCode::kClientNotCreated);
    MQTTAsync_responseOptions options = MQTTAsync_responseOptions_initializer;
    return transport_->Run(options, kCommandTimeout, [&](auto* reply) {
        return MQTTAsync_unsubscribe(transport_->handle, topic.c_str(), reply);
    });
}

std::string CMvMQTTClient::PrepareSyncPublish(const MqttMessage& msg) {
    std::string request_id;

    try {
        auto j     = json::parse(msg.payload);
        request_id = j.at("head").at("requestId").get<std::string>();
    } catch (const nlohmann::detail::exception& e) {
        LOG_WARN("[pub] parsing JSON failed, catch: {}", e.what());
    }

    if (!request_id.empty()) {
        SyncPubResult entry;
        entry.sync_state = static_cast<int>(SyncPubState::kSent);
        entry.request_id = request_id;

        std::unique_lock<std::mutex> lock(sync_mutex_);
        auto [it, inserted] = sync_results_.emplace(request_id, std::move(entry));
        if (!inserted) {
            LOG_ERRO("[pub] Already existing requestId: [{}]", request_id);
            request_id.clear();
        }
    }
    return request_id;
}

int CMvMQTTClient::WaitForAck(const std::string& request_id, int ack_timeout_ms, SyncPubResult* sync_result) {
    int ret = MQTTASYNC_SUCCESS;
    std::unique_lock<std::mutex> lock(sync_mutex_);

    auto completed = [&] {
        const auto it = sync_results_.find(request_id);
        return it != sync_results_.end() && it->second.sync_state != static_cast<int>(SyncPubState::kSent);
    };

    LOG_INFO("[pub] Wait ACK for requestId: [{}]", request_id);
    const bool ready = sync_cv_.wait_for(lock, std::chrono::milliseconds(ack_timeout_ms), completed);
    auto entry       = sync_results_.find(request_id);
    if (entry != sync_results_.end()) {
        *sync_result = std::move(entry->second);
        sync_results_.erase(entry);
    }
    if (ready) {
        if (sync_result->sync_state == static_cast<int>(SyncPubState::kError))
            ret = static_cast<int>(MqttErrorCode::kOffline);
    } else {
        LOG_ERRO("[pub] Wait ACK timeout, requestId: [{}]", request_id);
        ret = static_cast<int>(MqttErrorCode::kWaitAckTimeout);
    }

    return ret;
}

int CMvMQTTClient::MQTTClientPublish(const MqttMessage& msg, int ack_timeout_ms, SyncPubResult* sync_result) {
    std::string request_id;
    {
        std::lock_guard<std::mutex> lock(handle_mutex_);
        if (!transport_)
            return static_cast<int>(MqttErrorCode::kClientNotCreated);
        if (!IsConnectedLocked())
            return static_cast<int>(MqttErrorCode::kOffline);
        if (msg.payload.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
            return MQTTASYNC_FAILURE;
        if (sync_result && ack_timeout_ms > 0)
            request_id = PrepareSyncPublish(msg);
        // MQTTAsync copies the outgoing bytes into its command. A QoS acknowledgment does not
        // satisfy the business-level wait, which is resolved only by the incoming correlated message.
        const int result =
            MQTTAsync_send(transport_->handle, msg.topic.c_str(), static_cast<int>(msg.payload.size()),
                           msg.payload.data(), msg.qos, 0, nullptr);
        if (result != MQTTASYNC_SUCCESS) {
            if (!request_id.empty()) {
                std::lock_guard<std::mutex> sync_lock(sync_mutex_);
                sync_results_.erase(request_id);
            }
            return result;
        }
    }
    return request_id.empty() ? MQTTASYNC_SUCCESS : WaitForAck(request_id, ack_timeout_ms, sync_result);
}

void CMvMQTTClient::CancelPendingAcks() {
    std::lock_guard<std::mutex> lock(sync_mutex_);
    for (auto& item : sync_results_) {
        if (item.second.sync_state == static_cast<int>(SyncPubState::kSent))
            item.second.sync_state = static_cast<int>(SyncPubState::kError);
    }
    sync_cv_.notify_all();
}

int CMvMQTTClient::CloseLocked(int timeout_ms) {
    {
        std::lock_guard<std::mutex> lock(receive_mutex_);
        receive_enabled_ = false;
        received_.clear();
        loss_pending_ = false;
    }
    CancelPendingAcks();
    int result = MQTTASYNC_SUCCESS;
    if (transport_ && timeout_ms > 0 && IsConnectedLocked()) {
        MQTTAsync_disconnectOptions options = MQTTAsync_disconnectOptions_initializer;
        options.timeout                     = timeout_ms;
        result =
            transport_->Run(options, std::chrono::milliseconds(timeout_ms) + kCommandTimeout,
                            [this](auto* reply) { return MQTTAsync_disconnect(transport_->handle, reply); });
    }
    transport_.reset();
    return result;
}

int CMvMQTTClient::MQTTClientDestroy(int timeout_ms) {
    std::unique_lock<std::mutex> handle_lock(handle_mutex_);
    const int result = CloseLocked(timeout_ms);
    std::unique_lock<std::mutex> lock(receive_mutex_);
    const auto outstanding = dispatch_started_;
    const bool in_callback = receiver_.get_id() == std::this_thread::get_id();
    handle_lock.unlock();
    if (!in_callback)
        receive_cv_.wait(lock, [&] { return dispatch_finished_ >= outstanding; });
    return result;
}

bool CMvMQTTClient::MQTTClientIsConnected() {
    std::lock_guard<std::mutex> lock(handle_mutex_);
    return IsConnectedLocked();
}

bool CMvMQTTClient::IsConnectedLocked() const {
    return transport_ && MQTTAsync_isConnected(transport_->handle) != 0;
}

void CMvMQTTClient::InvokeMessageCallback(MessageArrived& msg) {
    void* ctx = nullptr;
    MessageArrivedCallback cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cb  = on_message_;
        ctx = user_context_;
    }
    if (cb) {
        cb(std::move(msg), ctx);
    } else {
        LOG_INFO("{}", "[invoke] Message arrived callback is nullptr");
    }
}

void CMvMQTTClient::InvokeConnectionLostCallback() {
    void* ctx = nullptr;
    ConnectionLostCallback cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cb  = on_connect_lost_;
        ctx = user_context_;
    }
    if (cb) {
        cb(ctx);
    } else {
        LOG_INFO("{}", "[invoke] Connect lost callback is nullptr");
    }
}

void CMvMQTTClient::InvokeReconnectCallback() {
    void* ctx = nullptr;
    ReconnectSuccessCallback cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cb  = on_reconnect_;
        ctx = user_context_;
    }
    if (cb) {
        cb(ctx);
    } else {
        LOG_INFO("{}", "[invoke] Reconnect success callback is nullptr");
    }
}

bool CMvMQTTClient::UpdateSyncResult(const SyncPubResult& result) {
    bool found = false;
    {
        std::unique_lock<std::mutex> lock(sync_mutex_);
        auto it = sync_results_.find(result.request_id);
        if (it != sync_results_.end() && it->second.sync_state == static_cast<int>(SyncPubState::kSent)) {
            it->second.payload = result.payload;
            it->second.topic   = result.topic;
            it->second.qos     = result.qos;
            it->second.sync_state |= result.sync_state;
            found = true;
        }
    }
    if (found) {
        LOG_INFO("[update] Notify requestId: [{}], state: [{}]", result.request_id, result.sync_state);
        sync_cv_.notify_all();
    }
    return found;
}

const std::string& CMvMQTTClient::GetSyncRequestIdPrefix() const {
    return sync_prefix_;
}

}  // namespace cosmo::network::mqtt
