#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphSelfCheck.h"

#include "../AssetObject.h"
#include "../EditorAnimationLog.h"
#include "../Preview/AnimationPreviewPanel.h"
#include "../SelfCheckAssets.h"
#include "../SkeletonAssetCreate.h"
#include "AnimationGraphApplying.h"
#include "AnimationGraphChecker.h"
#include "AnimationGraphCreate.h"
#include "AnimationGraphWindow.h"
#include "Members/AnimationGraphMemberDragOperation.h"
#include "Members/AnimationGraphMemberRow.h"
#include "Members/AnimationGraphMembersView.h"
#include "Preview/AnimationGraphPreview.h"
#include "Preview/AnimationGraphPreviewValues.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationValueType.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <Base/Guid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorFramework/Shell/AssetEditorSampleArgs.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNavigator.h>
#include <GraphView/GraphNodeActivityKind.h>
#include <GraphView/GraphViewModel.h>
#include <GraphView/GraphViewRead.h>
#include <Input/InputEvent.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Object/NativeClass.h>
#include <Platform/Clock.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

namespace rocks::editor {

namespace animation_graph_self_check {

constexpr StringView EditorName = "Animation graph editor";
constexpr StringView IdleClipPath = "/Game/SelfTest/A_SelfTestGraphIdle";
constexpr StringView WalkClipPath = "/Game/SelfTest/A_SelfTestGraphWalk";
constexpr usize ClipCount = 2;
constexpr uint32 ClipFrames = 30;
constexpr StringView ParameterName = "Moving";
constexpr StringView IdleName = "Idle";
constexpr StringView WalkName = "Walk";
constexpr StringView IdleCapture = "AnimationGraphWindowIdle.ppm";
constexpr StringView WalkCapture = "AnimationGraphWindowWalk.ppm";
// 노드 메뉴에 보이는 이름이다.
constexpr StringView MachineItem = "State Machine";
constexpr StringView StateItem = "State";
constexpr StringView ClipItem = "Play Clip";
constexpr StringView GetterPin = "Value";
constexpr StringView BoolGetterKey = "Animation.Parameter.Bool";
// 결과 노드의 왼쪽에 새 노드를 두는 거리다.
constexpr float BesideResult = 320.0f;
// 상태 기계의 시작에서 상태들까지의 거리다.
constexpr Vec2 IdleOffset{220.0f, -40.0f};
constexpr Vec2 WalkOffset{560.0f, -40.0f};
// 메시와 클립을 읽고 처음 보는 셰이더를 컴파일하는 시간의 상한이다. 닿으면 실패다.
constexpr uint64 PlayTimeoutSeconds = 300;

// 창의 그래프를 채우고 보는 검사다.
class GraphCheck {
public:
    GraphCheck(const AnimationGraphSelfCheckArgs& args,
               const PanelSelfCheckContext& context) noexcept
        : args_(args), window_(args.window), context_(context) {
    }

    bool Run() noexcept {
        const ui::DockManager& docks = *window_.Docks();
        Expect(docks.IsOpen(AnimationGraphEditorGraphTab) &&
                   docks.IsOpen(AnimationGraphEditorMembersTab) &&
                   docks.IsOpen(AnimationGraphEditorDetailsTab) &&
                   docks.IsOpen(AnimationGraphEditorViewportTab),
               "the graph, Members, Details and viewport tabs are open");
        if (!context_.scratchProject) {
            CheckSaved();
        } else if (Expect(context_.capture.IsBound() && context_.drawFrames.IsBound() &&
                              window_.Canvas() != nullptr && window_.Members() != nullptr,
                          "the window can be drawn and edited") &&
                   Fill()) {
            Play();
        }

        return passed_;
    }

private:
    bool Expect(bool condition, StringView check) noexcept {
        ExpectSelfCheck(condition, EditorName, check, passed_);
        return condition;
    }

    bool Draw() noexcept {
        return context_.drawFrames.Execute();
    }

    GraphCanvas& Canvas() const noexcept {
        return *window_.Canvas();
    }

