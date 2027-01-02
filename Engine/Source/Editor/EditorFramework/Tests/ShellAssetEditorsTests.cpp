#include "../../../Runtime/NodeGraph/Tests/NodeGraphMutatorTestSupport.h"
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/EditorWindowSize.h"
#include "../Private/Shell/ShellAssetEditing.h"
#include "../Private/Shell/ShellAssetEditors.h"
#include "../Private/Shell/ShellCommandSets.h"
#include "../Private/Shell/ShellExitPrompts.h"
#include "../Private/Shell/ShellFolderSaving.h"
#include "../Private/Shell/ShellLevels.h"
#include "../Private/Shell/ShellMissingReferences.h"
#include "../Private/Shell/ShellProgress.h"
#include "../Private/Shell/ShellReadOnlyBadge.h"
#include "../Private/Shell/SaveContentList.h"
#include "../Private/Shell/ShellSaveContent.h"
#include "../Private/Shell/ShellUnsavedWork.h"
#include "ShellNotificationTestSupport.h"
#include "ShellTestShaper.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Panels/PanelDrawer.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/AssetEditorSampleArgs.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <EditorFramework/Style/StrataStyle.h>

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Input/InputEvent.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <NodeGraph/GraphClone.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockWindowController.h>
#include <ToolElements/Drawers/DrawerBar.h>
#include <ToolElements/Menus/MenuBar.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <UiCore/ManualClock.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Rendering/EngineUiImages.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

// 공개 에셋 편집기 host 시험이다(Docs/Design/MaterialEditor 5.7절·5.10절 ME1b2a): 등록·거부와 빠질
// 때 알림, 여는 순서 셋(종류 open → 등록 편집기 → 기본 공장)과 공장 실패, 같은 에셋 다시 열기·제목
// dirty, 편집기 메뉴 막대와 하위 메뉴 부모·공통 항목·창 메뉴 문맥, Find in Asset Browser(Ctrl+B),
// 편집기 등록을 놓을 때 창 닫힘·메뉴 놓음·패키지 dirty 유지, 닫기 경로의 그래프 bracket 취소, 기본
// 공장 창. OS 창 대신 가짜 창을 넣는다(창 공장 주입 — 세부 4).
#if ROCKS_WITH_EDITOR_DATA

namespace shell_asset_editors_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using asset_fixture::EditableGraphAsset;
using asset_fixture::EditableLinkAsset;
using editor::AnyRevision;
using editor::AssetBrowsingProvider;
using editor::AssetDetailsArgs;
using editor::AssetDetailsContent;
using editor::AssetDetailsExtension;
using editor::AssetDetailsFactory;
using editor::AssetEditorArgs;
using editor::AssetEditorCloseReply;
using editor::AssetEditorContent;
using editor::AssetEditorDesc;
using editor::AssetEditorFactory;
using editor::AssetEditorListener;
using editor::AssetEditorMenuContext;
using editor::AssetEditorWindow;
using editor::AssetKindDesc;
using editor::AssetKindRegistry;
using editor::AssetKindToken;
using editor::AssetOpener;
using editor::AssetOperationReport;
using editor::CommandHeader;
using editor::EditorCommands;
using editor::EditorLevelSession;
using editor::EditorLevelSessionConfig;
using editor::EditorNotifications;
using editor::GraphBinding;
using editor::MenuEntryKind;
using editor::MenuKind;
using editor::MenuOutlineItem;
using editor::MenuOutlineKind;
using editor::MenuOwnerToken;
using editor::MenuRegistry;
using editor::PanelLabelFactory;
using editor::SaveContentButton;
using editor::ShellAssetBrowsing;
using editor::ShellAssetEditing;
using editor::ShellAssetEditors;
using editor::ShellAssets;
using editor::ShellCommandSets;
using editor::ShellExitPrompts;
using editor::ShellExtensions;
using editor::ShellExtensionToken;
using editor::ShellFolderSaving;
using editor::ShellLevels;
using editor::ShellProgress;
using editor::ShellResources;
using editor::ShellSaveContent;
using editor::ShellUnsavedWork;
using editor::StatusBarProgressSummary;
using editor::UnsavedWorkButton;

namespace {

constexpr uint64 PlainHostId = 3290;
constexpr uint64 GraphHostId = 3291;
constexpr uint64 LinkHostId = 3292;
// 쓸 수 없는 콘텐츠(`/Engine`)의 에셋이다(읽기 전용 창 — MaterialEditor 5.7절 ME1b4).
constexpr uint64 EngineHostId = 3293;
constexpr StringView PlainHostPath = "/Game/HostEdit/Plain";
constexpr StringView GraphHostPath = "/Game/HostEdit/Graph";
constexpr StringView LinkHostPath = "/Game/HostEdit/Link";
constexpr StringView EngineHostPath = "/Engine/HostEdit/Plain";
// 에디터 그림 폴더다(엔진 폴더 기준 — 셸 EditorFrameworkModule EditorIconDirectory와 같다).
constexpr StringView HostEditorIconDirectory = "Content/Editor/Icons";
constexpr StringView PlainHostName = "Plain";
constexpr StringView GraphEditorName = "GraphProbe";
constexpr StringView GraphMainMenu = "AssetEditor.GraphProbe.MainMenu";
constexpr StringView GraphToolBar = "AssetEditor.GraphProbe.ToolBar";
constexpr StringView GenericMainMenu = "AssetEditor.GenericAssetEditor.MainMenu";
constexpr uint32 GraphEditorWidth = 900;
constexpr uint32 GraphEditorHeight = 500;
constexpr uint32 HostWindowFallback = 320;
constexpr IntVec2 HostDesktopSize{1920, 1080};
constexpr usize AssetEditorBarMenus = 6;
// 주 창 Window 메뉴에 시험이 더하는 묶음이다(에셋 편집기 Window가 물려받는지 본다).
constexpr StringView HostShellWindowSection = "HostShellPanels";
// 주 창 상태 표시줄 도구 막대에 시험이 더하는 묶음이다(창 상태 표시줄 도구 막대가 같은 메뉴를
// 쓴다).
constexpr StringView HostStatusSection = "HostStatus";
// 서랍이 있는 시험 확장이다(창 서랍 — Content Drawer 자리).
constexpr StringView HostContentPanelId = "HostContent";
constexpr StringView HostContentDrawerId = "HostContentDrawer";
// 시험 독 영역 탭이다(A·B는 Window 목록에 있고 Hidden은 없다).
constexpr StringView HostTabA = "ProbeTabA";
constexpr StringView HostTabB = "ProbeTabB";
constexpr StringView HostTabHidden = "ProbeHidden";
// 시험 편집기 배치 판이다(판을 올린 등록은 저장 배치를 버린다).
constexpr uint32 HostLayoutVersion = 1;
// 창 툴바 공통 블록 수다(Save·Browse).
constexpr usize AssetEditorToolBarBlocks = 2;
constexpr Guid HostProbeCommand{0x484F535450524F42ULL, 1};
// 내용 안 요소 목록의 시험 명령이다(elementCommands — 단축키 F8).
constexpr Guid HostElementCommand{0x484F5354454C454DULL, 1};
constexpr ui::KeyChord HostElementChord{.key = input::Key::F8};

template <typename T>
ErrorCode HostErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 넣은 크기로 답하고 넣은 입력을 TakeEvents로 내주는 가짜 OS 창이다.
class HostFakeWindow final : public platform::Window {
public:
    HostFakeWindow(Allocator& allocator, uint32 width, uint32 height,
                   platform::WindowFrame frame) noexcept
        : pending(allocator), width_(width), height_(height), frame_(frame) {
    }

    void TakeEvents(input::InputQueue& queue) noexcept override {
        for (const input::InputEvent& event : pending) {
            pushed = queue.Push(event) && pushed;
        }

        pending.Clear();
    }

    // modifier를 누른 채 key를 누르고 뗀다(다음 Step에 그 창 Application이 받는다).
    bool PressChord(input::Key modifier, input::Key key) noexcept {
        return static_cast<bool>(pending.TryPushBack(input::InputEvent::KeyDown(modifier))) &&
               static_cast<bool>(pending.TryPushBack(input::InputEvent::KeyDown(key))) &&
               static_cast<bool>(pending.TryPushBack(input::InputEvent::KeyUp(key))) &&
               static_cast<bool>(pending.TryPushBack(input::InputEvent::KeyUp(modifier)));
    }

    Array<input::InputEvent> pending;
    // 큐가 넘치지 않았다.
    bool pushed = true;
    // 초점이 있는 창으로 답한다(키 입력 시험).
    bool focused = false;

    bool IsCloseRequested() const noexcept override {
        return closeRequested;
    }

    void ClearCloseRequest() noexcept override {
        closeRequested = false;
    }

    void RequestClose() noexcept override {
        closeRequested = true;
    }

    // 창 닫기 단추를 눌렀다(다음 Step이 본다).
    bool closeRequested = false;

    // 띄운 탭 창이 자리를 구한다(작업 영역은 창 하나 크기로 충분하다).
    Result<IntVec2> ClientToDesktop(IntVec2 point) const noexcept override {
        return Result<IntVec2>::Success(point);
    }

    Result<IntRect> WorkAreaAt(IntVec2) const noexcept override {
        return Result<IntRect>::Success(IntRect({0, 0}, HostDesktopSize));
    }

    void ShowAndActivate() noexcept override {
        ++raised;
    }

    // 앞으로 낸 수다.
    int raised = 0;

    uint32 Width() const noexcept override {
        return width_;
    }

    uint32 Height() const noexcept override {
        return height_;
    }

    bool ConsumeResize(uint32&, uint32&) noexcept override {
        return false;
    }

    bool HasFocus() const noexcept override {
        return focused;
    }

    bool IsMinimized() const noexcept override {
        return false;
    }

    platform::NativeWindowHandle NativeHandle() const noexcept override {
        return {};
    }

    Result<void> SetTitle(StringView) noexcept override {
        return Result<void>::Success();
    }

    platform::WindowFrame Frame() const noexcept override {
        return frame_;
    }

private:
    uint32 width_;
    uint32 height_;
    platform::WindowFrame frame_;
};

// 찾아가기 provider다(보인 에셋을 남긴다).
class HostBrowsingProvider final : public AssetBrowsingProvider {
public:
    explicit HostBrowsingProvider(Allocator& allocator) noexcept : shown(allocator) {
    }

