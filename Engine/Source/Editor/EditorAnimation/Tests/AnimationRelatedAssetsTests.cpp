#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Blend/AnimationBlendRegistration.h"
#include "../Private/Blend/Preview/AnimationBlendPreview.h"
#include "../Private/Composition/AnimationCompositionRegistration.h"
#include "../Private/Composition/AnimationCompositionWindow.h"
#include "../Private/Composition/Preview/AnimationCompositionPreview.h"
#include "../Private/Graph/Preview/AnimationGraphPreview.h"
#include "../Private/Preview/AnimationPreviewPanel.h"
#include "../Private/Preview/AnimationRelatedAssets.h"
#include "AnimationCompositionEditorTestBench.h"
#include "AnimationGraphEditorTestBench.h"
#include "AnimationPreviewMeshTestSupport.h"

#include <EditorFramework/Shell/AssetKindToken.h>
#include <SkeletonView/RelatedAssetBar.h>
#include <SkeletonView/RelatedAssetHistory.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/CheckState.h>

// 블렌드, 컴포지션, 그래프 창의 관련 에셋 줄 시험이다(Docs/Design/AnimationBlend 10.11.7절). 따라
// 하는 캐릭터의 메시는 AnimationGraphFollowTests.cpp가 본다.
namespace animation_related_assets_tests_file {

using namespace rocks;
using namespace rocks::editor;
namespace graph_support = rocks::editor::animation_graph_editor_test_support;
namespace composition_support = rocks::editor::animation_composition_editor_test_support;
namespace mesh_support = rocks::editor::animation_preview_mesh_test_support;
using rocks::asset_test::FixedId;
using Kind = RelatedAssetKind;

namespace {

// 창의 장면에 메시 셋, 스켈레톤과 메시의 종류, 연 에셋의 기록을 더한다.
template <class Bench>
struct RelatedBench : Bench {
    RelatedBench() noexcept : history(this->screen.allocator) {
        this->ready = this->ready && mesh_support::MakePreviewMeshes(this->assets) &&
                      AddKind(ObjectTypeIdOf<Skeleton>()) &&
                      AddKind(ObjectTypeIdOf<SkeletalMesh>());
    }

    bool AddKind(TypeId type) noexcept {
        auto token = this->kinds.Register({.type = type,
                                           .displayName = Text::FromValue("Kind"),
                                           .icon = ui::VectorImageKey::FromPath("Common/File"),
                                           .open = AssetOpener::CreateLambda([](AssetId) noexcept {
                                               return Result<void>::Success();
                                           })});
        return token && tokens.TryPushBack(Move(token.Value()));
    }

    // 저장하지 않는다.
    template <class Asset>
    bool SetSkeleton(ObjectHandle object, uint64 skeleton) noexcept {
        return this->assets.template Change<Asset>(object, [&](Asset& asset) noexcept {
            EditorPackageSet& packages = this->assets.Packages();
            return packages.Registry()
                .SetReference(packages.Access(), object, asset.skeleton,
                              this->assets.Asset(skeleton))
                .IsOk();
        });
    }

    bool SaysName(const RelatedAssetBar& bar, Kind kind, StringView expected) noexcept {
        const ui::CheckBox* const button = bar.OpenButton(kind);
        String text(this->screen.allocator);
        return button != nullptr && button->GetAccessibleText(text) && text.View() == expected;
    }