    // ---- 다시 연 그래프 ----
    void CheckSaved() noexcept {
        Expect(HasNoErrors() && !window_.Applying()->HasUnapplied(),
               "the saved graph has no errors and nothing to apply");
        Expect(HasSavedProgram(), "the saved graph plays the two clips");
        Expect(HasLinkedCondition(), "the saved condition is still linked");
        const AnimationGraphMember* const parameter =
            FindMember(AnimationGraphMemberKind::Parameter, ParameterName);
        Expect(parameter != nullptr && parameter->type == AnimationValueType::Bool,
               "the saved parameter is still a bool");
        Expect(FindMember(AnimationGraphMemberKind::Graph, IdleName) != nullptr &&
                   FindMember(AnimationGraphMemberKind::Graph, WalkName) != nullptr,
               "the saved states are still there");
    }

    // 마지막 검사가 지금 문서의 것이고 오류가 없는지다. 검사하지 못한 그래프에도 오류의 수는 0이다.
    bool HasNoErrors() const noexcept {
        const AnimationGraphChecker& checker = window_.Checker();
        return checker.IsCurrent() && (checker.State() == AnimationGraphCheckState::Valid ||
                                       checker.State() == AnimationGraphCheckState::Warnings);
    }

    // 컴파일러는 쓰이는 노드의 클립만 프로그램에 담으므로, 상태들이 이어져 있어야 둘이다.
    bool HasSavedProgram() const noexcept {
        bool isComplete = false;
        EditorPackageSet& packages = args_.assets.Packages();
        const auto read = ReadObject<AnimationGraph>(
            packages.Registry(), packages.Access(), args_.object,
            [&](const AnimationGraph& graph) noexcept {
                isComplete = !graph.program.IsEmpty() && graph.clips.Size() == ClipCount;
                return Result<void>::Success();
            });
        return read && isComplete;
    }

    bool HasLinkedCondition() const noexcept {
        const Name type = args_.nodes.Catalog().FindName(AnimationConditionOutputNodeKey);
        const auto read = Canvas().Model()->Read();
        if (!read) {
            return false;
        }

        for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                if (node.type == type) {
                    return !graph.edges.IsEmpty();
                }
            }
        }

        return false;
    }

    const AnimationGraphMember* FindMember(AnimationGraphMemberKind kind,
                                           StringView name) const noexcept {
        for (const AnimationGraphMember& member : window_.Members()->Model().Members()) {
            if (member.kind == kind && member.name.View() == name) {
                return &member;
            }
        }

        return nullptr;
    }

    // ---- 채우기 ----
    bool Fill() noexcept {
        return Expect(MakeClips(), "two clips are made for the skeleton of the graph") &&
               Expect(AddParameter(), "a parameter is added, named and made a bool") &&
               Expect(AddMachine(), "a state machine is added and drives the result") &&
               Expect(AddStates(), "two named states are added and linked") &&
               Expect(FillState(idle_, idleClip_) && FillState(walk_, walkClip_),
                      "each state plays its clip") &&
               Expect(FillCondition(), "the parameter dropped on the condition decides it") &&
               Expect(ShowMachine() && HasNoErrors(), "the filled graph has no errors");
    }

    bool MakeClips() noexcept {
        ObjectHandle skeleton;
        EditorPackageSet& packages = args_.assets.Packages();
        const auto read =
            ReadObject<AnimationGraph>(packages.Registry(), packages.Access(), args_.object,
                                       [&](const AnimationGraph& graph) noexcept {
                                           skeleton = graph.skeleton.Handle();
                                           return Result<void>::Success();
                                       });
        return read && MakeClip(IdleClipPath, skeleton, idleClip_) &&
               MakeClip(WalkClipPath, skeleton, walkClip_);
    }

    bool MakeClip(StringView path, ObjectHandle skeleton, AssetId& out) noexcept {
        const auto clip =
            MakeSelfCheckClip(args_.assets, path, skeleton, ClipFrames, args_.allocator);
        const auto asset = clip ? AssetOfObject(args_.assets.Packages(), clip.Value())
                                : Result<AssetId>::Failure(clip.Error());
        if (!asset) {
            Log::Error(LogEditorAnimation, "The self check could not make {Path} ({Error})", path,
                       ErrorCodeName(asset.Error()));
            return false;
        }

        out = asset.Value();
        return true;
    }

