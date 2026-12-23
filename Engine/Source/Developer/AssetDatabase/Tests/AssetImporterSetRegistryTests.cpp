#include "AssetDatabaseTestSupport.h"
#include "AssetImportTestSupport.h"

#include <AssetDatabase/AssetImporterSetRegistry.h>
#include <Core/Move.h>
#include <TestSupport/NFailAllocator.h>

// 플러그인 임포터 묶음 목록 시험이다(Docs/Design/MeshEditor 10.12절 2): 더하기·빼기, 순서대로 등록,
// 실패한 묶음은 하나도 남기지 않고 나머지는 등록, 할당 실패.
using namespace rocks;
namespace asset_importer_set_registry_tests_file {

using namespace rocks::asset_test;
using namespace rocks::import_test;

namespace {

// 임포터 둘을 등록하는 묶음이다. broken이면 둘째를 등록하지 않고 실패한다.
struct ImporterSet {
    ImporterSet(uint64 group, StringView first, StringView second, bool broken) noexcept
        : one(Info(group, 1, first)), two(Info(group, 2, second)), broken(broken) {
    }

    static AssetImporterInfo Info(uint64 group, uint64 low, StringView name) noexcept {
        AssetImporterInfo info = TestImporterInfo();
        info.id = Guid{group, low};
        info.name = name;
        info.extensions = {};
        return info;
    }

    static Result<void> Register(void* state, AssetImporterTable& table,
                                 Array<AssetImporterRegistration>& tokens) noexcept {
        auto& set = *static_cast<ImporterSet*>(state);
        AssetImporter* importers[] = {&set.one, &set.two};
        for (AssetImporter* importer : importers) {
            if (set.broken && importer == &set.two) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            auto token = table.Register(*importer);
            if (!token) {
                return Result<void>::Failure(token.Error());
            }

            if (auto kept = tokens.TryPushBack(rocks::Move(token.Value())); !kept) {
                return kept;
            }
        }

        return Result<void>::Success();
    }

    TestImporter one;
    TestImporter two;
    bool broken = false;
};

} // namespace

TEST(AssetImporterSetRegistry_AddRemoveRegister) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetImporterSetRegistry registry(env.allocator);
    ImporterSet a(0x101, "A1", "A2", false);
    ImporterSet b(0x102, "B1", "B2", true);
    ImporterSet c(0x103, "C1", "C2", false);
    REQUIRE(registry.Add("A", &ImporterSet::Register, &a));
    REQUIRE(registry.Add("B", &ImporterSet::Register, &b));
    REQUIRE(registry.Add("C", &ImporterSet::Register, &c));
    CHECK(registry.Add("B", &ImporterSet::Register, &c).Error() == ErrorCode::AlreadyExists &&
          registry.Add("", &ImporterSet::Register, &c).Error() == ErrorCode::InvalidArgument &&
          registry.Add("D", nullptr, &c).Error() == ErrorCode::InvalidArgument &&
          registry.Count() == 3);

    // 가운데 묶음이 실패해도 나머지는 등록되고, 실패한 묶음의 첫 임포터도 남지 않는다.
    AssetImporterTable table(env.allocator, env.types);
    Array<AssetImporterRegistration> tokens(env.allocator);
    CHECK(registry.RegisterAll(table, tokens).Error() == ErrorCode::Unsupported);
    REQUIRE(table.Count() == 4 && tokens.Size() == 4);
    CHECK(&table.ImporterAt(0) == &a.one && &table.ImporterAt(1) == &a.two &&
          &table.ImporterAt(2) == &c.one && &table.ImporterAt(3) == &c.two &&
          table.FindByName("B1") == nullptr);

    // 빼도 이미 등록한 표는 그대로다. 남은 순서를 지킨다.
    CHECK(registry.Remove("A") && !registry.Remove("A") && registry.Count() == 2);
    CHECK(table.FindByName("A1") == &a.one);
    b.broken = false;
    AssetImporterTable second(env.allocator, env.types);
    Array<AssetImporterRegistration> secondTokens(env.allocator);
    REQUIRE(registry.RegisterAll(second, secondTokens));
    REQUIRE(second.Count() == 4);
    CHECK(&second.ImporterAt(0) == &b.one && &second.ImporterAt(2) == &c.one);
}

TEST(AssetImporterSetRegistry_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetImporterSetRegistry registry(env.allocator);
    ImporterSet a(0x101, "A1", "A2", false);
    REQUIRE(registry.Add("A", &ImporterSet::Register, &a));
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetImporterTable table(failing, env.types);
        Array<AssetImporterRegistration> tokens(failing);
        failing.FailOnAttempt(attempt);
        auto registered = registry.RegisterAll(table, tokens);
        const bool triggered = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!triggered) {
            REQUIRE(registered);
            CHECK(table.Count() == 2);
            break;
        }

        CHECK(!registered && registered.Error() == ErrorCode::OutOfMemory && table.Count() == 0 &&
              tokens.IsEmpty());
        ++failures;
    }

    CHECK(failures > 0);
}

} // namespace asset_importer_set_registry_tests_file
