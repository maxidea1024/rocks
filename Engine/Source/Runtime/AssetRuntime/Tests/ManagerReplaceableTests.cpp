#include "ManagerTestSupport.h"
#include "PrepareTestSupport.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>

// 다시 요청해도 되는 때를 묻고 기다리는 시험이다(Docs/Design/AssetSystem 22.4절): 상주와 읽는
// 중에는 기다리고, 모두 놓은 뒤 한 번 알리며, callback에서 낸 요청이 새 판을 준다. 순서는 모두
// 시험이 정한다.
namespace rocks::manager_replaceable_tests_file {

using namespace asset_test;

namespace {

// callback이 불린 수와, 그 안에서 낸 요청이다.
struct Notice {
    AssetManager* manager = nullptr;
    uint32 calls = 0;
    // 0이 아니면 callback 안에서 요청한다.
    uint64 request = 0;
    LoadTicket ticket;
};

AssetReplaceableCallback CallbackOf(Allocator& allocator, Notice& notice) noexcept {
    auto made = AssetReplaceableCallback::TryCreate(allocator, [&notice]() noexcept {
        ++notice.calls;
        if (notice.request != 0) {
            auto ticket = notice.manager->RequestAsset(RequestOf(notice.request));
            CHECK(static_cast<bool>(ticket));
            notice.ticket = Move(ticket.Value());
        }
    });
    CHECK(static_cast<bool>(made));
    return Move(made.Value());
}

bool IsReplaceable(const AssetManager& manager, uint64 id) noexcept {
    const auto replaceable = manager.IsReplaceable(FixedId(id));
    CHECK(static_cast<bool>(replaceable));
    return replaceable.Value();
}

bool IsPending(const AssetManager& manager, uint64 id) noexcept {
    const auto pending = manager.IsReplacementPending(FixedId(id));
    CHECK(static_cast<bool>(pending));
    return pending.Value();
}

// 기다림이 길다는 Warning을 센다.
class WaitWarningCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            event.message.Contains("still in use", StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

} // namespace

TEST(AssetManager_ReplaceableAfterRelease) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    rig.scene.Add(1);
    rig.scene.Add(2);
    REQUIRE(rig.Cook());
    {
        AssetManager idle(rig.config);
        Notice unused;
        CHECK(idle.IsReplaceable(FixedId(1)).Error() == ErrorCode::InvalidArgument);
        CHECK(idle.IsReplacementPending(FixedId(1)).Error() == ErrorCode::InvalidArgument);
        CHECK(idle.NotifyWhenReplaceable(FixedId(1), CallbackOf(env.allocator, unused)).Error() ==
              ErrorCode::InvalidArgument);
    }

