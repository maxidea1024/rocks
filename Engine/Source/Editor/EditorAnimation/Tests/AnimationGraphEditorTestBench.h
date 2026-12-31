#pragma once

#include "../../EditorFramework/Tests/ShellUnsavedEditsTestSupport.h"
#include "../../GraphView/Tests/GraphViewTestCommands.h"
#include "../Private/AssetObject.h"
#include "../Private/Graph/AnimationGraphApplying.h"
#include "../Private/Graph/AnimationGraphChecker.h"
#include "../Private/Graph/AnimationGraphCreate.h"
#include "../Private/Graph/AnimationGraphEditorRegistration.h"
#include "../Private/Graph/AnimationGraphPreferences.h"
#include "../Private/Graph/AnimationGraphWindow.h"
#include "../Private/Preview/AnimationSkeletonPreferences.h"
#include "AnimationBlendEditorTestBench.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationGraphModule.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphTypeHooks.h>
#include <Core/Optional.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorFramework/Rendering/PreviewWorldHost.h>
#include <EditorFramework/Menus/MenuOutlineItem.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphTitleBar.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Object/ModuleRegistration.h>
#include <Platform/File.h>
#include <ToolElements/Controls/Breadcrumb.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>

// 애니메이션 그래프 편집기의 등록, 만들기, 저장, 창 시험이 함께 쓰는 장면이다
// (Docs/Design/AnimationGraph 24장). 블렌드 편집기 장면의 셸 대역과 에셋(스켈레톤, 클립)에 그래프
// 편집 기반과 이 편집기의 등록을 더한다.
namespace rocks::editor::animation_graph_editor_test_support {

using namespace animation_blend_editor_test_support;

inline constexpr StringView GraphPath = "/Game/Moves";
inline constexpr uint64 UnsavedGraphId = 0x9220;
// 노드 왼쪽 위에서 제목을 누를 자리까지다.
inline constexpr Vec2 NodeGrabInset{12, 6};
inline constexpr double FrameSeconds = 1.0 / 60.0;
// 왼쪽에 위아래로 놓인 미리 보기와 Members가 모두 보이는 크기다.
inline constexpr Vec2 GraphScreenSize{800, 600};

// EditorBackend 모듈의 타입을 등록한다. 노드 Details의 대리 객체가 쓴다.
Result<void> RegisterEditorBackendTypes(ModuleRegistration& modules) noexcept;

// app이 시계 delegate를 쥐므로 장면보다 먼저 만들고 늦게 부순다.
struct GraphBenchClock {
    ui::ManualClock clock;
};

struct GraphEditorBench : GraphBenchClock, BlendEditorBench {
    GraphEditorBench() noexcept
        : sets(screen.allocator), commands(screen.allocator), documents(screen.allocator),
          edits(screen.allocator, documents),
          editing(screen.allocator, assets.Packages(), documents, TransactionLimits{},
                  &extensions.AssetPreSave()),
          graphs(screen.allocator, editing, documents), graphCommands(graphs),
          previews(screen.allocator),
          unsaved(screen.allocator, assets.Packages(), platform::PhysicalFileSystem(),
                  assets.assets.session.Layout().SavedDirectory(), previews),
          applied(screen.allocator, editing, unsaved), registration(screen.allocator) {
        ready = ready && sets.ok && StartEditing() && StartCommands() && StartDetails();
        screen.app.SetClock(clock.Function());
        screen.size = GraphScreenSize;
    }

    ~GraphEditorBench() noexcept {
        CloseContent();
        registration.Release();
        extensions.AttachGraphEditing(nullptr);
        nodeDetails.Reset();
    }

    AnimationGraphEditorRegistration::Shell Shell() noexcept {
        return {.extensions = extensions,
                .kinds = kinds,
                .commands = commands,
                .menus = menus,
                .notifications = notifications,
                .preferences = preferences,
                .skeletons = skeletons,
                .viewports = previewModule,
                .relatedAssets = relatedAssets};
    }

    bool Register() noexcept {
        return registration.Register(Shell(), {}).IsOk();
    }

    Result<AssetId> Create(StringView path, AssetId skeleton) noexcept {
        return CreateSkeletonAsset({.allocator = screen.allocator,
                                    .extensions = extensions,
                                    .notifications = notifications},
                                   {.path = path, .type = ObjectTypeIdOf<AnimationGraph>()},
                                   skeleton,
                                   AnimationGraphAssetKind(extensions, registration.Nodes()));
    }

    // 새 그래프를 만들어 창으로 연다.
    bool OpenNew(StringView path = GraphPath) noexcept {
        auto made = Create(path, FixedId(SkeletonId));
        if (!made) {
            return false;
        }

        graphAsset = made.Value();
        return Open();
    }

