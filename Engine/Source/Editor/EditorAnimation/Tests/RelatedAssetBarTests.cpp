#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationEditorShellTestBench.h"
#include "RelatedAssetTestBench.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <SkeletonView/RelatedAssetBar.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/CheckState.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Menus/MenuRow.h>

// 관련 에셋의 단추 줄이다(Docs/Design/MeshEditor 20.4절).
namespace related_asset_bar_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::related_asset_test_support;
using namespace rocks::editor::animation_editor_shell_test_support;

namespace {

Vec2 CenterOf(const ui::Element& element) noexcept {
    const ui::Geometry& geometry = element.GetGeometry();
    return geometry.render.Apply(geometry.size * 0.5f);
}

// 블렌드 창의 줄이다. 종류마다 여는 함수가 연 에셋을 적는다.
struct BarBench : EditorShellBench<RelatedBench, BlendId> {
    BarBench() noexcept {
        subject = assets.BlendSubject();
        const TypeId types[] = {ObjectTypeIdOf<Skeleton>(),       ObjectTypeIdOf<SkeletalMesh>(),
                                ObjectTypeIdOf<AnimationClip>(),  ObjectTypeIdOf<AnimationBlend>(),
                                ObjectTypeIdOf<AnimationGraph>(), ObjectTypeIdOf<PhysicsAsset>()};
        for (const TypeId type : types) {
            ready = ready && RegisterKind(type);
        }

        ready = ready && MakeBar();
    }

    ~BarBench() noexcept {
        if (bar) {
            bar->Release();
        }
    }

    bool RegisterKind(TypeId type) noexcept {
        auto token =
            kinds.Register({.type = type,
                            .displayName = Text::FromValue("Kind"),
                            .icon = ui::VectorImageKey::FromPath("Common/File"),
                            .open = AssetOpener::CreateLambda([this](AssetId asset) noexcept {
                                ++opens;
                                opened = asset;
                                return openError == ErrorCode::None
                                           ? Result<void>::Success()
                                           : Result<void>::Failure(openError);
                            })});
        return token && tokens.TryPushBack(Move(token.Value()));
    }

    RelatedAssetBarArgs Args() noexcept {
        return {.packages = &assets.Packages(),
                .types = &assets.env.types,
                .kinds = &kinds,
                .history = &assets.history,
                .browsing = &browsing,
                .shaper = screen.MakeShaper(),
                .subject = Delegate<RelatedAssetSubject()>::CreateLambda(
                    [this]() noexcept { return subject; })};
    }

    bool MakeBar() noexcept {
        auto made = RelatedAssetBar::Make(screen.allocator, Args());
        if (!made) {
            return false;
        }

        bar = made.Value();
        return root->TryAddChild(bar) && Frame();
    }

    // 프레임 하나다. 줄은 프레임 타이머로 맞춘다.
    bool Frame() noexcept {
        screen.app.BeginFrame();
        return screen.Paint();
    }

    bool Click(const ui::Element* element) noexcept {
        return element != nullptr && screen.Click(CenterOf(*element));
    }

    bool SaysName(Kind kind, StringView expected) noexcept {
        const ui::CheckBox* const button = bar->OpenButton(kind);
        String text(assets.env.allocator);
        return button != nullptr && button->GetAccessibleText(text) && text.View() == expected;
    }

    bool SaysToolTip(Kind kind, StringView expected) noexcept {
        const ui::CheckBox* const button = bar->OpenButton(kind);
        String text(assets.env.allocator);
        return button != nullptr && button->GetToolTipText(text) && text.View() == expected;
    }

    bool IsPressed(Kind kind) const noexcept {
        const ui::CheckBox* const button = bar->OpenButton(kind);
        return button != nullptr && button->GetState() == ui::CheckState::Checked;
    }

    bool IsLatest(uint64 id) const noexcept {
        const Span<const AssetId> recent = assets.history.Assets();
        return !recent.IsEmpty() && recent[0] == FixedId(id);
    }

    RelatedAssetSubject subject;
    Array<AssetKindToken> tokens{screen.allocator};
    SharedPtr<RelatedAssetBar> bar;
    int32 opens = 0;
    AssetId opened{};
    ErrorCode openError = ErrorCode::None;
};

} // namespace