    REQUIRE(rig.Start());
    AssetManager& manager = *rig.manager;
    Notice notice;
    notice.manager = &manager;
    CHECK(manager.NotifyWhenReplaceable(AssetId{}, CallbackOf(env.allocator, notice)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(manager.NotifyWhenReplaceable(FixedId(1), AssetReplaceableCallback()).Error() ==
          ErrorCode::InvalidArgument);

    // 매니페스트에 없거나 아무도 쓰지 않는 에셋은 다음 Pump에서 바로 알린다.
    CHECK((IsReplaceable(manager, 1) && IsReplaceable(manager, 99)));
    REQUIRE(manager.NotifyWhenReplaceable(FixedId(1), CallbackOf(env.allocator, notice)));
    CHECK(notice.calls == 0);
    REQUIRE(rig.Pump());
    CHECK(notice.calls == 1);
    REQUIRE(rig.Pump());
    CHECK(notice.calls == 1);

    // 읽는 중이다.
    rig.io.hold = true;
    LoadTicket ticket = rig.Request(1);
    REQUIRE(rig.Pump());
    CHECK((!IsReplaceable(manager, 1) && IsReplaceable(manager, 2)));
    REQUIRE(manager.NotifyWhenReplaceable(FixedId(1), CallbackOf(env.allocator, notice)));
    rig.io.hold = false;
    rig.io.Complete();
    REQUIRE(rig.Settle());
    CHECK((rig.IsLoaded(1) && !IsReplaceable(manager, 1)));
    CHECK(notice.calls == 1);

    // 놓으면 한 번 알리고, callback에서 낸 요청이 다시 읽는다.
    notice.request = 1;
    ticket = LoadTicket();
    REQUIRE(rig.Pump());
    CHECK(notice.calls == 2);
    REQUIRE(rig.Settle());
    CHECK((rig.IsLoaded(1) && notice.calls == 2));

    // Shutdown은 부르지 않고 버린다.
    REQUIRE(manager.NotifyWhenReplaceable(FixedId(1), CallbackOf(env.allocator, notice)));
    REQUIRE(manager.Shutdown());
    CHECK(notice.calls == 2);
    CHECK(manager.IsReplaceable(FixedId(1)).Error() == ErrorCode::ShuttingDown);
    CHECK(manager.IsReplacementPending(FixedId(1)).Error() == ErrorCode::ShuttingDown);
    CHECK(manager.NotifyWhenReplaceable(FixedId(1), CallbackOf(env.allocator, notice)).Error() ==
          ErrorCode::ShuttingDown);
    notice.ticket = LoadTicket();
}

// 에디터 원천 모드에서 파일이 바뀌었다. 옛 판이 상주한 동안의 요청은 옛 판을 주고, 알림 뒤의 요청은
// 새 판을 준다.
TEST(AssetManager_ReplaceableLoadsNewVersion) {
    constexpr uint64 NewKey = 50;
    AssetEnv env;
    REQUIRE(env.Ready());
    TestPreparer preparer;
    CookedManifest initial(env.allocator);
    ManagerRig rig(env);
    preparer.scene = &rig.scene;
    preparer.allocator = &env.allocator;
    preparer.autoCook = true;
    rig.scene.Add(1);
    preparer.Know({1});
    REQUIRE(rig.Cook());
    FillManifestHeader(initial);
    rig.config.loader.manifest = &initial;
    rig.config.preparer = &preparer;
    REQUIRE(rig.Start());
    AssetManager& manager = *rig.manager;
    LoadTicket ticket = rig.Request(1);
    REQUIRE((rig.Settle() && rig.Settle()));
    REQUIRE(rig.IsLoaded(1));
    const auto keyOf = [&]() noexcept {
        AssetLoader& loader = manager.Loader();
        return loader.EntryAt(loader.FindEntryIndex(FixedId(1)))->cookKey;
    };
    preparer.changedKey = NewKey;
    LoadTicket again = rig.Request(1);
    REQUIRE((rig.Settle() && rig.Settle()));
    CHECK(!(keyOf() == ManifestDigestOf(NewKey)));

    Notice notice;
    notice.manager = &manager;
    notice.request = 1;
    REQUIRE(manager.NotifyWhenReplaceable(FixedId(1), CallbackOf(env.allocator, notice)));
    ticket = LoadTicket();
    again = LoadTicket();
    REQUIRE((rig.Settle() && rig.Settle() && rig.Settle()));
    CHECK(notice.calls == 1);
    CHECK((rig.IsLoaded(1) && keyOf() == ManifestDigestOf(NewKey)));
    notice.ticket = LoadTicket();
}

// 같은 에셋을 기다리던 곳은 같은 Pump에서 모두 불리고, 첫 callback의 요청이 뒤의 것을 막지 않는다.
TEST(AssetManager_ReplaceableCallsEveryWaiter) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    rig.scene.Add(1);
    rig.scene.Add(2);
    REQUIRE((rig.Cook() && rig.Start()));
    AssetManager& manager = *rig.manager;
    LoadTicket ticket = rig.Request(1);
    LoadTicket other = rig.Request(2);
    REQUIRE(rig.Settle());
    Notice first;
    first.manager = &manager;
    first.request = 1;
    Notice second;
    second.manager = &manager;
    second.request = 1;
    Notice third;
    REQUIRE(manager.NotifyWhenReplaceable(FixedId(1), CallbackOf(env.allocator, first)));
    REQUIRE(manager.NotifyWhenReplaceable(FixedId(2), CallbackOf(env.allocator, third)));
    REQUIRE(manager.NotifyWhenReplaceable(FixedId(1), CallbackOf(env.allocator, second)));
    CHECK((IsPending(manager, 1) && IsPending(manager, 2) && !IsPending(manager, 3)));
    REQUIRE(rig.Pump());
    CHECK((first.calls == 0 && second.calls == 0 && third.calls == 0));
    ticket = LoadTicket();
    REQUIRE(rig.Pump());
    CHECK((first.calls == 1 && second.calls == 1 && third.calls == 0));
    CHECK((!IsPending(manager, 1) && IsPending(manager, 2)));
    REQUIRE(rig.Settle());
    CHECK((rig.IsLoaded(1) && first.calls == 1 && second.calls == 1));
    other = LoadTicket();
    REQUIRE(rig.Pump());
    CHECK((third.calls == 1 && !IsPending(manager, 2)));
    first.ticket = LoadTicket();
    second.ticket = LoadTicket();
}

// 준비 중인 티켓은 옛 내용을 준비했을 수 있다. 그 티켓을 놓을 때까지 기다린다.
TEST(AssetManager_ReplaceableWaitsForPreparingTicket) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TestPreparer preparer;
    CookedManifest initial(env.allocator);
    ManagerRig rig(env);
    preparer.scene = &rig.scene;
    preparer.allocator = &env.allocator;
    rig.scene.Add(1);
    preparer.Know({1});
    REQUIRE(rig.Cook());
    FillManifestHeader(initial);
    rig.config.loader.manifest = &initial;
    rig.config.preparer = &preparer;
    REQUIRE(rig.Start());
    AssetManager& manager = *rig.manager;
    CHECK(IsReplaceable(manager, 1));
    LoadTicket ticket = rig.Request(1);
    REQUIRE(rig.Pump());
    CHECK((preparer.live == 1 && !IsReplaceable(manager, 1)));
    Notice notice;
    REQUIRE(manager.NotifyWhenReplaceable(FixedId(1), CallbackOf(env.allocator, notice)));
    REQUIRE(rig.Pump());
    CHECK(notice.calls == 0);
    REQUIRE(preparer.Cook(1));
    REQUIRE((rig.Settle() && rig.Settle()));
    REQUIRE(rig.IsLoaded(1));
    CHECK((notice.calls == 0 && !IsReplaceable(manager, 1)));
    ticket = LoadTicket();
    REQUIRE((rig.Settle() && rig.Settle()));
    CHECK((notice.calls == 1 && IsReplaceable(manager, 1)));
}

// 오래 기다린다는 Warning은 기다리는 곳이 여럿이어도 에셋마다 한 번이다.
TEST(AssetManager_ReplaceableWarnsOnce) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitWarningCounter warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE((logs.Start() && logs.AddSink(warnings)));
    const LogInstallScope installed(logs);
    ManagerRig rig(env);
    rig.scene.Add(1);
    REQUIRE((rig.Cook() && rig.Start()));
    LoadTicket ticket = rig.Request(1);
    REQUIRE(rig.Settle());
    Notice notice;
    REQUIRE(rig.manager->NotifyWhenReplaceable(FixedId(1), CallbackOf(env.allocator, notice)));
    REQUIRE(rig.manager->NotifyWhenReplaceable(FixedId(1), CallbackOf(env.allocator, notice)));
    for (uint32 pump = 1; pump < ReplaceableWarningPumps; ++pump) {
        REQUIRE(rig.Pump());
    }

    (void)logs.Pump();
    CHECK(warnings.count == 0);
    REQUIRE((rig.Pump() && rig.Pump() && rig.Pump()));
    (void)logs.Pump();
    CHECK((warnings.count == 1 && notice.calls == 0));
    ticket = LoadTicket();
    REQUIRE(rig.Settle());
    CHECK(notice.calls == 2);
}

} // namespace rocks::manager_replaceable_tests_file