    // 새 그래프를 저장하지 않은 채 창으로 연다. 만들기 명령은 파일까지 쓴다.
    bool OpenUnsaved(StringView path = GraphPath) noexcept {
        if (!assets.Create<AnimationGraph>(path, UnsavedGraphId)) {
            return false;
        }

        const AssetCreateInitArgs args{.asset = FixedId(UnsavedGraphId),
                                       .object = assets.Asset(UnsavedGraphId),
                                       .packages = assets.Packages()};
        graphAsset = args.asset;
        return AnimationGraphAssetKind(extensions, registration.Nodes())
                   .fill.Execute(args, assets.Asset(SkeletonId))
                   .IsOk() &&
               Open();
    }

    // 창의 재료다. 문서를 열지 못하면 비었다.
    AssetEditorArgs GraphArgs() noexcept {
        AssetEditorArgs args = EditorArgs();
        const auto object = OpenAssetObject(assets.Packages(), graphAsset);
        auto document = editing.OpenDocument(graphAsset);
        CHECK(object && document);
        args.details.document = document ? document.Value() : nullptr;
        args.details.commands = &edits;
        args.details.object = object ? object.Value() : ObjectHandle();
        args.graphs = &graphs;
        args.graphCommands = &graphCommands;
        args.bindings = &commands.Bindings();
        args.appliedEdits = &applied;
        args.preview.worlds = previewWorlds;
        return args;
    }

    // 셸 host처럼 graphAsset의 창 내용을 만들어 화면에 단다.
    bool Open() noexcept {
        auto made = extensions.MakeAssetEditor(ObjectTypeIdOf<AnimationGraph>(), GraphArgs());
        if (!made) {
            return false;
        }

        content = Move(made.Value());
        graphWindow = registration.FindWindow(content.docks.Get());
        return graphWindow && root->TryAddChild(content.element) && Frame();
    }

    // host가 창을 닫는 순서다. 두 번째 호출은 할 일이 없다.
    void CloseContent() noexcept {
        if (content.release.IsBound()) {
            content.release.Execute();
        }

        if (content.element) {
            CHECK(root->RemoveChild(*content.element));
        }

        content = {};
        graphWindow.Reset();
    }

    bool Frame() noexcept {
        clock.Advance(FrameSeconds);
        screen.app.BeginFrame();
        applied.Tick();
        unsaved.Tick();
        if (updates) {
            registration.Tick();
        }

        return screen.Paint();
    }

