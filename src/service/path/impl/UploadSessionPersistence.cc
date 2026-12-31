#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <filesystem>
#include <limits>
#include <new>
#include <stdexcept>
#include <system_error>
#include <utility>

#include "nlohmann/json.hpp"
#include "service/path/impl/UploadStagingInternal.h"
#include "service/path/impl/UploadStagingServiceImpl.h"
#include "util/Log.h"

namespace fs = std::filesystem;

namespace cosmo::service {
using namespace upload_detail;

namespace {
    constexpr std::uint32_t kManifestVersion = 1;

    std::uint64_t ManifestSizeLimit(const UploadStagingConfig& config) {
        constexpr auto max_value         = std::numeric_limits<std::uint64_t>::max();
        constexpr std::uint64_t overhead = 64 * 1024;
        return config.max_session_metadata_bytes > (max_value - overhead) / 4
                   ? max_value
                   : config.max_session_metadata_bytes * 4 + overhead;
    }

    bool WriteAll(int fd, const std::string& content) {
        std::size_t offset = 0;
        while (offset < content.size()) {
            const auto count = write(fd, content.data() + offset, content.size() - offset);
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count <= 0) {
                return false;
            }
            offset += static_cast<std::size_t>(count);
        }
        return true;
    }

}  // namespace

bool UploadStagingServiceImpl::PersistSession(const Session& session) const {
    if (!config_.persist_sessions) {
        return true;
    }
    if (!ValidateRootPath() || !IsUuidComponent(session.upload_id)) {
        return false;
    }

    const int session_fd =
        openat(root_fd_, session.upload_id.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (session_fd < 0) {
        return false;
    }
    ScopedFd scoped_session_fd(session_fd);
    struct stat session_status {};
    if (fstat(session_fd, &session_status) != 0 || !S_ISDIR(session_status.st_mode) ||
        session_status.st_uid != geteuid() || (session_status.st_mode & 0077) != 0 ||
        !SameIdentity(session_status, session.session_device, session.session_inode)) {
        return false;
    }

    nlohmann::json chunks = nlohmann::json::array();
    for (std::uint32_t index = 0; index < session.next_chunk_index; ++index) {
        const auto& chunk = session.chunks[index];
        chunks.push_back({{"size", chunk.size}, {"sha256", chunk.sha256}});
    }
    const char* state = session.state == SessionState::kOpen ? "open" : "complete";
    nlohmann::json manifest{
        {"version", kManifestVersion},
        {"uploadId", session.upload_id},
        {"principal", session.principal},
        {"purpose", std::string(UploadPurposeName(session.purpose))},
        {"clientRequestId", session.client_request_id},
        {"originalName", session.original_name},
        {"sha256", session.sha256},
        {"verifiedSha256", session.verified_sha256},
        {"totalSize", session.total_size},
        {"receivedSize", session.received_size},
        {"totalChunks", session.total_chunks},
        {"nextChunkIndex", session.next_chunk_index},
        {"expiresAtUnixMs", session.expires_at_unix_ms},
        {"absoluteExpiresAtUnixMs", session.absolute_expires_at_unix_ms},
        {"state", state},
        {"chunks", std::move(chunks)},
    };
    const auto serialized     = manifest.dump();
    const auto manifest_limit = ManifestSizeLimit(config_);
    if (serialized.empty() || serialized.size() > manifest_limit) {
        return false;
    }

    if (unlinkat(session_fd, kManifestTempName, 0) != 0 && errno != ENOENT) {
        return false;
    }
    const int manifest_fd = openat(session_fd, kManifestTempName,
                                   O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, kPrivateFileMode);
    if (manifest_fd < 0) {
        return false;
    }
    const bool written = WriteAll(manifest_fd, serialized) && fchmod(manifest_fd, kPrivateFileMode) == 0 &&
                         fsync(manifest_fd) == 0;
    const bool closed = CloseChecked(manifest_fd);
    if (!written || !closed || renameat(session_fd, kManifestTempName, session_fd, kManifestName) != 0 ||
        fsync(session_fd) != 0) {
        unlinkat(session_fd, kManifestTempName, 0);
        return false;
    }
    return true;
}

bool UploadStagingServiceImpl::RemoveSessionManifest(const Session& session) const {
    if (!config_.persist_sessions) {
        return true;
    }
    if (!ValidateRootPath() || !IsUuidComponent(session.upload_id)) {
        return false;
    }
    const int session_fd =
        openat(root_fd_, session.upload_id.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (session_fd < 0) {
        return false;
    }
    ScopedFd scoped_session_fd(session_fd);
    struct stat status {};
    if (fstat(session_fd, &status) != 0 || !S_ISDIR(status.st_mode) ||
        !SameIdentity(status, session.session_device, session.session_inode)) {
        return false;
    }
    if (unlinkat(session_fd, kManifestName, 0) != 0) {
        return false;
    }
    if (unlinkat(session_fd, kManifestTempName, 0) != 0 && errno != ENOENT) {
        return false;
    }
    return fsync(session_fd) == 0;
}

std::shared_ptr<UploadStagingServiceImpl::Session> UploadStagingServiceImpl::LoadPersistedSession(
    const std::string& upload_id, std::uint64_t& session_device, std::uint64_t& session_inode) const {
    session_device = 0;
    session_inode  = 0;
    if (!IsUuidComponent(upload_id)) {
        return nullptr;
    }

    if (!ValidateRootPath())
        throw std::runtime_error("upload staging root unavailable");

    const int session_fd =
        openat(root_fd_, upload_id.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (session_fd < 0) {
        if (errno == ENOENT || errno == ENOTDIR || errno == ELOOP)
            return nullptr;
        throw std::system_error(errno, std::generic_category(), "open upload session");
    }
    ScopedFd scoped_session_fd(session_fd);
    struct stat session_status {};
    if (fstat(session_fd, &session_status) != 0)
        throw std::system_error(errno, std::generic_category(), "inspect upload session");
    if (!S_ISDIR(session_status.st_mode) || session_status.st_uid != geteuid() ||
        (session_status.st_mode & 0077) != 0) {
        return nullptr;
    }
    session_device = static_cast<std::uint64_t>(session_status.st_dev);
    session_inode  = static_cast<std::uint64_t>(session_status.st_ino);

    if (unlinkat(session_fd, kManifestTempName, 0) != 0 && errno != ENOENT) {
        if (errno == EISDIR)
            return nullptr;
        throw std::system_error(errno, std::generic_category(), "remove pending upload manifest");
    }
    const int manifest_fd = openat(session_fd, kManifestName, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (manifest_fd < 0) {
        if (errno == ENOENT || errno == ELOOP)
            return nullptr;
        throw std::system_error(errno, std::generic_category(), "open upload manifest");
    }
    ScopedFd scoped_manifest_fd(manifest_fd);
    struct stat manifest_status {};
    const auto manifest_limit = ManifestSizeLimit(config_);
    if (fstat(manifest_fd, &manifest_status) != 0)
        throw std::system_error(errno, std::generic_category(), "inspect upload manifest");
    if (!S_ISREG(manifest_status.st_mode) || manifest_status.st_uid != geteuid() ||
        manifest_status.st_nlink != 1 || (manifest_status.st_mode & 0077) != 0 ||
        manifest_status.st_size <= 0 ||
        static_cast<std::uint64_t>(manifest_status.st_size) > manifest_limit ||
        static_cast<std::uint64_t>(manifest_status.st_size) > std::numeric_limits<std::size_t>::max()) {
        return nullptr;
    }

    std::string serialized(static_cast<std::size_t>(manifest_status.st_size), '\0');
    std::size_t offset = 0;
    while (offset < serialized.size()) {
        const auto count = pread(manifest_fd, serialized.data() + offset, serialized.size() - offset,
                                 static_cast<off_t>(offset));
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count < 0)
            throw std::system_error(errno, std::generic_category(), "read upload manifest");
        if (count == 0)
            return nullptr;
        offset += static_cast<std::size_t>(count);
    }

    const auto manifest = nlohmann::json::parse(serialized, nullptr, false);
    if (!manifest.is_object()) {
        return nullptr;
    }
    const auto string_field = [&manifest](const char* name, std::string& value) {
        const auto it = manifest.find(name);
        if (it == manifest.end() || !it->is_string()) {
            return false;
        }
        value = it->get<std::string>();
        return true;
    };
    const auto unsigned_field = [&manifest](const char* name, std::uint64_t& value) {
        const auto it = manifest.find(name);
        if (it == manifest.end() || !it->is_number_unsigned()) {
            return false;
        }
        value = it->get<std::uint64_t>();
        return true;
    };
    const auto signed_field = [&manifest](const char* name, std::int64_t& value) {
        const auto it = manifest.find(name);
        if (it == manifest.end() || !it->is_number_integer()) {
            return false;
        }
        value = it->get<std::int64_t>();
        return true;
    };

    std::uint64_t version{0};
    std::uint64_t total_chunks_value{0};
    std::uint64_t next_chunk_index_value{0};
    auto session = std::make_shared<Session>();
    std::string purpose_name;
    std::string state_name;
    if (!unsigned_field("version", version) || version != kManifestVersion ||
        !string_field("uploadId", session->upload_id) || session->upload_id != upload_id ||
        !string_field("principal", session->principal) || session->principal.empty() ||
        session->principal.size() > 256 || !string_field("purpose", purpose_name) ||
        !ParseUploadPurpose(purpose_name, session->purpose) ||
        !string_field("clientRequestId", session->client_request_id) ||
        !IsClientRequestIdValid(session->client_request_id) || session->client_request_id == upload_id ||
        !string_field("originalName", session->original_name) || !string_field("sha256", session->sha256) ||
        !IsSha256Valid(session->sha256) || !string_field("verifiedSha256", session->verified_sha256) ||
        !IsSha256Valid(session->verified_sha256) || !unsigned_field("totalSize", session->total_size) ||
        session->total_size == 0 || !unsigned_field("receivedSize", session->received_size) ||
        session->received_size > session->total_size || !unsigned_field("totalChunks", total_chunks_value) ||
        total_chunks_value == 0 || total_chunks_value > std::numeric_limits<std::uint32_t>::max() ||
        !unsigned_field("nextChunkIndex", next_chunk_index_value) ||
        next_chunk_index_value > total_chunks_value ||
        !signed_field("expiresAtUnixMs", session->expires_at_unix_ms) || session->expires_at_unix_ms <= 0 ||
        !signed_field("absoluteExpiresAtUnixMs", session->absolute_expires_at_unix_ms) ||
        session->absolute_expires_at_unix_ms < 0 || !string_field("state", state_name)) {
        return nullptr;
    }
    std::string normalized_name;
    if (!NormalizeOriginalName(session->original_name, normalized_name) ||
        normalized_name != session->original_name) {
        return nullptr;
    }
    session->total_chunks     = static_cast<std::uint32_t>(total_chunks_value);
    session->next_chunk_index = static_cast<std::uint32_t>(next_chunk_index_value);
    const auto metadata_bytes =
        SaturatingMultiply(session->total_chunks, static_cast<std::uint64_t>(sizeof(ChunkRecord)));
    if (metadata_bytes > config_.max_session_metadata_bytes ||
        (config_.max_total_size != 0 && session->total_size > config_.max_total_size) ||
        (config_.max_chunks != 0 && session->total_chunks > config_.max_chunks)) {
        return nullptr;
    }
    if (state_name == "open") {
        session->state = SessionState::kOpen;
    } else if (state_name == "complete") {
        session->state = SessionState::kComplete;
    } else {
        return nullptr;
    }

    const auto chunks_it = manifest.find("chunks");
    if (chunks_it == manifest.end() || !chunks_it->is_array() ||
        chunks_it->size() != session->next_chunk_index) {
        return nullptr;
    }
    session->chunks.resize(session->total_chunks);
    std::uint64_t chunk_total = 0;
    for (std::size_t index = 0; index < chunks_it->size(); ++index) {
        const auto& chunk_doc = (*chunks_it)[index];
        if (!chunk_doc.is_object()) {
            return nullptr;
        }
        const auto size_it = chunk_doc.find("size");
        const auto hash_it = chunk_doc.find("sha256");
        if (size_it == chunk_doc.end() || !size_it->is_number_unsigned() || hash_it == chunk_doc.end() ||
            !hash_it->is_string()) {
            return nullptr;
        }
        const auto chunk_size = size_it->get<std::uint64_t>();
        const auto chunk_hash = hash_it->get<std::string>();
        if (chunk_size == 0 || chunk_size > config_.max_chunk_size || chunk_size > session->total_size ||
            !IsSha256Valid(chunk_hash) || chunk_hash.empty() ||
            chunk_total > session->total_size - chunk_size) {
            return nullptr;
        }
        chunk_total += chunk_size;
        session->chunks[index] = ChunkRecord{chunk_size, chunk_hash};
    }
    if (chunk_total != session->received_size ||
        (session->state == SessionState::kComplete &&
         (session->next_chunk_index != session->total_chunks ||
          session->received_size != session->total_size || session->verified_sha256.empty()))) {
        return nullptr;
    }

    const auto system_now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::system_clock::now().time_since_epoch())
                                   .count();
    if (session->expires_at_unix_ms <= system_now_ms ||
        (session->absolute_expires_at_unix_ms > 0 &&
         (session->absolute_expires_at_unix_ms <= system_now_ms ||
          session->expires_at_unix_ms > session->absolute_expires_at_unix_ms))) {
        return nullptr;
    }
    const auto steady_now = now_();
    session->expires_at = steady_now + std::chrono::milliseconds(session->expires_at_unix_ms - system_now_ms);
    session->absolute_expires_at =
        session->absolute_expires_at_unix_ms == 0
            ? Clock::time_point::max()
            : steady_now + std::chrono::milliseconds(session->absolute_expires_at_unix_ms - system_now_ms);

    session->session_dir  = (fs::path(config_.root_path) / upload_id).string();
    session->payload_path = (fs::path(session->session_dir) / session->original_name).string();
    const int payload_fd =
        openat(session_fd, session->original_name.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (payload_fd < 0) {
        if (errno == ENOENT || errno == ELOOP)
            return nullptr;
        throw std::system_error(errno, std::generic_category(), "open upload payload");
    }
    ScopedFd scoped_payload_fd(payload_fd);
    struct stat payload_status {};
    if (fstat(payload_fd, &payload_status) != 0)
        throw std::system_error(errno, std::generic_category(), "inspect upload payload");
    if (!S_ISREG(payload_status.st_mode) || payload_status.st_uid != geteuid() ||
        payload_status.st_nlink != 1 || (payload_status.st_mode & 0077) != 0 || payload_status.st_size < 0 ||
        static_cast<std::uint64_t>(payload_status.st_size) != session->received_size) {
        return nullptr;
    }

    const int iterator_fd = fcntl(session_fd, F_DUPFD_CLOEXEC, 0);
    if (iterator_fd < 0)
        throw std::system_error(errno, std::generic_category(), "duplicate upload session descriptor");
    DIR* directory = fdopendir(iterator_fd);
    if (directory == nullptr) {
        const int error = errno;
        CloseChecked(iterator_fd);
        throw std::system_error(error, std::generic_category(), "open upload session listing");
    }
    bool contents_valid = true;
    errno               = 0;
    while (auto* entry = readdir(directory)) {
        const std::string_view name(entry->d_name);
        if (name == "." || name == ".." || name == kManifestName || name == session->original_name) {
            continue;
        }
        contents_valid = false;
        break;
    }
    const int read_error = errno;
    if (closedir(directory) != 0)
        throw std::system_error(errno, std::generic_category(), "close upload session listing");
    if (read_error != 0)
        throw std::system_error(read_error, std::generic_category(), "read upload session listing");
    if (!contents_valid) {
        return nullptr;
    }

    const auto desired_mode =
        session->state == SessionState::kComplete ? kCompletedFileMode : kPrivateFileMode;
    if (fchmod(payload_fd, desired_mode) != 0)
        throw std::system_error(errno, std::generic_category(), "restore upload payload mode");
    session->session_device = session_device;
    session->session_inode  = session_inode;
    session->payload_device = static_cast<std::uint64_t>(payload_status.st_dev);
    session->payload_inode  = static_cast<std::uint64_t>(payload_status.st_ino);
    return session;
}

bool UploadStagingServiceImpl::TryRecoverSession(const std::string& upload_id) {
    try {
        std::uint64_t session_device{0};
        std::uint64_t session_inode{0};
        auto session = LoadPersistedSession(upload_id, session_device, session_inode);
        if (!session) {
            if (session_device != 0 && session_inode != 0 &&
                !RemoveSessionAt(root_fd_, upload_id, session_device, session_inode)) {
                LOG_WARN("Failed to safely remove invalid persisted upload session {}", upload_id);
            }
            return true;
        }

        bool identifier_collision = sessions_.find(upload_id) != sessions_.end();
        identifier_collision =
            identifier_collision ||
            std::any_of(client_request_aliases_.begin(), client_request_aliases_.end(),
                        [&upload_id](const auto& alias) { return alias.first.second == upload_id; });
        if (!session->client_request_id.empty()) {
            identifier_collision =
                identifier_collision || sessions_.find(session->client_request_id) != sessions_.end() ||
                client_request_aliases_.find(std::make_pair(
                    session->principal, session->client_request_id)) != client_request_aliases_.end();
        }
        if (identifier_collision) {
            RemoveSessionAt(root_fd_, upload_id, session_device, session_inode);
            return true;
        }

        auto alias    = client_request_aliases_.end();
        auto inserted = sessions_.emplace(upload_id, session).first;
        try {
            if (!session->client_request_id.empty()) {
                alias =
                    client_request_aliases_
                        .emplace(std::make_pair(session->principal, session->client_request_id), upload_id)
                        .first;
            }
            ++principal_session_counts_[session->principal];
        } catch (...) {
            if (alias != client_request_aliases_.end())
                client_request_aliases_.erase(alias);
            sessions_.erase(inserted);
            throw;
        }
        ++active_session_count_;
        reserved_bytes_ = session->total_size > std::numeric_limits<std::uint64_t>::max() - reserved_bytes_
                              ? std::numeric_limits<std::uint64_t>::max()
                              : reserved_bytes_ + session->total_size;
        return true;
    } catch (const std::exception& error) {
        LOG_WARN("Deferring recovery of upload session {}: {}", upload_id, error.what());
        return false;
    }
}

void UploadStagingServiceImpl::RecoverSessions() {
    if (recovery_scan_pending_) {
        // A new directory stream starts at offset zero even after a partial scan.
        ScopedFd fd(openat(root_fd_, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
        DIR* raw = fd.Get() < 0 ? nullptr : fdopendir(fd.Get());
        if (!raw) {
            LOG_WARN("{}", "Failed to inspect persisted upload sessions");
            return;
        }
        (void)fd.Release();
        std::unique_ptr<DIR, int (*)(DIR*)> directory(raw, closedir);
        std::vector<std::string> ids;
        try {
            for (;;) {
                errno             = 0;
                const auto* entry = readdir(directory.get());
                if (!entry) {
                    if (errno != 0) {
                        LOG_WARN("{}", "Failed while enumerating persisted upload sessions");
                        return;
                    }
                    break;
                }
                std::string id(entry->d_name);
                if (IsUuidComponent(id))
                    ids.push_back(std::move(id));
            }
        } catch (const std::bad_alloc&) {
            LOG_WARN("{}", "Deferring upload session scan after allocation failure");
            return;
        }
        deferred_session_ids_.swap(ids);
        recovery_scan_pending_ = false;
    }

    deferred_session_ids_.erase(std::remove_if(deferred_session_ids_.begin(), deferred_session_ids_.end(),
                                               [this](const auto& id) { return TryRecoverSession(id); }),
                                deferred_session_ids_.end());
}

void UploadStagingServiceImpl::CleanupOrphans() {
    const int iterator_fd = fcntl(root_fd_, F_DUPFD_CLOEXEC, 0);
    if (iterator_fd < 0) {
        LOG_WARN("{}", "Failed to inspect orphan upload sessions");
        return;
    }
    DIR* directory = fdopendir(iterator_fd);
    if (directory == nullptr) {
        CloseChecked(iterator_fd);
        LOG_WARN("{}", "Failed to inspect orphan upload sessions");
        return;
    }
    errno = 0;
    while (auto* entry = readdir(directory)) {
        const std::string name(entry->d_name);
        if (!IsUuidComponent(name)) {
            continue;
        }
        const int session_fd =
            openat(root_fd_, name.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        struct stat status {};
        if (session_fd < 0 || fstat(session_fd, &status) != 0 || !S_ISDIR(status.st_mode)) {
            CloseChecked(session_fd);
            continue;
        }
        CloseChecked(session_fd);
        if (!RemoveSessionAt(root_fd_, name, static_cast<std::uint64_t>(status.st_dev),
                             static_cast<std::uint64_t>(status.st_ino))) {
            LOG_WARN("Failed to safely remove orphan upload session {}", name);
        }
        errno = 0;
    }
    closedir(directory);
}

}  // namespace cosmo::service