    Result<void> SelectedAssets(Array<AssetId>&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> ShowAssets(Span<const AssetId> assets) noexcept override {
        for (const AssetId asset : assets) {
            if (auto added = shown.TryPushBack(asset); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ImportInto(StringView) noexcept override {
        return Result<void>::Success();
    }

    Result<void> BeginCreate(editor::AssetInlineCreateArgs&&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Array<AssetId> shown;
};

// 편집기 등록이 빠질 때 받은 타입을 남긴다.
class HostEditorListener final : public AssetEditorListener {
public:
    explicit HostEditorListener(Allocator& allocator) noexcept : types(allocator) {
    }

    void OnAssetEditorReleasing(Span<const TypeId> released) noexcept override {
        ++calls;
        (void)types.TryAppend(released);
    }

    Array<TypeId> types;
    uint32 calls = 0;
};

// 초점을 잃을 때 칸의 값을 확정하는 내용이다(치던 칸 — 확정되면 committed가 참이고 onCommit을
// 부른다).
class HostTypingField final : public ui::Frame {
    ROCKS_UI_ELEMENT(HostTypingField, ui::Frame)

public:
    HostTypingField(Allocator& allocator, bool& committed,
                    const Delegate<void()>& onCommit) noexcept
        : ui::Frame(allocator), committed_(committed), onCommit_(onCommit) {
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    void OnFocusLost(uint32) noexcept override {
        committed_ = true;
        onCommit_.ExecuteIfBound();
    }

private:
    bool& committed_;
    const Delegate<void()>& onCommit_;
};

// 편집기 공장 기록이다: 부른 수·놓은 수, 받은 재료, 실패 주입, 그래프 bracket 열기.
struct HostEditorLog {
    explicit HostEditorLog(Allocator& owner) noexcept
        : allocator(owner), set(owner), elementSet(owner), mainMenu(owner), toolBar(owner) {
    }

    bool Initialize() noexcept {
        return static_cast<bool>(set.Add(HostProbeCommand, Invariant("Probe"), {},
                                         {.primary = {}, .secondary = {}})) &&
               static_cast<bool>(elementSet.Add(HostElementCommand, Invariant("Element"), {},
                                                {.primary = HostElementChord, .secondary = {}}));
    }

    Allocator& allocator;
    ui::CommandSet set;
    // 내용 안 요소 명령 셋이다(withElementCommands).
    ui::CommandSet elementSet;
    int calls = 0;
    int releases = 0;
    int probes = 0;
    String mainMenu;
    String toolBar;
    AssetEditorWindow* window = nullptr;
    editor::AssetWindowReimport* reimport = nullptr;
    // 놓기 안에서 재임포트를 청한 답이다(그때까지 살아 있는지 — None이면 청하지 않았다).
    ErrorCode releasingReimport = ErrorCode::None;
    bool hadGraphs = false;
    bool hadBindings = false;
    // None이 아니면 공장이 이 오류로 실패한다.
    ErrorCode fail = ErrorCode::None;
    // 참이면 그래프 세션을 열고 bracket을 연다(닫기 경로 취소 시험).
    bool beginInteraction = false;
    bool interactionBegun = false;
    GraphBinding* binding = nullptr;
    WeakPtr<ui::CommandList> commands;
    // 참이면 내용이 독 영역이다(탭 A·B 열림, 목록에 없는 탭 하나 — Window 탭 목록·배치 시험).
    bool withDocks = false;
    // 배치를 따로 저장하는 창의 묶음 이름이다.
    StringView layoutVariant;
    WeakPtr<ui::DockManager> docks;
    // 0보다 크면 이 크기의 toolBarEnd를 준다(MeshEditor 20.5절).
    Vec2 toolBarEndSize{};
    WeakPtr<ui::Element> toolBarEnd;
    // 참이면 내용 안 요소 목록(elementCommands)을 준다(MaterialEditor 5.8절 ME1c2 세부 4).
    bool withElementCommands = false;
    WeakPtr<ui::CommandList> elementCommands;
    int elementRuns = 0;
    // 참이면 닫기 물음 연결점을 준다(Strata 33.15절). onlyQuestion이면 confirmClose만 준다.
    bool withCloseHooks = false;
    bool onlyQuestion = false;
    // 적용하지 않은 값이 있다고 답한다.
    bool unapplied = false;
    // 물음 수와 아직 답하지 않은 물음이다.
    int asks = 0;
    AssetEditorCloseReply reply;
    // 참이면 저장 물음 연결점을 준다. 답은 reply로 한다.
    bool withSaveHook = false;
    int saveAsks = 0;
    // None이 아니면 물음을 열지 못한다. answerNow면 묻지 않고 바로 참을 답한다.
    ErrorCode askFail = ErrorCode::None;
    bool answerNow = false;
    // 있으면 이 목록을 딸린 패키지로 준다. companionFail이 None이 아니면 그 오류다.
    const Array<AssetId>* companions = nullptr;
    ErrorCode companionFail = ErrorCode::None;
    int companionAsks = 0;
    // 참이면 내용이 치던 칸이다(HostTypingField — 확정하면 unapplied가 켜진다). withDocks면 목록에
    // 없는 탭의 내용이 그 칸이고, 연 칸을 field에 남긴다.
    bool typing = false;
    WeakPtr<ui::Element> field;
    // 치던 칸이 확정될 때 부른다(typing — 비어도 된다).
    Delegate<void()> onCommit;
};

// 시험 독 영역 탭 하나를 만드는 생성기다(머리·내용 Frame).
ui::DockTabSpawner MakeHostTabSpawner() noexcept {
    return ui::DockTabSpawner::CreateLambda(
        [](Allocator& allocator) noexcept -> Result<ui::DockTabViews> {
            auto header = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
            auto body = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
            if (!header || !body) {
                return Result<ui::DockTabViews>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<ui::DockTabViews>::Success(
                {.header = SharedPtr<ui::Element>(header.Value()),
                 .content = SharedPtr<ui::Element>(body.Value())});
        });
}

// 치던 칸(HostTypingField)이 내용인 탭의 생성기다.
ui::DockTabSpawner MakeHostTypingSpawner(HostEditorLog& log) noexcept {
    HostEditorLog* self = &log;
    return ui::DockTabSpawner::CreateLambda(
        [self](Allocator& allocator) noexcept -> Result<ui::DockTabViews> {
            auto header = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
            auto body = SharedPtr<HostTypingField>::TryMake(allocator, allocator, self->unapplied,
                                                            self->onCommit);
            if (!header || !body) {
                return Result<ui::DockTabViews>::Failure(ErrorCode::OutOfMemory);
            }

            self->field = WeakPtr<ui::Element>(SharedPtr<ui::Element>(body.Value()));
            return Result<ui::DockTabViews>::Success(
                {.header = SharedPtr<ui::Element>(header.Value()),
                 .content = SharedPtr<ui::Element>(body.Value())});
        });
}

// 시험 독 영역이다: 탭 A·B를 열어 둔다(B는 A 오른쪽), 목록에 없는 탭은 자리 없이 닫힌 채다(그 탭의
// 생성기를 준다).
Result<SharedPtr<ui::DockManager>> MakeHostDocks(Allocator& allocator,
                                                 ui::DockTabSpawner&& hidden) noexcept {
    auto made = SharedPtr<ui::DockManager>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    ui::DockManager& docks = *made.Value();
    Result<void> ready = docks.RegisterSpawner(
        HostTabA, Invariant("Probe A"), {}, ui::DockRole::Panel, true, true, MakeHostTabSpawner());
    if (ready) {
        ready = docks.RegisterSpawner(HostTabB, Invariant("Probe B"), {}, ui::DockRole::Panel, true,
                                      true, MakeHostTabSpawner());
    }

    if (ready) {
        ready = docks.RegisterSpawner(HostTabHidden, Invariant("Probe Hidden"), {},
                                      ui::DockRole::Panel, false, true, Move(hidden));
    }

    if (ready) {
        ready = docks.OpenTab(HostTabA);
    }

    if (ready) {
        ready = docks.Dock(HostTabB, HostTabA, ui::DockSide::Right);
    }

    if (!ready) {
        return Result<SharedPtr<ui::DockManager>>::Failure(ready.Error());
    }

    return made;
}

AssetEditorFactory MakeHostEditorFactory(HostEditorLog& log) noexcept {
    HostEditorLog* self = &log;
    return AssetEditorFactory::CreateLambda([self](const AssetEditorArgs& args) noexcept
                                                -> Result<AssetEditorContent> {
        ++self->calls;
        (void)self->mainMenu.TryAssign(args.mainMenu);
        (void)self->toolBar.TryAssign(args.toolBar);
        self->window = args.window;
        self->reimport = args.reimport;
        self->hadGraphs = args.graphs != nullptr && args.graphCommands != nullptr;
        self->hadBindings = args.bindings != nullptr;
        if (self->fail != ErrorCode::None) {
            return Result<AssetEditorContent>::Failure(self->fail);
        }

        SharedPtr<ui::Element> element;
        SharedPtr<ui::DockManager> docks;
        if (self->withDocks) {
            auto made = MakeHostDocks(self->allocator, self->typing ? MakeHostTypingSpawner(*self)
                                                                    : MakeHostTabSpawner());
            if (!made) {
                return Result<AssetEditorContent>::Failure(made.Error());
            }

            docks = made.Value();
            self->docks = WeakPtr<ui::DockManager>(made.Value());
            element = SharedPtr<ui::Element>(made.Value());
        } else if (self->typing) {
            auto field = SharedPtr<HostTypingField>::TryMake(self->allocator, self->allocator,
                                                             self->unapplied, self->onCommit);
            if (!field) {
                return Result<AssetEditorContent>::Failure(field.Error());
            }

            element = SharedPtr<ui::Element>(field.Value());
        } else {
            auto frame = SharedPtr<ui::Frame>::TryMake(self->allocator, self->allocator);
            if (!frame) {
                return Result<AssetEditorContent>::Failure(frame.Error());
            }

            element = SharedPtr<ui::Element>(frame.Value());
        }

        auto commands = SharedPtr<ui::CommandList>::TryMake(self->allocator, self->allocator,
                                                            self->set, *args.bindings);
        if (!commands) {
            return Result<AssetEditorContent>::Failure(ErrorCode::OutOfMemory);
        }

        auto mapped = commands.Value()->Map(
            HostProbeCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { ++self->probes; })});
        if (!mapped) {
            return Result<AssetEditorContent>::Failure(mapped.Error());
        }

        if (self->beginInteraction) {
            auto session =
                args.graphs->Open(args.details.document->Id(), args.details.object, *self->binding);
            CommandHeader header;
            header.requestId = 1;
            header.document = args.details.document->Id();
            header.expectedRevision = AnyRevision;
            self->interactionBegun =
                session &&
                args.graphCommands->BeginInteraction(header, args.details.object).IsSuccess();
        }

        SharedPtr<ui::CommandList> elementCommands;
        if (self->withElementCommands) {
            auto made = SharedPtr<ui::CommandList>::TryMake(self->allocator, self->allocator,
                                                            self->elementSet, *args.bindings);
            if (!made) {
                return Result<AssetEditorContent>::Failure(made.Error());
            }

            if (auto added = made.Value()->Map(HostElementCommand,
                                               {.execute = Delegate<void()>::CreateLambda(
                                                    [self]() noexcept { ++self->elementRuns; })});
                !added) {
                return Result<AssetEditorContent>::Failure(added.Error());
            }

            elementCommands = made.Value();
            self->elementCommands = WeakPtr<ui::CommandList>(elementCommands);
        }

        SharedPtr<ui::Element> toolBarEnd;
        if (self->toolBarEndSize.x > 0.0f) {
            auto end = SharedPtr<ui::Frame>::TryMake(self->allocator, self->allocator);
            if (!end) {
                return Result<AssetEditorContent>::Failure(end.Error());
            }

            end.Value()->SetDesiredSize(self->toolBarEndSize);
            toolBarEnd = SharedPtr<ui::Element>(end.Value());
            self->toolBarEnd = WeakPtr<ui::Element>(toolBarEnd);
        }

        self->commands = WeakPtr<ui::CommandList>(commands.Value());
        AssetEditorContent content{
            .element = Move(element),
            .commands = commands.Value(),
            .elementCommands = Move(elementCommands),
            .docks = Move(docks),
            .toolBarEnd = Move(toolBarEnd),
            .layoutVariant = self->layoutVariant,
            .release = Delegate<void()>::CreateLambda([self]() noexcept {
                ++self->releases;
                if (self->reimport != nullptr) {
                    self->releasingReimport =
                        HostErrorOf(self->reimport->Request(editor::AssetReimportMode::Recorded));
                    self->reimport = nullptr;
                }
            })};
        if (self->withSaveHook) {
            content.confirmSave = Delegate<Result<void>(AssetEditorCloseReply&&)>::CreateLambda(
                [self](AssetEditorCloseReply&& reply) noexcept -> Result<void> {
                    ++self->saveAsks;
                    if (self->askFail != ErrorCode::None) {
                        return Result<void>::Failure(self->askFail);
                    }

                    if (self->answerNow) {
                        reply.Execute(true);
                    } else {
                        self->reply = Move(reply);
                    }

                    return Result<void>::Success();
                });
        }

        if (self->companions != nullptr) {
            content.companions = Delegate<Result<void>(Array<AssetId>&)>::CreateLambda(
                [self](Array<AssetId>& out) noexcept -> Result<void> {
                    ++self->companionAsks;
                    return self->companionFail == ErrorCode::None
                               ? out.TryAppend(self->companions->View())
                               : Result<void>::Failure(self->companionFail);
                });
        }

        if (self->withCloseHooks) {
            if (!self->onlyQuestion) {
                content.hasUnapplied =
                    Delegate<bool()>::CreateLambda([self]() noexcept { return self->unapplied; });
            }

            content.confirmClose = Delegate<Result<void>(AssetEditorCloseReply&&)>::CreateLambda(
                [self](AssetEditorCloseReply&& reply) noexcept -> Result<void> {
                    ++self->asks;
                    if (self->askFail != ErrorCode::None) {
                        return Result<void>::Failure(self->askFail);
                    }

                    if (self->answerNow) {
                        reply.Execute(true);
                        return Result<void>::Success();
                    }

                    self->reply = Move(reply);
                    return Result<void>::Success();
                });
        }

        return Result<AssetEditorContent>::Success(Move(content));
    });
}

// 기본 공장(에셋 세부) 기록이다.
struct HostDetailsLog {
    explicit HostDetailsLog(Allocator& owner) noexcept : allocator(owner) {
    }

    Allocator& allocator;
    int calls = 0;
    int releases = 0;
};

AssetDetailsFactory MakeHostDetailsFactory(HostDetailsLog& log) noexcept {
    HostDetailsLog* self = &log;
    return AssetDetailsFactory::CreateLambda(
        [self](const AssetDetailsArgs&) noexcept -> Result<AssetDetailsContent> {
            ++self->calls;
            auto element = SharedPtr<ui::Frame>::TryMake(self->allocator, self->allocator);
            if (!element) {
                return Result<AssetDetailsContent>::Failure(element.Error());
            }

            return Result<AssetDetailsContent>::Success(
                {.element = SharedPtr<ui::Element>(element.Value()),
                 .release =
                     Delegate<void()>::CreateLambda([self]() noexcept { ++self->releases; })});
        });
}

// 종류 열기 기록이다(종류 open — 여는 순서 첫째).
struct HostOpenLog {
    int calls = 0;
};

AssetKindDesc MakeHostKind(TypeId type, StringView name, AssetOpener open = {}) noexcept {
    return {.type = type,
            .displayName = Text::FromValue(name),
            .icon = ui::VectorImageKey::FromPath("AssetBrowser/Level"),
            .tint = ui::ThemeSlot::AccentOrange,
            .categories = 0,
            .open = Move(open),
            .lease = {}};
}

// element 아래 레이블 글을 트리 순서로 out에 더한다(메뉴 줄·묶음 머리글).
bool HostLabelTexts(ui::Element& element, Allocator& allocator, Array<String>& out) noexcept {
    if (ui::TextLabel* label = ui::ElementCast<ui::TextLabel>(&element)) {
        String text(allocator);
        return text.TryAssign(label->GetText()) && out.TryPushBack(Move(text));
    }

    for (usize at = 0; at < element.ChildCount(); ++at) {
        if (!HostLabelTexts(*element.ChildAt(at), allocator, out)) {
            return false;
        }
    }

    return true;
}

bool HostTextsHave(const Array<String>& texts, StringView text) noexcept {
    for (const String& candidate : texts) {
        if (candidate.View() == text) {
            return true;
        }
    }

    return false;
}

// 에셋 창의 Save 명령을 부른다(꺼져 있으면 거짓).
bool HostSave(editor::ShellAssetEditors& host, AssetId asset) noexcept {
    const editor::ShellMenuBar* bar = host.FindMenuBar(asset);
    const ui::CommandList* commands =
        bar != nullptr ? bar->FillContext().FindCommands(editor::AssetEditorSaveCommand) : nullptr;
    return commands != nullptr && commands->Execute(editor::AssetEditorSaveCommand);
}

// 에셋 창 Save 명령이 켜져 있는지다(창 메뉴 막대 채우기 문맥의 목록 — 툴바 단추와 같은 질의).
bool HostCanSave(editor::ShellAssetEditors& host, AssetId asset) noexcept {
    const editor::ShellMenuBar* bar = host.FindMenuBar(asset);
    const ui::CommandList* commands =
        bar != nullptr ? bar->FillContext().FindCommands(editor::AssetEditorSaveCommand) : nullptr;
    return commands != nullptr && commands->IsEnabled(editor::AssetEditorSaveCommand);
}

// root 아래(자신 포함)에 툴팁이 달린 요소가 있는지다.
bool HostHasToolTip(const ui::Element& root) noexcept {
    if (root.HasToolTip()) {
        return true;
    }

    for (usize at = 0; at < root.ChildCount(); ++at) {
        const ui::Element* child = root.ChildAt(at);
        if (child != nullptr && HostHasToolTip(*child)) {
            return true;
        }
    }

    return false;
}

// path에 파일(또는 폴더)이 있는지다.
bool HostPathExists(StringView path) noexcept {
    bool exists = false;
    const platform::FileStatus status =
        platform::PhysicalFileSystem().FileExists(path.Data(), path.ByteCount(), exists);
    return static_cast<bool>(status) && exists;
}

// 패널 내용 기록이다(만든 수 — 서랍 내용).
struct HostPanelLog {
    int made = 0;
};

// 가짜 창 공장 기록이다(마지막 창 크기와 그 창 — 창 집합이 쥔다).
struct HostWindowLog {
    int made = 0;
    uint32 width = 0;
    uint32 height = 0;
    HostFakeWindow* last = nullptr;
};

// 시험 장면이다: 에셋 세션(세 에셋), 레벨 세션·셸 에셋 편집, 셸 명령 셋, 메뉴 등록부(주 창
// Window·Tools·Help 자리), 확장 등록부, 종류 등록부, 창 집합(주 창), 찾아가기, host.
struct HostBench {
    HostBench() noexcept
        : scene(env, "shell-asset-editors-project", "shell-asset-editors-engine"),
          commands(env.allocator), sets(env.allocator), menus(env.allocator),
          extensions(env.allocator), kinds(env.allocator), nodes(env.names),
          renderer(env.allocator), icons(env.allocator, renderer),
          windows(env.allocator, renderer, {}, icons, {}), docks(env.allocator, windows),
          browsing(env.allocator), provider(env.allocator), editorLog(env.allocator),
          detailsLog(env.allocator), progress(env.allocator, notifications, nullptr) {
    }

    ~HostBench() noexcept {
        browsing.RemoveProvider(provider);
        if (host) {
            host->Detach();
        }

        extensions.Detach();
    }

    EditorLevelSessionConfig LevelConfig() noexcept {
        EditorLevelSessionConfig config;
        config.assets = &scene.session;
        config.types = &env.types;
        return config;
    }

    bool CreateAsset(StringView text, TypeId type, uint64 id) noexcept {
        auto path = ParseLogicalPath(env.allocator, text);
        auto scope = scene.session.BeginWrite();
        return path && scope && scene.session.Packages().Create(path.Value(), type, FixedId(id)) &&
               scene.session.Packages().Save(FixedId(id), scope.Value().Lock(),
                                             EditorSaveOptions{});
    }

    // 그래프 에셋에 표본 그래프를 넣는다(세션을 열 수 있게).
    bool SeedGraph() noexcept {
        EditorPackageSet& set = scene.session.Packages();
        nodegraph_test::Sample sample(nodes);
        return WithBorrow<EditableGraphAsset>(
            set.Registry(), RepresentativeOf(set, GraphHostId),
            [&](EditableGraphAsset& asset) noexcept {
                return nodegraph::CloneGraphDocument(sample.document, asset.graph).IsOk() &&
                       nodegraph::CloneGraphDocumentLayout(sample.layout, asset.layout).IsOk();
            });
    }

    // 두 참조의 대상이 없는 에셋 파일을 프로젝트에 둔다.
    bool WriteBrokenAsset() noexcept {
        Sources sources(env.allocator);
        return MakeSources(env, sources) &&
               WriteContentFile(env.allocator, scene.project, "Hero.rasset", sources.hero.View());
    }

    bool Start(bool registerEditor = true) noexcept {
        if (!env.Ready() || !scene.Prepare(env, nullptr) ||
            (withBrokenAsset && !WriteBrokenAsset()) || !scene.Open(env) ||
            !CreateAsset(PlainHostPath, GeneratedType<asset_fixture::EditableAsset>::Id(),
                         PlainHostId) ||
            !CreateAsset(GraphHostPath, GeneratedType<EditableGraphAsset>::Id(), GraphHostId) ||
            !CreateAsset(LinkHostPath, GeneratedType<EditableLinkAsset>::Id(), LinkHostId) ||
            !CreateAsset(EngineHostPath, GeneratedType<asset_fixture::EditableAsset>::Id(),
                         EngineHostId) ||
            !nodes.ready || !SeedGraph() || !sets.Register(commands) || !editorLog.Initialize()) {
            return false;
        }

        // 레벨 세션·셸 에셋 편집은 에셋 세션이 열린 뒤에 만든다(집합을 붙잡는다).
        auto madeLevels =
            UniquePtr<EditorLevelSession>::TryMake(env.allocator, env.allocator, LevelConfig());
        if (!madeLevels) {
            return false;
        }

        levels = Move(madeLevels.Value());
        auto madeEditing = UniquePtr<ShellAssetEditing>::TryMake(env.allocator, env.allocator,
                                                                 scene.session, *levels);
        if (!madeEditing || !madeEditing.Value()->Start()) {
            return false;
        }

        editing = Move(madeEditing.Value());

        binding = editor::MakeGraphBinding<EditableGraphAsset, &EditableGraphAsset::graph,
                                           &EditableGraphAsset::layout>(nodes.registry, "graph",
                                                                        "layout", &ids);
        editorLog.binding = &binding;
        auto shaped = SharedPtr<editor::ShellTestShaper>::TryMake(env.allocator, env.allocator);
        if (!shaped || !binding.IsValid()) {
            return false;
        }

        shaper = SharedPtr<ui::TextShaper>(shaped.Value());
        Allocator* labels = &env.allocator;
        SharedPtr<ui::TextShaper> labelShaper = shaper;
        makeLabel = PanelLabelFactory::CreateLambda(
            [labels, labelShaper](const Text& text, const ui::FontStyle& style) noexcept {
                return ui::MakeStyledLabel(*labels, labelShaper, text, style);
            });

        // 주 창 Window·Tools·Help 자리(공통 하위 메뉴의 부모)와 Window의 항목 하나다.
        auto owner = menus.CreateOwner("HostShell");
        if (!owner) {
            return false;
        }

        shellOwner = Move(owner.Value());
        if (!menus.RegisterMenu(shellOwner, editor::ShellWindowMenuName) ||
            !menus.RegisterMenu(shellOwner, editor::ShellToolsMenuName) ||
            !menus.RegisterMenu(shellOwner, editor::ShellHelpMenuName) ||
            !menus.AddEntry(shellOwner, editor::ShellWindowMenuName, HostShellWindowSection,
                            {.kind = MenuEntryKind::Action,
                             .name = "HostPanel",
                             .label = Invariant("Host Panel"),
                             .action = {}}) ||
            !menus.RegisterMenu(shellOwner, editor::ShellStatusBarToolBarName,
                                {.kind = MenuKind::ToolBar}) ||
            !menus.AddEntry(shellOwner, editor::ShellStatusBarToolBarName, HostStatusSection,
                            {.kind = MenuEntryKind::Action,
                             .name = "HostCompile",
                             .label = Invariant("Compile"),
                             .action = {.icon = ui::icons::Save}})) {
            return false;
        }

        HostOpenLog* opens = &linkOpens;
        auto plainKind = kinds.Register(
            MakeHostKind(GeneratedType<asset_fixture::EditableAsset>::Id(), "Plain"));
        auto graphKind =
            kinds.Register(MakeHostKind(GeneratedType<EditableGraphAsset>::Id(), "Graph"));
        auto linkKind =
            kinds.Register(MakeHostKind(GeneratedType<EditableLinkAsset>::Id(), "Link",
                                        AssetOpener::CreateLambda([opens](AssetId) noexcept {
                                            ++opens->calls;
                                            return Result<void>::Success();
                                        })));
        auto details =
            extensions.RegisterAssetDetails({.make = MakeHostDetailsFactory(detailsLog)});
        if (!plainKind || !graphKind || !linkKind || !details) {
            return false;
        }

        kindTokens[0] = Move(plainKind.Value());
        kindTokens[1] = Move(graphKind.Value());
        kindTokens[2] = Move(linkKind.Value());
        detailsToken = Move(details.Value());
        if (registerEditor && !RegisterGraphEditor()) {
            return false;
        }

        // 창 툴바 아이콘(Save·Browse)은 엔진 공용 그림이다(셸 RunWindows와 같다).
        if (!ui::RegisterEngineUiImages(icons)) {
            return false;
        }

        // 에디터 그림(Read Only 표시 Toolbar/ReadOnly 등)이다(셸 EditorFrameworkModule과 같은
        // 폴더).
        if (!ui::RegisterEngineImageDirectory(icons, HostEditorIconDirectory)) {
            return false;
        }

        auto mainContent = SharedPtr<ui::Frame>::TryMake(env.allocator, env.allocator);
        auto mainWindow =
            UniquePtr<HostFakeWindow>::TryMake(env.allocator, env.allocator, HostWindowFallback,
                                               HostWindowFallback, platform::WindowFrame::System);
        if (!mainContent || !mainWindow) {
            return false;
        }

        auto primary = windows.Add(UniquePtr<platform::Window>(Move(mainWindow.Value())),
                                   mainContent.Value(), Invariant("Main"));
        if (!primary || !browsing.AddProvider(provider, nullptr, {})) {
            return false;
        }

        auto made = UniquePtr<ShellAssetEditors>::TryMake(
            env.allocator, env.allocator, *editing, extensions, menus, makeLabel, sets.Generic(),
            sets.AssetEditor(), commands.Bindings(), shaper, &browsing, true);
        if (!made) {
            return false;
        }

        host = Move(made.Value());
        const auto makeWindowInto = [](HostWindowLog& window) noexcept {
            HostWindowLog* log = &window;
            return [log](Allocator& allocator, const platform::WindowDesc& desc) noexcept
                       -> Result<UniquePtr<platform::Window>> {
                // 직접 그린 테두리는 못 쓴다(시험 창은 OS 테두리 — host가 System으로 다시 연다).
                if (desc.frame == platform::WindowFrame::Custom) {
                    return Result<UniquePtr<platform::Window>>::Failure(ErrorCode::Unsupported);
                }

                auto window = UniquePtr<HostFakeWindow>::TryMake(allocator, allocator, desc.width,
                                                                 desc.height, desc.frame);
                if (!window) {
                    return Result<UniquePtr<platform::Window>>::Failure(window.Error());
                }

                ++log->made;
                log->width = desc.width;
                log->height = desc.height;
                log->last = window.Value().Get();
                return Result<UniquePtr<platform::Window>>::Success(
                    UniquePtr<platform::Window>(Move(window.Value())));
            };
        };
        host->SetWindowMaker(
            ShellAssetEditors::WindowMaker::CreateLambda(makeWindowInto(windowLog)));
        docks.SetWindowMaker(
            ui::DockWindowController::WindowMaker::CreateLambda(makeWindowInto(floatLog)));
        // 창 상태 표시줄 모양이다(셸과 같은 StrataStyle).
        auto registry = ui::CreateStandardStyleRegistry(env.allocator);
        auto strata = SharedPtr<ui::StyleSet>::TryMake(env.allocator, env.allocator);
        if (!registry || !strata || !editor::AddStrataStyles(*strata.Value()) ||
            !registry.Value()->Register(editor::StrataStyleName, strata.Value())) {
            return false;
        }

        styleRegistry = registry.Value();
        strataStyles = strata.Value();
        auto madeResources = UniquePtr<ShellResources>::TryMake(
            env.allocator, ShellResources{.styles = *styleRegistry, .strata = *strataStyles});
        if (!madeResources) {
            return false;
        }

        resources = Move(madeResources.Value());
        if (!StartPanels()) {
            return false;
        }

        auto madeCommands = SharedPtr<ui::CommandList>::TryMake(
            env.allocator, env.allocator, sets.MainFrame(), commands.Bindings());
        if (!madeCommands || !madeCommands.Value()->Map(editor::MainFrameSaveAllCommand,
                                                        {.execute = Delegate<void()>::CreateLambda(
                                                             [this]() noexcept { ++savedAll; })})) {
            return false;
        }

        mainFrameCommands = Move(madeCommands.Value());
        return host->RegisterMenus() &&
               host->Attach(
                   windows, *primary.Value(), {}, kinds,
                   {.resources = resources.Get(),
                    .progress = &progress,
                    .panels = drawerServices ? panels.Get() : nullptr,
                    .mainFrame = drawerServices ? &sets.MainFrame() : nullptr,
                    .mainFrameCommands = drawerServices ? mainFrameCommands.Get() : nullptr,
                    .docks = &docks});
    }

    // 주 독 영역·패널 등록부(Output Log 패널)와 서랍이 있는 확장(Content Drawer — 창 서랍 시험)을
    // 올린다(확장 등록부 Attach — 주 창 서랍 자리 없음).
    bool StartPanels() noexcept {
        auto madeArea = SharedPtr<ui::DockManager>::TryMake(env.allocator, env.allocator);
        if (!madeArea) {
            return false;
        }

        area = Move(madeArea.Value());
        Allocator* labels = &env.allocator;
        SharedPtr<ui::TextShaper> labelShaper = shaper;
        auto madePanels = UniquePtr<editor::PanelRegistry>::TryMake(
            env.allocator, env.allocator, *area,
            PanelLabelFactory::CreateLambda(
                [labels, labelShaper](const Text& text, const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*labels, labelShaper, text, style);
                }));
        if (!madePanels) {
            return false;
        }

        panels = Move(madePanels.Value());
        HostPanelLog* made = &panelLog;
        const auto content =
            [made](const editor::PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
            ++made->made;
            auto frame = SharedPtr<ui::Frame>::TryMake(context.allocator, context.allocator);
            if (!frame) {
                return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
            }

            return Result<SharedPtr<ui::Element>>::Success(SharedPtr<ui::Element>(frame.Value()));
        };

        if (!panels->Register(
                {.id = editor::ShellOutputLogPanelId,
                 .displayName = Invariant("Output Log"),
                 .owner = "HostShell",
                 .makeContent = editor::PanelContentFactory::CreateLambda(content)})) {
            return false;
        }

        auto drawer = extensions.RegisterPanel(
            {.panel = {.id = HostContentPanelId,
                       .displayName = Invariant("Content"),
                       .owner = "HostModule",
                       .makeContent = editor::PanelContentFactory::CreateLambda(content)},
             .openOnRegister = false,
             .drawer = {.id = HostContentDrawerId,
                        .buttonText = Invariant("Content Drawer"),
                        .order = editor::PanelDrawerOrderContent,
                        .revealsAssets = true}});
        if (!drawer) {
            return false;
        }

        drawerToken = Move(drawer.Value());
        extensions.Attach(*panels, nullptr);
        return true;
    }

    bool RegisterGraphEditor() noexcept {
        auto token = extensions.RegisterAssetEditor(GeneratedType<EditableGraphAsset>::Id(),
                                                    {.name = GraphEditorName,
                                                     .displayName = Invariant("Graph Probe Editor"),
                                                     .make = MakeHostEditorFactory(editorLog),
                                                     .windowWidth = GraphEditorWidth,
                                                     .windowHeight = GraphEditorHeight,
                                                     .layoutVersion = graphLayoutVersion});
        if (!token) {
            return false;
        }

        editorToken = Move(token.Value());
        return true;
    }

    Result<void> OpenKind(TypeId type, uint64 id) noexcept {
        return kinds.Open(type, FixedId(id));
    }

    // 등록부 menu를 window의 펼침 메뉴로 채운다(창 메뉴 막대 문맥 — 시험이 줄을 본다).
    Result<SharedPtr<ui::MenuPanel>> FillMenu(ui::UiWindow& window, StringView menu,
                                              const editor::MenuFillContext& context) noexcept {
        Allocator* labels = &env.allocator;
        SharedPtr<ui::TextShaper> labelShaper = shaper;
        auto menuContext = SharedPtr<ui::MenuContext>::TryMake(
            env.allocator, env.allocator, window.App(),
            ui::MenuLabelFactory::CreateLambda(
                [labels, labelShaper](const Text& text, const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*labels, labelShaper, text, style);
                }));
        if (!menuContext) {
            return Result<SharedPtr<ui::MenuPanel>>::Failure(menuContext.Error());
        }

        ui::MenuBuilder builder(menuContext.Value(), nullptr);
        if (auto filled = menus.Fill(menu, builder, context); !filled) {
            return Result<SharedPtr<ui::MenuPanel>>::Failure(filled.Error());
        }

        return builder.MakePanel();
    }

    // menu의 채운 순서에 name 항목이 kind로 있는지다(묶음 줄은 건너뛴다).
    bool OutlineHas(StringView menu, StringView name, MenuEntryKind kind,
                    StringView subMenu = {}) noexcept {
        Array<MenuOutlineItem> outline(env.allocator);
        if (!menus.Outline(menu, outline)) {
            return false;
        }

        for (const MenuOutlineItem& item : outline) {
            if (item.kind == MenuOutlineKind::Entry && item.name == name && item.entry == kind &&
                (subMenu.IsEmpty() || item.subMenu == subMenu)) {
                return true;
            }
        }

        return false;
    }

    // Start 전에 켜면 Hero가 프로젝트에 있다.
    bool withBrokenAsset = false;
    AssetEnv env;
    SessionScene scene;
    UniquePtr<EditorLevelSession> levels;
    UniquePtr<ShellAssetEditing> editing;
    EditorCommands commands;
    ShellCommandSets sets;
    MenuRegistry menus;
    MenuOwnerToken shellOwner;
    ShellExtensions extensions;
    AssetKindRegistry kinds;
    nodegraph_test::TestEnv nodes;
    nodegraph_test::SeededGraphIdSource ids{nodegraph_test::TestIdSeed, nodegraph_test::Id(0x47E)};
    GraphBinding binding;
    ui::NullUiRenderer renderer;
    ui::VectorImageAtlas icons;
    ui::UiWindowSet windows;
    // 탭을 창 밖에 띄우는 독 창 제어다(셸과 같이 창 집합보다 먼저 부서진다).
    ui::DockWindowController docks;
    ShellAssetBrowsing browsing;
    HostBrowsingProvider provider;
    HostEditorLog editorLog;
    HostDetailsLog detailsLog;
    HostOpenLog linkOpens;
    HostWindowLog windowLog;
    // 띄운 탭의 창이다.
    HostWindowLog floatLog;
    SharedPtr<ui::TextShaper> shaper;
    PanelLabelFactory makeLabel;
    AssetKindToken kindTokens[3];
    // 창 상태 표시줄 재료다(StrataStyle·진행 소비자 — host보다 오래 산다).
    EditorNotifications notifications;
    ShellProgress progress;
    SharedPtr<ui::StyleRegistry> styleRegistry;
    SharedPtr<ui::StyleSet> strataStyles;
    UniquePtr<ShellResources> resources;
    // 주 독 영역·패널 등록부다(창 서랍 패널 내용 — 확장 등록부가 Detach까지 가리킨다).
    SharedPtr<ui::DockManager> area;
    UniquePtr<editor::PanelRegistry> panels;
    HostPanelLog panelLog;
    // 거짓이면 host에 서랍 재료(패널 등록부·MainFrame 셋)를 넘기지 않는다(Start 전에 정한다).
    bool drawerServices = true;
    // 주 창 명령 목록 대신이다(Save All만 있다). 창이 부른 수를 savedAll이 센다.
    SharedPtr<ui::CommandList> mainFrameCommands;
    int savedAll = 0;
    // 그래프 편집기 등록의 배치 판이다(RegisterGraphEditor 전에 정한다).
    uint32 graphLayoutVersion = HostLayoutVersion;
    // 확장 등록은 host보다 먼저 놓는다(멤버 역순 — host가 마지막 멤버라 먼저 부서진다).
    ShellExtensionToken detailsToken;
    ShellExtensionToken editorToken;
    ShellExtensionToken drawerToken;
    UniquePtr<ShellAssetEditors> host;
};

} // namespace

// 등록 검사(세부 2): 빈 타입·공장 없음·이름 규칙 밖·예약 이름·창 크기 0은 InvalidArgument, 같은
// 타입 AlreadyExists. 이름은 복사한다. 공장이 빈 element면 InvalidArgument이고 release를 부른다.
// 토큰을 놓으면 알림 뒤 등록이 빠진다.
TEST(AssetEditorHost_RegisterValidates) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    HostEditorListener listener(allocator);
    extensions.SetAssetEditorListener(&listener);
    HostEditorLog log(allocator);
    REQUIRE(log.Initialize());
    constexpr TypeId ProbeType{0x48, 0x1};
    const auto make = [&log](StringView name, uint32 width = GraphEditorWidth) noexcept {
        return AssetEditorDesc{.name = name,
                               .displayName = Invariant("Probe Editor"),
                               .make = MakeHostEditorFactory(log),
                               .windowWidth = width,
                               .windowHeight = GraphEditorHeight};
    };

    CHECK(HostErrorOf(extensions.RegisterAssetEditor(TypeId{}, make("Probe"))) ==
          ErrorCode::InvalidArgument);
    CHECK(HostErrorOf(extensions.RegisterAssetEditor(ProbeType, {.name = "Probe"})) ==
          ErrorCode::InvalidArgument);
    CHECK(HostErrorOf(extensions.RegisterAssetEditor(ProbeType, make(""))) ==
          ErrorCode::InvalidArgument);
    CHECK(HostErrorOf(extensions.RegisterAssetEditor(ProbeType, make("Bad Name"))) ==
          ErrorCode::InvalidArgument);
    CHECK(HostErrorOf(extensions.RegisterAssetEditor(ProbeType, make("Bad.Name"))) ==
          ErrorCode::InvalidArgument);
    CHECK(HostErrorOf(extensions.RegisterAssetEditor(
              ProbeType, make("A1234567890123456789012345678901234567890123456789012"))) ==
          ErrorCode::InvalidArgument);
    // 표시 이름이 비면 거부한다(ME1b3 세부 7).
    CHECK(HostErrorOf(extensions.RegisterAssetEditor(
              ProbeType, {.name = "Probe", .make = MakeHostEditorFactory(log)})) ==
          ErrorCode::InvalidArgument);
    CHECK(HostErrorOf(extensions.RegisterAssetEditor(
              ProbeType, make(editor::GenericAssetEditorName))) == ErrorCode::InvalidArgument);
    CHECK(HostErrorOf(extensions.RegisterAssetEditor(ProbeType, make("Probe", 0))) ==
          ErrorCode::InvalidArgument);
    CHECK(extensions.AssetEditorName(ProbeType).IsEmpty());

    String name(allocator);
    REQUIRE(name.TryAssign("Probe64"));
    auto token = extensions.RegisterAssetEditor(ProbeType, make(name.View()));
    REQUIRE(token);
    name.Clear();
    CHECK(extensions.AssetEditorName(ProbeType) == "Probe64");
    uint32 width = 0;
    uint32 height = 0;
    CHECK(extensions.AssetEditorWindowSize(ProbeType, width, height) && width == GraphEditorWidth &&
          height == GraphEditorHeight);
    CHECK(HostErrorOf(extensions.RegisterAssetEditor(ProbeType, make("Other"))) ==
          ErrorCode::AlreadyExists);
    // 이름은 타입 사이에서도 하나다(메뉴·배치 파일 키).
    constexpr TypeId OtherType{0x48, 0x3};
    CHECK(HostErrorOf(extensions.RegisterAssetEditor(OtherType, make("Probe64"))) ==
          ErrorCode::AlreadyExists);
    // 52바이트는 받는다(경계 — 배치 이름 `AssetEditor-<name>`이 64바이트 안).
    {
        auto longest = extensions.RegisterAssetEditor(
            OtherType, make("A123456789012345678901234567890123456789012345678901"));
        REQUIRE(longest);
        CHECK(extensions.AssetEditorName(OtherType).ByteCount() == editor::AssetEditorNameMaxBytes);
        longest.Value().Reset();
        REQUIRE(listener.types.Size() == 1);
        listener.types.Clear();
    }

    CHECK(HostErrorOf(extensions.MakeAssetEditor(TypeId{0x49, 0x1}, {})) == ErrorCode::NotFound);

    // 빈 element는 InvalidArgument이고 공장이 만든 것을 놓는다.
    constexpr TypeId EmptyType{0x48, 0x2};
    int emptyReleases = 0;
    int* releases = &emptyReleases;
    auto empty = extensions.RegisterAssetEditor(
        EmptyType,
        {.name = "Empty",
         .displayName = Invariant("Empty Editor"),
         .make = AssetEditorFactory::CreateLambda([releases](const AssetEditorArgs&) noexcept {
             return Result<AssetEditorContent>::Success(
                 {.release =
                      Delegate<void()>::CreateLambda([releases]() noexcept { ++*releases; })});
         })});
    REQUIRE(empty);
    CHECK(HostErrorOf(extensions.MakeAssetEditor(EmptyType, {})) == ErrorCode::InvalidArgument);
    CHECK(emptyReleases == 1);

    token.Value().Reset();
    REQUIRE(listener.types.Size() == 1);
    CHECK(listener.types[0] == ProbeType);
    CHECK(extensions.AssetEditorName(ProbeType).IsEmpty());
    empty.Value().Reset();
    extensions.SetAssetEditorListener(nullptr);
}

// self-test의 에셋은 그 타입의 편집기가 만든다. 편집기나 만드는 함수가 없으면 NotFound다.
TEST(AssetEditorHost_MakesSelfTestSamples) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    HostEditorLog log(allocator);
    REQUIRE(log.Initialize());
    constexpr TypeId PlainType{0x48, 0x4};
    constexpr TypeId SampleType{0x48, 0x5};
    static constexpr AssetId Mesh{{0x50, 0x1}};
    static constexpr AssetId Made{{0x50, 0x2}};
    auto plain =
        extensions.RegisterAssetEditor(PlainType, {.name = "Plain",
                                                   .displayName = Invariant("Plain Editor"),
                                                   .make = MakeHostEditorFactory(log)});
    auto sample = extensions.RegisterAssetEditor(
        SampleType, {.name = "Sample",
                     .displayName = Invariant("Sample Editor"),
                     .make = MakeHostEditorFactory(log),
                     .makeSample = editor::AssetEditorSampleMaker::CreateLambda(
                         [](const editor::AssetEditorSampleArgs& args) noexcept {
                             return args.path == "/Game/Sample" && args.skeletalMesh == Mesh
                                        ? Result<AssetId>::Success(Made)
                                        : Result<AssetId>::Failure(ErrorCode::InvalidArgument);
                         })});
    REQUIRE(plain && sample);

