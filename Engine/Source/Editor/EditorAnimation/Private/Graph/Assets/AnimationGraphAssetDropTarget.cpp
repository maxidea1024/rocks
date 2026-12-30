#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphAssetDropTarget.h"

#include "../../AssetName.h"
#include "../../EditorAnimationLog.h"
#include "../AnimationGraphAssetMatch.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMenu.h>
#include <UiCore/DragEvent.h>

namespace rocks::editor {

namespace animation_graph_asset_drop {

using Action = AnimationAssetDropAction;
using Block = AnimationAssetDropBlock;
using Kind = AnimationDroppedKind;

constexpr TextLiteral PlaceTitle = Loc("AnimationGraphEditor.AssetDrop.Edit.Place", "Place Assets");
constexpr TextLiteral ChangeTitle =
    Loc("AnimationGraphEditor.AssetDrop.Edit.Change", "Change Node Asset");

constexpr TextLiteral ClipNodeText = Loc("AnimationGraphEditor.AssetDrop.Node.Clip", "Play Clip");
constexpr TextLiteral BlendNodeText =
    Loc("AnimationGraphEditor.AssetDrop.Node.Blend", "Play Blend");
constexpr TextLiteral AimOffsetNodeText =
    Loc("AnimationGraphEditor.AssetDrop.Node.AimOffset", "Aim Offset");
constexpr TextLiteral GraphNodeText =
    Loc("AnimationGraphEditor.AssetDrop.Node.Graph", "Call Graph");

constexpr TextLiteral CreateText =
    Loc("AnimationGraphEditor.AssetDrop.Create", "Create {Node} for {Name}",
        {.note = "Shown while an asset is dragged over a graph. Node is a node type."});
constexpr TextLiteral ConnectText =
    Loc("AnimationGraphEditor.AssetDrop.Connect", "Create {Node} for {Name} and connect it",
        {.note = "Shown while an asset is dragged over a pin. Node is a node type."});
constexpr TextLiteral CreateManyText =
    Loc("AnimationGraphEditor.AssetDrop.CreateMany",
        "Create {Count, plural, one {# node} other {# nodes}}",
        {.note = "Shown while several assets are dragged over a graph."});
constexpr TextLiteral CreateStateText =
    Loc("AnimationGraphEditor.AssetDrop.CreateState", "Create state {Name}",
        {.note = "Shown while an asset is dragged over a state machine."});
constexpr TextLiteral CreateStatesText =
    Loc("AnimationGraphEditor.AssetDrop.CreateStates",
        "Create {Count, plural, one {# state} other {# states}}",
        {.note = "Shown while several assets are dragged over a state machine."});
constexpr TextLiteral ChangeText =
    Loc("AnimationGraphEditor.AssetDrop.Change", "Change {Old} to {New}",
        {.note = "Shown while an asset is dragged over a node that uses another asset."});
constexpr TextLiteral ChangeLosingText =
    Loc("AnimationGraphEditor.AssetDrop.ChangeLosing",
        "Change {Old} to {New}. {Count, plural, one {# connection} other {# connections}} will be "
        "removed.",
        {.note = "Shown while a graph is dragged over a node that calls another graph."});
constexpr TextLiteral AssignText =
    Loc("AnimationGraphEditor.AssetDrop.Assign", "Set the asset to {New}",
        {.note = "Shown while an asset is dragged over a node without one."});
constexpr TextLiteral AssignLosingText =
    Loc("AnimationGraphEditor.AssetDrop.AssignLosing",
        "Set the asset to {New}. {Count, plural, one {# connection} other {# connections}} will be "
        "removed.",
        {.note = "Shown while a graph is dragged over a node that calls no graph."});

constexpr TextLiteral CompositionText =
    Loc("AnimationGraphEditor.AssetDrop.Composition",
        "Game code plays animation compositions on a slot. They cannot be placed in a graph.");
constexpr TextLiteral NotPlayableText =
    Loc("AnimationGraphEditor.AssetDrop.NotPlayable",
        "Only animation clips, animation blends and animation graphs can be placed here");
constexpr TextLiteral NotHereText =
    Loc("AnimationGraphEditor.AssetDrop.NotHere", "This graph cannot have pose nodes");
constexpr TextLiteral NotPoseInputText =
    Loc("AnimationGraphEditor.AssetDrop.NotPoseInput", "Assets can only be placed on pose inputs");
constexpr TextLiteral OneOnlyText =
    Loc("AnimationGraphEditor.AssetDrop.OneOnly", "Only one asset can be placed here");
constexpr TextLiteral NodeUsesOtherText = Loc("AnimationGraphEditor.AssetDrop.NodeUsesOther",
                                              "This node does not use this type of asset");
constexpr TextLiteral StateUsesOtherText =
    Loc("AnimationGraphEditor.AssetDrop.StateUsesOther",
        "The output of this state is connected to a node that does not use this type of asset");
constexpr TextLiteral SameAssetText =
    Loc("AnimationGraphEditor.AssetDrop.SameAsset", "Already uses {Name}");
constexpr TextLiteral MissingText =
    Loc("AnimationGraphEditor.AssetDrop.Missing", "{Name} no longer exists");
constexpr TextLiteral OtherSkeletonText =
    Loc("AnimationGraphEditor.AssetDrop.OtherSkeleton", "{Name} uses a different skeleton");
constexpr TextLiteral UncheckedText =
    Loc("AnimationGraphEditor.AssetDrop.Unchecked", "The graphs {Name} calls could not be read");
constexpr TextLiteral BecomesAdditiveText =
    Loc("AnimationGraphEditor.AssetDrop.BecomesAdditive",
        "{New} is a mesh space additive blend and the blend of this node is not");
constexpr TextLiteral StopsBeingAdditiveText =
    Loc("AnimationGraphEditor.AssetDrop.StopsBeingAdditive",
        "The blend of this node is a mesh space additive blend and {New} is not");
constexpr TextLiteral UnreadableGraphText =
    Loc("AnimationGraphEditor.AssetDrop.UnreadableGraph", "This animation graph could not be read");

constexpr TextLiteral FailedText =
    Loc("AnimationGraphEditor.AssetDrop.Failed", "The assets could not be placed");

constexpr bool IsBlend(Kind kind) noexcept {
    return kind == Kind::Blend || kind == Kind::MeshAdditiveBlend;
}

constexpr TextLiteral NodeTextOf(Kind kind, bool isAdditiveInput) noexcept {
    switch (kind) {
    case Kind::Blend:
        return BlendNodeText;
    case Kind::MeshAdditiveBlend:
        return isAdditiveInput ? BlendNodeText : AimOffsetNodeText;
    case Kind::Graph:
        return GraphNodeText;
    case Kind::Clip:
    case Kind::Other:
        break;
    }

    return ClipNodeText;
}

Text NameText(const AnimationDraggedAsset& item) noexcept {
    return Text::FromValue(item.name.View());
}

AnimationAssetDropSpot ToSpot(const GraphDropSpot& spot) noexcept {
    AnimationAssetDropSpot out;
    out.graph = spot.graph;
    out.point = spot.point;
    out.node = spot.node;
    if (spot.pin) {
        out.pin = nodegraph::GraphMenuPin{nodegraph::PinRef{spot.pin->node, spot.pin->pin},
                                          spot.pin->direction};
    }

    return out;
}

} // namespace animation_graph_asset_drop

AnimationGraphAssetDropTarget::AnimationGraphAssetDropTarget(Allocator& allocator) noexcept
    : allocator_(allocator), dragged_(allocator) {
}

Result<void> AnimationGraphAssetDropTarget::Start(AnimationGraphAssetDropArgs&& args) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const AnimationGraphMemberTarget& target = args.target;
    if (target.packages == nullptr || target.nodes == nullptr || target.edits == nullptr ||
        target.graphs == nullptr || !target.model || target.object.IsNull() ||
        args.signatures == nullptr || args.asset.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    started_ = true;
    return Result<void>::Success();
}

void AnimationGraphAssetDropTarget::Stop() noexcept {
    started_ = false;
    isAccepted_ = false;
    // 알림 안에서 창을 닫을 수 있다. 실행 중인 것은 비울 수만 있다.
    args_.notify.Unbind();
    args_.target = {};
    args_.signatures = nullptr;
    args_.asset = {};
    read_.Reset();
    dragged_.Clear();
}

AnimationDraggedAssets::Sources AnimationGraphAssetDropTarget::Sources() const noexcept {
    return {.packages = args_.target.packages,
            .nodes = args_.target.nodes,
            .signatures = args_.signatures,
            .graph = args_.asset};
}

// ---- 끌기 ----

ui::DragOverReply AnimationGraphAssetDropTarget::Judge(const GraphDropSpot& spot,
                                                       const ui::DragEvent& event) noexcept {
    auto* const drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    if (!started_ || drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    if (read_.Lock().Get() != event.operation.Get()) {
        dragged_.Read(Sources(), *drag, AnimationDraggedAssets::Purpose::Judge);
        read_ = WeakPtr<ui::DragOperation>(event.operation);
    }

    Verdict verdict = MakeVerdict(spot);
    isAccepted_ = verdict.isAccepted;
    const auto reply = isAccepted_ ? ui::DragOverReply::Accept : ui::DragOverReply::Reject;
    drag->SetVerdict(reply, Move(verdict.hint));
    return reply;
}

void AnimationGraphAssetDropTarget::Leave(const ui::DragEvent& event) noexcept {
    isAccepted_ = false;
    // 다시 들어오면 새로 읽는다. 그사이 고쳤을 수 있다.
    read_.Reset();
    if (auto* const drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool AnimationGraphAssetDropTarget::Drop(GraphCanvas& canvas, const GraphDropSpot& spot,
                                         const ui::DragEvent& event) noexcept {
    using namespace animation_graph_asset_drop;
    const auto* const drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    if (!started_ || drag == nullptr || !isAccepted_) {
        return false;
    }

    // 끄는 사이 에셋이나 문서가 바뀌었을 수 있다.
    isAccepted_ = false;
    read_.Reset();
    dragged_.Read(Sources(), *drag, AnimationDraggedAssets::Purpose::Drop);
    Verdict verdict = MakeVerdict(spot);
    if (!verdict.isAccepted) {
        Log::Warning(LogEditorAnimation,
                     "The assets dragged to the animation graph {Asset} cannot be placed any more",
                     args_.asset);
        NotifyFailed(Move(verdict.hint));
        return false;
    }

    AnimationGraphMemberChange change(allocator_);
    AnimationAssetDropResult result(allocator_);
    nodegraph::GraphIdSource* const ids = args_.target.model->Ids();
    auto done =
        ids == nullptr
            ? Result<void>::Failure(ErrorCode::NotReady)
            : ReadAnimationGraphMembers(
                  args_.target, allocator_, [&](const AnimationGraphMembersRead& read) noexcept {
                      Array<AnimationDroppedAsset> assets(allocator_);
                      auto collected = dragged_.Collect(assets);
                      return collected
                                 ? BuildAnimationAssetDrop(
                                       {read.view, read.layout, *args_.target.nodes, allocator_},
                                       verdict.plan, assets.View(), *ids, change.commands, result)
                                 : Move(collected);
                  });
    if (done) {
        done = ApplyAnimationGraphMemberChange(
            args_.target, change, verdict.plan.action == Action::Change ? ChangeTitle : PlaceTitle);
    }

    if (!done) {
        Log::Error(LogEditorAnimation,
                   "The dragged assets could not be placed in the animation graph {Asset} "
                   "({Error})",
                   args_.asset, ErrorCodeName(done.Error()));
        NotifyFailed(Text::FromValue(ErrorCodeName(done.Error())));
        return false;
    }

    canvas.SetSelection(result.nodes.View());
    return true;
}

void AnimationGraphAssetDropTarget::NotifyFailed(Text&& reason) noexcept {
    args_.notify.ExecuteIfBound(Text(animation_graph_asset_drop::FailedText), Move(reason));
}

// ---- 판정 ----

AnimationGraphAssetDropTarget::Verdict
AnimationGraphAssetDropTarget::MakeVerdict(const GraphDropSpot& spot) noexcept {
    using namespace animation_graph_asset_drop;
    Verdict verdict;
    verdict.hint = dragged_.Refusal().IsEmpty() ? FindMisfit() : dragged_.Refusal().Clone();
    if (!verdict.hint.IsEmpty()) {
        return verdict;
    }

    uint32 lost = 0;
    const auto judged = ReadAnimationGraphMembers(
        args_.target, allocator_, [&](const AnimationGraphMembersRead& read) noexcept {
            Array<AnimationDroppedAsset> assets(allocator_);
            if (auto collected = dragged_.Collect(assets); !collected) {
                return collected;
            }

            const AnimationGraphAssetContext context{read.view, read.layout, *args_.target.nodes,
                                                     allocator_};
            const auto plan = PlanAnimationAssetDrop(context, ToSpot(spot), assets.View());
            if (!plan) {
                return Result<void>::Failure(plan.Error());
            }

            verdict.plan = plan.Value();
            nodegraph::GraphIdSource* const ids = args_.target.model->Ids();
            if (verdict.plan.action != Action::Change || assets[0].kind != Kind::Graph ||
                ids == nullptr) {
                return Result<void>::Success();
            }

            // 끊길 선은 명령을 만들어 봐야 안다. 에셋을 바꾸는 명령은 새 id를 쓰지 않는다.
            nodegraph::GraphCommandList commands(allocator_);
            AnimationAssetDropResult result(allocator_);
            auto built = BuildAnimationAssetDrop(context, verdict.plan, assets.View(), *ids,
                                                 commands, result);
            lost = result.lostConnections;
            return built;
        });
    if (!judged) {
        verdict.hint = Text(UnreadableGraphText);
        return verdict;
    }

    if (verdict.plan.action == Action::None) {
        verdict.hint = BlockedText(verdict.plan);
        return verdict;
    }

    verdict.hint = BlendMismatchText(verdict.plan);
    if (!verdict.hint.IsEmpty()) {
        return verdict;
    }

    verdict.isAccepted = true;
    verdict.hint = AcceptedText(verdict.plan, lost);
    return verdict;
}

Text AnimationGraphAssetDropTarget::FindMisfit() noexcept {
    using namespace animation_graph_asset_drop;
    EditorPackageSet& packages = *args_.target.packages;
    const AnimationGraphAssetUser user{
        .graph = args_.asset,
        .skeleton = ReadAnimationGraphSkeleton(packages, args_.target.object)};
    for (const AnimationDraggedAsset& item : dragged_.Items()) {
        // 다른 모듈의 에셋은 Details처럼 칸의 종류만 본다.
        if (item.kind == Kind::Other) {
            continue;
        }

        switch (FitAnimationGraphAsset(packages, item.asset, item.kind == Kind::Graph, user,
                                       allocator_)) {
        case AnimationGraphAssetFit::Fits:
            break;
        case AnimationGraphAssetFit::Missing:
            return MissingText.Format({{"Name", NameText(item)}});
        case AnimationGraphAssetFit::OtherSkeleton:
            return OtherSkeletonText.Format({{"Name", NameText(item)}});
        case AnimationGraphAssetFit::Recursive:
            return Text(AnimationGraphRecursiveCallText);
        case AnimationGraphAssetFit::Unreadable:
            return UncheckedText.Format({{"Name", NameText(item)}});
        }
    }

    return Text();
}

Text AnimationGraphAssetDropTarget::BlockedText(const AnimationAssetDropPlan& plan) const noexcept {
    using namespace animation_graph_asset_drop;
    const bool isWrongType = plan.block == Block::NotPlayable ||
                             plan.block == Block::NodeUsesOther ||
                             plan.block == Block::StateUsesOther;
    for (const AnimationDraggedAsset& item : dragged_.Items()) {
        if (isWrongType && item.isComposition) {
            return Text(CompositionText);
        }
    }

    switch (plan.block) {
    case Block::NotPlayable:
        return Text(NotPlayableText);
    case Block::NotHere:
        return Text(NotHereText);
    case Block::NotPoseInput:
        return Text(NotPoseInputText);
    case Block::OneOnly:
        return Text(OneOnlyText);
    case Block::NodeUsesOther:
        return Text(NodeUsesOtherText);
    case Block::StateUsesOther:
        return Text(StateUsesOtherText);
    case Block::SameAsset:
        return SameAssetText.Format({{"Name", NameText(dragged_.Items()[0])}});
    case Block::None:
        break;
    }

    return Text(UnreadableGraphText);
}

Text AnimationGraphAssetDropTarget::BlendMismatchText(
    const AnimationAssetDropPlan& plan) const noexcept {
    using namespace animation_graph_asset_drop;
    const AnimationDraggedAsset& item = dragged_.Items()[0];
    if (plan.action != Action::Change || !IsBlend(item.kind) || plan.current.IsNull()) {
        return Text();
    }

    // 지금 것을 읽을 수 없으면 고쳐 넣게 한다.
    const Optional<bool> isAdditive = IsMeshAdditiveBlend(*args_.target.packages, plan.current);
    const bool becomesAdditive = item.kind == Kind::MeshAdditiveBlend;
    if (!isAdditive || *isAdditive == becomesAdditive) {
        return Text();
    }

    return (becomesAdditive ? BecomesAdditiveText : StopsBeingAdditiveText)
        .Format({{"New", NameText(item)}});
}

Text AnimationGraphAssetDropTarget::AcceptedText(const AnimationAssetDropPlan& plan,
                                                 uint32 lostConnections) const noexcept {
    using namespace animation_graph_asset_drop;
    const Span<const AnimationDraggedAsset> items = dragged_.Items();
    const AnimationDraggedAsset& first = items[0];
    const auto count = static_cast<uint32>(items.Size());
    switch (plan.action) {
    case Action::CreateStates:
        return count > 1 ? CreateStatesText.Format({{"Count", count}})
                         : CreateStateText.Format({{"Name", NameText(first)}});
    case Action::Change: {
        Text old = NameOf(plan.current);
        if (old.IsEmpty()) {
            return lostConnections == 0 ? AssignText.Format({{"New", NameText(first)}})
                                        : AssignLosingText.Format({{"New", NameText(first)},
                                                                   {"Count", lostConnections}});
        }

        return lostConnections == 0
                   ? ChangeText.Format({{"Old", Move(old)}, {"New", NameText(first)}})
                   : ChangeLosingText.Format({{"Old", Move(old)},
                                              {"New", NameText(first)},
                                              {"Count", lostConnections}});
    }
    case Action::Create:
        if (count > 1) {
            // 메시 공간 가산 블렌드는 노드 둘이 된다.
            uint32 nodes = count;
            for (const AnimationDraggedAsset& item : items) {
                nodes += item.kind == Kind::MeshAdditiveBlend ? 1 : 0;
            }

            return CreateManyText.Format({{"Count", nodes}});
        }

        break;
    case Action::Connect:
    case Action::FillState:
    case Action::None:
        break;
    }

    const TextLiteral& text = plan.action == Action::Create ? CreateText : ConnectText;
    return text.Format(
        {{"Node", Text(NodeTextOf(first.kind, plan.isAdditiveInput))}, {"Name", NameText(first)}});
}

Text AnimationGraphAssetDropTarget::NameOf(AssetId asset) const noexcept {
    String name(allocator_);
    return !asset.IsNull() && ReadAssetName(*args_.target.packages, asset, name, allocator_)
               ? Text::FromValue(name.View())
               : Text();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
