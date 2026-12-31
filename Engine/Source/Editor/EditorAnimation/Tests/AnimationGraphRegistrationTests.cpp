#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/AnimationGraphNodeActions.h"
#include "../Private/Preview/AnimationPreviewCommands.h"
#include "AnimationGraphEditorTestBench.h"

#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <Localization/Loc.h>
#include <SkeletonView/SkeletonViewCommands.h>
#include <ToolElements/Docking/DockManager.h>

// 애니메이션 그래프 편집기의 셸 등록 시험이다(Docs/Design/AnimationGraph 24.2절).
namespace animation_graph_registration_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

// 메뉴의 항목 이름이 expected와 차례로 같은지다. 묶음의 이름도 센다.
bool OutlineIs(GraphEditorBench& bench, StringView menu, Span<const StringView> expected) noexcept {
    Array<MenuOutlineItem> items(bench.screen.allocator);
    if (!bench.menus.Outline(menu, items) || items.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (items[index].name != expected[index]) {
            return false;
        }
    }

    return true;
}

bool HasNothing(const GraphEditorBench& bench) noexcept {
    const TypeId type = ObjectTypeIdOf<AnimationGraph>();
    return bench.kinds.FindExact(type) == nullptr && bench.kinds.Creations().IsEmpty() &&
           bench.extensions.AssetEditorName(type).IsEmpty() &&
           bench.extensions.AssetPreSave().Count() == 0 &&
           bench.commands.FindSet(AnimationGraphEditorCommandSetName) == nullptr &&
           !bench.menus.IsRegistered(AnimationGraphEditorWiresMenuName);
}

} // namespace

TEST(EditorAnimation_GraphRegistrationRegistersTheKindCreationAndEditor) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register());
    const TypeId type = ObjectTypeIdOf<AnimationGraph>();
    const AssetKindDesc* const kind = bench.kinds.FindExact(type);
    REQUIRE(kind != nullptr);
    CHECK(kind->displayName.SourcePattern() == "Animation Graph");
    CHECK(kind->categories == AssetCategoryBit(AssetCategory::Animation));
    // 스켈레톤 없이 만드는 길이 없다.
    CHECK(!kind->create.IsBound() && !bench.kinds.CanCreate(type));

    REQUIRE(bench.kinds.Creations().Size() == 1);
    const AssetCreationDesc& creation = bench.kinds.Creations()[0].desc;
    CHECK(creation.type == type && creation.begin.IsBound() && !creation.create.IsBound());
    CHECK(creation.displayName.SourcePattern() == "Animation Graph");
    CHECK(creation.defaultName == NewAnimationGraphName);

    CHECK(bench.extensions.AssetEditorName(type) == AnimationGraphEditorName);
    CHECK(bench.extensions.AssetEditorLayoutVersion(type) == 7);
    CHECK(bench.extensions.AssetPreSave().Find(type) != nullptr);

    CHECK(bench.registration.Register(bench.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(bench.kinds.Creations().Size() == 1);
    bench.registration.Release();
    CHECK(HasNothing(bench));
    REQUIRE(bench.Register());
    bench.registration.Release();
    CHECK(HasNothing(bench));
}

TEST(EditorAnimation_GraphCommandsAndToolBar) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register());
    const ui::CommandSet* const set = bench.commands.FindSet(AnimationGraphEditorCommandSetName);
    REQUIRE(set != nullptr);
    CHECK(set->Parent() == &bench.sets.graphEditor);
    constexpr usize OwnCommands = 8;
    constexpr usize NodeCommands = static_cast<usize>(AnimationGraphNodeAction::Count);
    usize previewCommands = 0;
    for (usize index = 0; index < static_cast<usize>(AnimationPreviewCommand::Count); ++index) {
        const auto command = static_cast<AnimationPreviewCommand>(index);
        previewCommands += HasAnimationPreviewCommand(AnimationPreviewKind::Live, command) ? 1 : 0;
    }

    constexpr usize SkeletonCommands = static_cast<usize>(SkeletonViewCommand::Count);
    CHECK(set->Commands().Size() ==
          OwnCommands + NodeCommands + SkeletonCommands + previewCommands);
    const ui::CommandInfo* const find = set->Find(AnimationGraphEditorFindCommand);
    REQUIRE(find != nullptr);
    CHECK((find->defaults.primary == ui::KeyChord{.key = input::Key::F, .control = true}));
    CHECK(find->category.SourcePattern() == "Animation Graph Editor");
    const ui::CommandInfo* const compile = set->Find(AnimationGraphEditorCompileCommand);
    REQUIRE(compile != nullptr);
    CHECK(compile->defaults.primary == ui::KeyChord{.key = input::Key::F7});
    const ui::CommandInfo* const play = set->Find(AnimationPreviewCommandId(
        AnimationGraphEditorCommandDomain, AnimationPreviewCommand::PlayPause));
    REQUIRE(play != nullptr);
    CHECK(play->defaults.primary == ui::KeyChord{.key = input::Key::Space});
    // 그래프의 재생에는 자리가 없다. 화살표는 캔버스가 쓴다.
    const ui::CommandInfo* const step = set->Find(AnimationPreviewCommandId(
        AnimationGraphEditorCommandDomain, AnimationPreviewCommand::StepForward));
    REQUIRE(step != nullptr);
    CHECK(step->defaults.primary == ui::KeyChord{});
    CHECK(set->Find(AnimationPreviewCommandId(AnimationGraphEditorCommandDomain,
                                              AnimationPreviewCommand::Restart)) != nullptr);
    CHECK(set->Find(AnimationPreviewCommandId(AnimationGraphEditorCommandDomain,
                                              AnimationPreviewCommand::PlayForward)) == nullptr);

    // 툴바는 창 host가 등록한다. 항목은 먼저 더해져 있다.
    auto host = bench.menus.CreateOwner("Test.Host", {});
    REQUIRE(host);
    REQUIRE(bench.menus.RegisterMenu(host.Value(), AnimationGraphEditorToolBarName,
                                     {.kind = MenuKind::ToolBar}));
    const StringView toolBar[] = {
        AnimationGraphEditorToolsSection, "Compile", "Find", "Home",
        AnimationGraphEditorGraphSection, "AutoArrange", "Wires",
        // 묶음과 그것을 채우는 것이다.
        AnimationGraphEditorPreviewMeshSection, AnimationGraphEditorPreviewMeshSection,
        AnimationGraphEditorDebugTargetSection, AnimationGraphEditorDebugTargetSection};
    const StringView wires[] = {AnimationGraphEditorWireShapeSection, "CurveWires", "LineWires"};
    CHECK(OutlineIs(bench, AnimationGraphEditorToolBarName, toolBar));
    CHECK(OutlineIs(bench, AnimationGraphEditorWiresMenuName, wires));

    // 다시 올려도 같은 셋을 쓴다.
    bench.registration.Release();
    CHECK(set->Parent() == nullptr);
    CHECK(OutlineIs(bench, AnimationGraphEditorToolBarName, {}));
    REQUIRE(bench.Register());
    CHECK(bench.commands.FindSet(AnimationGraphEditorCommandSetName) == set);
}