    const editor::AssetEditorSampleArgs args{.path = "/Game/Sample", .skeletalMesh = Mesh};
    const auto made = extensions.MakeAssetEditorSample(SampleType, args);
    CHECK(made && made.Value() == Made);
    CHECK(HostErrorOf(extensions.MakeAssetEditorSample(SampleType, {})) ==
          ErrorCode::InvalidArgument);
    CHECK(HostErrorOf(extensions.MakeAssetEditorSample(PlainType, args)) == ErrorCode::NotFound);
    sample.Value().Reset();
    CHECK(HostErrorOf(extensions.MakeAssetEditorSample(SampleType, args)) == ErrorCode::NotFound);
}

// 여러 타입이 편집기 하나를 나눠 쓴다(TextureEditor 7.3절): 어느 타입으로 찾아도 같은 편집기고, 빈
// 목록·빈 타입·같은 타입 두 번은 InvalidArgument, 하나라도 이미 있으면 AlreadyExists이고 나머지도
// 올리지 않는다. 놓으면 알림 하나에 타입을 모두 담고 모두 빠진다. 받은 목록은 복사한다.
TEST(AssetEditorHost_RegisterSharedByTypes) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    HostEditorListener listener(allocator);
    extensions.SetAssetEditorListener(&listener);
    HostEditorLog log(allocator);
    REQUIRE(log.Initialize());
    constexpr TypeId FirstType{0x48, 0x11};
    constexpr TypeId SecondType{0x48, 0x12};
    constexpr TypeId ThirdType{0x48, 0x13};
    const auto make = [&log](StringView name) noexcept {
        return AssetEditorDesc{.name = name,
                               .displayName = Invariant("Shared Editor"),
                               .make = MakeHostEditorFactory(log),
                               .windowWidth = GraphEditorWidth,
                               .windowHeight = GraphEditorHeight};
    };

    CHECK(HostErrorOf(extensions.RegisterAssetEditor(Span<const TypeId>(), make("Shared"))) ==
          ErrorCode::InvalidArgument);
    const TypeId withEmpty[] = {FirstType, TypeId{}};
    CHECK(HostErrorOf(extensions.RegisterAssetEditor(
              Span<const TypeId>(withEmpty), make("Shared"))) == ErrorCode::InvalidArgument);
    const TypeId repeated[] = {FirstType, SecondType, FirstType};
    CHECK(HostErrorOf(extensions.RegisterAssetEditor(
              Span<const TypeId>(repeated), make("Shared"))) == ErrorCode::InvalidArgument);
    CHECK(extensions.AssetEditorName(FirstType).IsEmpty());

    TypeId types[] = {FirstType, SecondType};
    auto shared = extensions.RegisterAssetEditor(Span<const TypeId>(types), make("Shared"));
    REQUIRE(shared);
    types[0] = ThirdType;
    CHECK(extensions.AssetEditorName(FirstType) == "Shared");
    CHECK(extensions.AssetEditorName(SecondType) == "Shared");
    CHECK(extensions.AssetEditorDisplayName(FirstType) ==
          extensions.AssetEditorDisplayName(SecondType));
    CHECK(extensions.AssetEditorName(ThirdType).IsEmpty());

    // 하나라도 이미 있으면 나머지 타입도 올리지 않는다.
    const TypeId overlapping[] = {ThirdType, SecondType};
    CHECK(HostErrorOf(extensions.RegisterAssetEditor(
              Span<const TypeId>(overlapping), make("Overlapping"))) == ErrorCode::AlreadyExists);
    CHECK(extensions.AssetEditorName(ThirdType).IsEmpty());
    CHECK(HostErrorOf(extensions.RegisterAssetEditor(SecondType, make("Single"))) ==
          ErrorCode::AlreadyExists);

    shared.Value().Reset();
    CHECK(listener.calls == 1);
    REQUIRE(listener.types.Size() == 2);
    CHECK(listener.types[0] == FirstType);
    CHECK(listener.types[1] == SecondType);
    CHECK(extensions.AssetEditorName(FirstType).IsEmpty());
    CHECK(extensions.AssetEditorName(SecondType).IsEmpty());
    extensions.SetAssetEditorListener(nullptr);
}

// 크기를 정하지 않은 편집기의 창은 작업 영역의 65%다(UE MainFrameModule.cpp).
TEST(AssetEditorHost_UnsizedEditorFollowsWorkArea) {
    const Vec2 size = editor::EditorWindowSizeFor({{100, 0}, {2660, 1400}}, 1.0f);
    CHECK(size.x == 1664.0f && size.y == 910.0f);
    const Vec2 scaled = editor::EditorWindowSizeFor({{0, 0}, {2560, 1400}}, 2.0f);
    CHECK(scaled.x == 832.0f && scaled.y == 455.0f);

    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    HostEditorLog log(allocator);
    REQUIRE(log.Initialize());
    constexpr TypeId UnsizedType{0x48, 0x21};
    auto token =
        extensions.RegisterAssetEditor(UnsizedType, {.name = "Unsized",
                                                     .displayName = Invariant("Unsized Editor"),
                                                     .make = MakeHostEditorFactory(log)});
    REQUIRE(token);
    uint32 width = 1;
    uint32 height = 1;
    CHECK(extensions.AssetEditorWindowSize(UnsizedType, width, height));
    CHECK(width == 0 && height == 0);
}

// 여는 순서(ME1b2 세부 1): 종류 open이 있으면 그것, 없으면 정확한 타입의 등록 편집기, 없으면 기본
// 공장이다. 등록 공장이 실패하면 창이 없고 기본 공장으로 넘어가지 않으며 이 호출이 연 문서를
// 닫는다.
TEST(AssetEditorHost_OpensInOrder) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;

    // 종류 open이 있는 에셋은 host가 열지 않는다.
    REQUIRE(bench.OpenKind(GeneratedType<EditableLinkAsset>::Id(), LinkHostId));
    CHECK(bench.linkOpens.calls == 1 && host.Count() == 0);

    // 등록 편집기다(편집기 창 크기, 공장 재료).
    REQUIRE(bench.OpenKind(GeneratedType<EditableGraphAsset>::Id(), GraphHostId));
    CHECK(host.Count() == 1);
    CHECK(host.FindEditorName(FixedId(GraphHostId)) == GraphEditorName);
    CHECK(bench.editorLog.calls == 1 && bench.detailsLog.calls == 0);
    CHECK(bench.editorLog.mainMenu.View() == GraphMainMenu);
    CHECK(bench.editorLog.toolBar.View() == GraphToolBar);
    REQUIRE(bench.editorLog.window != nullptr);
    CHECK(bench.editorLog.window->Asset() == FixedId(GraphHostId));
    CHECK(bench.editorLog.hadGraphs && bench.editorLog.hadBindings);
    CHECK(bench.windowLog.width == GraphEditorWidth && bench.windowLog.height == GraphEditorHeight);

    // 등록이 없는 타입은 기본 공장이다.
    REQUIRE(bench.OpenKind(GeneratedType<asset_fixture::EditableAsset>::Id(), PlainHostId));
    CHECK(host.Count() == 2);
    CHECK(host.FindEditorName(FixedId(PlainHostId)) == editor::GenericAssetEditorName);
    CHECK(bench.detailsLog.calls == 1);
    ui::UiWindow* const primary = bench.windows.Primary();
    REQUIRE(primary != nullptr);
    const Vec2 common = editor::EditorWindowSize(primary->NativeWindow());
    CHECK(bench.windowLog.width == static_cast<uint32>(common.x) &&
          bench.windowLog.height == static_cast<uint32>(common.y));

    // 공장 실패: 창 없음, 기본 공장으로 넘어가지 않음, 문서 닫음.
    REQUIRE(host.Close(FixedId(GraphHostId)));
    REQUIRE(bench.windows.Step());
    CHECK(host.Count() == 1);
    bench.editorLog.fail = ErrorCode::DependencyFailed;
    const int made = bench.windowLog.made;
    auto failed = bench.OpenKind(GeneratedType<EditableGraphAsset>::Id(), GraphHostId);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::DependencyFailed);
    CHECK(host.Count() == 1 && bench.windowLog.made == made && bench.detailsLog.calls == 1);
    CHECK(bench.editing->Editing().FindDocument(FixedId(GraphHostId)) == nullptr);
}

// 등록 편집기는 그 창의 재임포트를 받는다(MeshEditor 10.13절 1). 임포터가 없는 세션이라 꺼져 있고,
// 내용의 release까지 살아 있어 그 안에서 불러도 답한다(그 뒤에 host가 놓는다).
TEST(AssetEditorHost_GivesReimport) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    REQUIRE(host.Open(FixedId(GraphHostId)));
    REQUIRE(bench.editorLog.reimport != nullptr);
    CHECK(!bench.editorLog.reimport->CanReimport());
    REQUIRE(host.Close(FixedId(GraphHostId)));
    REQUIRE(bench.windows.Step());
    CHECK(bench.editorLog.releases == 1 && bench.editorLog.reimport == nullptr &&
          bench.editorLog.releasingReimport == ErrorCode::InvalidArgument);
}

// 등록 편집기는 자기 창으로 오류 창과 에디터 알림을 띄운다(MeshEditor 10.14절 5). 새 오류 창은 앞의
// 것을 닫고, 알림의 Show Log 링크는 청하고 셸이 열 수 있을 때만 있다.
TEST(AssetEditorHost_ShowsErrorsAndNotices) {
    HostBench bench;
    REQUIRE(bench.Start());
    Allocator& allocator = bench.env.allocator;
    REQUIRE(bench.host->Open(FixedId(GraphHostId)));
    REQUIRE(bench.windows.Step());
    AssetEditorWindow* window = bench.editorLog.window;
    REQUIRE(window != nullptr);
    bench.windows.SetWindowFactory(ui::UiWindowSet::WindowFactory::CreateLambda(
        [&allocator](
            const platform::WindowDesc& desc) noexcept -> Result<UniquePtr<platform::Window>> {
            auto made = UniquePtr<HostFakeWindow>::TryMake(allocator, allocator, desc.width,
                                                           desc.height, desc.frame);
            if (!made) {
                return Result<UniquePtr<platform::Window>>::Failure(made.Error());
            }

            return Result<UniquePtr<platform::Window>>::Success(
                UniquePtr<platform::Window>(Move(made.Value())));
        }));
    const auto shows = [&](StringView message) noexcept {
        ui::UiWindow* modal = bench.windows.ActiveModalWindow();
        Array<String> texts(allocator);
        return modal != nullptr && modal->App().GetRoot() &&
               HostLabelTexts(*modal->App().GetRoot(), allocator, texts) &&
               HostTextsHave(texts, message);
    };
    window->ShowError(Invariant("Import"), Invariant("The first file is broken."));
    CHECK(shows("The first file is broken."));
    window->ShowError(Invariant("Import"), Invariant("The second file is broken."));
    CHECK(shows("The second file is broken.") && !shows("The first file is broken."));

    // 알림 목록이 없으면 아무 일도 없다.
    const auto notify = [&](Text&& text) noexcept {
        ui::NotificationInfo notice(allocator);
        notice.text = Move(text);
        window->Notify(Move(notice), true);
    };
    notify(Invariant("Nowhere"));
    auto shaper =
        SharedPtr<shell_notification_test::NotificationTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto list = SharedPtr<ui::NotificationList>::TryMake(
        allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()), ui::Platform{});
    // 알림 목록은 앱에 붙어 있어야 알림을 받는다.
    auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    REQUIRE(list && root && root.Value()->TryAddSlot(list.Value(), 0));
    ui::ManualClock clock;
    ui::Application app(allocator);
    app.SetClock(clock.Function());
    app.SetRoot(root.Value());
    app.SetNotificationList(list.Value());
    app.BeginFrame();
    REQUIRE(app.UpdatePaintCache(ui::Geometry::Root({800, 600}, {}), 1));
    bench.notifications.Attach(list.Value(), {});
    bench.editing->SetNotifications(&bench.notifications);
    notify(Invariant("Imported"));
    REQUIRE(list.Value()->Count() == 1);
    CHECK(shell_notification_test::NoticeText(*list.Value(), 0) == "Imported");
    bench.editing->SetNotifications(nullptr);
    bench.notifications.Detach();
}

// 같은 에셋을 다시 열면 같은 창이다. 패키지가 dirty가 되면 Tick이 제목 끝에 "*"를 단다.
TEST(AssetEditorHost_ReopenAndTitle) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    REQUIRE(host.Open(FixedId(PlainHostId)));
    ui::UiWindow* window = host.FindWindow(FixedId(PlainHostId));
    REQUIRE(window != nullptr);
    CHECK(host.FindTitle(FixedId(PlainHostId)) == PlainHostName);
    REQUIRE(host.Open(FixedId(PlainHostId)));
    CHECK(host.Count() == 1 && host.FindWindow(FixedId(PlainHostId)) == window);
    CHECK(bench.detailsLog.calls == 1);

    REQUIRE(bench.scene.session.Packages().MarkDirty(FixedId(PlainHostId)));
    host.Tick();
    CHECK(host.FindTitle(FixedId(PlainHostId)) == "Plain*");
}

