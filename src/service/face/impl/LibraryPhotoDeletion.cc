#include "service/face/impl/LibraryPhotoDeletion.h"

#include <filesystem>
#include <stdexcept>
#include <unordered_set>
#include <vector>

#include "db/ArticlesReidDao.h"
#include "db/PersonRecogDao.h"
#include "util/Log.h"
#include "util/PathUtil.h"

namespace cosmo::service {
namespace fs = std::filesystem;
namespace {

    fs::path PhotoRoot(const db::PersonRecogDao&) {
        return path::GetPersonLibPhotoDir();
    }

    fs::path PhotoRoot(const db::ArticlesReidDao&) {
        return path::GetArticlesReidLibPhotoDir();
    }

    // The directory and original filename form a durable recovery record outside
    // the web alias. Never follow a substituted album or quarantine directory.
    fs::path Quarantine(const fs::path& album) {
        const auto pending = fs::path(path::GetBaseDir()) / ".library-photo-trash" / album.filename();
        for (const auto& dir : {album.parent_path(), album, pending.parent_path(), pending}) {
            if (fs::is_symlink(fs::symlink_status(dir))) {
                throw std::runtime_error("Invalid library photo directory");
            }
        }
        return pending;
    }

    void FinishPhoto(const fs::path& staged, const fs::path& original, bool restore) {
        std::error_code ec;
        if (restore) {
            const auto status = fs::symlink_status(original, ec);
            if (status.type() != fs::file_type::not_found) {
                LOG_ERRO("Cannot safely restore library photo {}", original.string());
                return;
            }
            fs::rename(staged, original, ec);
        } else {
            fs::remove(staged, ec);
        }
        if (ec) {
            LOG_ERRO("Library photo cleanup pending for {}: {}", staged.string(), ec.message());
        }
    }

    template <typename Dao>
    void Recover(SQLite::Database& database) {
        try {
            Dao dao(database);
            const auto album   = PhotoRoot(dao);
            const auto pending = Quarantine(album);
            if (!fs::exists(pending) || fs::is_empty(pending)) {
                return;
            }
            const auto names = dao.OwnedPhotoNames({}, {});
            const std::unordered_set<std::string> referenced(names.begin(), names.end());
            for (const auto& file : fs::directory_iterator(pending)) {
                const auto name = file.path().filename().string();
                if (path::IsSafePathComponent(name, 255) && fs::is_regular_file(file.symlink_status())) {
                    FinishPhoto(file.path(), album / name, referenced.count(name) != 0);
                }
            }
        } catch (const std::exception& ex) {
            LOG_ERRO("Library photo recovery pending: {}", ex.what());
        }
    }

}  // namespace

void RecoverLibraryPhotos(SQLite::Database& database) {
    // Each album reconciles only its own pending files against its own table.
    Recover<db::PersonRecogDao>(database);
    Recover<db::ArticlesReidDao>(database);
}

template <typename Dao>
bool DeleteLibraryPhotos(Dao& dao, const std::string& entryId, const std::string& libraryId,
                         const std::function<bool()>& deleteRows) {
    if (entryId.empty() && libraryId.empty()) {
        return false;
    }
    // A separate owner prevents accidentally committing a caller's transaction.
    db::DaoBase transaction(dao.Db());
    std::vector<std::pair<fs::path, fs::path>> staged;
    bool started = false;
    try {
        transaction.Begin();
        started            = true;
        const auto album   = PhotoRoot(dao);
        const auto pending = Quarantine(album);
        for (const auto& name : dao.OwnedPhotoNames(entryId, libraryId)) {
            if (!path::IsSafePathComponent(name, 255)) {
                throw std::runtime_error("Unsafe library photo filename");
            }
            const auto source = album / name;
            const auto status = fs::symlink_status(source);
            if (status.type() == fs::file_type::not_found) {
                continue;
            }
            const auto target = pending / name;
            if (!fs::is_regular_file(status) || fs::exists(fs::symlink_status(target))) {
                throw std::runtime_error("Invalid library photo or pending recovery");
            }
            if (staged.empty()) {
                fs::create_directories(pending);
            }
            staged.emplace_back(target, source);
            std::error_code ec;
            fs::rename(source, target, ec);
            if (ec) {
                staged.pop_back();
                throw fs::filesystem_error("Cannot quarantine library photo", source, ec);
            }
        }
        if (!deleteRows()) {
            throw std::runtime_error("Library deletion did not match the requested rows");
        }
        transaction.Commit();
    } catch (const std::exception& ex) {
        LOG_WARN("Cannot delete library data: {}", ex.what());
        for (const auto& [target, source] : staged) {
            FinishPhoto(target, source, true);
        }
        if (started) {
            try {
                transaction.Rollback();
            } catch (const std::exception& rollbackError) {
                LOG_ERRO("Library deletion rollback failed: {}", rollbackError.what());
            }
        }
        return false;
    }
    for (const auto& [target, source] : staged) {
        FinishPhoto(target, source, false);
    }
    return true;
}

template bool DeleteLibraryPhotos(db::PersonRecogDao&, const std::string&, const std::string&,
                                  const std::function<bool()>&);
template bool DeleteLibraryPhotos(db::ArticlesReidDao&, const std::string&, const std::string&,
                                  const std::function<bool()>&);

}  // namespace cosmo::service
