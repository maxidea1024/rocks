#include "../Private/Shell/ShellSettingsSync.h"

#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 셸 프레임 설정 sync 시험이다(Docs/Design/RocksStrata 31장 세부 11): 문맥이 없으면 할 일이 없음,
// Tick이 Sync해 OnSynced를 부름, Sync 호출 오류(OnSynced 안 다시 부르기 — Busy)를 기록하고 다음
// 성공에서 회복.
namespace shell_settings_sync_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

// Registry 문맥 ID다(시험 전용 고정 값).
constexpr ContextId ShellSyncContext{0x5348454c4c53594e, 1};

// 초기화한 config 문맥 하나다. 소멸 순서: 문맥 → Registry → pool → 형식.
struct SyncScene {
    SyncScene() noexcept
        : types(allocator), names(allocator),
          objects(allocator, types, ShellSyncContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
    }

    ~SyncScene() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

} // namespace

TEST(ShellSettingsSync_WithoutSettingsDoesNothing) {
    ShellSettingsSync sync(nullptr);
    CHECK(sync.Tick());
    CHECK(sync.LastError() == ErrorCode::None);
}

TEST(ShellSettingsSync_TickSyncsAndCallsOnSynced) {
    SyncScene scene;
    uint32 synced = 0;
    auto handle = scene.config->OnSynced().TryAddLambda(
        [&synced](const config::SyncChanges&) noexcept { ++synced; });
    REQUIRE(handle);
    ShellSettingsSync sync(scene.config.Get());
    CHECK(sync.Tick());
    CHECK(sync.Tick());
    CHECK(synced == 2);
    CHECK(sync.LastError() == ErrorCode::None);
    CHECK(scene.config->OnSynced().Remove(handle.Value()));
}

TEST(ShellSettingsSync_RecordsErrorOnceAndRecovers) {
    SyncScene scene;
    ShellSettingsSync sync(scene.config.Get());
    // OnSynced 안에서 다시 Sync하면 Busy다(콜백 안 Sync 금지). 같은 오류가 이어지면 기록한 오류는
    // 그대로이고, 바깥 Sync가 성공하면 회복한다.
    bool nested = false;
    bool firstInner = true;
    bool secondInner = true;
    ErrorCode during = ErrorCode::None;
    auto handle = scene.config->OnSynced().TryAddLambda([&](const config::SyncChanges&) noexcept {
        if (nested) {
            return;
        }

        nested = true;
        firstInner = sync.Tick();
        secondInner = sync.Tick();
        during = sync.LastError();
    });
    REQUIRE(handle);
    CHECK(sync.Tick());
    CHECK(nested);
    CHECK(!firstInner);
    CHECK(!secondInner);
    CHECK(during == ErrorCode::Busy);
    CHECK(sync.LastError() == ErrorCode::None);
    CHECK(sync.Tick());
    CHECK(sync.LastError() == ErrorCode::None);
    CHECK(scene.config->OnSynced().Remove(handle.Value()));
}

} // namespace shell_settings_sync_tests_file