// 메뉴(세부 5·6): 편집기 막대가 공통 막대를 부모로 두고 하위 메뉴 여섯이 자기 하위 메뉴를
// 가리킨다. 공통 항목(Save·Undo·Redo·Find in Asset Browser)이 물려지고, Window는 주 창 Window를
// 물려받는다. 창 메뉴 막대는 여섯 메뉴이고 채우기 문맥에 창 메뉴 문맥과 공장 명령 목록이 있다.
TEST(AssetEditorHost_MenusAndParents) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    REQUIRE(host.Open(FixedId(GraphHostId)));
    REQUIRE(host.Open(FixedId(PlainHostId)));
    CHECK(host.EditorMenuCount() == 2);
    CHECK(host.FindMainMenu(FixedId(GraphHostId)) == GraphMainMenu);
    CHECK(host.FindMainMenu(FixedId(PlainHostId)) == GenericMainMenu);
    CHECK(bench.menus.IsRegistered(editor::AssetEditorMainMenuName));
    CHECK(bench.menus.IsRegistered(GraphMainMenu));
    CHECK(bench.menus.IsRegistered(GenericMainMenu));

    // 편집기 막대 항목은 자기 하위 메뉴를 가리킨다(같은 이름이 부모 항목을 대신한다).
    CHECK(bench.OutlineHas(GraphMainMenu, editor::AssetEditorFileEntry, MenuEntryKind::SubMenu,
                           "AssetEditor.GraphProbe.MainMenu.File"));
    CHECK(bench.OutlineHas(GraphMainMenu, editor::AssetEditorHelpEntry, MenuEntryKind::SubMenu,
                           "AssetEditor.GraphProbe.MainMenu.Help"));
    CHECK(bench.OutlineHas("AssetEditor.GraphProbe.MainMenu.File", "Save", MenuEntryKind::Command));
    CHECK(bench.OutlineHas("AssetEditor.GraphProbe.MainMenu.File", "SaveAll",
                           MenuEntryKind::Command));
    CHECK(bench.OutlineHas("AssetEditor.GraphProbe.MainMenu.File", "ChooseFilesToSave",
                           MenuEntryKind::Command));
    CHECK(bench.OutlineHas("AssetEditor.GraphProbe.MainMenu.Window", "HostPanel",
                           MenuEntryKind::Action));
    CHECK(bench.OutlineHas("AssetEditor.GenericAssetEditor.MainMenu.File", "Save",
                           MenuEntryKind::Command));

    // 창 메뉴 막대와 채우기 문맥이다.
    editor::ShellMenuBar* bar = host.FindMenuBar(FixedId(GraphHostId));
    REQUIRE(bar != nullptr && bar->Current() != nullptr);
    CHECK(bar->Current()->MenuCount() == AssetEditorBarMenus);
    const AssetEditorMenuContext* context = bar->FillContext().Find<AssetEditorMenuContext>();
    REQUIRE(context != nullptr);
    CHECK(context->asset == FixedId(GraphHostId));
    CHECK(context->window == bench.editorLog.window);
    auto editorCommands = bench.editorLog.commands.Lock();
    REQUIRE(editorCommands);
    CHECK(context->commands == editorCommands.Get());
    CHECK(bar->FillContext().FindCommands(HostProbeCommand) == editorCommands.Get());
    CHECK(bar->FillContext().FindCommands(editor::AssetEditorSaveCommand) != nullptr);
    CHECK(bar->FillContext().FindCommands(editor::GenericUndoCommand) != nullptr);

    // 공장 명령 목록은 창에 붙는다(실행된다).
    CHECK(editorCommands->Execute(HostProbeCommand) && bench.editorLog.probes == 1);
}

// Find in Asset Browser(세부 8 — 26장 26.5절 7): 명령 글 "Browse to Asset"·Ctrl+B, 창 목록 실행과
// 단축키가 주 찾아가기로 그 에셋을 보인다.
TEST(AssetEditorHost_FindInAssetBrowser) {
    HostBench bench;
    REQUIRE(bench.Start());
    const ui::CommandInfo* info =
        bench.sets.AssetEditor().Find(editor::AssetEditorFindInAssetBrowserCommand);
    REQUIRE(info != nullptr);
    CHECK(info->label.SourcePattern() == "Browse to Asset");
    CHECK(info->defaults.primary == editor::FindInAssetBrowserChord);

    ShellAssetEditors& host = *bench.host;
    REQUIRE(host.Open(FixedId(PlainHostId)));
    editor::ShellMenuBar* bar = host.FindMenuBar(FixedId(PlainHostId));
    REQUIRE(bar != nullptr);
    const ui::CommandList* list =
        bar->FillContext().FindCommands(editor::AssetEditorFindInAssetBrowserCommand);
    REQUIRE(list != nullptr);
    CHECK(list->IsEnabled(editor::AssetEditorFindInAssetBrowserCommand));
    CHECK(list->Execute(editor::AssetEditorFindInAssetBrowserCommand));
    REQUIRE(bench.provider.shown.Size() == 1);
    CHECK(bench.provider.shown[0] == FixedId(PlainHostId));
    CHECK(list->Process(editor::FindInAssetBrowserChord, false));
    CHECK(bench.provider.shown.Size() == 2);

    // 등록부 채우기(세부 7): 메뉴 글은 항목 label("Find in Asset Browser...")이고 단축키는 명령
    // 그대로다.
    ui::UiWindow* window = host.FindWindow(FixedId(PlainHostId));
    REQUIRE(window != nullptr);
    Allocator* labels = &bench.env.allocator;
    SharedPtr<ui::TextShaper> labelShaper = bench.shaper;
    auto menuContext = SharedPtr<ui::MenuContext>::TryMake(
        bench.env.allocator, bench.env.allocator, window->App(),
        ui::MenuLabelFactory::CreateLambda(
            [labels, labelShaper](const Text& text, const ui::FontStyle& style) noexcept {
                return ui::MakeStyledLabel(*labels, labelShaper, text, style);
            }));
    REQUIRE(menuContext);
    ui::MenuBuilder builder(menuContext.Value(), nullptr);
    REQUIRE(bench.menus.Fill("AssetEditor.GenericAssetEditor.MainMenu.Asset", builder,
                             bar->FillContext()));
    auto panel = builder.MakePanel();
    REQUIRE(panel && panel.Value()->ChildCount() == 1);
    auto* row = ui::ElementCast<ui::MenuRow>(panel.Value()->ChildAt(0));
    REQUIRE(row != nullptr && row->ChildCount() == 2);
    CHECK(ui::StaticElementCast<ui::TextLabel>(row->ChildAt(0))->GetText() ==
          "Find in Asset Browser...");
    CHECK(ui::StaticElementCast<ui::TextLabel>(row->ChildAt(1))->GetText() == "CTRL+B");
    row->Invoke();
    CHECK(bench.provider.shown.Size() == 3);

    // 창이 닫히는 중이면 꺼진다.
    REQUIRE(host.Close(FixedId(PlainHostId)));
    CHECK(!list->IsEnabled(editor::AssetEditorFindInAssetBrowserCommand));
}

// Ctrl+W는 에셋 창을 창의 닫기 단추와 같은 길로 닫는다(UE FTabCommands::CloseMajorTab). 명령을
// 처리하는 동안에는 창이 남아 있다.
TEST(AssetEditorHost_CloseCommand) {
    HostBench bench;
    REQUIRE(bench.Start());
    const ui::CommandInfo* info = bench.sets.AssetEditor().Find(editor::AssetEditorCloseCommand);
    REQUIRE(info != nullptr);
    CHECK(info->defaults.primary == editor::CloseAssetChord);
    ShellAssetEditors& host = *bench.host;
    REQUIRE(host.Open(FixedId(PlainHostId)));
    editor::ShellMenuBar* bar = host.FindMenuBar(FixedId(PlainHostId));
    REQUIRE(bar != nullptr);
    const ui::CommandList* list = bar->FillContext().FindCommands(editor::AssetEditorCloseCommand);
    REQUIRE(list != nullptr);
    CHECK(list->Process(editor::CloseAssetChord, false));
    REQUIRE(host.FindWindow(FixedId(PlainHostId)) != nullptr);
    CHECK(host.ShouldCloseWindow(*host.FindWindow(FixedId(PlainHostId))));
}

// 편집기 등록을 놓으면(세부 2): 그 창의 내용을 놓고 문서를 닫고 다음 Step에 창이 닫힌다. 패키지는
// dirty로 남는다. 창이 다 빠진 뒤 Tick이 편집기 메뉴를 놓는다. 창을 먼저 닫고 등록을 놓아도 패키지
// dirty는 그대로다.
TEST(AssetEditorHost_ReleasingEditorClosesWindows) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    REQUIRE(host.Open(FixedId(GraphHostId)));
    REQUIRE(host.Open(FixedId(PlainHostId)));
    EditorPackageSet& set = bench.scene.session.Packages();
    REQUIRE(set.MarkDirty(FixedId(GraphHostId)));

    bench.editorToken.Reset();
    CHECK(bench.editorLog.releases == 1);
    CHECK(host.FindWindow(FixedId(GraphHostId)) == nullptr);
    CHECK(bench.editing->Editing().FindDocument(FixedId(GraphHostId)) == nullptr);
    CHECK(host.FindWindow(FixedId(PlainHostId)) != nullptr);
    // 창이 아직 있으면 Tick이 편집기 메뉴를 놓지 않는다(열린 막대가 사라진 메뉴로 짓지 않게).
    host.Tick();
    CHECK(bench.menus.IsRegistered(GraphMainMenu));
    CHECK(host.EditorMenuCount() == 2);
    REQUIRE(bench.windows.Step());
    CHECK(host.Count() == 1);
    CHECK(set.Find(FixedId(GraphHostId)) != nullptr && set.Find(FixedId(GraphHostId))->dirty);
    host.Tick();
    CHECK(host.EditorMenuCount() == 1);
    CHECK(!bench.menus.IsRegistered(GraphMainMenu));
    CHECK(bench.menus.IsRegistered(GenericMainMenu));

    // 창을 먼저 닫고 등록을 놓는다.
    REQUIRE(bench.RegisterGraphEditor());
    REQUIRE(host.Open(FixedId(GraphHostId)));
    CHECK(host.FindEditorName(FixedId(GraphHostId)) == GraphEditorName);
    REQUIRE(host.Close(FixedId(GraphHostId)));
    REQUIRE(bench.windows.Step());
    CHECK(bench.editorLog.releases == 2);
    bench.editorToken.Reset();
    CHECK(bench.editorLog.releases == 2);
    host.Tick();
    CHECK(set.Find(FixedId(GraphHostId))->dirty);
    CHECK(!bench.menus.IsRegistered(GraphMainMenu));
}

// 닫기 경로(MaterialEditor 5.6절): 창을 닫으면 문서를 닫기 전에 그 문서의 열린 그래프 bracket이
// 취소된다.
TEST(AssetEditorHost_CloseCancelsGraphInteraction) {
    HostBench bench;
    bench.editorLog.beginInteraction = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    REQUIRE(host.Open(FixedId(GraphHostId)));
    REQUIRE(bench.editorLog.interactionBegun);
    REQUIRE(bench.editing->GraphCommandsOf() != nullptr);
    CHECK(bench.editing->GraphCommandsOf()->InteractionOpen());

    REQUIRE(host.Close(FixedId(GraphHostId)));
    REQUIRE(bench.windows.Step());
    CHECK(host.Count() == 0);
    CHECK(!bench.editing->GraphCommandsOf()->InteractionOpen());
    CHECK(bench.editing->Editing().FindDocument(FixedId(GraphHostId)) == nullptr);
}

// 기본 공장 창(세부 3): 세부 공장 내용이고 창 명령 목록·독 영역이 없으며 480×640이다. 세부 공장
// 등록을 놓으면 그 창만 닫힌다.
TEST(AssetEditorHost_GenericEditorWindow) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    REQUIRE(host.Open(FixedId(PlainHostId)));
    REQUIRE(host.Open(FixedId(GraphHostId)));
    CHECK(host.FindContent(FixedId(PlainHostId)) != nullptr);
    editor::ShellMenuBar* bar = host.FindMenuBar(FixedId(PlainHostId));
    REQUIRE(bar != nullptr);
    const AssetEditorMenuContext* context = bar->FillContext().Find<AssetEditorMenuContext>();
    REQUIRE(context != nullptr);
    CHECK(context->commands == nullptr && context->docks == nullptr);

    bench.detailsToken.Reset();
    CHECK(bench.detailsLog.releases == 1);
    CHECK(host.FindWindow(FixedId(PlainHostId)) == nullptr);
    CHECK(host.FindWindow(FixedId(GraphHostId)) != nullptr);
    REQUIRE(bench.windows.Step());
    CHECK(host.Count() == 1);
}

// 툴바(ME1b2b 세부 1·3): 공통 툴바 CommonActions는 Save·Browse이고(편집기 묶음 앞 구분선은 묶음
// 구분선) 편집기 툴바가 부모로 물려받는다. 창 툴바는 그 순서로 지어지고 Browse 글은 바꾼 글, 명령은
// 창 목록에서 실행된다. 편집기 툴바에 항목을 더하면 다음 프레임에 다시 짓는다.
TEST(AssetEditorHost_ToolBarCommonActions) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    CHECK(bench.OutlineHas(editor::AssetEditorDefaultToolBarName, "Save", MenuEntryKind::Command));
    CHECK(
        bench.OutlineHas(editor::AssetEditorDefaultToolBarName, "Browse", MenuEntryKind::Command));
    REQUIRE(host.Open(FixedId(GraphHostId)));
    CHECK(bench.OutlineHas(GraphToolBar, "Save", MenuEntryKind::Command));
    CHECK(bench.OutlineHas(GraphToolBar, "Browse", MenuEntryKind::Command));

    editor::ShellMenuToolBar* toolBar = host.FindToolBar(FixedId(GraphHostId));
    REQUIRE(toolBar != nullptr && toolBar->Current() != nullptr);
    const ui::ToolBar& row = *toolBar->Current();
    REQUIRE(row.BlockCount() == AssetEditorToolBarBlocks);
    CHECK(row.BlockAt(0)->command == editor::AssetEditorSaveCommand);
    CHECK(row.BlockAt(0)->icon == ui::icons::Save);
    CHECK(row.BlockAt(1)->command == editor::AssetEditorFindInAssetBrowserCommand);
    CHECK(row.BlockAt(1)->label.SourcePattern() == "Browse");
    CHECK(row.BlockAt(1)->icon == ui::icons::BrowseContent);
    CHECK(toolBar->FillContext().Find<AssetEditorMenuContext>() != nullptr);
    row.BlockAt(1)->execute.Execute();
    REQUIRE(bench.provider.shown.Size() == 1);
    CHECK(bench.provider.shown[0] == FixedId(GraphHostId));

    // 편집기 묶음은 공통 묶음 뒤에 구분선 하나를 두고 온다(다음 프레임 다시 짓기).
    auto owner = bench.menus.CreateOwner("HostEditorModule");
    REQUIRE(owner);
    REQUIRE(bench.menus.AddEntry(owner.Value(), GraphToolBar, "HostEditorActions",
                                 {.kind = MenuEntryKind::Command,
                                  .name = "Probe",
                                  .label = Invariant("Probe"),
                                  .action = {.icon = ui::icons::Save},
                                  .command = HostProbeCommand}));
    CHECK(toolBar->IsRebuildPending());
    REQUIRE(bench.windows.Step());
    REQUIRE(toolBar->Current() != nullptr);
    CHECK(!toolBar->IsRebuildPending());
    const ui::ToolBar& rebuilt = *toolBar->Current();
    REQUIRE(rebuilt.BlockCount() == AssetEditorToolBarBlocks + 2);
    CHECK(rebuilt.BlockAt(AssetEditorToolBarBlocks)->kind == ui::ToolBarBlockKind::Separator);
    CHECK(rebuilt.BlockAt(AssetEditorToolBarBlocks + 1)->command == HostProbeCommand);
    owner.Value().Reset();
}

// 내용 안 요소 목록(MaterialEditor 5.8절 ME1c2 세부 4): 메뉴 막대·툴바 채우기 문맥에는 달려 명령
// 항목이 찾고, 창 Application에는 달지 않는다(같은 목록을 더하면 성공한다 — 이미 있으면
// AlreadyExists). 그래서 그 단축키는 창 키 처리로 실행되지 않는다.
TEST(AssetEditorHost_ElementCommands) {
    HostBench bench;
    REQUIRE(bench.Start());
    bench.editorLog.withElementCommands = true;
    ShellAssetEditors& host = *bench.host;
    REQUIRE(host.Open(FixedId(GraphHostId)));
    auto element = bench.editorLog.elementCommands.Lock();
    REQUIRE(element);

    editor::ShellMenuBar* bar = host.FindMenuBar(FixedId(GraphHostId));
    editor::ShellMenuToolBar* toolBar = host.FindToolBar(FixedId(GraphHostId));
    REQUIRE(bar != nullptr && toolBar != nullptr);
    CHECK(bar->FillContext().FindCommands(HostElementCommand) == element.Get());
    CHECK(toolBar->FillContext().FindCommands(HostElementCommand) == element.Get());
    // 창 목록(공장 commands)은 그대로 찾는다.
    CHECK(toolBar->FillContext().FindCommands(HostProbeCommand) != nullptr);

    // 창에 그 단축키(F8)를 보내도 실행되지 않는다. 같은 목록을 창에 달면 같은 키가 실행하므로(대조)
    // 키 경로가 아니라 목록을 달지 않은 것이 막는다.
    ui::UiWindow* window = host.FindWindow(FixedId(GraphHostId));
    REQUIRE(window != nullptr);
    ui::Application& app = window->App();
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(HostElementChord.key)));
    CHECK(bench.editorLog.elementRuns == 0);
    REQUIRE(app.AddWindowCommands(element));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(HostElementChord.key)));
    CHECK(bench.editorLog.elementRuns == 1);
    app.RemoveWindowCommands(*element);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(HostElementChord.key)));
    CHECK(bench.editorLog.elementRuns == 1);
}

// 창마다 서랍(ME1b3a 세부 2·3·4): 창 서랍 줄에 확장 서랍(Content Drawer)과 Output Log가 상태 글
// 앞에 있고, 그 창의 Ctrl+Space·Alt+~가 그 창 서랍만 연다. 에셋 창은 찾아가기 대체를 바꾸지 않는다.
// 창을 닫으면 확장 서랍 자리가 빠지고 서랍 내용을 놓으며, 확장을 풀면 남은 창 서랍에서도 빠진다.
TEST(AssetEditorHost_WindowDrawers) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    // 주 창 몫의 대체 보이기다(에셋 창이 바꾸지 않는다).
    int fallbacks = 0;
    int* counted = &fallbacks;
    bench.browsing.SetFallbackRevealer(
        editor::ShellAssetBrowsing::FallbackRevealer::CreateLambda([counted]() noexcept {
            ++*counted;
            return Result<void>::Failure(ErrorCode::NotFound);
        }));
    CHECK(bench.extensions.DrawerHostCount() == 0);
    REQUIRE(host.Open(FixedId(GraphHostId)));
    HostFakeWindow* graphWindow = bench.windowLog.last;
    REQUIRE(host.Open(FixedId(PlainHostId)));
    editor::ShellDrawers* graph = host.FindDrawers(FixedId(GraphHostId));
    editor::ShellDrawers* plain = host.FindDrawers(FixedId(PlainHostId));
    REQUIRE(graphWindow != nullptr && graph != nullptr && plain != nullptr);
    CHECK(graph->Bar().DrawerCount() == 2 && plain->Bar().DrawerCount() == 2);
    CHECK(graph->Bar().FindButton(HostContentDrawerId) != nullptr);
    CHECK(graph->Bar().FindButton(editor::OutputLogDrawerId) != nullptr);
    CHECK(graph->AssetsDrawer() == HostContentDrawerId);
    CHECK(bench.extensions.DrawerHostCount() == 2);

    // 상태 표시줄 서랍 줄은 상태 글 앞이다(배치 뒤 왼쪽 끝을 비교한다).
    const editor::ShellStatusBar* status = host.FindStatusBar(FixedId(GraphHostId));
    REQUIRE(status != nullptr && status->statusText != nullptr);
    CHECK(graph->Bar().IsWithin(*status->root));
    REQUIRE(bench.windows.Step());
    auto barBounds = graph->Bar().GetGeometry().WindowBounds();
    auto textBounds = status->statusText->GetGeometry().WindowBounds();
    REQUIRE(barBounds && textBounds);
    CHECK(barBounds.Value().max.x <= textBounds.Value().min.x);

    // 그 창 단축키가 그 창 서랍만 연다(Ctrl+Space Content Drawer, Alt+~ Output Log).
    graphWindow->focused = true;
    REQUIRE(graphWindow->PressChord(input::Key::LeftControl, input::Key::Space));
    REQUIRE(bench.windows.Step());
    CHECK(graphWindow->pushed);
    CHECK(graph->Bar().IsOpen(HostContentDrawerId));
    CHECK(plain->Bar().OpenedId().IsEmpty());
    CHECK(bench.panelLog.made == 1);
    REQUIRE(graphWindow->PressChord(input::Key::LeftAlt, input::Key::Grave));
    REQUIRE(bench.windows.Step());
    CHECK(graph->Bar().IsOpen(editor::OutputLogDrawerId));
    CHECK(plain->Bar().OpenedId().IsEmpty());
    CHECK(bench.panelLog.made == 2);

    // 창을 닫으면 그 자리가 빠지고 서랍 내용을 놓는다(확장을 풀어도 닫힌 창 자리를 부르지 않는다).
    WeakPtr<ui::Element> content(graph->PanelContent(HostContentDrawerId));
    REQUIRE(content.Lock());
    REQUIRE(host.Close(FixedId(GraphHostId)));
    REQUIRE(bench.windows.Step());
    CHECK(host.FindDrawers(FixedId(GraphHostId)) == nullptr);
    CHECK(bench.extensions.DrawerHostCount() == 1);
    CHECK(!content.Lock());
    bench.drawerToken.Reset();
    CHECK(plain->Bar().DrawerCount() == 1);
    CHECK(plain->AssetsDrawer().IsEmpty());

    // 찾아가기 대체는 주 창 것 그대로다(브라우저가 없으면 그것을 부른다).
    REQUIRE(host.Close(FixedId(PlainHostId)));
    REQUIRE(bench.windows.Step());
    bench.browsing.RemoveProvider(bench.provider);
    CHECK(!bench.browsing.ShowAsset(FixedId(PlainHostId)));
    CHECK(fallbacks == 1);
    bench.browsing.SetFallbackRevealer({});
}

// 서랍 재료(ME1b3a 세부 5): 패널 등록부·MainFrame 셋이 둘 다 없으면 서랍 줄 없이 열고(자리도 붙지
// 않는다), 하나만 있으면 Attach가 InvalidArgument다.
TEST(AssetEditorHost_WindowWithoutDrawers) {
    HostBench bench;
    bench.drawerServices = false;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    REQUIRE(host.Open(FixedId(PlainHostId)));
    CHECK(host.FindDrawers(FixedId(PlainHostId)) == nullptr);
    CHECK(bench.extensions.DrawerHostCount() == 0);
    const editor::ShellStatusBar* status = host.FindStatusBar(FixedId(PlainHostId));
    CHECK(status != nullptr && status->statusText != nullptr);

    ShellAssetEditors other(bench.env.allocator, *bench.editing, bench.extensions, bench.menus,
                            bench.makeLabel, bench.sets.Generic(), bench.sets.AssetEditor(),
                            bench.commands.Bindings(), bench.shaper, &bench.browsing, true);
    ui::UiWindow* primary = bench.windows.Primary();
    REQUIRE(primary != nullptr);
    CHECK(HostErrorOf(other.Attach(bench.windows, *primary, {}, bench.kinds,
                                   {.resources = bench.resources.Get(),
                                    .panels = bench.panels.Get()})) == ErrorCode::InvalidArgument);
}

