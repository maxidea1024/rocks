#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Extensions/MeshEditCloseQuestion.h"
#include "../Private/Extensions/MeshEditorExtensionRegistry.h"
#include "../Private/Extensions/MeshEditorExtensions.h"
#include "../Private/Skeleton/SkeletalMeshViewTool.h"
#include "SkeletalMeshViewTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EditorMesh/MeshEditorExtensionDesc.h>
#include <EditorMesh/MeshEditorHost.h>
#include <Localization/Loc.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonSelection.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiFramework/Layout/Overlay.h>

// 스킨 메시 편집기의 확장 자리 시험이다(Docs/Design/MeshModeling 4.1절): 등록과 토큰, 창이 부르는
// 차례, 탭, viewport 입력, LOD와 본 편집 막기, 저장과 닫기 물음.
namespace mesh_editor_extension_tests_file {

using namespace skeletal_mesh_view_test;
using editor::EditorPreviewViewportTool;
using editor::MeshEditCloseQuestion;
using editor::MeshEditorExtension;
using editor::MeshEditorExtensionRegistry;
using editor::MeshEditorExtensions;
using editor::MeshEditorExtensionToken;
using editor::MeshEditorHost;

constexpr StringView TestTab = "TestExtensionTab";
constexpr TextLiteral TestTabText = Invariant("Extension");

// 확장이 받은 일이다. 확장보다 오래 산다.
struct Calls {
    CountingPaint tool;
    MeshEditorHost* host = nullptr;
    ErrorCode meshEdit = ErrorCode::None;
    ErrorCode save = ErrorCode::None;
    ErrorCode apply = ErrorCode::None;
    ErrorCode tabs = ErrorCode::None;
    bool addsTab = false;
    bool active = false;
    bool unapplied = false;
    bool needsTick = false;
    uint32 made = 0;
    uint32 destroyed = 0;
    uint32 meshEdits = 0;
    uint32 saves = 0;
    uint32 savesEnded = 0;
    uint32 applies = 0;
    uint32 ticks = 0;
};

Result<void> ResultOf(ErrorCode error) noexcept {
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

class TestExtension final : public MeshEditorExtension {
public:
    TestExtension(Allocator& allocator, Calls& calls, MeshEditorHost* host) noexcept
        : allocator_(allocator), calls_(calls) {
        calls_.host = host;
        ++calls_.made;
    }

    ~TestExtension() noexcept override {
        ++calls_.destroyed;
    }

    Result<void> RegisterTabs(ui::DockManager& docks) noexcept override {
        if (calls_.addsTab) {
            auto content = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
            if (!content) {
                return Result<void>::Failure(content.Error());
            }

            auto spawner = ui::MakeDockTabSpawner(
                allocator_, calls_.host != nullptr ? calls_.host->Shaper() : nullptr, TestTabText,
                SharedPtr<ui::Element>(content.Value()));
            if (!spawner) {
                return Result<void>::Failure(spawner.Error());
            }

            if (auto added =
                    docks.RegisterSpawner(TestTab, Text(TestTabText), {}, ui::DockRole::Panel, true,
                                          true, Move(spawner.Value()));
                !added) {
                return added;
            }
        }

        return ResultOf(calls_.tabs);
    }

    EditorPreviewViewportTool* ViewportTool() noexcept override {
        return &calls_.tool;
    }

    void Tick(double) noexcept override {
        ++calls_.ticks;
    }

    bool NeedsTick() const noexcept override {
        return calls_.needsTick;
    }

    bool IsToolActive() const noexcept override {
        return calls_.active;
    }

    Result<void> BeforeMeshEdit() noexcept override {
        ++calls_.meshEdits;
        return ResultOf(calls_.meshEdit);
    }

    Result<void> BeforeSave() noexcept override {
        ++calls_.saves;
        return ResultOf(calls_.save);
    }

    void AfterSave() noexcept override {
        ++calls_.savesEnded;
    }

    bool HasUnapplied() const noexcept override {
        return calls_.unapplied;
    }

    Result<void> ApplyBeforeClose() noexcept override {
        ++calls_.applies;
        calls_.unapplied = calls_.apply != ErrorCode::None;
        return ResultOf(calls_.apply);
    }

private:
    Allocator& allocator_;
    Calls& calls_;
};

UniquePtr<MeshEditorExtension> MakeExtension(Allocator& allocator, Calls& calls) noexcept {
    auto made = UniquePtr<TestExtension>::TryMake(allocator, allocator, calls, nullptr);
    return made ? UniquePtr<MeshEditorExtension>(Move(made.Value()))
                : UniquePtr<MeshEditorExtension>();
}

editor::MeshEditorExtensionDesc DescOf(StringView name, Calls& calls) noexcept {
    return {
        .name = name,
        .make = Delegate<Result<UniquePtr<MeshEditorExtension>>(
            Allocator&, MeshEditorHost&)>::CreateLambda([&calls](Allocator& allocator,
                                                                 MeshEditorHost& host) noexcept {
            auto made = UniquePtr<TestExtension>::TryMake(allocator, allocator, calls, &host);
            return made ? Result<UniquePtr<MeshEditorExtension>>::Success(
                              UniquePtr<MeshEditorExtension>(Move(made.Value())))
                        : Result<UniquePtr<MeshEditorExtension>>::Failure(made.Error());
        })};
}

bool HasTab(const ui::DockManager& docks) noexcept {
    return docks.FindTabInfo(TestTab).HasValue();
}

// 확장 하나를 붙인 스킨 메시 창이다.
struct ExtensionBench {
    explicit ExtensionBench(Calls& calls) noexcept : registry(assets.scene.allocator) {
        auto added = registry.Register(DescOf("Test", calls));
        if (!assets.ready || !worlds.registered || !added) {
            return;
        }

        token = Move(added.Value());
        auto made = UniquePtr<SectionBench>::TryMake(assets.scene.allocator, assets.scene,
                                                     MeshEditorKind::Skeletal, worlds, nullptr,
                                                     nullptr, nullptr, &registry);
        if (made && made.Value()->ready) {
            screen = Move(made.Value());
            ready = true;
        }
    }

    ~ExtensionBench() noexcept {
        screen.Reset();
        token.Reset();
    }

    MeshEditorWindow& Window() noexcept {
        return *screen->window->window;
    }

    SkeletonScene assets;
    PreviewWorlds worlds;
    MeshEditorExtensionRegistry registry;
    MeshEditorExtensionToken token;
    UniquePtr<SectionBench> screen;
    bool ready = false;
};

// 이름과 만드는 함수가 있어야 하고 이름은 하나뿐이다. 놓으면 한 번 알리고, 다시 등록할 수 있다.
TEST(MeshEditorExtension_Registry) {
    SystemAllocator allocator;
    MeshEditorExtensionRegistry registry(allocator);
    Calls calls;
    uint32 removed = 0;
    registry.SetOnRemoved(
        Delegate<void(uint64)>::CreateLambda([&removed](uint64) noexcept { ++removed; }));
    CHECK(registry.Register(DescOf("", calls)).Error() == ErrorCode::InvalidArgument);
    CHECK(registry.Register({.name = "Empty"}).Error() == ErrorCode::InvalidArgument);

    auto first = registry.Register(DescOf("First", calls));
    auto second = registry.Register(DescOf("Second", calls));
    REQUIRE(first);
    REQUIRE(second);
    CHECK(registry.Register(DescOf("First", calls)).Error() == ErrorCode::AlreadyExists);
    REQUIRE(registry.Entries().Size() == 2u);
    CHECK(registry.Entries()[0]->name.View() == "First");

    MeshEditorExtensionToken moved = Move(first.Value());
    CHECK(moved.IsActive() && !first.Value().IsActive());
    first.Value().Reset();
    CHECK(removed == 0u && registry.Entries().Size() == 2u);
    moved.Reset();
    moved.Reset();
    CHECK(removed == 1u && registry.Entries().Size() == 1u && !moved.IsActive());
    moved = Move(second.Value());
    CHECK(registry.Register(DescOf("First", calls)).IsOk());
    // 바로 놓인 임시 토큰도 알린다.
    CHECK(removed == 2u && registry.Entries().Size() == 1u);
    moved.Reset();
    CHECK(registry.Entries().IsEmpty() && calls.made == 0u);
}

// 확장이 여럿이면 물음은 하나라도 참이면 참이고, 오류에서 멈춘다. 저장을 막으면 앞서 부른 것을
// 되돌린다.
TEST(MeshEditorExtension_Calls) {
    SystemAllocator allocator;
    Calls first;
    Calls second;
    {
        MeshEditorExtensions extensions(allocator);
        CHECK(extensions.IsEmpty() && extensions.BeforeMeshEdit("Test") &&
              extensions.BeforeSave() && extensions.ApplyBeforeClose() &&
              extensions.ViewportTool() == nullptr && !extensions.HasUnapplied() &&
              !extensions.IsToolActive() && !extensions.NeedsTick());
        REQUIRE(extensions.Add(1, {}, {}, MakeExtension(allocator, first), nullptr));
        REQUIRE(extensions.Add(2, {}, {}, MakeExtension(allocator, second), nullptr));
        CHECK(extensions.ViewportTool() == &first.tool);

        second.active = second.unapplied = second.needsTick = true;
        CHECK(extensions.IsToolActive() && extensions.HasUnapplied() && extensions.NeedsTick());
        extensions.Tick(0.1);
        CHECK(first.ticks == 1u && second.ticks == 1u);

        first.meshEdit = ErrorCode::NotReady;
        CHECK(extensions.BeforeMeshEdit("Test").Error() == ErrorCode::NotReady);
        CHECK(first.meshEdits == 1u && second.meshEdits == 0u);
        first.meshEdit = ErrorCode::None;
        CHECK(extensions.BeforeMeshEdit("Test") && second.meshEdits == 1u);

        second.save = ErrorCode::OutOfMemory;
        CHECK(extensions.BeforeSave().Error() == ErrorCode::OutOfMemory);
        CHECK(first.saves == 1u && first.savesEnded == 1u && second.savesEnded == 0u);
        second.save = ErrorCode::None;
        CHECK(extensions.BeforeSave());
        extensions.AfterSave();
        CHECK(first.savesEnded == 2u && second.savesEnded == 1u);

        // 적용할 것이 있는 확장만 적용한다.
        CHECK(extensions.ApplyBeforeClose() && first.applies == 0u && second.applies == 1u);

        extensions.Remove(1, nullptr);
        extensions.Remove(1, nullptr);
        CHECK(first.destroyed == 1u && second.destroyed == 0u &&
              extensions.ViewportTool() == &second.tool);
    }

    CHECK(first.destroyed == 1u && second.destroyed == 1u);
}

// 확장이 더한 탭은 등록을 놓을 때 빠진다. 탭을 더하다 실패하면 확장도 탭도 남지 않는다.
TEST(MeshEditorExtension_Tabs) {
    SystemAllocator allocator;
    auto made = SharedPtr<ui::DockManager>::TryMake(allocator, allocator);
    REQUIRE(made);
    ui::DockManager& docks = *made.Value();
    Calls calls;
    calls.addsTab = true;
    MeshEditorExtensions extensions(allocator);
    REQUIRE(extensions.Add(1, {}, {}, MakeExtension(allocator, calls), &docks));
    CHECK(HasTab(docks));
    extensions.Remove(1, &docks);
    CHECK(!HasTab(docks) && calls.destroyed == 1u && extensions.IsEmpty());

    calls.tabs = ErrorCode::NotReady;
    CHECK(extensions.Add(2, {}, {}, MakeExtension(allocator, calls), &docks).Error() ==
          ErrorCode::NotReady);
    CHECK(!HasTab(docks) && calls.destroyed == 2u && extensions.IsEmpty());

    // 창이 닫힐 때는 배치를 저장할 수 있게 탭을 남긴다.
    calls.tabs = ErrorCode::None;
    REQUIRE(extensions.Add(3, {}, {}, MakeExtension(allocator, calls), &docks));
    extensions.Release();
    CHECK(HasTab(docks) && calls.destroyed == 3u);
}

// 창은 확장을 만들고 자기 문서와 미리보기를 보인다. 프레임마다 부르고, 창이 문서를 놓을 때 부순다.
TEST(MeshEditorExtension_Window) {
    Calls calls;
    calls.addsTab = true;
    ExtensionBench bench(calls);
    REQUIRE(bench.ready);
    REQUIRE(calls.made == 1u);
    REQUIRE(calls.host != nullptr);
    MeshEditorHost& host = *calls.host;
    Scene& scene = bench.assets.scene;
    CHECK(&host.Document() == scene.bodyDoc && host.Mesh() == scene.body &&
          &host.Viewport() == bench.Window().Preview()->Viewport().Get() &&
          host.Scene() == bench.Window().Preview()->Scene());
    CHECK(&host.BoneSelection() == &bench.Window().Skeleton()->State()->Selection() &&
          &host.Skeleton() == &bench.Window().Skeleton()->State()->Model());
    CHECK(HasTab(*bench.Window().Docks()) && &host.Docks() == bench.Window().Docks().Get());

    bench.worlds.Frame(0.1);
    CHECK(calls.ticks == 1u);

    // 메시를 숨겼다 보인다.
    const auto shown = [&bench]() noexcept {
        bool visible = false;
        const auto read = bench.Window().Preview()->Scene()->GetWorld().With<SkeletalMeshComponent>(
            bench.Window().Preview()->Component(),
            [&visible](SkeletalMeshComponent& value) noexcept {
                visible = value.GetVisibleFlag();
            });
        return read && visible;
    };
    CHECK(shown());
    CHECK(host.SetMeshShown(false) && !shown());

    // 등록을 놓으면 열린 창에서 빠지고, 숨긴 메시가 다시 보인다.
    bench.Window().RemoveExtension(bench.registry.Entries()[0]->handle);
    CHECK(calls.destroyed == 1u && shown() && !HasTab(*bench.Window().Docks()) &&
          bench.Window().Extensions().IsEmpty());
    bench.worlds.Frame(0.1);
    CHECK(calls.ticks == 1u);
}

TEST(MeshEditorExtension_WindowRelease) {
    Calls calls;
    calls.active = true;
    ExtensionBench bench(calls);
    REQUIRE(bench.ready);
    bench.Window().Release();
    CHECK(calls.destroyed == 1u && !bench.Window().HasUnapplied() &&
          bench.Window().CloseQuestion() == nullptr);
    CHECK(bench.Window().PreviewState().CanChangeLod());
}

// 도구가 켜진 동안 미리보기 LOD를 바꾸지 않고 소켓을 고칠 수 없다.
TEST(MeshEditorExtension_ActiveTool) {
    Calls calls;
    ExtensionBench bench(calls);
    REQUIRE(bench.ready);
    MeshPreviewState& state = bench.Window().PreviewState();
    const editor::SkeletonEditing& editing = *bench.Window().Skeleton()->Editing();
    state.SetLod(1);
    CHECK(state.Lod() == 1 && calls.host->Lod() == 1u &&
          editing.CanEdit(SkeletonItemKind::MeshSocket));

    calls.active = true;
    state.SetLod(0);
    state.HighlightSection({.lod = 0, .section = 0});
    state.IsolateSection({.lod = 0, .section = 0});
    CHECK(!state.CanChangeLod() && state.Lod() == 1 && !state.HighlightedSection().HasValue() &&
          !state.IsolatedSection().HasValue() && !editing.CanEdit(SkeletonItemKind::MeshSocket));
    // 그리는 LOD의 섹션은 된다. 없어진 LOD는 놓는다.
    state.HighlightSection({.lod = 1, .section = 0});
    CHECK(state.HighlightedSection().HasValue());
    state.KeepLodBelow(1);
    CHECK(state.Lod() == MeshPreviewState::AutoLod && calls.host->Lod() == state.MinimumLod());

    calls.active = false;
    state.SetLod(1);
    CHECK(state.Lod() == 1 && editing.CanEdit(SkeletonItemKind::MeshSocket));
}

// 확장의 도구는 본보다 먼저 입력을 받는다. 도구가 고르기를 막지 않으면 본도 고른다.
TEST(MeshEditorExtension_ViewportInput) {
    Calls calls;
    ExtensionBench bench(calls);
    REQUIRE(bench.ready);
    SkeletalMeshViewTool* const tool = bench.Window().SkeletalViewTool();
    REQUIRE(tool != nullptr);
    const input::InputEvent press = input::InputEvent::KeyDown(input::Key::X);
    const ui::KeyEvent key{.input = press, .chord = {.key = input::Key::X}};
    CHECK(!tool->BlocksPicking() && !tool->OnKeyEvent(key) && calls.tool.keys == 1u);
    CHECK(!tool->OnPress({}) && calls.tool.downs == 1u && tool->GizmoModes() != nullptr);

    calls.tool.painting = true;
    CHECK(tool->BlocksPicking() && tool->GizmoModes() == nullptr && !tool->Focus());
    CHECK(tool->OnKeyEvent(key) && tool->OnPress({}));
    tool->OnDrag({});
    tool->OnOtherButtonDown(editor::EditorViewportButton::Right);
    tool->OnRelease({});
    CHECK(calls.tool.drags == 1u && calls.tool.others == 1u && calls.tool.ups == 1u);
    tool->OnMarquee({.start = {0, 0}, .end = {2000, 2000}, .orthographic = true});
    CHECK(calls.tool.marquees == 1u);

    // 누른 채로 확장이 빠지면 나머지 누름은 아무에게도 가지 않는다.
    CHECK(tool->OnPress({}));
    bench.Window().RemoveExtension(bench.registry.Entries()[0]->handle);
    tool->OnDrag({});
    tool->OnRelease({});
    CHECK(calls.tool.drags == 1u && calls.tool.ups == 1u && !tool->BlocksPicking() &&
          tool->GizmoModes() != nullptr);
}

// viewport 위의 화면은 하나이고, 확장이 빠지면 함께 빠진다.
TEST(MeshEditorExtension_ViewportOverlay) {
    Calls calls;
    ExtensionBench bench(calls);
    REQUIRE(bench.ready);
    Allocator& allocator = bench.assets.scene.allocator;
    auto first = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    auto second = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(calls.host->SetViewportOverlay(SharedPtr<ui::Element>(first.Value())) &&
          first.Value()->Parent() != nullptr);
    CHECK(calls.host->SetViewportOverlay(SharedPtr<ui::Element>(second.Value())) &&
          first.Value()->Parent() == nullptr && second.Value()->Parent() != nullptr);
    bench.Window().RemoveExtension(bench.registry.Entries()[0]->handle);
    CHECK(second.Value()->Parent() == nullptr);
}

// 닫기 물음: 적용이 되면 닫고, 실패하거나 그만두면 닫지 않는다. 버리기는 확장에 알리지 않는다.
TEST(MeshEditorExtension_CloseQuestion) {
    Calls calls;
    ExtensionBench bench(calls);
    REQUIRE(bench.ready);
    MeshEditCloseQuestion* const question = bench.Window().CloseQuestion();
    REQUIRE(question != nullptr);
    uint32 asked = 0;
    MeshEditCloseQuestion::Answer answer{};
    question->SetHook(MeshEditCloseQuestion::Hook::CreateLambda(
        [&](const Text&, MeshEditCloseQuestion::Answer&& taken) noexcept {
            ++asked;
            answer = Move(taken);
        }));
    uint32 replies = 0;
    bool closes = false;
    const auto ask = [&]() noexcept {
        return bench.Window().AskBeforeClose(
            editor::AssetEditorCloseReply::CreateLambda([&](bool close) noexcept {
                ++replies;
                closes = close;
            }));
    };
    // 물을 것이 없으면 바로 닫는다.
    CHECK(ask() && asked == 0u && replies == 1u && closes);

    calls.unapplied = true;
    CHECK(bench.Window().HasUnapplied());
    CHECK(ask() && asked == 1u && replies == 1u);
    answer.Execute(ui::AppReturnType::Cancel);
    CHECK(replies == 2u && !closes && calls.applies == 0u);

    CHECK(ask());
    answer.Execute(ui::AppReturnType::No);
    CHECK(replies == 3u && closes && calls.applies == 0u && calls.unapplied);

    calls.apply = ErrorCode::NotReady;
    CHECK(ask());
    answer.Execute(ui::AppReturnType::Yes);
    CHECK(replies == 4u && !closes && calls.applies == 1u);

    calls.apply = ErrorCode::None;
    CHECK(ask());
    answer.Execute(ui::AppReturnType::Yes);
    CHECK(replies == 5u && closes && calls.applies == 2u && !bench.Window().HasUnapplied());

    // 창이 닫히면 늦은 답은 버려진다.
    calls.unapplied = true;
    CHECK(ask());
    bench.Window().Release();
    answer.Execute(ui::AppReturnType::Yes);
    CHECK(replies == 5u && calls.applies == 2u);
}

// 천 칠하기를 켜기 전에 도구를 끝낸다. 끝내지 못하면 켜지 않는다.
TEST(MeshEditorExtension_ClothPaint) {
    Calls calls;
    calls.meshEdit = ErrorCode::NotReady;
    ExtensionBench bench(calls);
    REQUIRE(bench.ready);
    bench.Window().SetClothPaintActive(true);
    CHECK(calls.meshEdits == 1u && !bench.Window().IsClothPaintActive());
    bench.Window().SetClothPaintActive(false);
    CHECK(calls.meshEdits == 1u);
}

} // namespace mesh_editor_extension_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
