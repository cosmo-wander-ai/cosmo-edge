#include <SQLiteCpp/SQLiteCpp.h>

#include <filesystem>
#include <fstream>
#include <memory>

#include "catch_amalgamated.hpp"
#include "mock/MockDbService.h"
#include "service/face/impl/ArticlesReidDaoServiceImpl.h"
#include "service/face/impl/LibraryPhotoDeletion.h"
#include "service/face/impl/PersonRecogDaoServiceImpl.h"
#include "support/ScopedPathOverride.h"
#include "support/ScopedServiceOverride.h"
#include "util/PathUtil.h"
#include "util/UuidUtil.h"

namespace cosmo::test {
namespace fs = std::filesystem;

TEST_CASE("Library deletion retires only owned photos and recovers interrupted changes",
          "[library-photo-deletion][person-recog-dao][articles-reid-dao]") {
    const auto base = fs::path(path::GetBaseDir()) / util::GenerateUUID();
    ScopedPathOverride paths(base.string(), base.string());
    auto database =
        std::make_shared<SQLite::Database>(":memory:", SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
    db::PersonRecogDao(*database).CreateTable();
    db::ArticlesReidDao(*database).CreateTable();
    MockDbService mock;
    ScopedServiceOverride<service::IDbService> registration(mock);
    ALLOW_CALL(mock, GetDb()).RETURN(database);

    service::PersonRecogDaoServiceImpl body;
    service::ArticlesReidDaoServiceImpl items;
    db::LibInfo lib{};
    for (const auto* id : {"one", "two"}) {
        lib.id   = id;
        lib.name = id;
        REQUIRE(body.AddPersonLib(lib));
        REQUIRE(items.AddArticlesReidLib(lib));
    }
    const fs::path work    = path::GetPersonLibPhotoDir();
    const fs::path objects = path::GetArticlesReidLibPhotoDir();
    const auto photo       = work / "legacy.jpg";
    const auto item        = objects / "item.jpg";
    REQUIRE(body.AddPerson("a", "one", "legacy.jpg", {1.f}));
    REQUIRE(items.AddArticlesReid("item", "one", "label.jpg", {}));
    std::ofstream(photo) << "original";
    std::ofstream(item) << "original";
    std::ofstream(objects / "label.jpg") << "unrelated";

    SECTION("Individual deletion checks ownership and resolves the actual image, not the display label") {
        REQUIRE_FALSE(body.RemovePerson("a", "two"));
        REQUIRE_FALSE(items.RemoveArticlesReid("item", "two"));
        REQUIRE(fs::exists(photo));
        REQUIRE(fs::exists(item));
        REQUIRE(body.RemovePerson("a", "one"));
        REQUIRE(items.RemoveArticlesReid("item", "one"));
        CHECK_FALSE(fs::exists(photo));
        CHECK_FALSE(fs::exists(item));
        CHECK(fs::exists(objects / "label.jpg"));
        CHECK_FALSE(body.RemovePerson("a", "one"));
        CHECK_FALSE(items.RemoveArticlesReid("item", "one"));
    }

    SECTION("Clear and whole-library removal handle more than one page, missing and shared files") {
        REQUIRE(body.AddPerson("b", "two", "legacy.jpg", {1.f}));
        REQUIRE(items.AddArticlesReid("other", "two", "item.jpg", {}));
        std::ofstream(objects / "other.jpg") << "other";
        for (int i = 0; i < 12; ++i) {
            const auto id = std::to_string(i);
            REQUIRE(body.AddPerson(id, "one", "", {1.f}));
            if (i != 5)
                std::ofstream(work / (id + ".jpg")) << "work";
        }
        REQUIRE(body.ClearPersonLib("one"));
        REQUIRE(body.ClearPersonLib("one"));
        REQUIRE(items.RemoveArticlesReidLib("one"));
        CHECK_FALSE(fs::exists(item));
        CHECK(fs::exists(objects / "other.jpg"));
        CHECK(fs::exists(photo));
        for (int i = 0; i < 12; ++i) {
            CHECK_FALSE(fs::exists(work / (std::to_string(i) + ".jpg")));
        }
        REQUIRE(body.RemovePersonLib("two"));
        REQUIRE(items.ClearArticlesReidLib("two"));
        CHECK_FALSE(fs::exists(photo));
        CHECK_FALSE(fs::exists(objects / "other.jpg"));
        CHECK_FALSE(body.AddPerson("missing", "two", "missing.jpg", {1.f}));
        CHECK_FALSE(items.AddArticlesReid("missing", "one", "missing", {}));
    }

    SECTION("Database failure restores the row and file and releases the transaction for retry") {
        database->exec(
            "CREATE TRIGGER fail BEFORE DELETE ON t_person_lib BEGIN SELECT RAISE(ABORT,'fail'); END");
        REQUIRE_FALSE(body.RemovePersonLib("one"));
        CHECK(database->execAndGet("SELECT COUNT(*) FROM t_person_feature").getInt() == 1);
        CHECK(fs::file_size(photo) == 8);
        database->exec("DROP TRIGGER fail");
        REQUIRE(body.RemovePersonLib("one"));
        CHECK_FALSE(fs::exists(photo));
    }

    SECTION("Unsafe names and symbolic links cannot delete unrelated files") {
        const auto outside = work.parent_path() / "outside.jpg";
        std::ofstream(outside) << "unrelated";
        REQUIRE(body.AddPerson("bad", "one", "../outside.jpg", {1.f}));
        CHECK_FALSE(body.RemovePerson("bad", "one"));
        fs::remove(item);
        fs::create_symlink(outside, item);
        CHECK_FALSE(items.ClearArticlesReidLib("one"));
        CHECK(fs::is_regular_file(outside));
        CHECK(database->execAndGet("SELECT COUNT(*) FROM t_articlesreid_feature").getInt() == 1);
        CHECK(database->execAndGet("SELECT COUNT(*) FROM t_person_feature").getInt() == 2);
    }

    SECTION("A workwear recovery error cannot block or misdirect item recovery") {
        const auto pending     = base / ".library-photo-trash";
        const auto workPending = pending / work.filename() / "item.jpg";
        const auto itemPending = pending / objects.filename() / "item.jpg";
        fs::create_directories(workPending.parent_path());
        fs::create_directories(itemPending.parent_path());
        std::ofstream(workPending) << "pending";
        fs::rename(item, itemPending);
        database->exec("DROP TABLE t_person_feature");
        service::RecoverLibraryPhotos(*database);
        CHECK(fs::exists(workPending));
        CHECK_FALSE(fs::exists(work / "item.jpg"));
        CHECK_FALSE(fs::exists(itemPending));
        CHECK(fs::file_size(item) == 8);
    }

    SECTION("Startup restores uncommitted photos and discards committed leftovers") {
        const auto pending = base / ".library-photo-trash" / work.filename();
        fs::create_directories(pending);
        fs::rename(photo, pending / photo.filename());
        std::ofstream(pending / "deleted.jpg") << "obsolete";
        service::RecoverLibraryPhotos(*database);
        CHECK(fs::file_size(photo) == 8);
        CHECK_FALSE(fs::exists(work / "deleted.jpg"));
        CHECK(fs::is_empty(pending));
    }
}

}  // namespace cosmo::test