// 셸 끝 순서(ME1b3a 세부 1·4): 확장 Detach가 host Detach보다 먼저다 — 창 서랍에서 확장 서랍이
// 빠지고 자리 목록이 비며, 그 뒤 host Detach가 창을 닫는다.
TEST(AssetEditorHost_ExtensionsDetachFirst) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    REQUIRE(host.Open(FixedId(GraphHostId)));
    editor::ShellDrawers* drawers = host.FindDrawers(FixedId(GraphHostId));
    REQUIRE(drawers != nullptr && drawers->Bar().DrawerCount() == 2);
    bench.extensions.Detach();
    CHECK(drawers->Bar().DrawerCount() == 1 && drawers->AssetsDrawer().IsEmpty());
    CHECK(bench.extensions.DrawerHostCount() == 0);
    host.Detach();
    CHECK(host.Count() == 0);
}

// Window 탭 목록(ME1b3 세부 7·8): 등록 편집기 창 Window 메뉴 맨 앞 묶음은 머리글이 표시 이름이고
// listed 탭만 항목이다. 닫은 탭은 그 항목으로 다시 열린다. 기본 공장 창은 탭 묶음이 없다.
// 공통 메뉴의 글(RocksStrata 33.16절): 묶음 머리글은 UE와 같고, 재임포트할 수 없는 에셋에는
// Reimport가 없다. 주 창 명령은 주 창 목록이 부른다.
TEST(AssetEditorHost_CommonMenus) {
    HostBench bench;
    REQUIRE(bench.Start());
    REQUIRE(bench.host->Open(FixedId(GraphHostId)));
    ui::UiWindow* window = bench.host->FindWindow(FixedId(GraphHostId));
    editor::ShellMenuBar* bar = bench.host->FindMenuBar(FixedId(GraphHostId));
    REQUIRE(window != nullptr && bar != nullptr);
    const auto shows = [&](StringView menu, Array<String>& texts) noexcept {
        auto panel = bench.FillMenu(*window, menu, bar->FillContext());
        return panel && HostLabelTexts(*panel.Value(), bench.env.allocator, texts);
    };
    Array<String> file(bench.env.allocator);
    REQUIRE(shows("AssetEditor.GraphProbe.MainMenu.File", file));
    CHECK(HostTextsHave(file, "SAVE") && HostTextsHave(file, "Save") &&
          HostTextsHave(file, "Save All") && HostTextsHave(file, "Choose Files to Save..."));
    Array<String> edit(bench.env.allocator);
    REQUIRE(shows("AssetEditor.GraphProbe.MainMenu.Edit", edit));
    CHECK(HostTextsHave(edit, "HISTORY") && HostTextsHave(edit, "Undo") &&
          HostTextsHave(edit, "Redo"));
    Array<String> asset(bench.env.allocator);
    REQUIRE(shows("AssetEditor.GraphProbe.MainMenu.Asset", asset));
    CHECK(HostTextsHave(asset, "ACTIONS") && HostTextsHave(asset, "Find in Asset Browser..."));
    for (const String& text : asset) {
        CHECK(!text.View().StartsWith("Reimport"));
    }

    const ui::CommandList* shared =
        bar->FillContext().FindCommands(editor::MainFrameSaveAllCommand);
    REQUIRE(shared != nullptr);
    // 주 창 목록에 없는 명령은 꺼져 있다.
    CHECK(!shared->IsEnabled(editor::MainFrameChooseFilesToSaveCommand));
    CHECK(shared->IsEnabled(editor::MainFrameSaveAllCommand));
    CHECK(shared->Execute(editor::MainFrameSaveAllCommand) && bench.savedAll == 1);
}

TEST(AssetEditorHost_WindowTabs) {
    HostBench bench;
    bench.editorLog.withDocks = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    REQUIRE(host.Open(FixedId(GraphHostId)));
    REQUIRE(host.Open(FixedId(PlainHostId)));
    ui::UiWindow* window = host.FindWindow(FixedId(GraphHostId));
    editor::ShellMenuBar* bar = host.FindMenuBar(FixedId(GraphHostId));
    auto docks = bench.editorLog.docks.Lock();
    REQUIRE(window != nullptr && bar != nullptr && docks);
    const AssetEditorMenuContext* context = bar->FillContext().Find<AssetEditorMenuContext>();
    REQUIRE(context != nullptr && context->displayName != nullptr);
    CHECK(context->displayName->SourcePattern() == "Graph Probe Editor");

    auto panel =
        bench.FillMenu(*window, "AssetEditor.GraphProbe.MainMenu.Window", bar->FillContext());
    REQUIRE(panel);
    Array<String> texts(bench.env.allocator);
    REQUIRE(HostLabelTexts(*panel.Value(), bench.env.allocator, texts));
    REQUIRE(texts.Size() >= 3);
    // 탭 묶음이 맨 앞이고 그 뒤에 주 창 Window 항목이 온다.
    // 묶음 머리글은 대문자로 보인다(MenuBuilder 머리글 ToUpper — 셰이핑한 글).
    CHECK(texts[0].View() == "GRAPH PROBE EDITOR");
    CHECK(texts[1].View() == "Probe A" && texts[2].View() == "Probe B");
    CHECK(!HostTextsHave(texts, "Probe Hidden"));
    CHECK(HostTextsHave(texts, "Host Panel"));

    // 닫은 탭을 항목으로 다시 연다.
    REQUIRE(docks->CloseTab(HostTabB));
    REQUIRE(!docks->IsOpen(HostTabB));
    ui::MenuRow* reopen = nullptr;
    for (usize at = 0; at < panel.Value()->ChildCount(); ++at) {
        auto* row = ui::ElementCast<ui::MenuRow>(panel.Value()->ChildAt(at));
        auto* label = row != nullptr && row->ChildCount() > 0
                          ? ui::ElementCast<ui::TextLabel>(row->ChildAt(0))
                          : nullptr;
        if (label != nullptr && label->GetText() == "Probe B") {
            reopen = row;
        }
    }

    REQUIRE(reopen != nullptr);
    reopen->Invoke();
    CHECK(docks->IsOpen(HostTabB));

    // 기본 공장 창은 탭 묶음이 없다.
    ui::UiWindow* plainWindow = host.FindWindow(FixedId(PlainHostId));
    editor::ShellMenuBar* plainBar = host.FindMenuBar(FixedId(PlainHostId));
    REQUIRE(plainWindow != nullptr && plainBar != nullptr);
    const AssetEditorMenuContext* plainContext =
        plainBar->FillContext().Find<AssetEditorMenuContext>();
    REQUIRE(plainContext != nullptr);
    CHECK(plainContext->displayName == nullptr && plainContext->docks == nullptr);
    auto plainPanel = bench.FillMenu(*plainWindow, "AssetEditor.GenericAssetEditor.MainMenu.Window",
                                     plainBar->FillContext());
    REQUIRE(plainPanel);
    Array<String> plainTexts(bench.env.allocator);
    REQUIRE(HostLabelTexts(*plainPanel.Value(), bench.env.allocator, plainTexts));
    CHECK(!HostTextsHave(plainTexts, "Probe A"));
    REQUIRE(!plainTexts.IsEmpty());
    CHECK(plainTexts[0].View() == "Host Panel");
}

namespace {

// 창의 닫기 단추를 누르고 한 번 돈다.
bool HostPressClose(HostBench& bench, AssetId id) noexcept {
    ui::UiWindow* window = bench.host->FindWindow(id);
    if (window == nullptr) {
        return false;
    }

    static_cast<HostFakeWindow&>(window->NativeWindow()).closeRequested = true;
    return static_cast<bool>(bench.windows.Step());
}

// 열린 물음에 답한다(물음이 없으면 거짓).
bool HostAnswer(HostEditorLog& log, bool close) noexcept {
    if (!log.reply.IsBound()) {
        return false;
    }

    AssetEditorCloseReply reply = Move(log.reply);
    reply.Execute(close);
    return true;
}

// graph 창의 목록에 없는 탭을 새 창에 띄우고 그 창을 돌려준다(실패하면 null).
ui::UiWindow* HostFloatTab(HostBench& bench) noexcept {
    ui::UiWindow* window = bench.host->FindWindow(FixedId(GraphHostId));
    auto docks = bench.editorLog.docks.Lock();
    if (window == nullptr || !docks || !docks->InvokeTab(HostTabHidden) ||
        docks->IsOpen(HostTabHidden)) {
        return nullptr;
    }

    return bench.docks.FloatingWindow(*window, 0);
}

} // namespace

// 띄운 탭 창(MeshEditor 12.3절 3·4): 저장과 편집기 명령의 단축키가 그 에셋에 듣고, Window 메뉴는
// 띄운 탭도 원래 순서로 보이며 고르면 그 창을 앞으로 낸다.
TEST(AssetEditorHost_FloatingTabCommands) {
    HostBench bench;
    bench.editorLog.withDocks = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    const AssetId graph = FixedId(GraphHostId);
    REQUIRE(host.Open(graph));
    ui::UiWindow* floating = HostFloatTab(bench);
    REQUIRE(floating != nullptr);
    CHECK(bench.floatLog.made == 1 && bench.windowLog.made == 1);

    EditorPackageSet& packages = bench.scene.session.Packages();
    REQUIRE(packages.MarkDirty(graph));
    auto& native = static_cast<HostFakeWindow&>(floating->NativeWindow());
    native.focused = true;
    REQUIRE(native.PressChord(input::Key::LeftControl, input::Key::S));
    REQUIRE(bench.windows.Step());
    CHECK(native.pushed && !packages.Find(graph)->dirty);
    // 편집기 목록도 달려 있다(이미 단 목록이라 다시 달지 못한다).
    auto commands = bench.editorLog.commands.Lock();
    REQUIRE(commands);
    CHECK(floating->App().AddWindowCommands(commands).Error() == ErrorCode::AlreadyExists);

    // 메뉴를 처음 채우기 전에 A를 띄운다. 등록이 새 창으로 옮겨 가도 메뉴에서는 처음 순서다.
    ui::UiWindow* window = host.FindWindow(graph);
    auto docks = bench.editorLog.docks.Lock();
    editor::ShellMenuBar* bar = host.FindMenuBar(graph);
    REQUIRE(window != nullptr && docks && bar != nullptr);
    const auto menuTexts = [&](Array<String>& texts) noexcept {
        auto panel =
            bench.FillMenu(*window, "AssetEditor.GraphProbe.MainMenu.Window", bar->FillContext());
        return panel && HostLabelTexts(*panel.Value(), bench.env.allocator, texts);
    };
    ui::DockManager* area = bench.docks.FindTabArea(*window, HostTabHidden);
    REQUIRE(area != nullptr);
    REQUIRE(docks->TransferTabTo(HostTabA, *area, HostTabHidden, ui::DockSide::Center));
    Array<String> after(bench.env.allocator);
    REQUIRE(menuTexts(after) && after.Size() >= 3);
    CHECK(after[1].View() == "Probe A" && after[2].View() == "Probe B");
    const int raised = native.raised;
    REQUIRE(docks->InvokeTab(HostTabA));
    CHECK(docks->IsActiveInGroup(HostTabA) && native.raised == raised + 1);
}

// 닫기(MeshEditor 12.3절 2): 닫기 물음을 취소하면 띄운 창이 그대로이고, 닫으면 창과 함께 빠진다.
// 띄운 창에서 치던 칸도 묻기 전에 확정된다.
TEST(AssetEditorHost_FloatingTabCloseQuestion) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    log.withDocks = true;
    log.withCloseHooks = true;
    log.typing = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    const AssetId graph = FixedId(GraphHostId);
    REQUIRE(host.Open(graph));
    ui::UiWindow* floating = HostFloatTab(bench);
    REQUIRE(floating != nullptr && bench.windows.Step());
    REQUIRE(floating->App().SetFocus(0, log.field.Lock()));
    CHECK(!log.unapplied);

    REQUIRE(HostPressClose(bench, graph));
    CHECK(log.unapplied && log.asks == 1);
    REQUIRE(HostAnswer(log, false));
    REQUIRE(bench.windows.Step());
    ui::UiWindow* window = host.FindWindow(graph);
    REQUIRE(window != nullptr);
    CHECK(log.releases == 0 && bench.docks.FloatingWindowCount(*window) == 1);
    CHECK(bench.docks.IsTabOpen(*window, HostTabHidden));

    REQUIRE(HostPressClose(bench, graph));
    REQUIRE(HostAnswer(log, true));
    REQUIRE(bench.windows.Step());
    CHECK(host.Count() == 0 && log.releases == 1);
    CHECK(!log.field.Lock() && !log.docks.Lock());
    Array<ui::UiWindow*> left(bench.env.allocator);
    REQUIRE(bench.windows.CollectWindows(left));
    CHECK(left.Size() == 1);
}

// 띄운 탭이 있는 채 편집기 등록을 놓거나 셸이 끝나도 내용이 남지 않는다.
TEST(AssetEditorHost_FloatingTabRelease) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    log.withDocks = true;
    log.typing = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    REQUIRE(host.Open(FixedId(GraphHostId)));
    REQUIRE(HostFloatTab(bench) != nullptr && bench.windows.Step());
    bench.editorToken.Reset();
    REQUIRE(bench.windows.Step());
    host.Tick();
    CHECK(host.Count() == 0 && log.releases == 1 && !log.field.Lock());

    REQUIRE(bench.RegisterGraphEditor());
    REQUIRE(host.Open(FixedId(GraphHostId)));
    REQUIRE(HostFloatTab(bench) != nullptr && bench.windows.Step());
    host.Detach();
    CHECK(log.releases == 2 && !log.field.Lock());
    Array<ui::UiWindow*> left(bench.env.allocator);
    REQUIRE(bench.windows.CollectWindows(left));
    CHECK(left.Size() == 1);
}

namespace {

// 배치 로그를 센다(EditorFramework 범주 — 판 다름 Info·저장 실패 Warning·Error).
class HostLayoutSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category != "EditorFramework") {
            return Result<void>::Success();
        }

        if (event.level == LogLevel::Info &&
            event.messageTemplate.Contains("has another layout version")) {
            ++versionInfos;
        }

        if (event.level == LogLevel::Warning &&
            event.messageTemplate.Contains("layout could not be saved")) {
            ++saveWarnings;
        }

        if (event.level == LogLevel::Error) {
            ++errors;
        }

        return Result<void>::Success();
    }

    uint32 versionInfos = 0;
    uint32 saveWarnings = 0;
    uint32 errors = 0;
};

// 시험 범위에 설치할 로그 체계와 그 sink다(Manual — Pump로 보낸다).
struct HostLayoutLog {
    explicit HostLayoutLog(Allocator& allocator) noexcept : system(allocator, MakeConfig()) {
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    bool Start() noexcept {
        return system.AddSink(sink) && system.Start();
    }

    HostLayoutSink sink;
    LogSystem system;
};

// 시험 편집기 배치 폴더와 그래프 편집기 배치 파일 경로를 짓는다.
bool HostLayoutPaths(HostBench& bench, String& directory, String& file) noexcept {
    return directory.TryAssign(bench.scene.project.Root()) && directory.TryAppend("/Layouts") &&
           file.TryAssign(directory.View()) && file.TryAppend("/AssetEditor-GraphProbe.json");
}

} // namespace

// 배치(ME1b3 세부 9): 켜지 않으면 파일이 없다. 켜면 창을 닫을 때·편집기 등록을 놓을 때 저장하고
// 열 때 복원한다(없으면 공장 기본 배치). 판을 올린 등록은 저장 배치를 버린다(기본 배치).
TEST(AssetEditorHost_Layouts) {
    HostBench bench;
    bench.editorLog.withDocks = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    String directory(bench.env.allocator);
    String file(bench.env.allocator);
    REQUIRE(HostLayoutPaths(bench, directory, file));

    // 켜지 않으면 저장하지 않는다.
    CHECK(!host.HasLayoutFiles());
    REQUIRE(host.Open(FixedId(GraphHostId)));
    REQUIRE(host.Close(FixedId(GraphHostId)));
    REQUIRE(bench.windows.Step());
    CHECK(!HostPathExists(file.View()));

    CHECK(HostErrorOf(host.EnableLayoutFiles({})) == ErrorCode::InvalidArgument);
    REQUIRE(host.EnableLayoutFiles(directory.View()));
    CHECK(HostErrorOf(host.EnableLayoutFiles(directory.View())) == ErrorCode::AlreadyExists);

    // 저장 파일이 없으면 공장 기본 배치(A·B 열림)다. 닫을 때 저장한다.
    REQUIRE(host.Open(FixedId(GraphHostId)));
    auto docks = bench.editorLog.docks.Lock();
    REQUIRE(docks && docks->IsOpen(HostTabA) && docks->IsOpen(HostTabB));
    REQUIRE(docks->CloseTab(HostTabB));
    docks.Reset();
    REQUIRE(host.Close(FixedId(GraphHostId)));
    REQUIRE(bench.windows.Step());
    CHECK(HostPathExists(file.View()));

    // 다시 열면 저장 배치(B 닫힘)다. 편집기 등록을 놓을 때도 저장한다(B 다시 엶).
    REQUIRE(host.Open(FixedId(GraphHostId)));
    docks = bench.editorLog.docks.Lock();
    REQUIRE(docks);
    CHECK(docks->IsOpen(HostTabA) && !docks->IsOpen(HostTabB));
    REQUIRE(docks->OpenTab(HostTabB));
    docks.Reset();
    bench.editorToken.Reset();
    REQUIRE(bench.windows.Step());
    host.Tick();
    REQUIRE(bench.RegisterGraphEditor());
    REQUIRE(host.Open(FixedId(GraphHostId)));
    docks = bench.editorLog.docks.Lock();
    REQUIRE(docks);
    CHECK(docks->IsOpen(HostTabB));
    REQUIRE(docks->CloseTab(HostTabB));
    docks.Reset();
    REQUIRE(host.Close(FixedId(GraphHostId)));
    REQUIRE(bench.windows.Step());

    // 판을 올린 등록은 저장 배치(B 닫힘)를 버리고 기본 배치다(Info 한 줄 — LayoutFile).
    bench.editorToken.Reset();
    host.Tick();
    bench.graphLayoutVersion = HostLayoutVersion + 1;
    REQUIRE(bench.RegisterGraphEditor());
    HostLayoutLog log(bench.env.allocator);
    REQUIRE(log.Start());
    {
        LogInstallScope installed(log.system);
        REQUIRE(host.Open(FixedId(GraphHostId)));
        (void)log.system.Pump();
    }

    CHECK(log.sink.versionInfos == 1);
    docks = bench.editorLog.docks.Lock();
    REQUIRE(docks);
    CHECK(docks->IsOpen(HostTabB));
}

// 묶음 이름을 준 창은 배치를 따로 저장한다. 같은 편집기의 다른 창과 섞이지 않는다.
TEST(AssetEditorHost_LayoutVariants) {
    HostBench bench;
    bench.editorLog.withDocks = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    String directory(bench.env.allocator);
    String file(bench.env.allocator);
    REQUIRE(HostLayoutPaths(bench, directory, file));
    String variant(bench.env.allocator);
    REQUIRE(variant.TryAssign(directory.View()) &&
            variant.TryAppend("/AssetEditor-GraphProbe-Function.json"));
    REQUIRE(host.EnableLayoutFiles(directory.View()));

    // 묶음 창에서 B를 닫는다.
    bench.editorLog.layoutVariant = "Function";
    REQUIRE(host.Open(FixedId(GraphHostId)));
    auto docks = bench.editorLog.docks.Lock();
    REQUIRE(docks && docks->CloseTab(HostTabB));
    docks.Reset();
    REQUIRE(host.Close(FixedId(GraphHostId)));
    REQUIRE(bench.windows.Step());
    CHECK(HostPathExists(variant.View()) && !HostPathExists(file.View()));

    // 묶음이 없는 창은 기본 배치다.
    bench.editorLog.layoutVariant = {};
    REQUIRE(host.Open(FixedId(GraphHostId)));
    docks = bench.editorLog.docks.Lock();
    REQUIRE(docks);
    CHECK(docks->IsOpen(HostTabA) && docks->IsOpen(HostTabB));
    docks.Reset();
    REQUIRE(host.Close(FixedId(GraphHostId)));
    REQUIRE(bench.windows.Step());
    CHECK(HostPathExists(file.View()));

    // 다시 연 묶음 창은 자기 배치다.
    bench.editorLog.layoutVariant = "Function";
    REQUIRE(host.Open(FixedId(GraphHostId)));
    docks = bench.editorLog.docks.Lock();
    REQUIRE(docks);
    CHECK(docks->IsOpen(HostTabA) && !docks->IsOpen(HostTabB));
}

// 창 내용 다시 만들기(Font 17.4절): 다음 Tick에 한 번 다시 만들고, 배치는 묶음마다 남으며 창·문서·
// 실행 취소 기록은 그대로다. 메뉴·툴바·단축키·탭 목록은 새 내용의 것이다.
TEST(AssetEditorHost_RebuildContent) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    log.withDocks = true;
    log.withElementCommands = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    String directory(bench.env.allocator);
    String file(bench.env.allocator);
    REQUIRE(HostLayoutPaths(bench, directory, file));
    REQUIRE(host.EnableLayoutFiles(directory.View()));
    const AssetId graph = FixedId(GraphHostId);
    REQUIRE(host.Open(graph));
    REQUIRE(bench.windows.Step());
    ui::UiWindow* window = host.FindWindow(graph);
    editor::AssetDocument* document = host.FindDocument(graph);
    editor::ShellMenuBar* bar = host.FindMenuBar(graph);
    REQUIRE(window != nullptr && document != nullptr && bar != nullptr);
    const usize lists = bar->FillContext().CommandListCount();
    const auto oldDocks = log.docks;
    const auto oldCommands = log.commands;
    {
        auto docks = log.docks.Lock();
        REQUIRE(docks && docks->CloseTab(HostTabB));
    }

    // 청한 자리에서는 아무것도 바뀌지 않는다. 두 번 청해도 한 번이다.
    log.layoutVariant = "Function";
    log.window->RequestContentRebuild();
    log.window->RequestContentRebuild();
    CHECK(log.calls == 1 && log.releases == 0);
    host.Tick();
    CHECK(log.calls == 2 && log.releases == 1);
    CHECK(HostPathExists(file.View()));
    CHECK(host.Count() == 1 && host.FindWindow(graph) == window);
    CHECK(host.FindDocument(graph) == document);
    REQUIRE(bench.windows.Step());
    host.Tick();
    CHECK(log.calls == 2);
    // 앞 내용은 다음 Tick에 모두 놓인다.
    CHECK(!oldDocks.Lock() && !oldCommands.Lock());

    // 새 묶음은 저장한 배치가 없어 공장의 기본 배치다.
    auto docks = log.docks.Lock();
    auto commands = log.commands.Lock();
    auto elementCommands = log.elementCommands.Lock();
    REQUIRE(docks && commands && elementCommands);
    CHECK(host.FindContent(graph) == docks.Get() && docks->Parent() != nullptr);
    CHECK(docks->IsOpen(HostTabA) && docks->IsOpen(HostTabB));
    const AssetEditorMenuContext* context = bar->FillContext().Find<AssetEditorMenuContext>();
    REQUIRE(context != nullptr);
    CHECK(context->docks == docks.Get() && context->commands == commands.Get());
    CHECK(bar->IsShown() && bar->Current() != nullptr);
    CHECK(bar->FillContext().CommandListCount() == lists);
    CHECK(bar->FillContext().FindCommands(HostProbeCommand) == commands.Get());
    CHECK(bar->FillContext().FindCommands(HostElementCommand) == elementCommands.Get());
    editor::ShellMenuToolBar* toolBar = host.FindToolBar(graph);
    REQUIRE(toolBar != nullptr && toolBar->Current() != nullptr);
    CHECK(toolBar->FillContext().FindCommands(HostProbeCommand) == commands.Get());
    CHECK(window->App().AddWindowCommands(commands).Error() == ErrorCode::AlreadyExists);

    // 되돌아온 묶음은 앞에서 저장한 배치(B 닫힘)다.
    docks.Reset();
    commands.Reset();
    elementCommands.Reset();
    log.layoutVariant = {};
    log.window->RequestContentRebuild();
    host.Tick();
    docks = log.docks.Lock();
    REQUIRE(docks);
    CHECK(docks->IsOpen(HostTabA) && !docks->IsOpen(HostTabB));
    CHECK(log.calls == 3 && log.releases == 2);

    // 다시 만든 창도 보통 창처럼 닫힌다.
    docks.Reset();
    REQUIRE(host.Close(graph));
    REQUIRE(bench.windows.Step());
    CHECK(host.Count() == 0 && log.releases == 3 && !log.docks.Lock());
    CHECK(bench.editing->Editing().FindDocument(graph) == nullptr);
}

