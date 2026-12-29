#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphNodeLayout.h"

#include "../AssetObject.h"
#include "../Details/AnimationCells.h"
#include "../EditorAnimationLog.h"
#include "../Slots/AnimationSlotManagerPanel.h"
#include "AnimationGraphAssetMatch.h"
#include "AnimationGraphSignatures.h"
#include "Members/AnimationGraphMemberNameCell.h"
#include "Members/AnimationGraphMembersView.h"

#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationBlendSampleProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCallGraphProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipSampleProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationPlayRandomProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateAliasProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateTransitionProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateValueProperties.generated.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphSignature.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.generated.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <GraphView/GraphPinValueField.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphNodeName.h>
#include <NodeGraph/GraphReadView.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/Styles/CoreIcons.h>

namespace rocks::editor {

namespace animation_graph_node_layout {

using ElementResult = Result<SharedPtr<ui::Element>>;

constexpr StringView NamePath = "properties.name";
constexpr StringView SlotPath = "properties.slot";
constexpr StringView InputsPath = "properties.inputs";
constexpr StringView ParametersPath = "properties.parameters";

constexpr StringView InputPoseCategory = "Input Pose";
constexpr StringView ParametersCategory = "Parameters";
constexpr StringView PinsCategory = "Inputs";
// 설명 줄의 범주다(GraphNodeObject).
constexpr StringView NodeCategory = "Node";

constexpr TextLiteral InputPoseText = Loc("AnimationGraphEditor.Details.InputPose", "Input Pose");
constexpr TextLiteral ParametersText = Loc("AnimationGraphEditor.Details.Parameters", "Parameters");
constexpr TextLiteral PinsText = Loc("AnimationGraphEditor.Details.Inputs", "Inputs");
constexpr TextLiteral NameText = Loc("AnimationGraphEditor.Details.Name", "Name");
constexpr TextLiteral InputPoseNameToolTip =
    Loc("AnimationGraphEditor.Details.InputPoseNameToolTip",
        "The name of the pin that gives this pose on nodes that call this animation graph.");
constexpr TextLiteral LockedNameToolTip =
    Loc("AnimationGraphEditor.Details.LockedNameToolTip",
        "Each node needs its own name. Select one node to change its name.");
constexpr TextLiteral ParameterToolTip =
    Loc("AnimationGraphEditor.Details.ParameterToolTip",
        "Shows this parameter as an input pin of the node. Without a pin, the called animation "
        "graph uses its default value.");
constexpr TextLiteral UnreadableCallText =
    Loc("AnimationGraphEditor.Details.UnreadableCall",
        "The parameters of the called animation graph could not be read.");
constexpr TextLiteral ShowPinTitle =
    Loc("AnimationGraphEditor.Details.ShowParameterPin", "Show Parameter Pin");
constexpr TextLiteral HidePinTitle =
    Loc("AnimationGraphEditor.Details.HideParameterPin", "Hide Parameter Pin");
constexpr TextLiteral PinFailedText = Loc("AnimationGraphEditor.Details.ParameterPinFailed",
                                          "The parameter pin could not be changed");

ElementResult NotReady() noexcept {
    return ElementResult::Failure(ErrorCode::NotReady);
}

// path를 out의 뒤에 더한다.
Result<void> AddPath(StringView path, Array<String>& out, Allocator& allocator) noexcept {
    String copy(allocator);
    auto added = copy.TryAssign(path);
    return added ? out.TryPushBack(Move(copy)) : Move(added);
}

// 스켈레톤이나 부르는 관계를 따지는 에셋 칸의 경로를 out에 모은다. 앞 노드가 더한 것은 두고, 없는
// 것만 더한다.
Result<void> CollectAssetPaths(const InstancedStruct<>& properties, Array<String>& out,
                               Allocator& allocator) noexcept {
    if (const auto* const random = properties.Get<AnimationPlayRandomProperties>()) {
        for (usize index = out.Size(); index < random->entries.Size(); ++index) {
            StringBuilder<> path(allocator);
            auto added = path.TryAppendFormat("properties.entries[{}].clip", index);
            added = added ? AddPath(path.View(), out, allocator) : Move(added);
            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    const bool hasClip = properties.Get<AnimationClipNodeProperties>() != nullptr ||
                         properties.Get<AnimationClipSampleProperties>() != nullptr;
    const bool hasBlend = properties.Get<AnimationBlendNodeProperties>() != nullptr ||
                          properties.Get<AnimationBlendSampleProperties>() != nullptr;
    const bool hasGraph = properties.Get<AnimationCallGraphProperties>() != nullptr ||
                          properties.Get<AnimationLayerProperties>() != nullptr;
    const StringView path = hasClip    ? StringView("properties.clip")
                            : hasBlend ? StringView("properties.blend")
                            : hasGraph ? StringView("properties.graph")
                                       : StringView();
    return path.IsEmpty() || !out.IsEmpty() ? Result<void>::Success()
                                            : AddPath(path, out, allocator);
}

// 부르는 노드가 부르는 그래프다.
AssetId CalledGraph(const InstancedStruct<>& properties) noexcept {
    if (const auto* const call = properties.Get<AnimationCallGraphProperties>()) {
        return call->graph;
    }

    const auto* const layer = properties.Get<AnimationLayerProperties>();
    return layer != nullptr ? layer->graph : AssetId{};
}

} // namespace animation_graph_node_layout

AnimationGraphNodeLayout::AnimationGraphNodeLayout(Allocator& allocator) noexcept
    : allocator_(allocator), writer_(allocator, this), plan_(allocator) {
}

AnimationGraphNodeLayout::~AnimationGraphNodeLayout() noexcept = default;

InspectorInstanceLayout AnimationGraphNodeLayout::MakeLayout() noexcept {
    return {.type = TypeIdOf<GraphNodeObject>(),
            .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                this, &AnimationGraphNodeLayout::Customize)};
}

void AnimationGraphNodeLayout::Start(AnimationGraphNodeLayoutArgs&& args) noexcept {
    args_ = Move(args);
}

void AnimationGraphNodeLayout::Release() noexcept {
    writer_.End(false);
    args_ = {};
    refresh_ = {};
    plan_ = Plan(allocator_);
    stamp_ = {};
}

bool AnimationGraphNodeLayout::CanEdit() const noexcept {
    return args_.model && !args_.model->IsReadOnly();
}

// ---- 읽기 ----

uint64 AnimationGraphNodeLayout::EditsOf(AssetId asset) const noexcept {
    const EditorPackageInfo* const package =
        args_.packages != nullptr && !asset.IsNull() ? args_.packages->Find(asset) : nullptr;
    // 열려 있지 않은 것과 아직 고치지 않은 것을 가린다.
    return package != nullptr ? package->generation + 1 : 0;
}

AssetId AnimationGraphNodeLayout::ReadSkeleton() const noexcept {
    const ObjectHandle skeleton =
        args_.lists != nullptr ? args_.lists->SkeletonObject() : ObjectHandle{};
    if (skeleton.IsNull()) {
        return {};
    }

    const auto owner = AssetOfObject(*args_.packages, skeleton);
    return owner ? owner.Value() : AssetId{};
}

AnimationCallParameterChoice* AnimationGraphNodeLayout::FindParameter(Name parameter) noexcept {
    for (AnimationCallParameterChoice& each : plan_.parameters) {
        if (each.name == parameter) {
            return &each;
        }
    }

    return nullptr;
}

const GraphPinValueEntry* AnimationGraphNodeLayout::FindPin(Name pin) const noexcept {
    for (const GraphPinValueEntry& each : plan_.pins) {
        if (each.pin == pin) {
            return &each;
        }
    }

    return nullptr;
}

AnimationGraphNodeLayout::Stamp AnimationGraphNodeLayout::ReadStamp() const noexcept {
    Stamp stamp;
    if (args_.shown == nullptr) {
        return stamp;
    }

    stamp.graph = EditsOf(args_.asset);
    stamp.skeleton = ReadSkeleton();
    stamp.skeletonEdits = EditsOf(stamp.skeleton);
    stamp.calledEdits = EditsOf(plan_.called);
    stamp.calledSignature = args_.signatures->RevisionOf(plan_.called);
    stamp.types = args_.shown->TypeRevision();
    stamp.canEdit = CanEdit();
    return stamp;
}

Result<void> AnimationGraphNodeLayout::ReadPlan(Plan& out) const noexcept {
    const Span<const ObjectHandle> targets = args_.shown->Targets();
    ObjectRegistry& registry = args_.shown->Document().History().Registry();
    const ObjectAccessContext access = registry.OwnerAccess();
    AnimationNameIssueFinder finder(allocator_, *args_.lists, args_.nodes->Names());
    Name type{};
    for (usize index = 0; index < targets.Size(); ++index) {
        const Optional<GraphNodePlace> place = args_.shown->FindPlace(targets[index]);
        if (!place) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto read = ReadObject<GraphNodeObject>(
            registry, access, targets[index], [&](const GraphNodeObject& object) noexcept {
                const AnimationNodeType* const found = args_.nodes->Catalog().Find(object.nodeType);
                out.isUniform = found != nullptr && (index == 0 || object.nodeType == type);
                type = object.nodeType;
                if (!out.isUniform) {
                    return Result<void>::Success();
                }

                out.kind = found->kind;
                return ReadNode(object, {place->graph, place->node}, finder, out);
            });
        if (!read) {
            return read;
        }

        if (!out.isUniform) {
            // 종류가 다르거나 주석이면 필드 줄 그대로다.
            return Result<void>::Success();
        }
    }

    if (targets.Size() == 1) {
        out.place = out.readers[0].place;
    }

    auto read = targets.IsEmpty() ? Result<void>::Success() : ReadPlace(out);
    read = read ? ReadMachine(out) : Move(read);
    return read ? WriteKey(out) : Move(read);
}

Result<void> AnimationGraphNodeLayout::ReadNode(const GraphNodeObject& object,
                                                const AnimationGraphMemberNode& place,
                                                AnimationNameIssueFinder& finder,
                                                Plan& out) const noexcept {
    using namespace animation_graph_node_layout;
    AnimationNameReader reader{.place = place, .kind = out.kind};
    if (const auto* const value = object.properties.Get<AnimationStateValueProperties>()) {
        reader.machine = value->machine;
    }

    if (const auto* const slot = object.properties.Get<AnimationSlotNodeProperties>()) {
        out.slot = !out.hasSlots || out.slot == slot->slot ? slot->slot : Name{};
        out.hasSlots = true;
    }

    // 아래의 셋은 하나를 골랐을 때만 쓴다.
    if (const auto* const transition =
            object.properties.Get<AnimationStateTransitionProperties>()) {
        out.isCustomBlend = transition->mode == AnimationTransitionMode::Custom;
    }

    if (const auto* const alias = object.properties.Get<AnimationStateAliasProperties>()) {
        out.hasAllStates = alias->allStates;
    }

    out.called = CalledGraph(object.properties);
    auto added = out.readers.TryPushBack(reader);
    added = added ? CollectAssetPaths(object.properties, out.assets, allocator_) : Move(added);
    return added ? finder.Collect(object.properties, reader, out.issues) : Move(added);
}

Result<void> AnimationGraphNodeLayout::ReadPlace(Plan& out) const noexcept {
    auto read = args_.model->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const bool isOne = out.readers.Size() == 1;
    if (!isOne) {
        const AnimationGraphMemberNode& first = out.readers[0].place;
        const nodegraph::Graph* const graph = view.FindGraph(first.graph);
        const nodegraph::GraphNode* const node =
            graph != nullptr ? view.FindNode(*graph, first.node) : nullptr;
        if (node == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        String name(allocator_);
        const auto hasName = nodegraph::ReadGraphNodeName(view, *node, allocator_, name);
        if (!hasName) {
            return Result<void>::Failure(hasName.Error());
        }

        out.called = {};
        out.locksName = hasName.Value() || out.kind == AnimationNodeKind::InputPose;
        return Result<void>::Success();
    }

    auto listed =
        CollectGraphPinValues(allocator_, view, out.place.graph, out.place.node, out.pins);
    if (!listed || out.called.IsNull()) {
        return listed;
    }

    const AnimationGraphNodeContext context{read.Value().Document(), read.Value().Layout(),
                                            args_.nodes->Catalog(), args_.nodes->Names(),
                                            allocator_};
    return ReadCall(context, out);
}

Result<void> AnimationGraphNodeLayout::ReadCall(const AnimationGraphNodeContext& context,
                                                Plan& out) const noexcept {
    AnimationGraphSignature signature(allocator_);
    if (auto resolved = args_.signatures->Resolve(*args_.packages, out.called, args_.asset,
                                                  *args_.nodes, signature);
        !resolved) {
        // 검사기가 그 패키지를 열거나 고치면 다시 읽는다.
        out.call = CallState::Unreadable;
        return resolved.Error() == ErrorCode::OutOfMemory ? Move(resolved)
                                                          : Result<void>::Success();
    }

    out.call = CallState::Listed;
    return CollectAnimationCallParameters(context, out.place, signature, out.parameters);
}

Result<void> AnimationGraphNodeLayout::ReadMachine(Plan& out) const noexcept {
    const bool isPart =
        out.kind == AnimationNodeKind::StateTransition || out.kind == AnimationNodeKind::StateAlias;
    if (!isPart || out.readers.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<AnimationGraphMemberNode> places(allocator_);
    for (const AnimationNameReader& reader : out.readers) {
        if (auto added = places.TryPushBack(reader.place); !added) {
            return added;
        }
    }

    auto read = args_.model->Read();
    return read ? ReadAnimationGraphMachinePlan(read.Value().View(), args_.nodes->Catalog(),
                                                out.kind, places.View(), allocator_, out.machine)
                : Result<void>::Failure(read.Error());
}

Result<void> AnimationGraphNodeLayout::WriteKey(Plan& out) const noexcept {
    StringBuilder<> key(allocator_);
    auto written = key.TryAppendFormat("{} {} {} {} {}\n", static_cast<uint32>(out.kind),
                                       out.assets.Size(), out.locksName ? 1 : 0,
                                       out.hasSlots ? 1 : 0, static_cast<uint32>(out.call));
    for (const AnimationNameIssue& issue : out.issues) {
        written = written ? key.TryAppendFormat("{} {}\n", issue.path.View(), issue.name.View())
                          : Move(written);
    }

    const AnimationGraphMachinePlan& machine = out.machine;
    const bool isOne = out.readers.Size() == 1;
    const bool ignoresCondition = machine.condition.isAutomatic && machine.condition.isConnected;
    written =
        written
            ? key.TryAppendFormat("{} {} {} {}\n", isOne ? 1 : 0, machine.entersJunction ? 1 : 0,
                                  isOne && out.isCustomBlend ? 1 : 0, ignoresCondition ? 1 : 0)
            : Move(written);
    for (const AnimationAliasChoice& choice : machine.states) {
        written = written ? key.TryAppendFormat("{} {} {}\n", choice.state.high, choice.state.low,
                                                choice.name.View())
                          : Move(written);
    }

    const auto addName = [&](Name name, StringView shown) noexcept {
        if (!written) {
            return;
        }

        const auto text = args_.nodes->Names().Acquire(name);
        written = text ? key.TryAppendFormat("{} {}\n", text.Value().View(), shown)
                       : Result<void>::Failure(text.Error());
    };
    for (const AnimationCallParameterChoice& parameter : out.parameters) {
        addName(parameter.name, "parameter");
    }

    for (const GraphPinValueEntry& pin : out.pins) {
        addName(pin.pin, pin.name.SourcePattern());
    }

    return written ? out.key.TryAssign(key.View()) : Move(written);
}

// ---- 맞추기 ----

bool AnimationGraphNodeLayout::NeedsSync() const noexcept {
    // 대리 값이 문서보다 낡았으면 맞춰질 때까지 기다린다. 값을 끄는 동안에도 그렇다.
    return args_.shown != nullptr && !args_.shown->Targets().IsEmpty() &&
           !args_.shown->HasPending() && !(ReadStamp() == stamp_);
}

void AnimationGraphNodeLayout::Sync() noexcept {
    if (!NeedsSync()) {
        return;
    }

    Plan plan(allocator_);
    if (auto read = ReadPlan(plan); !read) {
        if (read.Error() != ErrorCode::Busy) {
            // 다음에 바뀔 때 다시 읽는다. 프레임마다 되풀이하지 않는다.
            stamp_ = ReadStamp();
            Log::Warning(LogEditorAnimation,
                         "The selected nodes of the animation graph {Asset} could not be read "
                         "({Error})",
                         args_.asset, ErrorCodeName(read.Error()));
        }

        return;
    }

    const bool isSame = plan.key.View() == plan_.key.View();
    // 구성이 같으면 핀의 수도 같다.
    bool keepsArrows = true;
    for (usize index = 0; isSame && index < plan.pins.Size(); ++index) {
        const GraphPinValueEntry& before = plan_.pins[index];
        const GraphPinValueEntry& after = plan.pins[index];
        keepsArrows = keepsArrows && before.isStored == after.isStored &&
                      before.isConnected == after.isConnected;
    }

    plan_ = Move(plan);
    stamp_ = ReadStamp();
    if (auto kept = args_.lists->SetReaders(plan_.readers.View()); !kept) {
        Log::Warning(LogEditorAnimation, "The name lists could not follow the selection ({Error})",
                     ErrorCodeName(kept.Error()));
    }

    if (!isSame) {
        refresh_.Request();
        return;
    }

    args_.cells->Refresh();
    // 핀 값은 대리 객체에 없다. 보기가 되돌리기 화살표를 다시 묻게 한다. 줄을 다시 지으면 고치던
    // 칸이 초점을 잃는다.
    TransactionHistory& history = args_.shown->Document().History();
    if (!keepsArrows && history.CheckIdle()) {
        history.NoteUnrecorded();
    }
}

// ---- 줄 ----

Result<void> AnimationGraphNodeLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_graph_node_layout;
    refresh_ = layout.RefreshRequest();
    rowUi_ = layout.RowUi();
    if (args_.shown == nullptr) {
        return Result<void>::Success();
    }

    // 실패하면 필드 줄 그대로 보이고, 다음 Sync가 다시 읽는다.
    plan_ = Plan(allocator_);
    stamp_ = {};
    Plan plan(allocator_);
    auto done = ReadPlan(plan);
    done = done ? args_.lists->SetReaders(plan.readers.View()) : Move(done);
    if (!done) {
        return done;
    }

    plan_ = Move(plan);
    stamp_ = ReadStamp();
    if (!plan_.isUniform) {
        return Result<void>::Success();
    }

    done = EditNames(layout);
    done = done ? EditAssets(layout) : Move(done);
    done = done ? AddInputPoseName(layout) : Move(done);
    done = done ? AddCallParameters(layout) : Move(done);
    done = done ? AddMachineRows(layout) : Move(done);
    done = done ? AddPins(layout) : Move(done);
    // 설명은 끝에 둔다.
    return done ? layout.EditCategory(NodeCategory, InspectorCategoryPriority::Uncommon)
                : Move(done);
}

Result<void> AnimationGraphNodeLayout::EditNames(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_graph_node_layout;
    if (plan_.locksName) {
        InspectorFieldEdit edit;
        edit.toolTip = Text(LockedNameToolTip);
        edit.enabled = Delegate<bool()>::CreateLambda([]() noexcept { return false; });
        if (auto edited = layout.EditField(NamePath, Move(edit)); !edited) {
            return edited;
        }
    }

    bool hasSlotRow = false;
    for (const AnimationNameIssue& issue : plan_.issues) {
        InspectorFieldEdit edit;
        if (issue.path.View() == SlotPath) {
            // 필드 하나는 한 번만 꾸밀 수 있다.
            AddSlotButton(edit);
            hasSlotRow = true;
        }

        edit.nameWarning = issue.text.Clone();
        // 표시는 한 줄이라 넘치면 줄어든다.
        edit.toolTip = issue.text.Clone();
        if (auto edited = layout.EditField(issue.path.View(), Move(edit)); !edited) {
            return edited;
        }
    }

    if (!plan_.hasSlots || hasSlotRow) {
        return Result<void>::Success();
    }

    InspectorFieldEdit edit;
    AddSlotButton(edit);
    return layout.EditField(SlotPath, Move(edit));
}

void AnimationGraphNodeLayout::AddSlotButton(InspectorFieldEdit& edit) noexcept {
    if (!args_.openSlotManager.IsBound()) {
        return;
    }

    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    edit.makeAfterValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
        return self ? self->MakeSlotButton(allocator) : animation_graph_node_layout::NotReady();
    });
}

Result<SharedPtr<ui::Element>>
AnimationGraphNodeLayout::MakeSlotButton(Allocator& allocator) noexcept {
    if (args_.cells == nullptr) {
        return animation_graph_node_layout::NotReady();
    }

    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    return args_.cells->MakeButton(
        allocator, rowUi_,
        {.icon = ui::icons::BrowseContent,
         .toolTip = Delegate<Text()>::CreateLambda(
             []() noexcept { return Text(AnimationSlotManagerOpenToolTip); }),
         .run = Delegate<void()>::CreateLambda([weak]() noexcept {
             if (const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock()) {
                 self->args_.openSlotManager.ExecuteIfBound(self->plan_.slot);
             }
         })});
}

Result<void> AnimationGraphNodeLayout::EditAssets(InspectorLayoutBuilder& layout) noexcept {
    const bool isGraph = plan_.kind == AnimationNodeKind::CallGraph;
    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    for (const String& path : plan_.assets) {
        InspectorFieldEdit edit;
        edit.acceptsAsset =
            Delegate<bool(AssetId)>::CreateLambda([weak, isGraph](AssetId asset) noexcept {
                const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
                return self && self->Accepts(asset, isGraph);
            });
        if (auto edited = layout.EditField(path.View(), Move(edit)); !edited) {
            return edited;
        }
    }

    return Result<void>::Success();
}

bool AnimationGraphNodeLayout::Accepts(AssetId asset, bool isGraph) const noexcept {
    if (args_.packages == nullptr ||
        !UsesAnimationSkeleton(*args_.packages, asset, ReadSkeleton())) {
        return false;
    }

    if (!isGraph) {
        return true;
    }

    const auto calls = CallsAnimationGraph(*args_.packages, asset, args_.asset, allocator_);
    return calls && !calls.Value();
}

Result<void> AnimationGraphNodeLayout::AddInputPoseName(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_graph_node_layout;
    if (plan_.kind != AnimationNodeKind::InputPose || plan_.readers.Size() != 1) {
        return Result<void>::Success();
    }

    // 부르는 그래프의 핀 이름이라 Members와 같은 물음을 거친다. 필드를 바로 쓰지 않는다.
    InspectorFieldEdit hidden;
    hidden.hidden = true;
    auto done = layout.EditField(NamePath, Move(hidden));
    done = done ? layout.EditCategory(InputPoseCategory, InspectorCategoryPriority::Default,
                                      Text(InputPoseText))
                : Move(done);
    if (!done) {
        return done;
    }

    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    InspectorCustomRow row;
    row.tag = "Name";
    row.name = Text(NameText);
    row.toolTip = Text(InputPoseNameToolTip);
    row.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
        return self ? self->MakeNameCell(allocator) : NotReady();
    });
    return layout.AddCustomRow(InputPoseCategory, Move(row));
}

