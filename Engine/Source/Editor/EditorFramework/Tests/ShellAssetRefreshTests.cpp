#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellAssetRefresh.h"

#include <Base/Compiler.h>
#include <EditorFramework/Shell/ShellAssetEvents.h>
#include <TestSupport/Test.h>

// 바뀐 에셋을 viewport에 알리기의 시험이다(Docs/Design/RocksStrata 49.6절): 시작할 때와 새 에셋은
// 알리지 않음, 내용이 바뀐 저장은 그 id 하나, 같은 내용 저장은 없음, 알리기 실패는 다음 바뀜에
// 다시.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_asset_refresh_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::AssetDeleteMode;
using editor::AssetOperationReport;
using editor::ShellAssetEvents;
using editor::ShellAssetRefresh;

constexpr uint64 HeroRefreshId = 3280;
constexpr uint64 OtherRefreshId = 3281;
constexpr uint64 LateRefreshId = 3282;
constexpr StringView HeroRefreshPath = "/Game/ShellRefresh/Hero";
constexpr StringView OtherRefreshPath = "/Game/ShellRefresh/Other";
constexpr StringView LateRefreshPath = "/Game/ShellRefresh/Late";

// 알린 id를 모으고, 정한 오류로 거부한다.
struct RefreshRecorder {
    explicit RefreshRecorder(Allocator& allocator) noexcept : ids(allocator) {
    }

    ShellAssetRefresh::Refresh Listener() noexcept {
        return ShellAssetRefresh::Refresh::CreateLambda(
            [this](Span<const AssetId> changed) noexcept {
                ++calls;
                ids.Clear();
                return ids.TryAppend(changed) && error == ErrorCode::None
                           ? Result<void>::Success()
                           : Result<void>::Failure(error);
            });
    }

    Array<AssetId> ids;
    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
};

// 저장한 에셋 둘이 있는 세션이다.
struct RefreshScene {
    RefreshScene() noexcept
        : scene(env, "shell-asset-refresh-project", "shell-asset-refresh-engine"),
          events(env.allocator), recorder(env.allocator) {
    }

    bool Prepare() noexcept {
        return env.Ready() && scene.Prepare(env, nullptr) && scene.Open(env) &&
               scene.CreateSaved(HeroRefreshPath, HeroRefreshId) &&
               scene.CreateSaved(OtherRefreshPath, OtherRefreshId);
    }

    const AssetIndex& Index() noexcept {
        return scene.session.Service().Index();
    }

    // id의 값을 level로 바꾸어 저장하고, isPublished면 색인 바뀜을 알린다.
    bool Save(uint64 id, int32 level, bool isPublished = true) noexcept {
        EditorPackageSet& set = scene.session.Packages();
        auto* asset = Pointer<EditableAsset>(set.Registry(), RepresentativeOf(set, id));
        auto scope = scene.session.BeginWrite();
        if (asset == nullptr || !scope) {
            return false;
        }

        asset->level = level;
        const bool saved = set.MarkDirty(FixedId(id)) &&
                           set.Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{});
        if (isPublished) {
            Publish();
        }

        return saved;
    }

    void Publish() noexcept {
        events.Publish(Index().Revision());
    }

    // 열린 id의 지금 파일을 refresh가 알렸는가다.
    bool HasSent(const ShellAssetRefresh& refresh, uint64 id) noexcept {
        const EditorPackageInfo* const package = scene.session.Packages().Find(FixedId(id));
        return package != nullptr && refresh.HasSent(FixedId(id), package->fingerprint);
    }

    AssetEnv env;
    SessionScene scene;
    ShellAssetEvents events;
    RefreshRecorder recorder;
};

TEST(ShellAssetRefresh_SavedContentOnly) {
    RefreshScene rig;
    REQUIRE(rig.Prepare());
    ShellAssetRefresh refresh(rig.env.allocator, rig.Index(), rig.events, rig.recorder.Listener());
    refresh.Start();
    rig.Publish();
    CHECK(rig.recorder.calls == 0);

    REQUIRE(rig.Save(HeroRefreshId, 5));
    CHECK(rig.recorder.calls == 1);
    REQUIRE(rig.recorder.ids.Size() == 1);
    CHECK(rig.recorder.ids[0] == FixedId(HeroRefreshId));

    // 내용이 같은 저장은 새 판이 아니다.
    REQUIRE(rig.Save(HeroRefreshId, 5));
    CHECK(rig.recorder.calls == 1);

    // 새 에셋은 알리지 않고, 그것을 다시 저장하면 알린다.
    REQUIRE(rig.scene.CreateSaved(LateRefreshPath, LateRefreshId));
    rig.Publish();
    CHECK(rig.recorder.calls == 1);
    REQUIRE(rig.Save(LateRefreshId, 2));
    CHECK(rig.recorder.calls == 2);
    REQUIRE(rig.recorder.ids.Size() == 1);
    CHECK(rig.recorder.ids[0] == FixedId(LateRefreshId));
}

