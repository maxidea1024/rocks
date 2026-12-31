#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/AssetObject.h"
#include "../Private/Blend/AnimationBlendCreate.h"
#include "AnimationBlendEditorTestBench.h"

#include <ToolElements/Dialogs/CustomDialog.h>

// 새 블렌드 시험이다(Docs/Design/AnimationBlend 10.2절): 스켈레톤을 고르고 이름을 지은 뒤 만든다.
namespace animation_blend_create_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_blend_editor_test_support;

namespace {

constexpr uint64 MissingId = 0x9299;
constexpr StringView Folder = "/Game/Moves";

struct CreateBench : BlendEditorBench {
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

    void Begin(uint32 axisCount) noexcept {
        // 폴더의 글은 부르는 동안만 산다.
        String folder(screen.allocator);
        CHECK(folder.TryAssign(Folder));
        BeginAnimationBlendCreate(
            Services(), {.owner = *root, .browsing = browsing, .folder = folder.View()}, axisCount);
    }

    void Pick(uint64 skeleton) noexcept {
        const AssetId ids[] = {FixedId(skeleton)};
        picked.onConfirmed.Execute(ids);
    }

    Result<AssetId> Create(StringView path, AssetId skeleton, uint32 axisCount) noexcept {
        return CreateAnimationBlend(Services(),
                                    {.path = path, .type = ObjectTypeIdOf<AnimationBlend>()},
                                    skeleton, axisCount);
    }

    // 만든 블렌드의 축 수와 스켈레톤이다.
    bool Matches(AssetId blend, usize axisCount, uint64 skeleton) noexcept {
        const auto object = OpenAssetObject(assets.Packages(), blend);
        bool matches = false;
        return object &&
               ReadObject<AnimationBlend>(
                   assets.Packages().Registry(), assets.Packages().Access(), object.Value(),
                   [&](const AnimationBlend& value) noexcept {
                       matches = value.axes.Size() == axisCount && value.samples.IsEmpty() &&
                                 value.skeleton.Handle() == assets.Asset(skeleton);
                       return Result<void>::Success();
                   }) &&
               matches;
    }

    // 등록이 쥐는 자리다. 놓으면 요청이 끝난다.
    SharedPtr<AssetBrowsingToken> pending;
};

} // namespace

TEST(EditorAnimation_BlendCreatePicksASkeletonThenNames) {
    CreateBench bench;
    REQUIRE(bench.ready);
    const StringView names[] = {"NewAnimationBlend1D", "NewAnimationBlend"};
    const StringView paths[] = {"/Game/Moves/Line", "/Game/Moves/Plane"};
    for (uint32 axisCount = 1; axisCount <= AnimationBlendMaxAxes; ++axisCount) {
        bench.Begin(axisCount);
        REQUIRE(bench.modals->isOpen);
        CHECK(ShowsAs(bench.modals->title, "Pick Skeleton"));
        CHECK(bench.pickers == static_cast<int32>(axisCount) && bench.picksSkeleton);
        CHECK(bench.picked.selection == AssetPickerSelectionMode::Single);
        CHECK(bench.browser.begun == static_cast<int32>(axisCount) - 1);

        bench.Pick(OtherSkeletonId);
        CHECK(!bench.modals->isOpen);
        REQUIRE(bench.browser.begun == static_cast<int32>(axisCount));
        CHECK(bench.browser.folder.View() == Folder);
        CHECK(bench.browser.name.View() == names[axisCount - 1]);
        CHECK(bench.browser.type == ObjectTypeIdOf<AnimationBlend>());

        const auto made = bench.browser.create.Execute(
            {.path = paths[axisCount - 1], .type = ObjectTypeIdOf<AnimationBlend>()});
        REQUIRE(made);
        CHECK(bench.Matches(made.Value(), axisCount, OtherSkeletonId));
    }

    CHECK(bench.list->Count() == 0);
}

// 고르지 않고 닫으면 이름을 짓지 않는다.
TEST(EditorAnimation_BlendCreateCancelMakesNothing) {
    CreateBench bench;
    REQUIRE(bench.ready);
    bench.Begin(1);
    REQUIRE(bench.modals->isOpen);
    auto* const dialog = ui::ElementCast<ui::CustomDialog>(bench.modals->content.Get());
    REQUIRE(dialog != nullptr);
    // Open, Cancel 순서다.
    CHECK(!dialog->ButtonAt(0)->IsEnabled());
    REQUIRE(dialog->PressButton(1));
    CHECK(!bench.modals->isOpen && bench.browser.begun == 0 && bench.list->Count() == 0);
}

// 시작하지 못하면 알린다: 선택기가 없음, 이름을 지을 곳이 없음.
TEST(EditorAnimation_BlendCreateReportsWhatDidNotStart) {
    CreateBench bench;
    REQUIRE(bench.ready);
    bench.browser.result = ErrorCode::Busy;
    bench.Begin(2);
    bench.Pick(SkeletonId);
    CHECK(bench.browser.begun == 1 && bench.list->Count() == 1);

    bench.browsing.SetPickerSource(nullptr, {});
    bench.Begin(2);
    CHECK(!bench.modals->isOpen && bench.list->Count() == 2);
}

TEST(EditorAnimation_BlendCreateReportsWhatWasNotCreated) {
    CreateBench bench;
    REQUIRE(bench.ready);
    // 고른 뒤 지운 스켈레톤이다.
    CHECK(bench.Create("/Game/Lost", FixedId(MissingId), 1).Error() == ErrorCode::NotFound);
    CHECK(bench.list->Count() == 1 && bench.assets.assets.Entry("/Game/Lost") == nullptr);
    // 논리 경로가 아니다.
    CHECK(!bench.Create("Move", FixedId(SkeletonId), 1));
    CHECK(bench.list->Count() == 2);

    bench.extensions.AttachAssetSession(nullptr);
    CHECK(bench.Create("/Game/Late", FixedId(SkeletonId), 1).Error() == ErrorCode::NotReady);
    CHECK(bench.list->Count() == 3);
}

} // namespace animation_blend_create_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