// 다시 만들기는 고친 값과 실행 취소 기록을 그대로 둔다. 열린 그래프 편집은 취소된다.
TEST(AssetEditorHost_RebuildContentKeepsHistory) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    log.beginInteraction = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    const AssetId graph = FixedId(GraphHostId);
    REQUIRE(host.Open(graph));
    REQUIRE(log.interactionBegun);
    REQUIRE(bench.editing->GraphCommandsOf()->InteractionOpen());
    log.beginInteraction = false;
    log.window->RequestContentRebuild();
    host.Tick();
    CHECK(log.calls == 2);
    CHECK(!bench.editing->GraphCommandsOf()->InteractionOpen());

    // 기록은 셸에 하나다. 다른 문서의 편집을 적고 다시 만든다.
    const AssetId plain = FixedId(PlainHostId);
    REQUIRE(host.Open(plain));
    editor::AssetDocument* edited = host.FindDocument(plain);
    REQUIRE(edited != nullptr);
    EditorPackageSet& set = bench.scene.session.Packages();
    const ObjectHandle targets[] = {RepresentativeOf(set, PlainHostId)};
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(set.Registry(), set.Access(), targets[0], "level", path));
    editor::CommandHeader header;
    header.requestId = 1;
    header.document = edited->Id();
    header.expectedRevision = editor::AnyRevision;
    auto begun = bench.editing->Commands().BeginInteractive(header, targets, path.View());
    REQUIRE(begun.IsSuccess());
    header.transactionId = begun.transactionId;
    FieldValue value(bench.env.allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = 41;
    REQUIRE(bench.editing->Commands().UpdateInteractive(header, value).IsSuccess());
    REQUIRE(bench.editing->Commands().CommitInteractive(header, value).IsSuccess());
    editor::TransactionHistory& history = bench.editing->Editing().History();
    REQUIRE(history.UndoCount() == 1);
    REQUIRE(set.MarkDirty(graph));
    log.window->RequestContentRebuild();
    host.Tick();
    CHECK(log.calls == 3 && history.UndoCount() == 1 && history.CanUndo().allowed);
    CHECK(bench.scene.session.Packages().Find(graph)->dirty);
    CHECK(host.FindTitle(graph).EndsWith("*"));
}

// 툴바 줄의 오른쪽 칸은 새 내용을 따라 생기고 없어진다.
TEST(AssetEditorHost_RebuildContentToolBarEnd) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    const AssetId graph = FixedId(GraphHostId);
    REQUIRE(host.Open(graph));
    REQUIRE(bench.windows.Step());

    log.toolBarEndSize = Vec2(120.0f, 10.0f);
    log.window->RequestContentRebuild();
    host.Tick();
    REQUIRE(bench.windows.Step());
    {
        const SharedPtr<ui::Element> end = log.toolBarEnd.Lock();
        REQUIRE(end && end->Parent() != nullptr);
        const auto shown = end->GetGeometry().WindowBounds();
        REQUIRE(shown);
        CHECK(shown.Value().max.x - shown.Value().min.x == 120.0f);
    }

    log.toolBarEndSize = {};
    log.window->RequestContentRebuild();
    host.Tick();
    REQUIRE(bench.windows.Step());
    host.Tick();
    CHECK(!log.toolBarEnd.Lock());
    editor::ShellMenuToolBar* toolBar = host.FindToolBar(graph);
    REQUIRE(toolBar != nullptr && toolBar->Current() != nullptr);
    CHECK(toolBar->Current()->Parent() != nullptr);
}

// 띄운 탭의 창은 앞 내용과 함께 빠지고, 거기서 치던 칸은 먼저 확정된다.
TEST(AssetEditorHost_RebuildContentClosesFloatingTabs) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    log.withDocks = true;
    log.typing = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    const AssetId graph = FixedId(GraphHostId);
    REQUIRE(host.Open(graph));
    ui::UiWindow* floating = HostFloatTab(bench);
    REQUIRE(floating != nullptr && bench.windows.Step());
    const auto field = log.field;
    REQUIRE(floating->App().SetFocus(0, field.Lock()));
    CHECK(!log.unapplied);

    log.window->RequestContentRebuild();
    host.Tick();
    CHECK(log.unapplied && log.calls == 2 && log.releases == 1);
    ui::UiWindow* window = host.FindWindow(graph);
    REQUIRE(window != nullptr);
    CHECK(bench.docks.FloatingWindowCount(*window) == 0);
    REQUIRE(bench.windows.Step());
    host.Tick();
    CHECK(!field.Lock());
    Array<ui::UiWindow*> left(bench.env.allocator);
    REQUIRE(bench.windows.CollectWindows(left));
    CHECK(left.Size() == 2);

    // 새 내용의 탭도 띄울 수 있다.
    CHECK(HostFloatTab(bench) != nullptr);
}

// 공장이 실패하면 문서를 닫고 창을 닫는다. 고친 패키지는 남고, 창이 빠지기 전에도 다시 열 수 있다.
TEST(AssetEditorHost_RebuildContentFails) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    log.withDocks = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    const AssetId graph = FixedId(GraphHostId);
    REQUIRE(host.Open(graph));
    REQUIRE(bench.windows.Step());
    REQUIRE(bench.scene.session.Packages().MarkDirty(graph));

    log.fail = ErrorCode::NotReady;
    log.window->RequestContentRebuild();
    host.Tick();
    CHECK(log.calls == 2 && log.releases == 1);
    CHECK(host.FindWindow(graph) == nullptr);
    CHECK(bench.editing->Editing().FindDocument(graph) == nullptr);
    CHECK(bench.scene.session.Packages().Find(graph)->dirty);

    log.fail = ErrorCode::None;
    REQUIRE(host.Open(graph));
    CHECK(host.Count() == 2 && host.FindWindow(graph) != nullptr);
    REQUIRE(bench.windows.Step());
    host.Tick();
    CHECK(host.Count() == 1 && host.FindWindow(graph) != nullptr);
    CHECK(log.calls == 3 && log.releases == 1);
}

// 닫기를 묻는 동안에는 답을 기다린다. 닫기로 했으면 다시 만들지 않는다.
TEST(AssetEditorHost_RebuildContentWaitsForQuestion) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    log.withCloseHooks = true;
    log.unapplied = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    const AssetId graph = FixedId(GraphHostId);
    REQUIRE(host.Open(graph));
    REQUIRE(HostPressClose(bench, graph));
    REQUIRE(host.IsPrompting());
    log.window->RequestContentRebuild();
    host.Tick();
    CHECK(log.calls == 1 && log.releases == 0 && host.IsPrompting());
    REQUIRE(HostAnswer(log, false));
    host.Tick();
    CHECK(log.calls == 2 && log.releases == 1);

    REQUIRE(HostPressClose(bench, graph));
    log.window->RequestContentRebuild();
    REQUIRE(HostAnswer(log, true));
    host.Tick();
    REQUIRE(bench.windows.Step());
    CHECK(host.Count() == 0 && log.calls == 2 && log.releases == 2);
}

// 띄운 탭의 창도 편집기 배치에 남는다(MeshEditor 12.3절 5): 창을 띄운 채 닫은 편집기를 다시 열면
// 떠 있던 창이 다시 열리고, 거기서도 편집기 명령이 듣는다.
TEST(AssetEditorHost_LayoutsKeepFloatingTabs) {
    HostBench bench;
    bench.editorLog.withDocks = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    String directory(bench.env.allocator);
    String file(bench.env.allocator);
    REQUIRE(HostLayoutPaths(bench, directory, file));
    REQUIRE(host.EnableLayoutFiles(directory.View()));
    REQUIRE(host.Open(FixedId(GraphHostId)));
    REQUIRE(HostFloatTab(bench) != nullptr && bench.windows.Step());
    REQUIRE(host.Close(FixedId(GraphHostId)));
    REQUIRE(bench.windows.Step());
    Array<ui::UiWindow*> left(bench.env.allocator);
    REQUIRE(bench.windows.CollectWindows(left));
    CHECK(left.Size() == 1);

    REQUIRE(host.Open(FixedId(GraphHostId)));
    ui::UiWindow* window = host.FindWindow(FixedId(GraphHostId));
    REQUIRE(window != nullptr && bench.windows.Step());
    REQUIRE(bench.docks.FloatingWindowCount(*window) == 1);
    auto docks = bench.editorLog.docks.Lock();
    REQUIRE(docks);
    CHECK(docks->IsOpenInGroup(HostTabHidden) && !docks->IsOpen(HostTabHidden));
    CHECK(docks->IsOpen(HostTabA) && docks->IsOpen(HostTabB));
    ui::UiWindow* const floating = bench.docks.FloatingWindow(*window, 0);
    auto commands = bench.editorLog.commands.Lock();
    REQUIRE(floating != nullptr && commands);
    CHECK(floating->App().AddWindowCommands(commands).Error() == ErrorCode::AlreadyExists);
}

// 배치(ME1b3 세부 9): 셸 끝(host Detach)에도 저장한다.
TEST(AssetEditorHost_LayoutsShellEnd) {
    HostBench bench;
    bench.editorLog.withDocks = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    String directory(bench.env.allocator);
    String file(bench.env.allocator);
    REQUIRE(HostLayoutPaths(bench, directory, file));
    REQUIRE(host.EnableLayoutFiles(directory.View()));

    // 셸 끝 저장: 닫은 탭 B가 저장 배치에 남는다(새 독 영역으로 읽어 본다).
    REQUIRE(host.Open(FixedId(GraphHostId)));
    auto docks = bench.editorLog.docks.Lock();
    REQUIRE(docks);
    REQUIRE(docks->CloseTab(HostTabB));
    docks.Reset();
    host.Detach();
    REQUIRE(HostPathExists(file.View()));
    auto fresh = MakeHostDocks(bench.env.allocator, MakeHostTabSpawner());
    REQUIRE(fresh);
    editor::LayoutFile reader(bench.env.allocator, directory.View(), "AssetEditor-GraphProbe",
                              HostLayoutVersion);
    auto restored = reader.Restore(*fresh.Value());
    REQUIRE(restored);
    CHECK(restored.Value() == editor::LayoutRestoreState::Restored);
    CHECK(fresh.Value()->IsOpen(HostTabA) && !fresh.Value()->IsOpen(HostTabB));
}

// 읽지 못한 배치 파일(그 이름의 폴더)은 덮어쓰지 않고 창은 공장 기본 배치로 연다.
TEST(AssetEditorHost_LayoutUnreadableKept) {
    HostBench bench;
    bench.editorLog.withDocks = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    String directory(bench.env.allocator);
    String file(bench.env.allocator);
    REQUIRE(HostLayoutPaths(bench, directory, file));
    REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), file.View().Data(),
                                        file.View().ByteCount()));
    REQUIRE(host.EnableLayoutFiles(directory.View()));
    // 읽기 실패 Error는 복원 때 한 번이고, 닫을 때 저장을 시도하지 않는다(저장 Warning·Error 없음).
    HostLayoutLog log(bench.env.allocator);
    REQUIRE(log.Start());
    {
        LogInstallScope installed(log.system);
        REQUIRE(host.Open(FixedId(GraphHostId)));
        auto docks = bench.editorLog.docks.Lock();
        REQUIRE(docks);
        CHECK(docks->IsOpen(HostTabA) && docks->IsOpen(HostTabB));
        REQUIRE(docks->CloseTab(HostTabB));
        docks.Reset();
        REQUIRE(host.Close(FixedId(GraphHostId)));
        REQUIRE(bench.windows.Step());
        (void)log.system.Pump();
    }

    CHECK(log.sink.errors == 1);
    CHECK(log.sink.saveWarnings == 0);
    // 폴더가 그대로다(파일로 덮어쓰지 않았다).
    bool isDirectory = false;
    const platform::FileStatus status = platform::PhysicalFileSystem().DirectoryExists(
        file.View().Data(), file.View().ByteCount(), isDirectory);
    CHECK(static_cast<bool>(status) && isDirectory);
}

// 상태 표시줄(ME1b2b 세부 4·5): 상태 글 "Ready", 상태 표시줄 도구 막대(주 창과 같은 메뉴), 진행
// 영역이 진행 소비자에 붙어 요약이 모든 창 영역에 옮겨진다. 창을 닫으면 영역이 빠진다.
TEST(AssetEditorHost_StatusBar) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    REQUIRE(host.Open(FixedId(GraphHostId)));
    REQUIRE(host.Open(FixedId(PlainHostId)));
    const editor::ShellStatusBar* graph = host.FindStatusBar(FixedId(GraphHostId));
    const editor::ShellStatusBar* plain = host.FindStatusBar(FixedId(PlainHostId));
    REQUIRE(graph != nullptr && plain != nullptr);
    REQUIRE(graph->statusText != nullptr && graph->progress != nullptr);
    CHECK(graph->statusText->GetText().IsEmpty());
    // 편집기가 바꾼 글은 자기 창에만 보이고, 빈 글이면 비워진다.
    REQUIRE(bench.editorLog.window != nullptr);
    bench.editorLog.window->SetStatusMessage(Invariant("Hold Shift"));
    CHECK(graph->statusText->GetText() == "Hold Shift" && plain->statusText->GetText().IsEmpty());
    bench.editorLog.window->SetStatusMessage(Text());
    CHECK(graph->statusText->GetText().IsEmpty());
    editor::ShellMenuToolBar* statusToolBar = host.FindStatusToolBar(FixedId(GraphHostId));
    REQUIRE(statusToolBar != nullptr && statusToolBar->Current() != nullptr);
    CHECK(statusToolBar->Current()->BlockCount() == 1);
    CHECK(bench.progress.AddedStatusBarCount() == 2);
    CHECK(!graph->progress->IsShown() && !plain->progress->IsShown());

    StatusBarProgressSummary shown;
    shown.visible = true;
    shown.fraction = 0.5f;
    shown.message = Text::FromValue("Cooking");
    bench.progress.ApplyStatusBar(shown);
    CHECK(graph->progress->IsShown() && plain->progress->IsShown());
    CHECK(plain->progress->ShownText() == "Cooking");

    SharedPtr<editor::StatusBarProgressArea> kept = graph->progress;
    REQUIRE(host.Close(FixedId(GraphHostId)));
    REQUIRE(bench.windows.Step());
    CHECK(bench.progress.AddedStatusBarCount() == 1);
    bench.progress.ApplyStatusBar({});
    CHECK(!plain->progress->IsShown());
    CHECK(kept->IsShown());
}

// 쓸 수 없는 콘텐츠의 에셋 창(MaterialEditor 5.7절 ME1b4 세부 2·3): `/Engine` 에셋 창은 패키지·
// 문서가 읽기 전용이고 툴바 줄 끝에 Read Only 표시(이유 Content)가 붙으며 Save가 꺼진다. 툴바 줄
// 묶음 수는 `/Game` 창과 같다. 창을 닫았다 다시 열어도 읽기 전용이다.
TEST(AssetEditorHost_ReadOnlyEngineAsset) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    const AssetId engine = FixedId(EngineHostId);
    REQUIRE(host.Open(engine));
    REQUIRE(host.Open(FixedId(PlainHostId)));
    const EditorPackageInfo* info = bench.scene.session.Packages().Find(engine);
    REQUIRE(info != nullptr);
    CHECK(info->writeProtected && !info->readOnly);
    CHECK(host.IsReadOnly(engine));
    CHECK(!HostCanSave(host, engine));
    ui::Element* badge = host.FindReadOnlyBadge(engine);
    REQUIRE(badge != nullptr);
    CHECK(badge->Parent() != nullptr);
    const Optional<editor::ReadOnlyBadgeReason> reason = host.FindReadOnlyReason(engine);
    REQUIRE(reason.HasValue());
    CHECK(*reason == editor::ReadOnlyBadgeReason::Content);
    // 표시에 이유 툴팁이 달리고, 두 이유의 글은 서로 다르며 비지 않는다(세부 3).
    CHECK(HostHasToolTip(*badge));
    const Text contentTip = editor::ReadOnlyBadgeTip(editor::ReadOnlyBadgeReason::Content);
    const Text packageTip = editor::ReadOnlyBadgeTip(editor::ReadOnlyBadgeReason::Package);
    CHECK(!contentTip.IsEmpty() && !packageTip.IsEmpty() && !contentTip.IsIdentical(packageTip));
    // 이미 열린 창을 다시 열면 같은 창이고 표시가 그대로다(다시 표시해도 참 — 바뀌지 않는다).
    REQUIRE(host.Open(engine));
    const EditorPackageInfo* reopened = bench.scene.session.Packages().Find(engine);
    CHECK(host.FindReadOnlyBadge(engine) == badge && reopened != nullptr &&
          reopened->writeProtected);

    editor::ShellMenuToolBar* engineBar = host.FindToolBar(engine);
    editor::ShellMenuToolBar* plainBar = host.FindToolBar(FixedId(PlainHostId));
    REQUIRE(engineBar != nullptr && engineBar->Current() != nullptr && plainBar != nullptr &&
            plainBar->Current() != nullptr);
    CHECK(engineBar->Current()->BlockCount() == plainBar->Current()->BlockCount());

    REQUIRE(host.Close(engine));
    REQUIRE(bench.windows.Step());
    CHECK(host.FindReadOnlyBadge(engine) == nullptr);
    REQUIRE(host.Open(engine));
    CHECK(host.IsReadOnly(engine));
    CHECK(host.FindReadOnlyBadge(engine) != nullptr);
}

// `/Game` 에셋 창은 읽기 전용이 아니다(회귀 — 표시·이유 없음, 패키지 표시 안 바뀜).
TEST(AssetEditorHost_ReadOnlyGameAsset) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    const AssetId plain = FixedId(PlainHostId);
    REQUIRE(host.Open(plain));
    const EditorPackageInfo* info = bench.scene.session.Packages().Find(plain);
    REQUIRE(info != nullptr);
    CHECK(!info->readOnly && !info->writeProtected);
    CHECK(!host.IsReadOnly(plain));
    CHECK(host.FindReadOnlyBadge(plain) == nullptr);
    CHECK(!host.FindReadOnlyReason(plain).HasValue());
}

// 내용의 toolBarEnd는 툴바 줄의 오른쪽 끝, Read Only 표시의 왼쪽이다(MeshEditor 20.5절). 툴바를
// 다시 지어도 남고, 내용을 놓으면 칸에서 빠지고, 창이 없어지면 함께 없어진다.
TEST(AssetEditorHost_ToolBarEnd) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    const AssetId graph = FixedId(GraphHostId);
    EditorPackageSet& set = bench.scene.session.Packages();
    REQUIRE(set.Open(graph, nullptr, nullptr) && set.MarkReadOnly(graph));
    bench.editorLog.toolBarEndSize = Vec2(120.0f, 10.0f);
    REQUIRE(host.Open(graph));
    REQUIRE(bench.windows.Step());
    editor::ShellMenuToolBar* toolBar = host.FindToolBar(graph);
    REQUIRE(toolBar != nullptr && toolBar->Current() != nullptr);
    {
        const SharedPtr<ui::Element> end = bench.editorLog.toolBarEnd.Lock();
        ui::Element* badge = host.FindReadOnlyBadge(graph);
        REQUIRE(end && badge != nullptr);
        const auto bar = toolBar->Current()->GetGeometry().WindowBounds();
        const auto shown = end->GetGeometry().WindowBounds();
        const auto readOnly = badge->GetGeometry().WindowBounds();
        REQUIRE(bar && shown && readOnly);
        CHECK(shown.Value().max.x - shown.Value().min.x == 120.0f);
        CHECK(shown.Value().max.y - shown.Value().min.y == 10.0f);
        CHECK(bar.Value().max.x + 4.0f <= shown.Value().min.x);
        CHECK(shown.Value().max.x <= readOnly.Value().min.x);
        CHECK(!toolBar->Current()->IsOverflowing());
        // 칸은 툴바와 같은 바탕이고, 툴바에서 Read Only 표시까지 빈틈없이 줄 높이를 채운다.
        const auto* cell = static_cast<const ui::Frame*>(end->Parent());
        REQUIRE(cell != nullptr);
        CHECK(cell->GetStyleBrush().HasValue() &&
              cell->GetStyleBrush().Value() == ui::DefaultSlimToolBarStyle().background);
        const auto filled = cell->GetGeometry().WindowBounds();
        REQUIRE(filled);
        CHECK(filled.Value().min.x == bar.Value().max.x &&
              filled.Value().max.x == readOnly.Value().min.x);
        CHECK(filled.Value().min.y == readOnly.Value().min.y &&
              filled.Value().max.y == readOnly.Value().max.y);

        toolBar->RequestRebuild();
        REQUIRE(bench.windows.Step());
        CHECK(!toolBar->IsRebuildPending() && end->Parent() != nullptr);

        // 등록이 빠지면 창이 닫히기 전에 칸에서 빠진다.
        bench.editorToken.Reset();
        CHECK(bench.editorLog.releases == 1 && end->Parent() == nullptr);
        CHECK(badge->Parent() != nullptr);
    }

    REQUIRE(bench.windows.Step());
    CHECK(!bench.editorLog.toolBarEnd.Lock());
}