// 편집기가 이미 있으면 먼저 올린 것을 모두 놓는다.
TEST(EditorAnimation_GraphRegistrationRollsBackOnClash) {
    GraphEditorBench bench;
    REQUIRE(bench.ready);
    const TypeId type = ObjectTypeIdOf<AnimationGraph>();
    auto clash = bench.extensions.RegisterAssetEditor(
        type, {.name = "OtherEditor",
               .displayName = Text(Invariant("Other")),
               .make = AssetEditorFactory::CreateLambda([](const AssetEditorArgs&) noexcept {
                   return Result<AssetEditorContent>::Failure(ErrorCode::NotReady);
               })});
    REQUIRE(clash);
    CHECK(bench.registration.Register(bench.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(bench.extensions.AssetEditorName(type) == "OtherEditor");
    clash.Value().Reset();
    CHECK(HasNothing(bench));
    CHECK(bench.Register());
}

// 그래프 편집 기반이나 명령 셋이 없는 셸에서는 창을 열지 않는다. 재료가 모자라도 같다.
TEST(EditorAnimation_GraphEditorNeedsItsShell) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register());
    auto made = bench.Create(GraphPath, FixedId(SkeletonId));
    REQUIRE(made);
    bench.graphAsset = made.Value();
    const auto error = [&](const AssetEditorArgs& args) noexcept {
        const auto content =
            bench.extensions.MakeAssetEditor(ObjectTypeIdOf<AnimationGraph>(), args);
        return content ? ErrorCode::None : content.Error();
    };
    AssetEditorArgs args = bench.GraphArgs();
    args.graphs = nullptr;
    CHECK(error(args) == ErrorCode::NotReady);
    args = bench.GraphArgs();
    args.graphCommands = nullptr;
    CHECK(error(args) == ErrorCode::NotReady);
    args = bench.GraphArgs();
    args.bindings = nullptr;
    CHECK(error(args) == ErrorCode::InvalidArgument);
    args = bench.GraphArgs();
    args.details.document = nullptr;
    CHECK(error(args) == ErrorCode::InvalidArgument);
    // 앞의 실패는 아무것도 짓기 전이다.
    CHECK(bench.graphDetailsMade == 0 && bench.graphs.SessionCount() == 0);

    bench.graphToken.Reset();
    CHECK(error(bench.GraphArgs()) == ErrorCode::NotReady);
}

} // namespace animation_graph_registration_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