Result<SharedPtr<ui::Element>>
AnimationGraphNodeLayout::MakeNameCell(Allocator& allocator) noexcept {
    if (args_.cells == nullptr || !args_.members) {
        return animation_graph_node_layout::NotReady();
    }

    return MakeAnimationMemberNameCell(allocator, rowUi_, *args_.cells, args_.members,
                                       {.node = plan_.place.node});
}

Result<void> AnimationGraphNodeLayout::AddCallParameters(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_graph_node_layout;
    if (plan_.kind != AnimationNodeKind::CallGraph) {
        return Result<void>::Success();
    }

    // 핀은 불린 그래프가 정한다. 손으로 고치지 않는다.
    for (const StringView path : {InputsPath, ParametersPath}) {
        InspectorFieldEdit hidden;
        hidden.hidden = true;
        if (auto edited = layout.EditField(path, Move(hidden)); !edited) {
            return edited;
        }
    }

    const bool hasRows = plan_.call == CallState::Unreadable || !plan_.parameters.IsEmpty();
    if (!hasRows) {
        return Result<void>::Success();
    }

    if (auto titled = layout.EditCategory(ParametersCategory, InspectorCategoryPriority::Default,
                                          Text(ParametersText));
        !titled) {
        return titled;
    }

    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    if (plan_.call == CallState::Unreadable) {
        InspectorCustomRow row;
        row.tag = "Unreadable";
        row.name = Text(UnreadableCallText);
        row.makeWholeRow = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
            const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
            return self ? self->MakeCallNotice(allocator) : NotReady();
        });
        return layout.AddCustomRow(ParametersCategory, Move(row));
    }

    for (usize index = 0; index < plan_.parameters.Size(); ++index) {
        const Name parameter = plan_.parameters[index].name;
        const auto name = args_.nodes->Names().Acquire(parameter);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        StringBuilder<> tag(allocator_);
        if (auto written = tag.TryAppendFormat("Parameter{}", index); !written) {
            return written;
        }

        InspectorCustomRow row;
        row.tag = tag.View();
        row.name = Text::FromValue(name.Value().View());
        row.toolTip = Text(ParameterToolTip);
        row.makeValue =
            InspectorRowFactory::CreateLambda([weak, parameter](Allocator& allocator) noexcept {
                const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
                return self ? self->MakeParameterCell(parameter, allocator) : NotReady();
            });
        if (auto added = layout.AddCustomRow(ParametersCategory, Move(row)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>>
AnimationGraphNodeLayout::MakeCallNotice(Allocator& allocator) noexcept {
    using namespace animation_graph_node_layout;
    return args_.cells != nullptr
               ? args_.cells->MakeText(allocator, rowUi_,
                                       Delegate<Text()>::CreateLambda(
                                           []() noexcept { return Text(UnreadableCallText); }))
               : NotReady();
}

Result<SharedPtr<ui::Element>>
AnimationGraphNodeLayout::MakeParameterCell(Name parameter, Allocator& allocator) noexcept {
    if (args_.cells == nullptr) {
        return animation_graph_node_layout::NotReady();
    }

    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    return args_.cells->MakeCheck(
        allocator, rowUi_,
        {.read = Delegate<Optional<bool>()>::CreateLambda(
             [weak, parameter]() noexcept -> Optional<bool> {
                 const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
                 const AnimationCallParameterChoice* const choice =
                     self ? self->FindParameter(parameter) : nullptr;
                 return choice != nullptr ? Optional<bool>(choice->isPin) : Optional<bool>();
             }),
         .write = Delegate<void(bool)>::CreateLambda([weak, parameter](bool isPin) noexcept {
             if (const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock()) {
                 self->SetParameterPin(parameter, isPin);
             }
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
             return self && self->CanEdit();
         })});
}

Result<void>
AnimationGraphNodeLayout::BuildParameterPin(Name parameter, bool isPin,
                                            nodegraph::GraphCommandList& out) const noexcept {
    auto read = args_.model->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    AnimationGraphSignature signature(allocator_);
    if (auto resolved = args_.signatures->Resolve(*args_.packages, plan_.called, args_.asset,
                                                  *args_.nodes, signature);
        !resolved) {
        return resolved;
    }

    const AnimationGraphNodeContext context{read.Value().Document(), read.Value().Layout(),
                                            args_.nodes->Catalog(), args_.nodes->Names(),
                                            allocator_};
    const auto built = BuildAnimationCallParameters(context, plan_.place, signature,
                                                    Span<const Name>(&parameter, 1), isPin, out);
    return built ? Result<void>::Success() : Result<void>::Failure(built.Error());
}

void AnimationGraphNodeLayout::SetParameterPin(Name parameter, bool isPin) noexcept {
    using namespace animation_graph_node_layout;
    if (FindParameter(parameter) == nullptr || !CanEdit()) {
        return;
    }

    nodegraph::GraphCommandList commands(allocator_);
    if (!RunCommands(BuildParameterPin(parameter, isPin, commands), commands,
                     isPin ? ShowPinTitle : HidePinTitle, PinFailedText)) {
        return;
    }

    // 다음 Sync가 문서에서 다시 읽는다. 그때까지 확인란이 옛 값으로 돌아가지 않게 한다.
    if (AnimationCallParameterChoice* const choice = FindParameter(parameter)) {
        choice->isPin = isPin;
    }
}

bool AnimationGraphNodeLayout::RunCommands(const Result<void>& built,
                                           const nodegraph::GraphCommandList& commands,
                                           const TextLiteral& title,
                                           const TextLiteral& failedText) noexcept {
    ErrorCode error = built ? ErrorCode::None : built.Error();
    if (built && commands.Size() != 0) {
        const GraphEditResult done = args_.model->Execute(commands, Text(title));
        if (!done.IsSuccess()) {
            // 까닭 코드가 없는 거절(읽기 전용 등)도 실패다.
            error = done.error == ErrorCode::None ? ErrorCode::PermissionDenied : done.error;
        }
    }

    if (error == ErrorCode::None) {
        return true;
    }

    Log::Error(LogEditorAnimation,
               "The selected nodes of the animation graph {Asset} could not be edited ({Error})",
               args_.asset, ErrorCodeName(error));
    args_.notify.ExecuteIfBound(Text(failedText), Text::FromValue(ErrorCodeName(error)));
    return false;
}

// ---- 입력 핀 ----

Result<void> AnimationGraphNodeLayout::AddPins(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_graph_node_layout;
    if (plan_.pins.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto titled =
            layout.EditCategory(PinsCategory, InspectorCategoryPriority::Default, Text(PinsText));
        !titled) {
        return titled;
    }

    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    for (usize index = 0; index < plan_.pins.Size(); ++index) {
        StringBuilder<> tag(allocator_);
        if (auto written = tag.TryAppendFormat("Pin{}", index); !written) {
            return written;
        }

        const Name pin = plan_.pins[index].pin;
        InspectorCustomRow row;
        row.tag = tag.View();
        row.name = plan_.pins[index].name.Clone();
        row.makeValue =
            InspectorRowFactory::CreateLambda([weak, pin](Allocator& allocator) noexcept {
                const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
                return self ? self->MakePinCell(pin, allocator) : NotReady();
            });
        row.reset = Delegate<void()>::CreateLambda([weak, pin]() noexcept {
            if (const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock()) {
                self->ResetPin(pin);
            }
        });
        row.resetVisible = Delegate<bool()>::CreateLambda([weak, pin]() noexcept {
            const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
            const GraphPinValueEntry* const shown = self ? self->FindPin(pin) : nullptr;
            return shown != nullptr && self->CanEdit() && shown->isStored && !shown->isConnected;
        });
        if (auto added = layout.AddCustomRow(PinsCategory, Move(row)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>>
AnimationGraphNodeLayout::MakePinCell(Name pin, Allocator& allocator) noexcept {
    using namespace animation_graph_node_layout;
    if (args_.cells == nullptr || FindPin(pin) == nullptr) {
        return NotReady();
    }

    auto field = SharedPtr<GraphPinValueField>::TryMake(allocator, allocator);
    if (!field) {
        return ElementResult::Failure(field.Error());
    }

    auto ready = field.Value()->Initialize({.model = args_.model,
                                            .place = {plan_.place.graph, plan_.place.node, pin},
                                            .shaper = rowUi_.shaper,
                                            .platform = rowUi_.platform,
                                            .fontSize = rowUi_.fontSize});
    const SharedPtr<ui::Element> element(field.Value());
    if (ready) {
        const WeakPtr<GraphPinValueField> weak = field.Value();
        ready = args_.cells->Follow(
            element, Delegate<void()>::CreateLambda([weak]() noexcept {
                const SharedPtr<GraphPinValueField> shown = weak.Lock();
                const auto done = shown ? shown->Refresh() : Result<void>::Success();
                if (!done) {
                    Log::Warning(LogEditorAnimation,
                                 "The value of a pin could not be shown ({Error})",
                                 ErrorCodeName(done.Error()));
                }
            }),
            // 칸이 모델을 함께 쥔다. 놓은 창의 칸이 초점을 잃으며 문서에 쓰지 않게 뗀다.
            Delegate<void()>::CreateLambda([weak]() noexcept {
                if (const SharedPtr<GraphPinValueField> shown = weak.Lock()) {
                    shown->Detach();
                }
            }));
    }

    return ready ? ElementResult::Success(element) : ElementResult::Failure(ready.Error());
}

void AnimationGraphNodeLayout::ResetPin(Name pin) noexcept {
    if (CanEdit() && FindPin(pin) != nullptr) {
        // 실패는 GraphPinValueWriter가 로그로 남긴다.
        (void)writer_.Reset(args_.model, {plan_.place.graph, plan_.place.node, pin});
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