    // 검색 칸의 글을 text로 바꿔 친다. SearchBox::SetText는 바뀐 것을 알리지 않는다.
    bool TypeSearch(ui::SearchBox& search, StringView text) noexcept {
        ui::EditableText& editor = search.Box()->Editor();
        if (!screen.app.SetFocus(0, search)) {
            return false;
        }

        editor.SelectAllText();
        bool isTyped = !text.IsEmpty() ||
                       (screen.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Backspace)) &&
                        screen.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Backspace)));
        for (usize index = 0; isTyped && index < text.ByteCount(); ++index) {
            isTyped = static_cast<bool>(screen.app.RouteKey(
                0, input::InputEvent::Text(static_cast<uint8>(text.Data()[index]))));
        }

        clock.Advance(ui::SearchBoxChangeDelaySeconds * 2.0);
        return isTyped && Frame() && Frame();
    }

    const AnimationGraphChecker& Checker() const noexcept {
        return graphWindow->Checker();
    }

    AnimationGraphApplying& Applying() const noexcept {
        return *graphWindow->Applying();
    }

    // 미리 보기 에셋을 쓴 횟수다.
    uint32 PreviewWrites() const noexcept {
        return previews.previewCalls;
    }

    GraphCanvas& Canvas() noexcept {
        return *graphWindow->Canvas();
    }

    // 이동 줄의 index번째 조각이다.
    StringView Crumb(usize index) noexcept {
        const ui::Breadcrumb* const trail = graphWindow->TitleBar()->Trail();
        return index < trail->CrumbCount() ? trail->CrumbText(index) : StringView();
    }

    // 보이는 그래프를 fn(그래프)으로 본다.
    template <class Fn>
    bool ReadShown(Fn&& fn) noexcept {
        auto read = Canvas().Model()->Read();
        const nodegraph::Graph* const graph =
            read ? read.Value().View().FindGraph(Canvas().Graph()) : nullptr;
        if (graph != nullptr) {
            fn(*graph);
        }

        return graph != nullptr;
    }

    usize NodeCount() noexcept {
        usize count = 0;
        CHECK(
            ReadShown([&](const nodegraph::Graph& graph) noexcept { count = graph.nodes.Size(); }));
        return count;
    }

    usize EdgeCount() noexcept {
        usize count = 0;
        CHECK(
            ReadShown([&](const nodegraph::Graph& graph) noexcept { count = graph.edges.Size(); }));
        return count;
    }

    // 보이는 그래프에서 종류가 key인 마지막 노드다. 없으면 빈 id다.
    Guid FindNode(StringView key) noexcept {
        const Name type = registration.Nodes().Documents().Catalog().FindName(key);
        Guid found{};
        CHECK(ReadShown([&](const nodegraph::Graph& graph) noexcept {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                found = node.type == type ? node.id : found;
            }
        }));
        return found;
    }

    // 노드 메뉴에서 displayName을 골라 넣는다.
    bool AddFromMenu(StringView displayName, Vec2 at) noexcept {
        if (!Canvas().OpenActionMenu(at, {})) {
            return false;
        }

        GraphActionMenu* const menu = Canvas().OpenedActionMenu();
        for (usize index = 0; menu != nullptr && index < menu->EntryCount(); ++index) {
            if (menu->EntryAt(index).displayName == displayName) {
                return menu->ChooseEntry(index) && Frame() && LeaveNodeName();
            }
        }

        return false;
    }

    // 새로 만든 노드에 저절로 열린 이름 칸을 닫는다. 열려 있으면 제목을 누를 때 칸이 받는다.
    bool LeaveNodeName() noexcept {
        if (Canvas().RenamingNode() == Guid{}) {
            return true;
        }

        return screen.Key(input::Key::Escape) && Frame() && Canvas().RenamingNode() == Guid{};
    }

    bool Execute(const nodegraph::GraphCommandList& list) noexcept {
        return Canvas().Model()->Execute(list, Text::FromValue("Edit")).IsSuccess() && Frame();
    }

    bool Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        auto source = assets.env.names.TryIntern(fromPin);
        auto target = assets.env.names.TryIntern(toPin);
        nodegraph::GraphCommandList list(screen.allocator);
        return source && target &&
               list.Connect(Canvas().Graph(), {.fromNode = from,
                                               .fromPin = source.Value(),
                                               .toNode = to,
                                               .toPin = target.Value()}) &&
               Execute(list);
    }

    // node를 문서에서 옮긴다. 내용은 바뀌지 않는다.
    bool MoveNode(Guid node, Vec2 to) noexcept {
        nodegraph::NodeLayout place(screen.allocator);
        place.node = node;
        place.position = to;
        nodegraph::GraphCommandList list(screen.allocator);
        return list.SetLayout(Canvas().Graph(), node, place) && Execute(list);
    }

    // 클립 노드가 clip을 재생하게 한다.
    bool SetClip(Guid node, AssetId clip) noexcept {
        nodegraph::NodePropertyWriter writer(screen.allocator,
                                             GeneratedType<AnimationClipNodeProperties>::Schema());
        if (!writer.WriteGuid("clip", clip.value)) {
            return false;
        }

        auto bytes = writer.Finish();
        nodegraph::GraphCommandList list(screen.allocator);
        return bytes && list.SetNodeProperties(Canvas().Graph(), node, bytes.Value().View()) &&
               Execute(list);
    }

    // 결과 노드에 클립 노드를 잇는다. 넣은 노드를 준다. 실패하면 빈 id다.
    Guid AddClip(uint64 clip) noexcept {
        const Guid result = FindNode(AnimationOutputNodeKey);
        if (!AddFromMenu("Play Clip", {-300, 0})) {
            return {};
        }

        const Guid node = FindNode(AnimationClipNodeKey);
        return SetClip(node, FixedId(clip)) && Connect(node, "Pose", result, "Result") ? node
                                                                                       : Guid{};
    }

    // 노드를 화면 가운데로 옮겨 제목을 두 번 누른다. 상자가 아닌 노드는 가운데를 누른다. 테두리
    // 노드의 가장자리는 잇는 자리다.
    bool DoubleClick(Guid node) noexcept {
        if (!Canvas().JumpToNode(node) || !Frame()) {
            return false;
        }

        const GraphNodeElement* const element = Canvas().FindNodeElement(node);
        const Optional<Box2<float>> bounds = Canvas().NodeBounds(node);
        if (element == nullptr || !bounds) {
            return false;
        }

        const bool box = element->Content().form == GraphNodeForm::Box;
        const Vec2 panel =
            Canvas().View().GraphToPanel(box ? bounds->min + NodeGrabInset : bounds->Center());
        const Vec2 at = Canvas().GetGeometry().render.Apply(panel);
        return screen.Click(at) &&
               screen.Send(ui::PointerEventType::Down, at, input::MouseButton::Left, 2) &&
               screen.Up(at) && Frame();
    }

    // 저장 전 hook을 거치는 셸 저장이다.
    Result<void> Save(AssetDiagnostic* failure = nullptr) noexcept {
        auto scope = assets.assets.session.BeginWrite();
        return scope ? editing.Save(graphAsset, scope.Value().Lock(), {}, nullptr, failure)
                     : Result<void>::Failure(scope.Error());
    }

    // 그래프 에셋을 fn(에셋)으로 본다.
    template <class Fn>
    bool ReadGraph(Fn&& fn) noexcept {
        const auto object = OpenAssetObject(assets.Packages(), graphAsset);
        return object && ReadObject<AnimationGraph>(assets.Packages().Registry(),
                                                    assets.Packages().Access(), object.Value(),
                                                    [&](const AnimationGraph& graph) noexcept {
                                                        fn(graph);
                                                        return Result<void>::Success();
                                                    });
    }

    editor::test::GraphViewTestCommands sets;
    EditorCommands commands;
    CommandSetToken genericToken;
    CommandSetToken graphToken;
    EditDocuments documents;
    EditCommands edits;
    AssetEditing editing;
    GraphEditing graphs;
    GraphCommands graphCommands;
    // 셸의 적용한 상태와 그것을 보이는 화면의 대역이다.
    shell_unsaved_edits_test::FakeEditsHost previews;
    ShellUnsavedEdits unsaved;
    ShellAppliedEdits applied;
    // 열린 창이 모두 나눠 쓰는 사용자 설정이다. 설정 파일에 붙지 않았다.
    AnimationGraphPreferences preferences;
    AnimationSkeletonPreferences skeletons;
    AnimationGraphEditorRegistration registration;
    ShellExtensionToken nodeDetails;
    AssetEditorContent content;
    SharedPtr<AnimationGraphWindow> graphWindow;
    AssetId graphAsset{};
    // 미리 보기의 World를 만들 서비스와 조명 설정을 맡은 모듈이다. null이면 장면이나 설정 탭이
    // 없다.
    PreviewWorldHost* previewWorlds = nullptr;
    EditorViewportModuleApi* previewModule = nullptr;
    // 연 에셋의 기록이다. 있으면 창에 관련 에셋 줄이 있다.
    RelatedAssetHistory* relatedAssets = nullptr;
    // 세부 내용의 대상을 바꾼 횟수와 마지막 대상의 수다.
    int32 retargets = 0;
    usize targets = 0;
    int32 graphDetailsMade = 0;
    int32 graphDetailsReleased = 0;
    // 거짓이면 창을 갱신하지 않는다. 창 없이 저장하는 때처럼 자동 검사가 돌지 않는다.
    bool updates = true;