TEST(RelatedAssetBar_ShowsOneButtonPerKind) {
    BarBench bench;
    REQUIRE(bench.ready);
    // 창이 열린 것도 기억한다.
    CHECK(bench.IsLatest(BlendId));
    CHECK(bench.SaysName(Kind::Skeleton, "Skeleton: Hero"));
    CHECK(bench.SaysName(Kind::SkeletalMesh, "Skeletal Mesh: Ant"));
    CHECK(bench.SaysName(Kind::Animation, "Animation: Move"));
    CHECK(bench.SaysName(Kind::AnimationGraph, "Animation Graph: Locomotion"));
    CHECK(bench.SaysName(Kind::PhysicsAsset, "Physics: Body"));
    CHECK(bench.SaysToolTip(Kind::SkeletalMesh, "Ant\n/Game/Ant"));

    CHECK(bench.IsPressed(Kind::Animation) && !bench.IsPressed(Kind::SkeletalMesh) &&
          !bench.IsPressed(Kind::Skeleton));
    // 후보가 둘 이상인 칸만 메뉴가 있다.
    CHECK(bench.bar->MenuButton(Kind::SkeletalMesh) != nullptr &&
          bench.bar->MenuButton(Kind::Animation) != nullptr);
    CHECK(bench.bar->MenuButton(Kind::Skeleton) == nullptr &&
          bench.bar->MenuButton(Kind::AnimationGraph) == nullptr &&
          bench.bar->MenuButton(Kind::PhysicsAsset) == nullptr);

    // 두 단추는 높이가 같고, 사이에는 구분선만 있다. 칸 사이는 16이다.
    const ui::Geometry& open = bench.bar->OpenButton(Kind::SkeletalMesh)->GetGeometry();
    const ui::Geometry& menu = bench.bar->MenuButton(Kind::SkeletalMesh)->GetGeometry();
    const ui::Geometry& next = bench.bar->OpenButton(Kind::Animation)->GetGeometry();
    CHECK(open.size == Vec2(48, 24) && menu.size == Vec2(24, 24));
    CHECK(bench.bar->OpenButton(Kind::Skeleton)->GetGeometry().size == Vec2(72, 24));
    const float openLeft = open.render.Apply(Vec2()).x;
    const float menuLeft = menu.render.Apply(Vec2()).x;
    CHECK(menuLeft == openLeft + 48 + 1);
    CHECK(next.render.Apply(Vec2()).x == menuLeft + 24 + 16);
}

TEST(RelatedAssetBar_OpensAndRemembers) {
    BarBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Click(bench.bar->OpenButton(Kind::SkeletalMesh)));
    CHECK(bench.opens == 1 && bench.opened == FixedId(AntId) && bench.IsLatest(AntId));
    CHECK(!bench.IsPressed(Kind::SkeletalMesh));

    // 창의 에셋 자신이다.
    REQUIRE(bench.Click(bench.bar->OpenButton(Kind::Animation)));
    CHECK(bench.opens == 1 && bench.IsLatest(AntId) && bench.IsPressed(Kind::Animation));

    // 열지 못한 것은 기억하지 않는다.
    bench.openError = ErrorCode::IoError;
    REQUIRE(bench.Click(bench.bar->OpenButton(Kind::Skeleton)));
    CHECK(bench.opens == 2 && bench.IsLatest(AntId));
}

TEST(RelatedAssetBar_MenuChoosesAnAsset) {
    BarBench bench;
    REQUIRE(bench.ready);
    ui::ComboButton* const menu = bench.bar->MenuButton(Kind::Animation);
    REQUIRE(menu != nullptr);
    REQUIRE(bench.Click(menu));
    REQUIRE((menu->IsOpen() && bench.pickers == 1));
    CHECK(bench.pickedTypes.Size() == 1 &&
          bench.pickedTypes[0] == ObjectTypeIdOf<AnimationAsset>());
    CHECK(bench.picked.selection == AssetPickerSelectionMode::Single &&
          bench.picked.view == AssetPickerViewMode::List &&
          bench.picked.initialSelection == FixedId(BlendId));
    CHECK(bench.picked.filter.Execute(FixedId(WalkId)) &&
          !bench.picked.filter.Execute(FixedId(GallopId)) &&
          !bench.picked.filter.Execute(FixedId(AntId)));

    // 검색 글을 고치면 선택기가 빈 고르기를 보내기도 한다.
    bench.picked.onSelected.Execute({});
    CHECK(menu->IsOpen() && bench.opens == 0);
    const AssetId walk[] = {FixedId(WalkId)};
    bench.picked.onSelected.Execute(walk);
    REQUIRE(bench.Frame());
    CHECK(!menu->IsOpen() && bench.opens == 1 && bench.opened == FixedId(WalkId) &&
          bench.IsLatest(WalkId));

    // 창의 에셋을 두 번 누르면 메뉴만 닫힌다.
    REQUIRE(bench.Click(menu));
    REQUIRE(menu->IsOpen());
    const AssetId own[] = {FixedId(BlendId)};
    bench.picked.onConfirmed.Execute(own);
    REQUIRE(bench.Frame());
    CHECK(!menu->IsOpen() && bench.opens == 1);

    REQUIRE(bench.Click(menu));
    ui::MenuRow* const show =
        BlendWindowBench::FindRow(menu->MenuContent(), "Show In Asset Browser");
    REQUIRE(show != nullptr);
    CHECK(show->IsEnabled());
    show->Invoke();
    CHECK(bench.browser.shown == FixedId(BlendId) && bench.opens == 1);
}