    bool AddParameter() noexcept {
        AnimationGraphMembersView& members = *window_.Members();
        members.AddParameter(0);
        parameter_ = members.SelectedKey();
        if (parameter_ == NoAnimationGraphMemberKey || !Draw()) {
            return false;
        }

        // 새 줄은 이름 칸이 열린 채다. 닫아야 확정한 이름이 줄에 보인다.
        const AnimationGraphMemberRow* const row = members.RowFor(parameter_);
        if (row == nullptr || !row->Label()->IsInEditMode()) {
            return false;
        }

        row->Label()->CancelEditMode();
        members.CommitName(parameter_, ParameterName);
        members.CommitType(parameter_, AnimationValueType::Bool);
        if (!Draw()) {
            return false;
        }

        const AnimationGraphMember* const added = members.Model().Find(parameter_);
        return added != nullptr && added->name.View() == ParameterName &&
               added->type == AnimationValueType::Bool;
    }

    bool AddMachine() noexcept {
        machine_ = AddBesideResult(MachineItem);
        return machine_ != Guid{} &&
               Connect(machine_, "Pose", Find(AnimationOutputNodeKey), "Result");
    }

    bool AddStates() noexcept {
        if (!Enter(machine_)) {
            return false;
        }

        machineGraph_ = Canvas().Graph();
        const Guid entry = Find(AnimationStateEntryNodeKey);
        const Optional<Box2<float>> place = Canvas().NodeBounds(entry);
        if (!place) {
            return false;
        }

        idle_ = Add(StateItem, place->max + IdleOffset, IdleName);
        walk_ = Add(StateItem, place->max + WalkOffset, WalkName);
        if (idle_ == Guid{} || walk_ == Guid{} || !Connect(entry, "Out", idle_, "In") ||
            !Connect(idle_, "Out", walk_, "In")) {
            return false;
        }

        // 두 상태를 이으면 그 사이에 전이 노드가 생긴다.
        transition_ = Find(AnimationStateTransitionNodeKey);
        return transition_ != Guid{};
    }

    bool FillState(Guid state, AssetId clip) noexcept {
        if (!ShowMachine() || !Enter(state)) {
            return false;
        }

        const Guid node = AddBesideResult(ClipItem);
        nodegraph::NodePropertyWriter writer(args_.allocator,
                                             GeneratedType<AnimationClipNodeProperties>::Schema());
        if (node == Guid{} || !writer.WriteGuid("clip", clip.value)) {
            return false;
        }

        auto bytes = writer.Finish();
        nodegraph::GraphCommandList list(args_.allocator);
        return bytes &&
               list.SetNodeProperties(Canvas().Graph(), node, bytes.Value().View()).IsOk() &&
               Execute(list) && Connect(node, "Pose", Find(AnimationOutputNodeKey), "Result");
    }

    // Members에서 파라미터를 끌어 전이의 조건 그래프에 놓는다.
    bool FillCondition() noexcept {
        if (!ShowMachine() || !Enter(transition_)) {
            return false;
        }

        auto drag = SharedPtr<AnimationGraphMemberDragOperation>::TryMake(
            args_.allocator, window_.Members()->Shaper(), args_.asset, parameter_);
        const Guid result = Find(AnimationConditionOutputNodeKey);
        const Optional<Vec2> spot = SideOf(result);
        if (!drag || !spot) {
            return false;
        }

        GraphCanvas& canvas = Canvas();
        const ui::DragEvent event{
            .pointer = {ui::PointerEventType::Move,
                        canvas.GetGeometry().render.Apply(canvas.View().GraphToPanel(*spot))},
            .modifiers = {},
            .operation = drag.Value()};
        if (canvas.OnDragOver(event) != ui::DragOverReply::Accept || !canvas.OnDrop(event) ||
            !Draw()) {
            return false;
        }

        const Guid getter = Find(BoolGetterKey);
        return getter != Guid{} && Connect(getter, GetterPin, result, "Result");
    }