private:
    bool StartEditing() noexcept {
        // 블렌드 장면의 편집 기반을 이 장면의 것으로 바꾼다. 패키지 집합에는 하나만 붙는다.
        assets.edits.Release();
        assets.editing.Reset();
        assets.document = nullptr;
        const bool started =
            RegisterAnimationGraphTypes(assets.env.modules).IsOk() &&
            RegisterEditorBackendTypes(assets.env.modules).IsOk() &&
            RegisterAnimationGraphTypeHooks(nullptr, assets.assets.hooks, assets.hooks).IsOk() &&
            editing.Start().IsOk() && graphs.Start().IsOk();
        extensions.AttachGraphEditing(&graphs);
        unsaved.Start();
        return started;
    }

    bool StartCommands() noexcept {
        auto generic = commands.RegisterSet(GenericCommandSetName, sets.generic);
        auto graph = commands.RegisterSet(GraphEditorCommandSetName, sets.graphEditor);
        if (!generic || !graph) {
            return false;
        }

        genericToken = Move(generic.Value());
        graphToken = Move(graph.Value());
        return true;
    }

    // 대상을 바꿀 수 있는 세부 내용으로 바꾼다.
    bool StartDetails() noexcept {
        details.Reset();
        auto made = extensions.RegisterAssetDetails(
            {.make = AssetDetailsFactory::CreateLambda(
                 [this](const AssetDetailsArgs&) noexcept { return MakeGraphDetails(); }),
             .lease = {}});
        if (!made) {
            return false;
        }

        nodeDetails = Move(made.Value());
        return true;
    }

    Result<AssetDetailsContent> MakeGraphDetails() noexcept {
        using Made = Result<AssetDetailsContent>;
        auto frame = SharedPtr<ui::Frame>::TryMake(screen.allocator, screen.allocator);
        if (!frame) {
            return Made::Failure(frame.Error());
        }

        ++graphDetailsMade;
        return Made::Success(
            {.element = SharedPtr<ui::Element>(frame.Value()),
             .release =
                 Delegate<void()>::CreateLambda([this]() noexcept { ++graphDetailsReleased; }),
             .retarget = Delegate<Result<void>(const AssetDetailsTargets&)>::CreateLambda(
                 [this](const AssetDetailsTargets& shown) noexcept {
                     ++retargets;
                     targets = shown.objects.Size();
                     return Result<void>::Success();
                 })});
    }
};

} // namespace rocks::editor::animation_graph_editor_test_support