// 좁은 창에서는 toolBarEnd가 제 폭을 지키고 툴바의 칸이 넘침 메뉴로 들어간다.
TEST(AssetEditorHost_ToolBarEndKeepsWidth) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    constexpr float LeftForToolBar = 40.0f;
    const float width = static_cast<float>(GraphEditorWidth) - LeftForToolBar;
    bench.editorLog.toolBarEndSize = Vec2(width, 10.0f);
    REQUIRE(host.Open(FixedId(GraphHostId)));
    REQUIRE(bench.windows.Step());
    editor::ShellMenuToolBar* toolBar = host.FindToolBar(FixedId(GraphHostId));
    const SharedPtr<ui::Element> end = bench.editorLog.toolBarEnd.Lock();
    REQUIRE(toolBar != nullptr && toolBar->Current() != nullptr && end);
    const auto shown = end->GetGeometry().WindowBounds();
    REQUIRE(shown);
    CHECK(shown.Value().max.x - shown.Value().min.x == width);
    CHECK(toolBar->Current()->IsOverflowing());
}

// 창을 만들지 못하면 내용을 놓고 toolBarEnd도 남지 않는다.
TEST(AssetEditorHost_ToolBarEndOpenFailure) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    bench.editorLog.toolBarEndSize = Vec2(120.0f, 10.0f);
    host.SetWindowMaker(ShellAssetEditors::WindowMaker::CreateLambda(
        [](Allocator&,
           const platform::WindowDesc&) noexcept -> Result<UniquePtr<platform::Window>> {
            return Result<UniquePtr<platform::Window>>::Failure(ErrorCode::OutOfMemory);
        }));
    CHECK(!host.Open(FixedId(GraphHostId)));
    CHECK(host.Count() == 0 && bench.editorLog.releases == 1);
    CHECK(!bench.editorLog.toolBarEnd.Lock());
}

// 패키지 판정으로 읽기 전용인 `/Game` 에셋 창은 표시 이유가 Package다(세부 3 툴팁).
TEST(AssetEditorHost_ReadOnlyPackage) {
    HostBench bench;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    const AssetId plain = FixedId(PlainHostId);
    EditorPackageSet& set = bench.scene.session.Packages();
    REQUIRE(set.Open(plain, nullptr, nullptr));
    REQUIRE(set.MarkReadOnly(plain));
    REQUIRE(host.Open(plain));
    CHECK(host.IsReadOnly(plain));
    CHECK(!HostCanSave(host, plain));
    CHECK(host.FindReadOnlyBadge(plain) != nullptr);
    const Optional<editor::ReadOnlyBadgeReason> reason = host.FindReadOnlyReason(plain);
    REQUIRE(reason.HasValue());
    CHECK(*reason == editor::ReadOnlyBadgeReason::Package);
}

namespace {

// Link 에셋에 둘째 편집기를 등록한 장면이다(끝내기 사슬이 창 둘을 묻는다). 등록 토큰은 장면이
// 부서지기 전에 놓인다(멤버 역순).
struct HostClosePair {
    HostClosePair() noexcept : linkLog(bench.env.allocator) {
        bench.editorLog.withCloseHooks = true;
        linkLog.withCloseHooks = true;
    }

    bool Start() noexcept {
        if (!bench.Start() || !linkLog.Initialize()) {
            return false;
        }

        auto token = bench.extensions.RegisterAssetEditor(
            GeneratedType<EditableLinkAsset>::Id(), {.name = "LinkProbe",
                                                     .displayName = Invariant("Link Probe Editor"),
                                                     .make = MakeHostEditorFactory(linkLog),
                                                     .windowWidth = GraphEditorWidth,
                                                     .windowHeight = GraphEditorHeight});
        if (!token) {
            return false;
        }

        linkToken = Move(token.Value());
        return bench.host->Open(FixedId(GraphHostId)) && bench.host->Open(FixedId(LinkHostId));
    }

    // 끝내기 사슬을 연다(끝까지 가면 continued가 오른다).
    void Ask() noexcept {
        int* count = &continued;
        bench.host->ConfirmClose(
            ShellAssetEditors::Continuation::CreateLambda([count]() noexcept { ++*count; }));
    }

    int continued = 0;
    HostBench bench;
    HostEditorLog linkLog;
    ShellExtensionToken linkToken;
};

} // namespace

// 닫기 단추(Strata 33.15절 2): 물을 것이 없으면 바로 닫히고, 있으면 묻고 참일 때만 닫힌다. 거절한
// 창은 다시 닫으면 다시 묻는다. 묻는 동안 온 닫기 요청은 새 물음을 열지 않는다.
TEST(AssetEditorHost_CloseQuestion) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    log.withCloseHooks = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    const AssetId graph = FixedId(GraphHostId);
    REQUIRE(host.Open(graph));
    REQUIRE(HostPressClose(bench, graph));
    CHECK(host.Count() == 0);
    CHECK(log.asks == 0 && log.releases == 1);

    REQUIRE(host.Open(graph));
    log.unapplied = true;
    REQUIRE(HostPressClose(bench, graph));
    CHECK(host.Count() == 1 && log.asks == 1 && host.IsPrompting());
    REQUIRE(HostPressClose(bench, graph));
    CHECK(host.Count() == 1 && log.asks == 1);
    REQUIRE(HostAnswer(log, false));
    REQUIRE(bench.windows.Step());
    CHECK(host.Count() == 1 && !host.IsPrompting() && log.releases == 1);

    REQUIRE(HostPressClose(bench, graph));
    CHECK(log.asks == 2);
    REQUIRE(HostAnswer(log, true));
    REQUIRE(bench.windows.Step());
    CHECK(host.Count() == 0 && log.releases == 2);
    CHECK(bench.editing->Editing().FindDocument(graph) == nullptr);

    // 바로 참을 답하면 이번에 닫히고, 묻지 못하면 남는다(다음 요청은 다시 묻는다).
    REQUIRE(host.Open(graph));
    log.askFail = ErrorCode::NotReady;
    REQUIRE(HostPressClose(bench, graph));
    CHECK(host.Count() == 1 && log.asks == 3 && !host.IsPrompting());
    log.askFail = ErrorCode::None;
    log.answerNow = true;
    REQUIRE(HostPressClose(bench, graph));
    CHECK(host.Count() == 0 && log.asks == 4);
}

// 저장 물음(MaterialEditor 12.4절): 참일 때만 저장하고, 묻는 동안 온 저장은 새 물음을 열지 않는다.
// 묻지 못하면 저장하지 않고, 창이 닫힌 뒤 온 답은 버린다.
TEST(AssetEditorHost_SaveQuestion) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    log.withSaveHook = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    EditorPackageSet& set = bench.scene.session.Packages();
    const AssetId graph = FixedId(GraphHostId);
    REQUIRE(host.Open(graph));
    REQUIRE(set.MarkDirty(graph));
    REQUIRE(HostSave(host, graph));
    CHECK(log.saveAsks == 1 && set.Find(graph)->dirty);
    REQUIRE(HostSave(host, graph));
    CHECK(log.saveAsks == 1);
    REQUIRE(HostAnswer(log, false));
    CHECK(set.Find(graph)->dirty);
    REQUIRE(HostSave(host, graph));
    REQUIRE(HostAnswer(log, true));
    CHECK(log.saveAsks == 2 && !set.Find(graph)->dirty);

    REQUIRE(set.MarkDirty(graph));
    log.askFail = ErrorCode::NotReady;
    REQUIRE(HostSave(host, graph));
    CHECK(log.saveAsks == 3 && set.Find(graph)->dirty);
    log.askFail = ErrorCode::None;
    log.answerNow = true;
    REQUIRE(HostSave(host, graph));
    CHECK(log.saveAsks == 4 && !set.Find(graph)->dirty);

    log.answerNow = false;
    REQUIRE(set.MarkDirty(graph));
    REQUIRE(HostSave(host, graph));
    log.window->RequestClose();
    REQUIRE(bench.windows.Step());
    CHECK(host.Count() == 0);
    REQUIRE(HostAnswer(log, true));
    CHECK(set.Find(graph) != nullptr && set.Find(graph)->dirty);
}

// 창은 다른 에셋도 저장할 수 있다. 저장 물음은 부르지 않는다. 열려 있지 않은 에셋이면 그 창에
// 오류를 보인다.
TEST(AssetEditorHost_SaveAnotherAsset) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    log.withSaveHook = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    EditorPackageSet& set = bench.scene.session.Packages();
    const AssetId graph = FixedId(GraphHostId);
    const AssetId link = FixedId(LinkHostId);
    // 만든 패키지는 열려 있다.
    REQUIRE(set.Close(link));
    REQUIRE(host.Open(graph));
    CHECK(!log.window->CanSaveAsset(link));
    CHECK(!log.window->SaveAsset(link));

    REQUIRE(set.Open(link));
    REQUIRE(set.MarkDirty(link));
    REQUIRE(set.MarkDirty(graph));
    CHECK(log.window->CanSaveAsset(link));
    REQUIRE(log.window->SaveAsset(link));
    CHECK(!set.Find(link)->dirty && set.Find(graph)->dirty);

    // 자기 에셋도 묻지 않고 저장한다.
    REQUIRE(log.window->SaveAsset(graph));
    CHECK(log.saveAsks == 0 && !set.Find(graph)->dirty);
}

// 딸린 패키지(Docs/Design/Font 17.4절): 딸린 것만 고쳐도 제목에 표시되고 Save가 함께 저장한다. 자기
// 자신, 겹친 것, 열리지 않은 것은 건너뛴다. 고치지 않은 것은 저장하지 않는다.
TEST(AssetEditorHost_SaveCompanions) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    const AssetId graph = FixedId(GraphHostId);
    const AssetId link = FixedId(LinkHostId);
    const AssetId plain = FixedId(PlainHostId);
    Array<AssetId> companions(bench.env.allocator);
    REQUIRE(companions.TryPushBack(graph) && companions.TryPushBack(link) &&
            companions.TryPushBack(link) && companions.TryPushBack(plain));
    log.companions = &companions;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    EditorPackageSet& set = bench.scene.session.Packages();
    REQUIRE(set.Close(plain));
    REQUIRE(host.Open(graph));
    host.Tick();
    // 견본 그래프를 넣은 것은 dirty를 바꾸지 않는다.
    CHECK(!set.Find(graph)->dirty && !host.FindTitle(graph).EndsWith("*"));

    REQUIRE(set.MarkDirty(link));
    host.Tick();
    CHECK(host.FindTitle(graph).EndsWith("*"));
    REQUIRE(HostSave(host, graph));
    CHECK(!set.Find(link)->dirty && set.Find(plain) == nullptr);
    host.Tick();
    CHECK(!host.FindTitle(graph).EndsWith("*"));

    // 다른 창이 이 에셋을 저장해도 같다.
    REQUIRE(set.MarkDirty(link));
    REQUIRE(set.MarkDirty(graph));
    REQUIRE(log.window->SaveAsset(graph));
    CHECK(!set.Find(link)->dirty && !set.Find(graph)->dirty);

    // 딸린 것을 저장하는 것은 이 에셋을 저장하지 않는다.
    REQUIRE(set.MarkDirty(link));
    REQUIRE(set.MarkDirty(graph));
    REQUIRE(log.window->SaveAsset(link));
    CHECK(!set.Find(link)->dirty && set.Find(graph)->dirty);
}

// 딸린 것을 저장하지 못하거나 목록을 얻지 못하면 에셋도 저장하지 않는다. 창이 닫히면 목록을 다시
// 묻지 않는다.
TEST(AssetEditorHost_SaveCompanionsFails) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    const AssetId graph = FixedId(GraphHostId);
    const AssetId link = FixedId(LinkHostId);
    Array<AssetId> companions(bench.env.allocator);
    REQUIRE(companions.TryPushBack(link));
    log.companions = &companions;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    EditorPackageSet& set = bench.scene.session.Packages();
    REQUIRE(host.Open(graph));
    REQUIRE(set.MarkDirty(link));
    REQUIRE(set.MarkDirty(graph));

    log.companionFail = ErrorCode::OutOfMemory;
    CHECK(!log.window->SaveAsset(graph));
    CHECK(set.Find(link)->dirty && set.Find(graph)->dirty);
    log.companionFail = ErrorCode::None;

    // 파일이 밖에서 바뀌면 저장은 덮어쓰지 않고 거절한다.
    constexpr uint8 Changed[] = {'c', 'h', 'a', 'n', 'g', 'e', 'd'};
    REQUIRE(WriteContentFile(bench.env.allocator, bench.scene.project, "HostEdit/Link.rasset",
                             Changed));
    CHECK(!log.window->SaveAsset(graph));
    CHECK(set.Find(link)->dirty && set.Find(graph)->dirty);

    log.window->RequestClose();
    REQUIRE(bench.windows.Step());
    CHECK(host.Count() == 0);
    const int asked = log.companionAsks;
    host.Tick();
    CHECK(log.companionAsks == asked);
}

// 치던 칸은 묻기 전에 확정된다.
TEST(AssetEditorHost_CloseCommitsTypedValue) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    log.withCloseHooks = true;
    log.typing = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    const AssetId graph = FixedId(GraphHostId);
    REQUIRE(host.Open(graph));
    REQUIRE(bench.windows.Step());
    REQUIRE(host.FindWindow(graph)->App().SetFocus(0, *host.FindContent(graph)));
    CHECK(!log.unapplied);
    REQUIRE(HostPressClose(bench, graph));
    CHECK(log.unapplied);
    CHECK(host.Count() == 1 && log.asks == 1);
    REQUIRE(HostAnswer(log, false));

    log.unapplied = false;
    REQUIRE(host.FindWindow(graph)->App().SetFocus(0, *host.FindContent(graph)));
    CHECK(host.HasUnapplied());
}

// 묻지 않는 길: 편집기의 RequestClose, 패키지 닫힘, 편집기 등록 놓기, 셸 끝. 답을 기다리던 창이
// 없어지면 늦은 답은 버린다. 연결점이 하나뿐이면 열지 않는다.
TEST(AssetEditorHost_CloseWithoutQuestion) {
    HostBench bench;
    HostEditorLog& log = bench.editorLog;
    log.withCloseHooks = true;
    log.unapplied = true;
    REQUIRE(bench.Start());
    ShellAssetEditors& host = *bench.host;
    const AssetId graph = FixedId(GraphHostId);
    REQUIRE(host.Open(graph));
    log.window->RequestClose();
    REQUIRE(bench.windows.Step());
    CHECK(host.Count() == 0);

    REQUIRE(host.Open(graph));
    REQUIRE(HostPressClose(bench, graph));
    CHECK(log.asks == 1 && host.IsPrompting());
    REQUIRE(bench.scene.session.Packages().Close(graph));
    CHECK(!host.IsPrompting());
    REQUIRE(HostAnswer(log, true));
    REQUIRE(bench.windows.Step());
    CHECK(host.Count() == 0 && log.asks == 1);

    log.onlyQuestion = true;
    CHECK(HostErrorOf(host.Open(graph)) == ErrorCode::InvalidArgument);
    CHECK(host.Count() == 0);
    log.onlyQuestion = false;

    REQUIRE(host.Open(graph));
    bench.editorToken.Reset();
    REQUIRE(bench.windows.Step());
    CHECK(host.Count() == 0);

    REQUIRE(bench.RegisterGraphEditor());
    REQUIRE(host.Open(graph));
    host.Detach();
    CHECK(host.Count() == 0 && log.asks == 1);
}

// 끝내기 사슬(33.15절 3): 창을 연 순서로 하나씩 묻고 모두 참이면 다음 일을 한다. 창은 닫지 않는다.
// 하나라도 거절하면 멈추고, 다음 요청은 첫 창부터 다시 묻는다. 열린 동안 온 요청은 무시한다.
TEST(AssetEditorHost_ExitQuestionChain) {
    HostClosePair pair;
    REQUIRE(pair.Start());
    HostEditorLog& first = pair.bench.editorLog;
    HostEditorLog& second = pair.linkLog;
    ShellAssetEditors& host = *pair.bench.host;
    CHECK(!host.HasUnapplied());
    pair.Ask();
    CHECK(pair.continued == 1 && first.asks == 0 && second.asks == 0);

    first.unapplied = true;
    second.unapplied = true;
    CHECK(host.HasUnapplied());
    pair.Ask();
    CHECK(first.asks == 1 && second.asks == 0 && host.IsPrompting());
    pair.Ask();
    CHECK(first.asks == 1 && pair.continued == 1);
    REQUIRE(HostAnswer(first, true));
    CHECK(second.asks == 1 && host.IsPrompting() && pair.continued == 1);
    REQUIRE(HostAnswer(second, false));
    CHECK(pair.continued == 1 && !host.IsPrompting());
    CHECK(host.Count() == 2);

    // 첫 창은 참을 답했어도 값이 남아 있다 — 다시 묻는다.
    pair.Ask();
    CHECK(first.asks == 2);
    REQUIRE(HostAnswer(first, true));
    REQUIRE(HostAnswer(second, true));
    CHECK(pair.continued == 2 && !host.IsPrompting());
    REQUIRE(pair.bench.windows.Step());
    CHECK(host.Count() == 2 && first.releases == 0 && second.releases == 0);

    // 바로 참을 답하는 창과 물을 것이 없어진 창은 건너간다.
    first.answerNow = true;
    second.unapplied = false;
    pair.Ask();
    CHECK(pair.continued == 3 && first.asks == 3 && second.asks == 2);

    // 묻지 못하면 멈춘다.
    first.askFail = ErrorCode::NotReady;
    pair.Ask();
    CHECK(pair.continued == 3 && !host.IsPrompting());
}

// 창 닫기 물음과 끝내기 사슬이 겹치면 먼저 연 물음만 산다. 사슬이 기다리던 창이 없어지면 사슬이
// 멈추고 다음 요청을 받는다.
TEST(AssetEditorHost_ExitQuestionOverlap) {
    HostClosePair pair;
    REQUIRE(pair.Start());
    HostEditorLog& first = pair.bench.editorLog;
    HostEditorLog& second = pair.linkLog;
    ShellAssetEditors& host = *pair.bench.host;
    first.unapplied = true;
    second.unapplied = true;
    REQUIRE(HostPressClose(pair.bench, FixedId(GraphHostId)));
    CHECK(first.asks == 1);
    pair.Ask();
    CHECK(first.asks == 1 && second.asks == 0);
    REQUIRE(HostAnswer(first, false));
    CHECK(pair.continued == 0 && second.asks == 0);

    // 사슬이 열린 동안의 창 닫기는 무시된다.
    pair.Ask();
    CHECK(first.asks == 2);
    REQUIRE(HostPressClose(pair.bench, FixedId(LinkHostId)));
    CHECK(second.asks == 0 && host.Count() == 2);
    REQUIRE(pair.bench.scene.session.Packages().Close(FixedId(GraphHostId)));
    CHECK(!host.IsPrompting());
    REQUIRE(HostAnswer(first, true));
    CHECK(pair.continued == 0 && second.asks == 0);
    REQUIRE(pair.bench.windows.Step());
    CHECK(host.Count() == 1);

    pair.Ask();
    CHECK(second.asks == 1);
    REQUIRE(HostAnswer(second, true));
    CHECK(pair.continued == 1);
}

namespace {

// 형식 없는 모듈 하나다(로더 표는 비어 있을 수 없다 — 레벨 재료가 로더를 받기만 한다).
const ModuleEntry& HostExitProbeEntry() noexcept {
    static constexpr ModuleEntry entry =
        ::rocks::detail::MakeModuleEntry<::rocks::DefaultModuleImplementation>("HostExitProbe");
    return entry;
}

constexpr ModuleTableRow HostExitProbeRows[] = {
    {"HostExitProbe", &HostExitProbeEntry, nullptr, 0, LoadingPhase::Default},
};

// 끝내기 물음까지 이은 장면이다: 그래프 편집기 창 하나, 레벨은 열지 않은 레벨 재료, 시험 장면의
// dirty 패키지를 주 창 모달(가짜 창)로 묻는 Save Content와 그 사슬이다.
struct HostExitBench {
    HostExitBench() noexcept : log(bench.editorLog) {
        log.withCloseHooks = true;
    }

    ~HostExitBench() noexcept {
        if (content) {
            content->DetachWindow();
        }

        if (work) {
            work->DetachWindow();
        }
    }

    // 끝내기 사슬에 확장의 저장하지 않은 일을 단다(extensions는 이 객체보다 오래 산다).
    bool AttachWork(ShellExtensions& extensions) noexcept {
        auto made = UniquePtr<ShellUnsavedWork>::TryMake(bench.env.allocator, bench.env.allocator,
                                                         extensions, bench.shaper);
        if (!made) {
            return false;
        }

        work = Move(made.Value());
        work->AttachWindow(bench.windows.Primary()->App().GetRoot());
        exits->SetUnsavedWork(work.Get());
        return true;
    }

    // 열린 저장하지 않은 일 물음의 단추를 누른다(물음이 없으면 거짓).
    bool Press(UnsavedWorkButton button) noexcept {
        ui::CustomDialog* dialog = work->Dialog();
        return dialog != nullptr && dialog->PressButton(static_cast<usize>(button)) &&
               bench.windows.Step();
    }

    bool Start() noexcept {
        Allocator& allocator = bench.env.allocator;
        if (!bench.Start() || !bench.host->Open(FixedId(GraphHostId))) {
            return false;
        }

        bench.windows.SetWindowFactory(ui::UiWindowSet::WindowFactory::CreateLambda(
            [&allocator](
                const platform::WindowDesc& desc) noexcept -> Result<UniquePtr<platform::Window>> {
                auto window = UniquePtr<HostFakeWindow>::TryMake(allocator, allocator, desc.width,
                                                                 desc.height, desc.frame);
                if (!window) {
                    return Result<UniquePtr<platform::Window>>::Failure(window.Error());
                }

                return Result<UniquePtr<platform::Window>>::Success(
                    UniquePtr<platform::Window>(Move(window.Value())));
            }));
        auto madeLoader = ModuleLoader::TryCreate(allocator, ModuleTable(HostExitProbeRows));
        if (!madeLoader) {
            return false;
        }

        loader = Move(madeLoader.Value());
        auto madeAssets = UniquePtr<ShellAssets>::TryMake(allocator, allocator, *loader, nullptr);
        if (!madeAssets) {
            return false;
        }

        assets = Move(madeAssets.Value());
        auto madeLevels = UniquePtr<ShellLevels>::TryMake(
            allocator, allocator, *assets, bench.shaper, nullptr, nullptr, OuterSubsystemLookup{},
            editor::EditorWorldEndHook{}, nullptr, nullptr);
        auto madeContent = UniquePtr<ShellSaveContent>::TryMake(allocator, allocator,
                                                                *bench.editing, bench.shaper);
        if (!madeLevels || !madeContent) {
            return false;
        }

        levels = Move(madeLevels.Value());
        content = Move(madeContent.Value());
        content->AttachWindow(bench.windows.Primary()->App().GetRoot());
        auto madeExits = UniquePtr<ShellExitPrompts>::TryMake(allocator, *levels, content.Get());
        if (!madeExits) {
            return false;
        }

        exits = Move(madeExits.Value());
        exits->AttachWindow(*bench.windows.Primary());
        exits->SetAssetEditors(bench.host.Get());
        return static_cast<bool>(bench.windows.Step());
    }