    // ---- 재생 ----
    void Play() noexcept {
        AnimationGraphPreview& preview = *window_.Preview();
        if (!Expect(preview.Panel() != nullptr && preview.Panel()->HasScene(),
                    "the preview has a scene")) {
            return;
        }

        preview.SetPlaying(true);
        Expect(DrawUntilOnlyRuns(idle_, walk_), "the preview plays the Idle state");
        Expect(context_.capture.Execute(IdleCapture), "the running Idle state is captured");

        NamePool* const names = args_.assets.Packages().Registry().Names();
        const auto name = names != nullptr ? names->TryIntern(ParameterName)
                                           : Result<Name>::Failure(ErrorCode::NotReady);
        if (!Expect(name.IsOk(), "the parameter has a name")) {
            return;
        }

        AnimationGraphValue moving;
        moving.boolValue = true;
        preview.GiveValue(AnimationGraphPreviewValues::MainScope, name.Value(),
                          AnimationValueType::Bool, moving);
        Expect(DrawUntilOnlyRuns(walk_, idle_), "the parameter moves the preview to Walk");
        Expect(context_.capture.Execute(WalkCapture), "the running Walk state is captured");

        Expect(window_.Applying()->HasUnapplied(), "the new graph waits to be applied");
        Expect(window_.Commands()->Execute(AnimationGraphEditorCompileCommand) && Draw() &&
                   !window_.Applying()->HasUnapplied(),
               "Compile applies the graph");
    }

    // running만 돌 때까지 그린다. 섞는 동안에는 앞 상태도 돈다. 기다림의 끝은 화면의 상태가 정하고,
    // 시간은 상한일 뿐이다.
    bool DrawUntilOnlyRuns(Guid running, Guid still) noexcept {
        const uint64 start = platform::MonotonicTicks();
        const uint64 limit = PlayTimeoutSeconds * platform::MonotonicTickFrequency();
        do {
            if (!Draw()) {
                return false;
            }

            if (Canvas().NodeActivity(running).kind == GraphNodeActivityKind::Running &&
                Canvas().NodeActivity(still).kind != GraphNodeActivityKind::Running) {
                return true;
            }
        } while (platform::MonotonicTicks() - start < limit);

        return false;
    }

    // ---- 캔버스 조작 ----
    bool Enter(Guid node) noexcept {
        return window_.Navigator().Enter(node) && Draw();
    }

    bool ShowMachine() noexcept {
        return window_.Navigator().Open(machineGraph_) && Draw() && Canvas().FitAll() && Draw();
    }

    // 지금 그래프에서 종류가 key인 첫 노드다. 없으면 빈 id다.
    Guid Find(StringView key) noexcept {
        const Name type = args_.nodes.Catalog().FindName(key);
        const auto read = Canvas().Model()->Read();
        const nodegraph::Graph* const graph =
            read ? read.Value().View().FindGraph(Canvas().Graph()) : nullptr;
        if (graph != nullptr) {
            for (const nodegraph::GraphNode& node : graph->nodes) {
                if (node.type == type) {
                    return node.id;
                }
            }
        }

        return {};
    }

    // node의 왼쪽 자리다. 없는 노드면 비어 있다.
    Optional<Vec2> SideOf(Guid node) const noexcept {
        const Optional<Box2<float>> bounds = Canvas().NodeBounds(node);
        return bounds ? Optional<Vec2>(bounds->min - Vec2{BesideResult, 0.0f}) : Optional<Vec2>();
    }

    Guid AddBesideResult(StringView item) noexcept {
        const Optional<Vec2> at = SideOf(Find(AnimationOutputNodeKey));
        return at ? Add(item, *at) : Guid{};
    }

    // 노드 메뉴로 노드를 만든다. name이 있으면 저절로 열린 이름 칸에 써서 확정하고, 없으면 이름
    // 칸을 닫는다. 실패하면 빈 id다.
    Guid Add(StringView item, Vec2 at, StringView name = {}) noexcept {
        GraphCanvas& canvas = Canvas();
        if (!canvas.OpenActionMenu(at, {}) || !Choose(item) || !Draw() ||
            canvas.Selection().Count() != 1) {
            return {};
        }

        const Guid added = *canvas.Selection().begin();
        return FinishName(added, name) ? added : Guid{};
    }

    bool Choose(StringView item) noexcept {
        GraphActionMenu* const menu = Canvas().OpenedActionMenu();
        for (usize index = 0; menu != nullptr && index < menu->EntryCount(); ++index) {
            if (menu->EntryAt(index).displayName == item) {
                return menu->ChooseEntry(index);
            }
        }

        return false;
    }