// 선택기를 만들 수 없는 화면의 메뉴에는 고르는 목록이 없다.
TEST(RelatedAssetBar_MenuWithoutPicker) {
    BarBench bench;
    REQUIRE(bench.ready);
    bench.browsing.SetPickerSource(nullptr, {});
    ui::ComboButton* const menu = bench.bar->MenuButton(Kind::SkeletalMesh);
    REQUIRE(menu != nullptr);
    REQUIRE(bench.Click(menu));
    CHECK(menu->IsOpen() && bench.pickers == 0 &&
          BlendWindowBench::FindRow(menu->MenuContent(), "Show In Asset Browser") != nullptr);
}

TEST(RelatedAssetBar_FollowsItsAssets) {
    BarBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.bar->ShowsUnsaved(Kind::SkeletalMesh));
    REQUIRE((bench.assets.SetBody(AntId, OtherBodyId) && bench.Frame()));
    CHECK(bench.bar->ShowsUnsaved(Kind::SkeletalMesh) && !bench.bar->ShowsUnsaved(Kind::Skeleton));
    // 저장한 의존이 바뀌었으므로 물리 에셋의 칸도 바뀐다.
    REQUIRE((bench.assets.Save(AntId) && bench.Frame()));
    CHECK(!bench.bar->ShowsUnsaved(Kind::SkeletalMesh) &&
          bench.SaysName(Kind::PhysicsAsset, "Physics: Aloof"));

    // 다른 창이 적은 기록을 따른다. bear에는 물리 에셋이 없다.
    bench.assets.history.Record(FixedId(BearId));
    REQUIRE(bench.Frame());
    CHECK(bench.SaysName(Kind::SkeletalMesh, "Skeletal Mesh: bear") &&
          bench.bar->OpenButton(Kind::PhysicsAsset) == nullptr);

    // 창이 저장하지 않은 스켈레톤을 바로 따른다.
    bench.subject.skeleton = FixedId(OtherSkeletonId);
    REQUIRE(bench.Frame());
    CHECK(bench.SaysName(Kind::SkeletalMesh, "Skeletal Mesh: Aardvark") &&
          bench.SaysName(Kind::Animation, "Animation: Move"));
}

// 열 수 없는 종류의 칸은 없다. 창의 에셋 칸은 남는다.
TEST(RelatedAssetBar_HidesKindsThatCannotOpen) {
    BarBench bench;
    REQUIRE(bench.ready);
    bench.tokens.Clear();
    REQUIRE(bench.Frame());
    CHECK(bench.bar->OpenButton(Kind::Skeleton) == nullptr &&
          bench.bar->OpenButton(Kind::SkeletalMesh) == nullptr &&
          bench.bar->OpenButton(Kind::AnimationGraph) == nullptr);
    CHECK(bench.IsPressed(Kind::Animation));
    REQUIRE(bench.RegisterKind(ObjectTypeIdOf<SkeletalMesh>()));
    REQUIRE(bench.Frame());
    CHECK(bench.bar->OpenButton(Kind::SkeletalMesh) != nullptr &&
          bench.bar->OpenButton(Kind::Skeleton) == nullptr);
}

TEST(RelatedAssetBar_ReleaseStopsIt) {
    BarBench bench;
    REQUIRE(bench.ready);
    ui::ComboButton* const menu = bench.bar->MenuButton(Kind::Animation);
    REQUIRE(menu != nullptr);
    REQUIRE(bench.Click(menu));
    REQUIRE((menu->IsOpen() && bench.pickers == 1));
    bench.bar->Release();
    bench.bar->Release();
    const AssetId walk[] = {FixedId(WalkId)};
    bench.picked.onSelected.Execute(walk);
    CHECK(bench.opens == 0 && !bench.IsLatest(WalkId));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Click(bench.bar->OpenButton(Kind::SkeletalMesh)));
    CHECK(bench.opens == 0);
    bench.assets.history.Record(FixedId(BearId));
    REQUIRE(bench.Frame());
    bench.bar->Refresh();
    CHECK(bench.SaysName(Kind::SkeletalMesh, "Skeletal Mesh: Ant"));
}

TEST(RelatedAssetBar_NeedsItsParts) {
    BarBench bench;
    REQUIRE(bench.ready);
    Allocator& allocator = bench.screen.allocator;
    RelatedAssetBarArgs args = bench.Args();
    args.packages = nullptr;
    CHECK(RelatedAssetBar::Make(allocator, Move(args)).Error() == ErrorCode::InvalidArgument);
    args = bench.Args();
    args.history = nullptr;
    CHECK(RelatedAssetBar::Make(allocator, Move(args)).Error() == ErrorCode::InvalidArgument);
    args = bench.Args();
    args.subject.Unbind();
    CHECK(RelatedAssetBar::Make(allocator, Move(args)).Error() == ErrorCode::InvalidArgument);
    args = bench.Args();
    args.shaper = {};
    CHECK(RelatedAssetBar::Make(allocator, Move(args)).Error() == ErrorCode::InvalidArgument);
}

} // namespace related_asset_bar_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