    HostFakeWindow& Primary() noexcept {
        return static_cast<HostFakeWindow&>(bench.windows.Primary()->NativeWindow());
    }

    Result<void> MarkDirty() noexcept {
        return bench.scene.session.Packages().MarkDirty(FixedId(GraphHostId));
    }

    // 열린 Save Content의 단추를 누른다(물음이 없으면 거짓).
    bool Press(SaveContentButton button) noexcept {
        ui::CustomDialog* dialog = content->Dialog();
        return dialog != nullptr && dialog->PressButton(static_cast<usize>(button)) &&
               bench.windows.Step();
    }

    HostBench bench;
    HostEditorLog& log;
    UniquePtr<ModuleLoader> loader;
    UniquePtr<ShellAssets> assets;
    UniquePtr<ShellLevels> levels;
    UniquePtr<ShellSaveContent> content;
    UniquePtr<ShellUnsavedWork> work;
    UniquePtr<ShellExitPrompts> exits;
};

// 시험이 바꾸는 저장하지 않은 일이다.
struct HostUnsavedWork {
    editor::UnsavedWorkExtension Extension(StringView owner) noexcept {
        HostUnsavedWork* self = this;
        return {.owner = owner,
                .question = Delegate<Text()>::CreateLambda([self]() noexcept {
                    return self->unsaved ? Text::FromValue("Save the probe?") : Text();
                }),
                .save = Delegate<Result<void>()>::CreateLambda([self]() noexcept {
                    ++self->saves;
                    if (self->failSave) {
                        return Result<void>::Failure(ErrorCode::PermissionDenied);
                    }

                    self->unsaved = false;
                    return Result<void>::Success();
                })};
    }

    bool unsaved = false;
    bool failSave = false;
    uint32 saves = 0;
};

} // namespace

// 끝내기(33.15절 3): 물을 것이 없으면 바로 끝낸다. dirty가 없어도 적용하지 않은 값이 있으면 묻는다.
// 거절하면 끝내지 않고, 참이면 주 창 닫기를 다시 요청하고 그때는 묻지 않는다.
TEST(ShellExitPrompts_AsksAboutUnappliedOnly) {
    HostExitBench scene;
    REQUIRE(scene.Start());
    CHECK(scene.exits->RequestExit());
    CHECK(scene.log.asks == 0);

    scene.log.unapplied = true;
    CHECK(!scene.exits->RequestExit());
    CHECK(scene.log.asks == 1 && scene.content->Dialog() == nullptr);
    CHECK(!scene.exits->RequestExit());
    CHECK(scene.log.asks == 1);
    REQUIRE(HostAnswer(scene.log, false));
    CHECK(!scene.exits->IsExitConfirmed() && !scene.Primary().closeRequested);

    CHECK(!scene.exits->RequestExit());
    CHECK(scene.log.asks == 2);
    REQUIRE(HostAnswer(scene.log, true));
    CHECK(scene.exits->IsExitConfirmed() && scene.Primary().closeRequested);
    CHECK(scene.exits->RequestExit());
    CHECK(scene.log.asks == 2);
}

// 확장의 저장하지 않은 일(Docs/Design/Localization 7.10절): 에셋 창 물음 다음에 등록 순서로 묻고,
// 물을 말이 빈 것은 건너뛴다. Cancel과 저장 실패는 끝내지 않는다. Don't Save는 아무 함수도 부르지
// 않으며 다음 물음으로 간다. 토큰을 놓은 확장은 묻지 않는다.
TEST(ShellExitPrompts_AsksAboutUnsavedWork) {
    HostExitBench scene;
    REQUIRE(scene.Start());
    ShellExtensions extensions(scene.bench.env.allocator);
    REQUIRE(scene.AttachWork(extensions));
    HostUnsavedWork first;
    HostUnsavedWork second;
    HostUnsavedWork third;
    auto firstToken = extensions.RegisterUnsavedWork(first.Extension("First"));
    auto secondToken = extensions.RegisterUnsavedWork(second.Extension("Second"));
    auto thirdToken = extensions.RegisterUnsavedWork(third.Extension("Third"));
    REQUIRE(firstToken && secondToken && thirdToken);
    CHECK(scene.exits->RequestExit());

    // 에셋 창이 먼저다.
    first.unsaved = true;
    third.unsaved = true;
    scene.log.unapplied = true;
    CHECK(!scene.exits->RequestExit());
    CHECK(scene.log.asks == 1 && scene.work->Dialog() == nullptr);
    scene.log.unapplied = false;
    REQUIRE(HostAnswer(scene.log, true));
    REQUIRE(scene.work->Dialog() != nullptr);

    // 묻는 동안의 요청은 새 물음을 열지 않는다.
    CHECK(!scene.exits->RequestExit());
    REQUIRE(scene.Press(UnsavedWorkButton::Cancel));
    CHECK(scene.work->Dialog() == nullptr && !scene.exits->IsExitConfirmed());
    CHECK(first.saves == 0 && first.unsaved && third.unsaved);

    first.failSave = true;
    CHECK(!scene.exits->RequestExit());
    REQUIRE(scene.Press(UnsavedWorkButton::Save));
    CHECK(first.saves == 1 && third.saves == 0);
    CHECK(scene.work->Dialog() == nullptr && !scene.exits->IsExitConfirmed());

    // 첫째는 저장하지 않고, 물을 것이 없는 둘째를 건너 셋째를 묻는다.
    CHECK(!scene.exits->RequestExit());
    REQUIRE(scene.Press(UnsavedWorkButton::DontSave));
    CHECK(first.saves == 1 && first.unsaved);
    REQUIRE(scene.work->Dialog() != nullptr);
    CHECK(!scene.exits->IsExitConfirmed());
    REQUIRE(scene.Press(UnsavedWorkButton::Save));
    CHECK(third.saves == 1 && second.saves == 0);
    CHECK(scene.exits->IsExitConfirmed() && scene.Primary().closeRequested);
}

// 저장이 아니라 그만두어도 되는지 묻는 일은 단추가 둘이다. 둘째 단추는 Cancel이고 끝내지 않는다.
TEST(ShellExitPrompts_AsksToConfirm) {
    HostExitBench scene;
    REQUIRE(scene.Start());
    ShellExtensions extensions(scene.bench.env.allocator);
    REQUIRE(scene.AttachWork(extensions));
    HostUnsavedWork work;
    work.unsaved = true;
    editor::UnsavedWorkExtension extension = work.Extension("Agent");
    extension.confirm = Text::FromValue("Stop and Continue");
    extension.title = Text::FromValue("Agents Are Working");
    auto token = extensions.RegisterUnsavedWork(Move(extension));
    REQUIRE(token);

    CHECK(!scene.exits->RequestExit());
    REQUIRE(scene.work->Dialog() != nullptr);
    CHECK(scene.work->Dialog()->ButtonCount() == 2);
    REQUIRE(scene.work->Dialog()->PressButton(1) && scene.bench.windows.Step());
    CHECK(work.saves == 0 && !scene.exits->IsExitConfirmed());

    CHECK(!scene.exits->RequestExit());
    REQUIRE(scene.Press(UnsavedWorkButton::Save));
    CHECK(work.saves == 1 && scene.exits->IsExitConfirmed());
}

TEST(ShellExitPrompts_UnsavedWorkRegistration) {
    HostExitBench scene;
    REQUIRE(scene.Start());
    ShellExtensions extensions(scene.bench.env.allocator);
    REQUIRE(scene.AttachWork(extensions));
    HostUnsavedWork work;
    work.unsaved = true;
    auto unnamed = extensions.RegisterUnsavedWork(work.Extension({}));
    CHECK(!unnamed && unnamed.Error() == ErrorCode::InvalidArgument);
    auto idle = extensions.RegisterUnsavedWork({.owner = "Idle"});
    CHECK(!idle && idle.Error() == ErrorCode::InvalidArgument);

    auto token = extensions.RegisterUnsavedWork(work.Extension("Probe"));
    REQUIRE(token);
    CHECK(scene.work->HasWork());
    token.Value().Reset();
    CHECK(!scene.work->HasWork());
    CHECK(scene.exits->RequestExit());
}

// 에셋 창에서 적용해 dirty가 된 패키지는 뒤따르는 Save Content 행에 나온다(에셋 창을 먼저 묻는
// 까닭). Save Content에서 취소하면 끝내지 않는다.
TEST(ShellExitPrompts_OffersWhatWasApplied) {
    HostExitBench scene;
    REQUIRE(scene.Start());
    scene.log.unapplied = true;
    CHECK(!scene.exits->RequestExit());
    CHECK(scene.log.asks == 1 && !scene.content->HasDirty());
    REQUIRE(scene.MarkDirty());
    scene.log.unapplied = false;
    REQUIRE(HostAnswer(scene.log, true));
    REQUIRE(scene.content->Dialog() != nullptr);
    CHECK(scene.content->RowCount() == 1 && !scene.exits->IsExitConfirmed());
    REQUIRE(scene.Press(SaveContentButton::Cancel));
    CHECK(scene.content->Dialog() == nullptr && !scene.exits->IsExitConfirmed());

    CHECK(!scene.exits->RequestExit());
    CHECK(scene.log.asks == 1);
    REQUIRE(scene.Press(SaveContentButton::DontSave));
    CHECK(scene.exits->IsExitConfirmed() && scene.Primary().closeRequested);
}

// 재임포트가 함께 저장하라고 한 패키지의 행은 이어져 있다(Docs/Design/MeshEditor 10.11절 5): 먼저
// 저장할 행을 끄면 기다리는 행도 꺼지고, 기다리는 행을 켜면 먼저 저장할 행도 켜진다. 기다리는 행만
// 끄는 것은 다른 행을 바꾸지 않는다.
TEST(ShellExitPrompts_LinkedSaveRows) {
    HostExitBench scene;
    REQUIRE(scene.Start());
    EditorPackageSet& set = scene.bench.scene.session.Packages();
    const AssetId plain = FixedId(PlainHostId);
    const AssetId graph = FixedId(GraphHostId);
    REQUIRE(set.Open(plain));
    EditorImportState state(scene.bench.env.allocator);
    REQUIRE(set.CopyImportState(graph, state) && state.saveFirst.TryPushBack(plain) &&
            set.SetImportState(graph, Move(state)) && set.MarkDirty(plain) && scene.MarkDirty());
    CHECK(!scene.exits->RequestExit());
    REQUIRE(scene.content->Dialog() != nullptr && scene.content->RowCount() == 2);

    // 행은 집합 순서(id)다. 행 칸은 창이 한 번 배치된 뒤에 있다.
    REQUIRE(scene.bench.windows.Step());
    editor::SaveContentList& list = *scene.content->List();
    REQUIRE(list.RowCheck(0) != nullptr && list.RowCheck(1) != nullptr);
    ui::CheckBox& first = *list.RowCheck(0);
    ui::CheckBox& waiting = *list.RowCheck(1);
    // 누른 뒤 한 번 그려야 묶인 칸이 새 상태를 읽는다.
    const auto toggle = [&scene](ui::CheckBox& check) noexcept {
        (void)check.SendKey(0, input::InputEvent::KeyDown(input::Key::Space));
        (void)check.SendKey(0, input::InputEvent::KeyUp(input::Key::Space));
        (void)scene.bench.windows.Step();
    };
    const auto chosen = [&](bool plainRow, bool graphRow) noexcept {
        return list.IsChosen(0) == plainRow && list.IsChosen(1) == graphRow;
    };
    CHECK(chosen(true, true) && list.AllState() == ui::CheckState::Checked);
    toggle(first);
    CHECK(chosen(false, false));
    toggle(waiting);
    CHECK(chosen(true, true));
    toggle(waiting);
    CHECK(chosen(true, false) && list.AllState() == ui::CheckState::Indeterminate);

    // 목록에서 고른 행의 칸을 누르면 고른 행이 함께 바뀐다.
    REQUIRE(list.View()->SelectAll());
    list.ToggleRow(1, true);
    CHECK(chosen(true, true));
    list.ToggleRow(1, false);
    CHECK(chosen(false, false) && list.AllState() == ui::CheckState::Unchecked);
    list.View()->ClearSelection();
    list.SetAllChosen(true);
    list.ToggleRow(1, false);
    CHECK(chosen(true, false));

    // 정렬은 보이는 차례만 바꾼다.
    const usize top = list.RowAt(0);
    list.SortBy(editor::SaveContentAssetColumn, ui::ColumnSortMode::Descending);
    CHECK(list.RowAt(1) == top && chosen(true, false));
    REQUIRE(scene.Press(SaveContentButton::Save));
    CHECK(!set.Find(plain)->dirty && set.Find(graph)->dirty && scene.exits->IsExitConfirmed());
}

// dirty 레벨은 에셋과 한 창에 맨 앞 행으로 나온다(UE SaveDirtyPackages). 고르면 레벨을 저장하고,
// 저장하지 못하면 끝내지 않는다. 끄면 저장하지 않고 이어 간다.
TEST(ShellExitPrompts_ListsTheDirtyLevel) {
    HostExitBench scene;
    REQUIRE(scene.Start());
    EditorAssetSession& assets = scene.bench.scene.session;
    AssetOperationReport report(scene.bench.env.allocator);
    REQUIRE(assets.CreateLevel("/Game/Maps/ExitLevel", report));
    REQUIRE(scene.bench.levels->Open(report.id));
    REQUIRE(assets.Packages().MarkDirty(report.id) && scene.bench.levels->IsDirty());
    CHECK(!scene.content->OffersLevel());

    bool saves = false;
    uint32 asked = 0;
    scene.content->SetLevelSaving(
        ShellSaveContent::SaveLevelCallback::CreateLambda([&saves, &asked]() noexcept {
            ++asked;
            return saves;
        }));
    CHECK(scene.content->OffersLevel());
    REQUIRE(scene.MarkDirty());
    uint32 continued = 0;
    const auto ask = [&scene, &continued]() noexcept {
        scene.exits->ConfirmSave(
            ShellExitPrompts::Continuation::CreateLambda([&continued]() noexcept { ++continued; }));
        return scene.content->List();
    };
    editor::SaveContentList* list = ask();
    REQUIRE(list != nullptr && list->RowCount() == 2);
    CHECK(list->Row(0).id == report.id && list->Row(0).name.View() == "ExitLevel");
    REQUIRE(scene.Press(SaveContentButton::Save));
    CHECK(asked == 1 && continued == 0);

    saves = true;
    list = ask();
    REQUIRE(list != nullptr);
    list->SetChosen(0, false);
    list->SetChosen(1, false);
    REQUIRE(scene.Press(SaveContentButton::Save));
    CHECK(asked == 1 && continued == 1);

    // 레벨만 묻는 길(새 레벨)에는 에셋 행이 없다.
    scene.content->Confirm(
        ShellSaveContent::Continuation::CreateLambda([&continued]() noexcept { ++continued; }),
        editor::SaveContentScope::Level);
    REQUIRE(scene.content->RowCount() == 1);
    scene.content->List()->SetChosen(0, true);
    REQUIRE(scene.Press(SaveContentButton::Save));
    CHECK(asked == 2 && continued == 2);
}

// 치던 칸의 확정이 문서를 dirty로 만들면 그 끝내기에서 저장을 묻는다(dirty는 확정 뒤에 본다).
TEST(ShellExitPrompts_CommitsTypedValueBeforeDirtyCheck) {
    bool marked = false;
    HostExitBench scene;
    scene.log.typing = true;
    HostExitBench* self = &scene;
    scene.log.onCommit = Delegate<void()>::CreateLambda([self, &marked]() noexcept {
        self->log.unapplied = false;
        marked = static_cast<bool>(self->MarkDirty());
    });
    REQUIRE(scene.Start());
    ShellAssetEditors& host = *scene.bench.host;
    const AssetId graph = FixedId(GraphHostId);
    REQUIRE(host.FindWindow(graph)->App().SetFocus(0, *host.FindContent(graph)));
    CHECK(!marked && !scene.content->HasDirty());
    CHECK(!scene.exits->RequestExit());
    CHECK(marked && scene.log.asks == 0);
    REQUIRE(scene.content->Dialog() != nullptr);
    CHECK(scene.content->RowCount() == 1);
    REQUIRE(scene.Press(SaveContentButton::Cancel));
}

// 저장만 묻는 길(33.15절 4 — 폴더 Save All 앞 물음)은 에셋 창의 적용하지 않은 값을 묻지 않는다.
// Save Content가 열려 있는 동안의 끝내기는 무시한다.
TEST(ShellExitPrompts_ConfirmSaveSkipsAssetWindows) {
    HostExitBench scene;
    REQUIRE(scene.Start());
    scene.log.unapplied = true;
    ShellFolderSaving saving(scene.bench.env.allocator, scene.content.Get(),
                             scene.levels->Session(), ShellFolderSaving::SaveLevelCallback());
    saving.SetPrompts(scene.exits.Get());
    int continued = 0;
    const auto ask = [&saving, &continued]() noexcept {
        saving.ConfirmSaveDirty(ShellFolderSaving::Continuation::CreateLambda(
            [&continued]() noexcept { ++continued; }));
    };
    ask();
    CHECK(continued == 1 && scene.log.asks == 0);

    REQUIRE(scene.MarkDirty());
    ask();
    REQUIRE(scene.content->Dialog() != nullptr);
    CHECK(continued == 1 && scene.log.asks == 0);
    CHECK(!scene.exits->RequestExit());
    CHECK(scene.log.asks == 0);
    REQUIRE(scene.Press(SaveContentButton::DontSave));
    CHECK(continued == 2 && scene.log.asks == 0 && !scene.exits->IsExitConfirmed());
}

// 앱 전체 끝내기는 모든 창에 닫기를 요청한다: 에셋 창은 혼자 묻지 않고 남고, 주 창 닫기 요청이
// 살아서 사슬이 그 창을 묻는다.
TEST(ShellExitPrompts_AppQuitAsksThroughTheChain) {
    HostExitBench scene;
    REQUIRE(scene.Start());
    scene.log.unapplied = true;
    scene.Primary().closeRequested = true;
    REQUIRE(HostPressClose(scene.bench, FixedId(GraphHostId)));
    ShellAssetEditors& host = *scene.bench.host;
    CHECK(host.Count() == 1 && scene.log.asks == 0 && !host.IsPrompting());
    CHECK(scene.Primary().closeRequested);

    // UiWindowSet::Run이 하는 차례다: guard가 거절하면 주 창 요청을 지운다.
    CHECK(!scene.exits->RequestExit());
    scene.Primary().closeRequested = false;
    CHECK(scene.log.asks == 1);
    REQUIRE(HostAnswer(scene.log, true));
    CHECK(scene.exits->IsExitConfirmed() && scene.Primary().closeRequested);
}

// 창이 다른 에셋을 저장하다가 끊긴 참조에 막히면 오류 대신 물음을 연다. 아직 저장하지 않았으므로
// 거짓이고, 지우고 저장한다고 답하면 저장된다.
TEST(AssetEditorHost_SaveAnotherAssetAsksAboutMissing) {
    HostExitBench scene;
    scene.bench.withBrokenAsset = true;
    REQUIRE(scene.Start());
    editor::ShellMissingReferences missing(scene.bench.env.allocator, *scene.bench.editing,
                                           scene.bench.shaper);
    scene.bench.host->SetMissingReferences(&missing);
    EditorPackageSet& set = scene.bench.scene.session.Packages();
    const AssetId hero = FixedId(HeroId);
    REQUIRE(set.Open(hero));
    REQUIRE(set.MarkDirty(hero));

    using Button = editor::MissingReferencesButton;
    const auto press = [&](Button button) noexcept {
        ui::CustomDialog* dialog = missing.Dialog();
        return dialog != nullptr && dialog->PressButton(static_cast<usize>(button)) &&
               scene.bench.windows.Step();
    };
    CHECK(!scene.log.window->SaveAsset(hero));
    CHECK(missing.IsPrompting() && missing.FindAsset(hero) != nullptr);
    // 묻는 동안 다시 불러도 물음은 하나다.
    CHECK(!scene.log.window->SaveAsset(hero));
    CHECK(set.Find(hero)->dirty);
    REQUIRE(press(Button::Cancel));
    CHECK(!missing.IsPrompting() && set.Find(hero)->dirty);

    CHECK(!scene.log.window->SaveAsset(hero));
    REQUIRE(press(Button::Remove));
    CHECK(!missing.IsPrompting() && !set.Find(hero)->dirty);
    CHECK(scene.log.window->SaveAsset(hero));
    missing.CloseQuestion();
    scene.bench.host->SetMissingReferences(nullptr);
}

// 딸린 패키지가 끊긴 참조에 막히면 그것을 묻고, 지우고 저장한다고 답하면 창의 에셋까지 저장한다.
TEST(AssetEditorHost_SaveCompanionsAsksAboutMissing) {
    HostExitBench scene;
    scene.bench.withBrokenAsset = true;
    const AssetId hero = FixedId(HeroId);
    const AssetId graph = FixedId(GraphHostId);
    Array<AssetId> companions(scene.bench.env.allocator);
    REQUIRE(companions.TryPushBack(hero));
    scene.log.companions = &companions;
    REQUIRE(scene.Start());
    editor::ShellMissingReferences missing(scene.bench.env.allocator, *scene.bench.editing,
                                           scene.bench.shaper);
    scene.bench.host->SetMissingReferences(&missing);
    EditorPackageSet& set = scene.bench.scene.session.Packages();
    REQUIRE(set.Open(hero));
    REQUIRE(set.MarkDirty(hero));
    REQUIRE(scene.MarkDirty());

    using Button = editor::MissingReferencesButton;
    const auto press = [&](Button button) noexcept {
        ui::CustomDialog* dialog = missing.Dialog();
        return dialog != nullptr && dialog->PressButton(static_cast<usize>(button)) &&
               scene.bench.windows.Step();
    };
    REQUIRE(HostSave(*scene.bench.host, graph));
    CHECK(missing.IsPrompting() && missing.FindAsset(hero) != nullptr);
    REQUIRE(press(Button::Cancel));
    CHECK(set.Find(hero)->dirty && set.Find(graph)->dirty);

    REQUIRE(HostSave(*scene.bench.host, graph));
    REQUIRE(press(Button::Remove));
    CHECK(!missing.IsPrompting() && !set.Find(hero)->dirty && !set.Find(graph)->dirty);
    missing.CloseQuestion();
    scene.bench.host->SetMissingReferences(nullptr);
}

} // namespace shell_asset_editors_tests_file

#endif
