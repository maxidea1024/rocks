#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Blend/AnimationBlendRegistration.h"
#include "../Private/Blend/Preview/AnimationBlendPreview.h"
#include "../Private/Preview/AnimationPreviewCommands.h"
#include "../Private/Preview/AnimationPreviewControl.h"
#include "../Private/Preview/AnimationPreviewPanel.h"
#include "AnimationBlendEditorTestBench.h"

#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <Localization/Loc.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/ThemeColors.h>

// 블렌드 편집기의 셸 등록 시험이다(Docs/Design/AnimationBlend 10.2절).
namespace animation_blend_registration_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_blend_editor_test_support;

namespace {

AnimationBlendRegistration::Shell ShellOf(BlendEditorBench& bench) noexcept {
    return {.extensions = bench.extensions,
            .kinds = bench.kinds,
            .commands = bench.shell.commands,
            .menus = bench.menus,
            .notifications = bench.notifications,
            .skeletons = bench.skeletons,
            .platform = BlendWindowBench::Clipboard()};
}

bool HasNothing(const BlendEditorBench& bench) noexcept {
    const TypeId type = ObjectTypeIdOf<AnimationBlend>();
    return bench.kinds.FindExact(type) == nullptr && bench.kinds.Creations().IsEmpty() &&
           bench.extensions.AssetEditorName(type).IsEmpty() &&
           bench.shell.commands.FindSet(AnimationBlendEditorCommandSetName) == nullptr;
}

} // namespace