// 이벤트가 오기 전의 바뀜도 Update가 알린다. 그때까지, 그리고 알리지 못한 동안은 남은 일이 있다.
TEST(ShellAssetRefresh_UpdateBeforeTheEvent) {
    RefreshScene rig;
    REQUIRE(rig.Prepare());
    ShellAssetRefresh refresh(rig.env.allocator, rig.Index(), rig.events, rig.recorder.Listener());
    refresh.Update();
    CHECK(!refresh.IsPending());
    refresh.Start();
    rig.Publish();
    CHECK(!refresh.IsPending() && rig.recorder.calls == 0);

    REQUIRE(rig.Save(HeroRefreshId, 5, false));
    CHECK(refresh.IsPending() && rig.recorder.calls == 0);
    refresh.Update();
    CHECK(!refresh.IsPending() && rig.recorder.calls == 1);
    REQUIRE(rig.recorder.ids.Size() == 1);
    CHECK(rig.recorder.ids[0] == FixedId(HeroRefreshId));
    refresh.Update();
    rig.Publish();
    CHECK(rig.recorder.calls == 1);

    rig.recorder.error = ErrorCode::OutOfMemory;
    REQUIRE(rig.Save(OtherRefreshId, 5, false));
    refresh.Update();
    CHECK(refresh.IsPending() && rig.recorder.calls == 2);
    // 색인이 그대로면 되풀이하지 않는다.
    refresh.Update();
    CHECK(rig.recorder.calls == 2);
    rig.recorder.error = ErrorCode::None;
    REQUIRE(rig.Save(HeroRefreshId, 6, false));
    refresh.Update();
    CHECK(!refresh.IsPending() && rig.recorder.ids.Size() == 2);
}

// 지웠다 다른 내용으로 되살린 에셋은 바뀐 것이다(viewport가 아직 옛 판을 쥐고 있을 수 있다).
TEST(ShellAssetRefresh_RevivedAsset) {
    RefreshScene rig;
    REQUIRE(rig.Prepare());
    REQUIRE(rig.Save(HeroRefreshId, 5));
    ShellAssetRefresh refresh(rig.env.allocator, rig.Index(), rig.events, rig.recorder.Listener());
    refresh.Start();
    AssetOperationReport report(rig.env.allocator);
    REQUIRE(rig.scene.session.Delete(HeroRefreshPath, AssetDeleteMode::Normal, report));
    rig.Publish();
    CHECK(rig.recorder.calls == 0);
    REQUIRE(rig.scene.CreateSaved(HeroRefreshPath, HeroRefreshId));
    rig.Publish();
    CHECK(rig.recorder.calls == 1);
    REQUIRE(rig.recorder.ids.Size() == 1);
    CHECK(rig.recorder.ids[0] == FixedId(HeroRefreshId));
}

TEST(ShellAssetRefresh_FailureTriesAgain) {
    RefreshScene rig;
    REQUIRE(rig.Prepare());
    ShellAssetRefresh refresh(rig.env.allocator, rig.Index(), rig.events, rig.recorder.Listener());
    CHECK(!rig.HasSent(refresh, HeroRefreshId));
    refresh.Start();
    CHECK(rig.HasSent(refresh, HeroRefreshId) && rig.HasSent(refresh, OtherRefreshId));
    rig.recorder.error = ErrorCode::OutOfMemory;
    REQUIRE(rig.Save(HeroRefreshId, 5));
    CHECK(rig.recorder.calls == 1);
    CHECK(!rig.HasSent(refresh, HeroRefreshId) && rig.HasSent(refresh, OtherRefreshId));

    rig.recorder.error = ErrorCode::None;
    REQUIRE(rig.Save(OtherRefreshId, 6));
    CHECK(rig.recorder.calls == 2);
    REQUIRE(rig.recorder.ids.Size() == 2);
    CHECK(rig.recorder.ids[0] == FixedId(HeroRefreshId));
    CHECK(rig.recorder.ids[1] == FixedId(OtherRefreshId));
    CHECK(rig.HasSent(refresh, HeroRefreshId) && rig.HasSent(refresh, OtherRefreshId));
}

// 시작하지 않았거나 사라진 뒤에는 듣지 않는다.
TEST(ShellAssetRefresh_ListensWhileAlive) {
    RefreshScene rig;
    REQUIRE(rig.Prepare());
    {
        ShellAssetRefresh refresh(rig.env.allocator, rig.Index(), rig.events,
                                  rig.recorder.Listener());
        REQUIRE(rig.Save(HeroRefreshId, 5));
        CHECK(rig.recorder.calls == 0);
        refresh.Start();
        refresh.Start();
        REQUIRE(rig.Save(HeroRefreshId, 6));
        CHECK(rig.recorder.calls == 1);
    }

    REQUIRE(rig.Save(HeroRefreshId, 7));
    CHECK(rig.recorder.calls == 1);
}

} // namespace shell_asset_refresh_tests_file

#endif
