#pragma once

#include <functional>
#include <string>

namespace SQLite {
class Database;
}

namespace cosmo::service {

// Select the files and run deleteRows under the same connection transaction.
template <typename Dao>
bool DeleteLibraryPhotos(Dao& dao, const std::string& entryId, const std::string& libraryId,
                         const std::function<bool()>& deleteRows);

// Run after database initialization, before serving library requests.
void RecoverLibraryPhotos(SQLite::Database& database);

}  // namespace cosmo::service
