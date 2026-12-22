// Paho owns the network threads. Copy incoming data before acknowledging delivery and
// invoke application callbacks on our worker so they can safely call client operations.
#include "network/mqtt/MqttClientInternal.h"
#include "nlohmann/json.hpp"

namespace cosmo::network::mqtt {

int CMvMQTTClient::InstallReceiveCallbacks(void* handle) {
    return MQTTAsync_setCallbacks(
        handle, this, [](void* context, char*) { static_cast<CMvMQTTClient*>(context)->ConnectionLost(); },
        [](void* context, char* topic, int length, MQTTAsync_message* packet) -> int {
            try {
                MessageArrived message;
                if (length > 0)
                    message.topic.assign(topic, static_cast<size_t>(length));
                else
                    message.topic.assign(topic);
                if (packet->payloadlen > 0)
                    message.payload.assign(static_cast<const char*>(packet->payload),
                                           static_cast<size_t>(packet->payloadlen));
                message.qos = packet->qos;
                static_cast<CMvMQTTClient*>(context)->QueueReceived(std::move(message));
            } catch (...) {
                // Returning zero leaves both buffers with Paho for redelivery.
                return 0;
            }
            MQTTAsync_freeMessage(&packet);
            MQTTAsync_free(topic);
            return 1;
        },
        nullptr);
}

void CMvMQTTClient::ConnectionLost() {
    std::lock_guard<std::mutex> lock(receive_mutex_);
    if (!receive_enabled_)
        return;
    receive_enabled_ = false;
    loss_pending_    = true;
    CancelPendingAcks();
    receive_cv_.notify_all();
}

void CMvMQTTClient::QueueReceived(MessageArrived&& message) {
    std::lock_guard<std::mutex> lock(receive_mutex_);
    if (!receive_enabled_)
        return;

    // Complete replies on receipt, even if a business callback is waiting for its own publish.
    const auto parsed = nlohmann::json::parse(message.payload, nullptr, false);
    if (parsed.is_object()) {
        auto head = parsed.find("head");
        if (head != parsed.end() && head->is_object()) {
            auto id = head->find("requestId");
            if (id != head->end() && id->is_string()) {
                const auto& request_id = id->get_ref<const std::string&>();
                if (!request_id.empty() && request_id.compare(0, sync_prefix_.size(), sync_prefix_) == 0) {
                    SyncPubResult ack;
                    ack.request_id = request_id;
                    ack.sync_state = static_cast<int>(SyncPubState::kAcked);
                    ack.qos        = message.qos;
                    ack.payload    = message.payload;
                    ack.topic      = message.topic;
                    if (UpdateSyncResult(ack))
                        return;
                }
            }
        }
    }
    received_.push_back(std::move(message));
    receive_cv_.notify_one();
}

void CMvMQTTClient::ReceiveLoop() {
    std::unique_lock<std::mutex> lock(receive_mutex_);
    for (;;) {
        receive_cv_.wait(lock, [this] { return terminating_ || !received_.empty() || loss_pending_; });
        if (terminating_)
            return;
        const bool lost = received_.empty();
        MessageArrived message;
        if (lost) {
            loss_pending_ = false;
        } else {
            message = std::move(received_.front());
            received_.pop_front();
        }
        ++dispatch_started_;
        lock.unlock();
        try {
            if (lost) {
                InvokeConnectionLostCallback();
                InvokeReconnectCallback();
            } else {
                InvokeMessageCallback(message);
            }
        } catch (const std::exception& e) {
            LOG_ERRO("MQTT callback failed: {}", e.what());
        } catch (...) {
            LOG_ERRO("{}", "MQTT callback failed");
        }
        lock.lock();
        ++dispatch_finished_;
        receive_cv_.notify_all();
    }
}

}  // namespace cosmo::network::mqtt
