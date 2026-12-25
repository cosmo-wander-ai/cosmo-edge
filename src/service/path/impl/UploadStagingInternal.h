#pragma once

#include <sys/stat.h>

#include <cstdint>
#include <string>

namespace cosmo::service::upload_detail {

inline constexpr mode_t kPrivateFileMode       = 0600;
inline constexpr mode_t kCompletedFileMode     = 0400;
inline constexpr const char* kManifestName     = ".session.json";
inline constexpr const char* kManifestTempName = ".session.json.tmp";

bool CloseChecked(int fd);
bool SameIdentity(const struct stat& status, std::uint64_t device, std::uint64_t inode);
bool IsUuidComponent(const std::string& value);
bool RemoveSessionAt(int root_fd, const std::string& session_name, std::uint64_t expected_device,
                     std::uint64_t expected_inode);
std::uint64_t SaturatingMultiply(std::uint64_t lhs, std::uint64_t rhs);

class ScopedFd {
public:
    explicit ScopedFd(int fd = -1) noexcept : fd_(fd) {}

    ~ScopedFd() {
        CloseChecked(fd_);
    }

    ScopedFd(const ScopedFd&)            = delete;
    ScopedFd& operator=(const ScopedFd&) = delete;

    ScopedFd(ScopedFd&& other) noexcept : fd_(other.Release()) {}

    ScopedFd& operator=(ScopedFd&& other) noexcept {
        if (this != &other) {
            CloseChecked(fd_);
            fd_ = other.Release();
        }
        return *this;
    }

    [[nodiscard]] int Get() const noexcept {
        return fd_;
    }

    [[nodiscard]] int Release() noexcept {
        const int fd = fd_;
        fd_          = -1;
        return fd;
    }

private:
    int fd_{-1};
};

}  // namespace cosmo::service::upload_detail
