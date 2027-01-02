#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/AssetObject.h"
#include "../Private/Composition/AnimationCompositionCreate.h"
#include "AnimationCompositionChildTestBench.h"
#include "AnimationCompositionEditorTestBench.h"

// 새 컴포지션 시험이다(Docs/Design/AnimationComposition 13.2절): 스켈레톤을 고르거나 클립에서
// 만든다.
namespace animation_composition_create_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_editor_test_support;

namespace {

constexpr uint64 MissingId = 0x9299;
constexpr StringView Folder = "/Game/Moves";

struct CreateBench : CompositionEditorBench {
    SkeletonAssetCreateServices Services() noexcept {
        if (!pending) {
            auto made = SharedPtr<AssetBrowsingToken>::TryMake(screen.allocator);
            CHECK(made);
            pending = made ? Move(made.Value()) : SharedPtr<AssetBrowsingToken>();
        }

        return {.allocator = screen.allocator,
                .extensions = extensions,
                .notifications = notifications,
                .pending = pending};
    }

    Result<AssetId> FromClip(StringView path, uint64 clip) noexcept {
        return CreateAnimationCompositionFromClip(
            Services(), {.path = path, .type = ObjectTypeIdOf<AnimationComposition>()},
            FixedId(clip));
    }

    void FromClips(Span<const AssetId> clips, bool shows = true) noexcept {
        CreateAnimationCompositionsFromClips(Services(), clips, shows ? &browsing : nullptr);
    }

    // 만든 컴포지션이다. 기본 슬롯의 줄 하나, Default 섹션 하나, 세그먼트 segments개다.
    bool Matches(AssetId made, uint64 skeleton, usize segments) noexcept {
        const auto object = OpenAssetObject(assets.Packages(), made);
        bool matches = false;
        return object &&
               ReadObject<AnimationComposition>(
                   assets.Packages().Registry(), assets.Packages().Access(), object.Value(),
                   [&](const AnimationComposition& value) noexcept {
                       matches = value.skeleton.Handle() == assets.Asset(skeleton) &&
                                 value.slotTracks.Size() == 1 &&
                                 value.slotTracks[0].slot == assets.N("DefaultSlot") &&
                                 value.slotTracks[0].segments.Size() == segments &&
                                 value.clips.Size() == segments && value.sections.Size() == 1 &&
                                 value.sections[0].name == assets.N("Default");
                       return Result<void>::Success();
                   }) &&
               matches;
    }

    // 경로에 있는 에셋이다. 없으면 null이다.
    AssetId Find(StringView path) noexcept {
        const auto* const entry = assets.assets.Entry(path);
        return entry != nullptr ? entry->id : AssetId{};
    }

    // 등록이 쥐는 자리다. 놓으면 요청이 끝난다.
    SharedPtr<AssetBrowsingToken> pending;
};

} // namespace

TEST(EditorAnimation_CompositionCreatePicksASkeletonThenNames) {
    CreateBench bench;
    REQUIRE(bench.ready);
    String folder(bench.screen.allocator);
    REQUIRE(folder.TryAssign(Folder));
    BeginAnimationCompositionCreate(
        bench.Services(),
        {.owner = *bench.root, .browsing = bench.browsing, .folder = folder.View()});
    REQUIRE(bench.modals->isOpen && bench.picksSkeleton);
    const AssetId picked[] = {FixedId(OtherSkeletonId)};
    bench.picked.onConfirmed.Execute(picked);
    REQUIRE(!bench.modals->isOpen && bench.browser.begun == 1);
    CHECK(bench.browser.folder.View() == Folder);
    CHECK(bench.browser.name.View() == NewAnimationCompositionName);
    CHECK(bench.browser.type == ObjectTypeIdOf<AnimationComposition>());
    const auto made = bench.browser.create.Execute(
        {.path = "/Game/Moves/Kick", .type = ObjectTypeIdOf<AnimationComposition>()});
    REQUIRE(made);
    CHECK(bench.Matches(made.Value(), OtherSkeletonId, 0) && bench.list->Count() == 0);
}