    bool FinishName(Guid node, StringView name) noexcept {
        GraphCanvas& canvas = Canvas();
        const bool isOpen = canvas.RenamingNode() == node;
        if (name.IsEmpty()) {
            return !isOpen || (PressKey(input::Key::Escape) && canvas.RenamingNode() == Guid{});
        }

        return isOpen && canvas.NodeRenameBox()->Editor().SetText(name) &&
               PressKey(input::Key::Enter) && canvas.RenamingNode() == Guid{};
    }

    bool PressKey(input::Key key) noexcept {
        ui::Application* const application = ui::Application::Find(Canvas());
        const auto handled = application != nullptr
                                 ? application->RouteKey(0, input::InputEvent::KeyDown(key))
                                 : Result<bool>::Failure(ErrorCode::NotReady);
        return handled && handled.Value() && Draw();
    }

    bool Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        NamePool* const names = args_.assets.Packages().Registry().Names();
        if (names == nullptr || from == Guid{} || to == Guid{}) {
            return false;
        }

        const auto source = names->TryIntern(fromPin);
        const auto target = names->TryIntern(toPin);
        nodegraph::GraphCommandList list(args_.allocator);
        return source && target &&
               list.Connect(Canvas().Graph(), {.fromNode = from,
                                               .fromPin = source.Value(),
                                               .toNode = to,
                                               .toPin = target.Value()}) &&
               Execute(list);
    }

    bool Execute(const nodegraph::GraphCommandList& list) noexcept {
        return Canvas().Model()->Execute(list, Invariant("Self Check Edit")).IsSuccess() && Draw();
    }

    const AnimationGraphSelfCheckArgs& args_;
    AnimationGraphWindow& window_;
    const PanelSelfCheckContext& context_;
    AssetId idleClip_{};
    AssetId walkClip_{};
    uint64 parameter_ = NoAnimationGraphMemberKey;
    Guid machineGraph_{};
    Guid machine_{};
    Guid idle_{};
    Guid walk_{};
    Guid transition_{};
    bool passed_ = true;
};

// 메시의 스켈레톤 에셋이다.
Result<AssetId> SkeletonOfMesh(EditorPackageSet& packages, AssetId mesh) noexcept {
    const auto object = OpenAssetObject(packages, mesh);
    if (!object) {
        return Result<AssetId>::Failure(object.Error());
    }

    ObjectHandle skeleton;
    const auto read =
        ReadObject<SkeletalMesh>(packages.Registry(), packages.Access(), object.Value(),
                                 [&](const SkeletalMesh& value) noexcept {
                                     skeleton = value.skeleton.Handle();
                                     return Result<void>::Success();
                                 });
    return read ? AssetOfObject(packages, skeleton) : Result<AssetId>::Failure(read.Error());
}

} // namespace animation_graph_self_check

Result<AssetId> MakeAnimationGraphSample(const SkeletonAssetCreateServices& services,
                                         AnimationGraphEditorNodes& nodes,
                                         const AssetEditorSampleArgs& args) noexcept {
    EditorAssetSession* const session = services.extensions.AssetSession();
    if (session == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    const auto skeleton =
        animation_graph_self_check::SkeletonOfMesh(session->Packages(), args.skeletalMesh);
    if (!skeleton) {
        return Result<AssetId>::Failure(skeleton.Error());
    }

    const SkeletonAssetKind made = AnimationGraphAssetKind(services.extensions, nodes);
    const SkeletonAssetKind sample{
        .type = made.type,
        .defaultName = made.defaultName,
        .failed = made.failed,
        .fill = SkeletonAssetKind::Fill::CreateLambda(
            [&made, &args](const AssetCreateInitArgs& init, ObjectHandle object) noexcept {
                auto filled = made.fill.Execute(init, object);
                return filled ? WriteObject<AnimationGraph>(
                                    init.packages.Registry(), init.packages.Access(), init.object,
                                    [&args](AnimationGraph& graph) noexcept {
                                        return graph.previewMesh.TryAssign(args.skeletalMesh, {});
                                    })
                              : Move(filled);
            })};
    return CreateSkeletonAsset(services, {.path = args.path, .type = made.type}, skeleton.Value(),
                               sample);
}

bool RunAnimationGraphSelfCheck(const AnimationGraphSelfCheckArgs& args,
                                const PanelSelfCheckContext& context) noexcept {
    return animation_graph_self_check::GraphCheck(args, context).Run();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