TEST(EditorAnimation_BlendRegistrationRegistersTheKindCreationsAndEditor) {
    BlendEditorBench bench;
    REQUIRE(bench.ready);
    AnimationBlendRegistration registration(bench.screen.allocator);
    REQUIRE(registration.Register(ShellOf(bench), {}));

    const TypeId type = ObjectTypeIdOf<AnimationBlend>();
    const AssetKindDesc* const kind = bench.kinds.FindExact(type);
    REQUIRE(kind != nullptr);
    CHECK(kind->displayName.SourcePattern() == "Animation Blend");
    CHECK(kind->categories == AssetCategoryBit(AssetCategory::Animation));
    // 스켈레톤 없이 만드는 길이 없다.
    CHECK(!kind->create.IsBound() && !bench.kinds.CanCreate(type));

    const Span<const AssetKindRegistry::Creation> creations = bench.kinds.Creations();
    REQUIRE(creations.Size() == 2);
    const StringView labels[] = {"Animation Blend 1D", "Animation Blend"};
    const StringView names[] = {"NewAnimationBlend1D", "NewAnimationBlend"};
    for (usize index = 0; index < creations.Size(); ++index) {
        const AssetCreationDesc& creation = creations[index].desc;
        CHECK(creation.type == type && creation.begin.IsBound() && !creation.create.IsBound());
        CHECK(creation.displayName.SourcePattern() == labels[index]);
        CHECK(creation.defaultName == names[index]);
        CHECK(creation.categories == AssetCategoryBit(AssetCategory::Animation));
    }

    CHECK(bench.extensions.AssetEditorName(type) == AnimationBlendEditorName);
    CHECK(bench.extensions.AssetEditorLayoutVersion(type) == 3);

    // 창의 단축키다. 단축키가 겹치는지는 공용 편집 셋과 함께 본다.
    const ui::CommandSet* const set =
        bench.shell.commands.FindSet(AnimationBlendEditorCommandSetName);
    REQUIRE(set != nullptr);
    CHECK(set->Parent() == &bench.shell.set);
    CHECK(set->Find(AnimationBlendEditorApplyPreviewMeshCommand) != nullptr);
    using Command = AnimationPreviewCommand;
    const auto chordOf = [set](Command command) noexcept {
        const ui::CommandInfo* const info =
            set->Find(AnimationPreviewCommandId(AnimationBlendEditorCommandDomain, command));
        return info != nullptr ? info->defaults.primary : ui::KeyChord{.key = input::Key::F12};
    };
    CHECK(chordOf(Command::PlayPause) == ui::KeyChord{.key = input::Key::Space});
    CHECK(chordOf(Command::StepBackward) == ui::KeyChord{.key = input::Key::Left});
    CHECK(chordOf(Command::StepForward) == ui::KeyChord{.key = input::Key::Right});
    CHECK(chordOf(Command::ToStart) == ui::KeyChord{.key = input::Key::Home});
    CHECK(chordOf(Command::ToEnd) == ui::KeyChord{.key = input::Key::End});
    CHECK(chordOf(Command::PlayForward) == ui::KeyChord{});

    // 두 번 올리지 못하고, 다른 등록의 실패가 앞 등록을 건드리지 않는다.
    CHECK(registration.Register(ShellOf(bench), {}).Error() == ErrorCode::AlreadyExists);
    AnimationBlendRegistration other(bench.screen.allocator);
    CHECK(other.Register(ShellOf(bench), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(bench.kinds.Creations().Size() == 2);
    CHECK(bench.extensions.AssetEditorName(type) == AnimationBlendEditorName);

    registration.Release();
    CHECK(HasNothing(bench));
    REQUIRE(other.Register(ShellOf(bench), {}));
    other.Release();
    CHECK(HasNothing(bench));
}

// 이름을 짓는 사이에 등록을 놓으면 그 뒤에 지은 이름으로 만들지 않는다.
TEST(EditorAnimation_BlendReleaseEndsTheNaming) {
    BlendEditorBench bench;
    REQUIRE(bench.ready);
    AnimationBlendRegistration registration(bench.screen.allocator);
    REQUIRE(registration.Register(ShellOf(bench), {}) && bench.kinds.Creations().Size() == 2);
    bench.kinds.Creations()[0].desc.begin.Execute(
        {.owner = *bench.root, .browsing = bench.browsing, .folder = "/Game"});
    const AssetId picked[] = {FixedId(OtherSkeletonId)};
    bench.picked.onConfirmed.Execute(picked);
    REQUIRE(bench.browser.begun == 1 && bench.browser.create.IsBound());
    registration.Release();
    const auto late = bench.browser.create.Execute(
        {.path = "/Game/Late", .type = ObjectTypeIdOf<AnimationBlend>()});
    CHECK(late.Error() == ErrorCode::Cancelled);
    CHECK(bench.assets.assets.Entry("/Game/Late") == nullptr);

    // 다시 올리면 다시 만든다.
    REQUIRE(registration.Register(ShellOf(bench), {}) && bench.kinds.Creations().Size() == 2);
    bench.kinds.Creations()[0].desc.begin.Execute(
        {.owner = *bench.root, .browsing = bench.browsing, .folder = "/Game"});
    bench.picked.onConfirmed.Execute(picked);
    REQUIRE(bench.browser.begun == 2 && bench.browser.create.IsBound());
    CHECK(bench.browser.create.Execute(
        {.path = "/Game/Again", .type = ObjectTypeIdOf<AnimationBlend>()}));
    registration.Release();
}

// 편집기가 이미 있으면 먼저 올린 종류, 만드는 방법, 툴바 묶음을 모두 놓는다.
TEST(EditorAnimation_BlendRegistrationRollsBackOnClash) {
    BlendEditorBench bench;
    REQUIRE(bench.ready);
    const TypeId type = ObjectTypeIdOf<AnimationBlend>();
    auto clash = bench.extensions.RegisterAssetEditor(
        type, {.name = "OtherEditor",
               .displayName = Text(Invariant("Other")),
               .make = AssetEditorFactory::CreateLambda([](const AssetEditorArgs&) noexcept {
                   return Result<AssetEditorContent>::Failure(ErrorCode::NotReady);
               })});
    REQUIRE(clash);
    AnimationBlendRegistration registration(bench.screen.allocator);
    CHECK(registration.Register(ShellOf(bench), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(bench.kinds.FindExact(type) == nullptr && bench.kinds.Creations().IsEmpty());
    CHECK(bench.extensions.AssetEditorName(type) == "OtherEditor");

    clash.Value().Reset();
    REQUIRE(registration.Register(ShellOf(bench), {}));
    registration.Release();
}

// 창 공장: 만든 창을 독 영역으로 찾고, 그 창의 툴바에만 상태가 나온다. release 뒤에는 내용이 남아도
// 문서를 쓰지 않는다.
TEST(EditorAnimation_BlendRegistrationMakesWindows) {
    BlendEditorBench bench;
    REQUIRE(bench.ready);
    AnimationBlendRegistration registration(bench.screen.allocator);
    REQUIRE(registration.Register(ShellOf(bench), {}));
    const AssetEditorArgs args = bench.EditorArgs();
    auto made = bench.extensions.MakeAssetEditor(ObjectTypeIdOf<AnimationBlend>(), args);
    REQUIRE(made);
    AssetEditorContent content = Move(made.Value());
    REQUIRE(content.docks && content.release.IsBound() && content.confirmSave.IsBound());
    CHECK(content.element.Get() == content.docks.Get());
    REQUIRE(bench.root->TryAddChild(content.element));
    REQUIRE(bench.screen.Paint());
    const SharedPtr<AnimationBlendWindow> window = registration.FindWindow(content.docks.Get());
    REQUIRE(window);
    CHECK(!registration.FindWindow(bench.root.Get()) && !registration.FindWindow(nullptr));
    CHECK(content.commands && content.commands == window->Commands());
    const AnimationPreviewWindow shown = registration.FindPreviewWindow(content.docks.Get());
    CHECK(shown.panel && shown.commands == content.commands);
    CHECK(!registration.FindPreviewWindow(bench.root.Get()).panel);
    const SharedPtr<ui::Element> viewport = window->Preview()->Viewport();
    REQUIRE(viewport);
    CHECK(registration.FindPreview(viewport.Get()));
    CHECK(!registration.FindPreview(bench.root.Get()) && !registration.FindPreview(nullptr));

    // 이름이 있는 묶음만 센다.
    const auto blocks = [&](const ui::Element* docks) noexcept -> usize {
        AssetEditorMenuContext editor;
        editor.docks = content.docks.Get();
        MenuFillContext context;
        if (docks != nullptr) {
            CHECK(context.Add(editor));
        }

        ui::ToolBarBuilder bar(bench.screen.allocator, bench.screen.MakeShaper(), {},
                               ui::ToolBarKind::Slim);
        // 툴바는 창 host가 등록한다.
        CHECK(bench.menus.FillToolBar(AnimationBlendEditorToolBarName, bar, context));
        auto toolBar = bar.MakeToolBar();
        if (!toolBar || toolBar.Value()->BlockCount() == 0) {
            return 0;
        }

        // 메시 콤보가 처음이고 상태가 끝이다.
        const usize count = toolBar.Value()->BlockCount();
        CHECK(ShowsAs(toolBar.Value()->BlockAt(0)->label, "Preview Mesh"));
        CHECK(ShowsAs(toolBar.Value()->BlockAt(count - 1)->label, "Ready"));
        usize named = 0;
        for (usize index = 0; index < count; ++index) {
            named += toolBar.Value()->BlockAt(index)->label.IsEmpty() ? 0 : 1;
        }

        return named;
    };
    auto host = bench.menus.CreateOwner("Test.Host", {});
    REQUIRE(host);
    REQUIRE(bench.menus.RegisterMenu(host.Value(), AnimationBlendEditorToolBarName,
                                     {.kind = MenuKind::ToolBar}));
    // Preview Mesh, Apply to Asset, 상태다.
    CHECK(blocks(content.docks.Get()) == 3);
    CHECK(blocks(nullptr) == 0);

    content.release.Execute();
    CHECK(bench.detailsMade == 1 && bench.detailsReleased == 1);
    content.release = {};
    content.confirmSave = {};
    CHECK(!registration.FindWindow(content.docks.Get()));
    CHECK(!registration.FindPreview(viewport.Get()));
    CHECK(blocks(content.docks.Get()) == 0);
    CHECK(bench.screen.Paint());

    // 재료가 모자라면 만들지 않는다.
    AssetEditorArgs broken = bench.EditorArgs();
    broken.details.document = nullptr;
    CHECK(bench.extensions.MakeAssetEditor(ObjectTypeIdOf<AnimationBlend>(), broken).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bench.root->RemoveChild(*content.docks));
}

} // namespace animation_blend_registration_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