// 클립 전체가 세그먼트 하나다. 만든 것은 문제가 없다.
TEST(EditorAnimation_CompositionCreateFromAClip) {
    CreateBench bench;
    REQUIRE(bench.ready);
    const auto made = bench.FromClip("/Game/Step", WalkId);
    REQUIRE(made && bench.Matches(made.Value(), SkeletonId, 1));
    const auto object = OpenAssetObject(bench.assets.Packages(), made.Value());
    REQUIRE(object);
    bool isWhole = false;
    REQUIRE(ReadObject<AnimationComposition>(
        bench.assets.Packages().Registry(), bench.assets.Packages().Access(), object.Value(),
        [&](const AnimationComposition& value) noexcept {
            const AnimationCompositionSegment& segment = value.slotTracks[0].segments[0];
            isWhole = segment.clipStartTime == 0.0f && segment.clipEndTime == 1.0f;
            Array<AnimationCompositionDiagnostic> issues(bench.screen.allocator);
            return CollectAnimationCompositionIssues(bench.assets.Packages().Registry(),
                                                     bench.assets.Packages().Access(), value,
                                                     issues)
                               .IsOk() &&
                           issues.IsEmpty()
                       ? Result<void>::Success()
                       : Result<void>::Failure(ErrorCode::InvalidArgument);
        }));
    CHECK(isWhole);
}

// 놓을 수 없는 클립이면 만들지 않고 까닭을 알린다.
TEST(EditorAnimation_CompositionCreateReportsABadClip) {
    CreateBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.FromClip("/Game/Lost", MissingId).Error() == ErrorCode::NotFound);
    CHECK(bench.list->Count() == 1);
    REQUIRE(bench.assets.Create<AnimationClip>("/Game/Loose", ExtraId) &&
            bench.assets.Save(ExtraId));
    CHECK(bench.FromClip("/Game/Lost", ExtraId).Error() == ErrorCode::InvalidArgument);
    REQUIRE(bench.assets.MakeClip("/Game/Nothing", ExtraId + 1, SkeletonId,
                                  [](AnimationClip& clip) noexcept {
                                      clip.source.frameCount = 0;
                                      return true;
                                  }));
    CHECK(bench.FromClip("/Game/Lost", ExtraId + 1).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.list->Count() == 3 && bench.Find("/Game/Lost").IsNull());

    bench.extensions.AttachAssetSession(nullptr);
    CHECK(bench.FromClip("/Game/Lost", WalkId).Error() == ErrorCode::NotReady);
    bench.FromClips(Span<const AssetId>());
    CHECK(bench.list->Count() == 5);
}

// 하나면 이름을 짓게 하고, 여럿이면 클립마다 바로 만들어 보여 준다. 실패한 것은 건너뛴다.
TEST(EditorAnimation_CompositionCreateFromSelectedClips) {
    CreateBench bench;
    REQUIRE(bench.ready);
    const AssetId one[] = {FixedId(WalkId)};
    bench.FromClips(one);
    REQUIRE(bench.browser.begun == 1);
    CHECK(bench.browser.folder.View() == "/Game" &&
          bench.browser.name.View() == "Walk_Composition");
    CHECK(bench.Find("/Game/Walk_Composition").IsNull());
    const auto named = bench.browser.create.Execute({.path = "/Game/Walk_Composition"});
    REQUIRE(named && bench.Matches(named.Value(), SkeletonId, 1));

    const AssetId many[] = {FixedId(WalkId), FixedId(MissingId), FixedId(RunId)};
    bench.FromClips(many);
    CHECK(bench.browser.begun == 1 && bench.list->Count() == 1);
    const AssetId run = bench.Find("/Game/Run_Composition");
    CHECK(!run.IsNull() && bench.Matches(run, SkeletonId, 1));
    // 차 있는 이름에는 번호가 붙고, 처음 만든 것부터 보인다.
    CHECK(!bench.browser.shown.IsNull() && !(bench.browser.shown == run) &&
          !(bench.browser.shown == named.Value()));

    // Asset Browser가 없으면 하나라도 바로 만든다.
    const AssetId jog[] = {FixedId(JogId)};
    bench.FromClips(jog, false);
    CHECK(!bench.Find("/Game/Jog_Composition").IsNull() && bench.browser.begun == 1);
}