    RelatedAssetHistory history;
    Array<AssetKindToken> tokens{this->screen.allocator};
};

// 창의 에셋이다.
struct EditedAsset {
    ObjectHandle object{};
    AssetId id{};
    Kind kind = Kind::Animation;
    // 그 칸의 접근 이름이다.
    StringView name{};
};

// 줄이 툴바 끝에 있고, 저장하지 않은 스켈레톤과 창에서 고른 메시를 바로 따르고, 창을 놓으면
// 멈추는지 본다. 창의 내용은 여기서 놓는다.
template <class Asset, class Bench, class Window>
void CheckWindow(Bench& bench, const Window& window, const AssetEditorContent& content,
                 const EditedAsset& edited) noexcept {
    const SharedPtr<RelatedAssetBar> bar = window.RelatedAssets();
    REQUIRE(bar);
    CHECK(content.toolBarEnd.Get() == static_cast<ui::Element*>(bar.Get()));
    // 단추의 눌린 상태는 묶은 값이라 프레임을 그려야 읽힌다. 셸의 툴바 대신 화면에 잠깐 둔다.
    REQUIRE(bench.root->TryAddChild(bar));
    const bool isDrawn = bench.screen.Paint();
    REQUIRE(bench.root->RemoveChild(*bar) && isDrawn);
    CHECK(bench.SaysName(*bar, edited.kind, edited.name) &&
          bar->OpenButton(edited.kind)->GetState() == ui::CheckState::Checked);
    CHECK(bench.SaysName(*bar, Kind::Skeleton, "Skeleton: Hero") &&
          bar->OpenButton(Kind::Skeleton)->GetState() == ui::CheckState::Unchecked);
    const Span<const AssetId> recent = bench.history.Assets();
    CHECK(recent.Size() == 1 && recent[0] == edited.id);

    // 에셋에 적어 둔 메시가 없으면 목록의 첫째이고, 그 뒤에는 창에서 고른 것이다.
    AnimationPreviewPanel& panel = *window.Preview()->Panel();
    panel.Update();
    bar->Refresh();
    CHECK(bench.SaysName(*bar, Kind::SkeletalMesh, "Skeletal Mesh: Ant"));
    panel.ChooseMesh(FixedId(mesh_support::BearId));
    bar->Refresh();
    CHECK(bench.SaysName(*bar, Kind::SkeletalMesh, "Skeletal Mesh: bear"));

    // 미리 보기가 새 스켈레톤의 메시로 바꾸기 전에도 다른 스켈레톤의 메시는 보이지 않는다.
    REQUIRE(bench.template SetSkeleton<Asset>(edited.object, graph_support::OtherSkeletonId));
    bar->Refresh();
    CHECK(bench.SaysName(*bar, Kind::Skeleton, "Skeleton: Horse"));
    CHECK(bench.SaysName(*bar, Kind::SkeletalMesh, "Skeletal Mesh: Aardvark"));
    CHECK(bench.SaysName(*bar, edited.kind, edited.name));

    // 창을 놓은 뒤에는 에셋을 읽지 않는다.
    content.release.Execute();
    CHECK(!window.RelatedAssets());
    REQUIRE(bench.template SetSkeleton<Asset>(edited.object, graph_support::SkeletonId));
    bar->Refresh();
    CHECK(bench.SaysName(*bar, Kind::Skeleton, "Skeleton: Horse"));
}

using BlendBench = RelatedBench<graph_support::BlendEditorBench>;
using CompositionBench = RelatedBench<composition_support::CompositionEditorBench>;
using GraphBench = RelatedBench<graph_support::GraphEditorBench>;

AnimationBlendRegistration::Shell BlendShell(BlendBench& bench,
                                             RelatedAssetHistory* history) noexcept {
    return {.extensions = bench.extensions,
            .kinds = bench.kinds,
            .commands = bench.shell.commands,
            .menus = bench.menus,
            .notifications = bench.notifications,
            .skeletons = bench.skeletons,
            .relatedAssets = history};
}

} // namespace

TEST(EditorAnimation_BlendWindowShowsRelatedAssets) {
    BlendBench bench;
    REQUIRE(bench.ready);
    AnimationBlendRegistration registration(bench.screen.allocator);
    REQUIRE(registration.Register(BlendShell(bench, &bench.history), {}));
    auto made =
        bench.extensions.MakeAssetEditor(ObjectTypeIdOf<AnimationBlend>(), bench.EditorArgs());
    REQUIRE(made);
    const AssetEditorContent content = Move(made.Value());
    const SharedPtr<AnimationBlendWindow> window = registration.FindWindow(content.docks.Get());
    REQUIRE(window);
    CheckWindow<AnimationBlend>(bench, *window, content,
                                {.object = bench.assets.Asset(graph_support::BlendId),
                                 .id = FixedId(graph_support::BlendId),
                                 .name = "Animation: Move"});
}

TEST(EditorAnimation_CompositionWindowShowsRelatedAssets) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionRegistration registration(bench.screen.allocator);
    REQUIRE(registration.Register({.extensions = bench.extensions,
                                   .kinds = bench.kinds,
                                   .commands = bench.shell.commands,
                                   .menus = bench.menus,
                                   .notifications = bench.notifications,
                                   .preferences = bench.preferences,
                                   .skeletons = bench.skeletons,
                                   .relatedAssets = &bench.history},
                                  {}));
    auto made = bench.extensions.MakeAssetEditor(ObjectTypeIdOf<AnimationComposition>(),
                                                 bench.EditorArgs());
    REQUIRE(made);
    const AssetEditorContent content = Move(made.Value());
    const SharedPtr<AnimationCompositionWindow> window =
        registration.FindWindow(content.docks.Get());
    REQUIRE(window);
    CheckWindow<AnimationComposition>(
        bench, *window, content,
        {.object = bench.assets.Asset(composition_support::CompositionId),
         .id = FixedId(composition_support::CompositionId),
         .name = "Animation: Attack"});
}

TEST(EditorAnimation_GraphWindowShowsRelatedAssets) {
    GraphBench bench;
    bench.relatedAssets = &bench.history;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    const auto object = OpenAssetObject(bench.assets.Packages(), bench.graphAsset);
    REQUIRE(object);
    const SharedPtr<AnimationGraphWindow> window = bench.graphWindow;
    CheckWindow<AnimationGraph>(bench, *window, bench.content,
                                {.object = object.Value(),
                                 .id = bench.graphAsset,
                                 .kind = Kind::AnimationGraph,
                                 .name = "Animation Graph: Moves"});
}

// 기록이나 종류 등록부가 없으면 줄이 없고 창은 열린다.
TEST(EditorAnimation_RelatedAssetsNeedHistoryAndKinds) {
    BlendBench bench;
    REQUIRE(bench.ready);
    AnimationBlendRegistration registration(bench.screen.allocator);
    REQUIRE(registration.Register(BlendShell(bench, nullptr), {}));
    AssetEditorArgs args = bench.EditorArgs();
    auto made = bench.extensions.MakeAssetEditor(ObjectTypeIdOf<AnimationBlend>(), args);
    REQUIRE(made);
    const AssetEditorContent content = Move(made.Value());
    const SharedPtr<AnimationBlendWindow> window = registration.FindWindow(content.docks.Get());
    REQUIRE(window);
    CHECK(!content.toolBarEnd && !window->RelatedAssets());

    Allocator& allocator = bench.screen.allocator;
    const SharedPtr<AnimationPreviewPanel> panel = window->Preview()->Panel();
    CHECK(MakeAnimationRelatedAssets(allocator, args, &bench.history, {}).Error() ==
          ErrorCode::InvalidArgument);
    args.details.kinds = nullptr;
    const auto noKinds = MakeAnimationRelatedAssets(allocator, args, &bench.history, panel);
    CHECK(noKinds && !noKinds.Value());
    CHECK(bench.history.Assets().IsEmpty());

    content.release.Execute();
    CHECK(panel->RelatedSubject() == RelatedAssetSubject{});
}

} // namespace animation_related_assets_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