// 고르거나 이름을 짓는 사이에 등록이 끝나면, 그 뒤의 답과 남은 메뉴는 아무것도 하지 않는다.
TEST(EditorAnimation_CompositionCreateEndsWithTheRegistration) {
    CreateBench bench;
    REQUIRE(bench.ready);
    BeginAnimationCompositionCreate(
        bench.Services(), {.owner = *bench.root, .browsing = bench.browsing, .folder = Folder});
    REQUIRE(bench.modals->isOpen && bench.pending->IsActive());
    bench.pending.Reset();
    const AssetId skeleton[] = {FixedId(OtherSkeletonId)};
    bench.picked.onConfirmed.Execute(skeleton);
    CHECK(!bench.modals->isOpen && bench.browser.begun == 0);

    const AssetId clip[] = {FixedId(WalkId)};
    const SkeletonAssetCreateServices left = bench.Services();
    CreateAnimationCompositionsFromClips(left, clip, &bench.browsing);
    REQUIRE(bench.browser.begun == 1 && bench.pending->IsActive());
    bench.pending.Reset();
    CHECK(bench.browser.create.Execute({.path = "/Game/Walk_Composition"}).Error() ==
          ErrorCode::Cancelled);
    CHECK(bench.Find("/Game/Walk_Composition").IsNull());

    const int32 pickers = bench.pickers;
    BeginAnimationCompositionCreate(
        left, {.owner = *bench.root, .browsing = bench.browsing, .folder = Folder});
    CreateAnimationCompositionsFromClips(left, clip, &bench.browsing);
    CreateAnimationCompositionsFromClips(left, clip, nullptr);
    CHECK(bench.pickers == pickers && bench.browser.begun == 1);
    // 기능이 끝난 뒤이므로 알림은 없다.
    CHECK(bench.Find("/Game/Walk_Composition").IsNull() && bench.list->Count() == 0);
}

// 자식에는 부모와 스켈레톤만 적힌다. 자식은 부모가 될 수 없다.
TEST(EditorAnimation_CompositionCreateAChild) {
    CreateBench bench;
    REQUIRE(bench.ready);
    const AssetId parents[] = {FixedId(CompositionId)};
    CHECK(!IsIndexedChildComposition(bench.Services(), parents[0]));
    CreateChildAnimationCompositions(bench.Services(), parents, &bench.browsing);
    REQUIRE(bench.browser.begun == 1 && bench.browser.name.View() == "Attack_Child");
    CHECK(bench.browser.type == ObjectTypeIdOf<AnimationComposition>());

    CreateChildAnimationCompositions(bench.Services(), parents, nullptr);
    const AssetId made = bench.Find("/Game/Attack_Child");
    REQUIRE(!made.IsNull());
    CHECK(IsIndexedChildComposition(bench.Services(), made) && bench.list->Count() == 0);
    const auto object = OpenAssetObject(bench.assets.Packages(), made);
    REQUIRE(object);
    bool isChild = false;
    REQUIRE(ReadObject<AnimationComposition>(
        bench.assets.Packages().Registry(), bench.assets.Packages().Access(), object.Value(),
        [&](const AnimationComposition& child) noexcept {
            isChild = child.parent.Handle() == bench.assets.Asset(CompositionId) &&
                      child.skeleton.Handle() == bench.assets.Asset(SkeletonId) &&
                      child.slotTracks.IsEmpty() && child.sections.IsEmpty();
            return Result<void>::Success();
        }));
    CHECK(isChild);

    const auto refused = CreateChildAnimationComposition(
        bench.Services(),
        {.path = "/Game/Grandchild", .type = ObjectTypeIdOf<AnimationComposition>()}, made);
    CHECK(refused.Error() == ErrorCode::InvalidArgument && bench.list->Count() == 1);
    CHECK(bench.Find("/Game/Grandchild").IsNull());
}

} // namespace animation_composition_create_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
