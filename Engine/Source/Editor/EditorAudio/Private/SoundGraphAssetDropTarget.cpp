#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphAssetDropTarget.h"

#include "EditorAudioLog.h"
#include "SoundGraphPatchGathering.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/PackageReader.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <AudioAssets/WaveTableBank.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeTypeMenu.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraphPatch.generated.h>
#include <SoundGraph/SoundGraphPatch.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

using soundgraph::SoundGraphPinDrop;
using soundgraph::SoundPinType;

constexpr TextLiteral DropOnGraphTitle =
    Loc("SoundGraphEditor.AssetDrop.EditGraph", "Drop Assets on Graph");
constexpr TextLiteral DropOnPinTitle =
    Loc("SoundGraphEditor.AssetDrop.EditPin", "Drop Assets on Pin");

constexpr TextLiteral ConnectHint = Loc(
    "SoundGraphEditor.AssetDrop.Connect",
    "Add a node with {Name} as a connected input (Shift: set on the node, Alt: only the input)");
constexpr TextLiteral ConnectManyHint =
    Loc("SoundGraphEditor.AssetDrop.ConnectMany",
        "Add a node with {Name} as a connected input (Alt: only the input)");
constexpr TextLiteral ValueHint =
    Loc("SoundGraphEditor.AssetDrop.Value", "Add a node with {Name} set on it");
constexpr TextLiteral InputHint =
    Loc("SoundGraphEditor.AssetDrop.Input", "Add a graph input with {Name}");
constexpr TextLiteral PatchHint = Loc("SoundGraphEditor.AssetDrop.Patch", "Add {Name}");
constexpr TextLiteral PinValueHint = Loc("SoundGraphEditor.AssetDrop.PinValue", "Set to {Name}");
constexpr TextLiteral PinInputHint =
    Loc("SoundGraphEditor.AssetDrop.PinInput", "Connect a graph input with {Name}");

constexpr TextLiteral FolderReject =
    Loc("SoundGraphEditor.AssetDrop.Folder", "Folders cannot be placed in a sound graph");
constexpr TextLiteral TypeReject = Loc(
    "SoundGraphEditor.AssetDrop.Type",
    "Only sound clips, wave table banks and sound graph patches can be placed in a sound graph");
constexpr TextLiteral MixedReject =
    Loc("SoundGraphEditor.AssetDrop.Mixed", "Place assets of one type at a time");
constexpr TextLiteral RecursiveReject =
    Loc("SoundGraphEditor.AssetDrop.Recursive", "A patch cannot call itself");
constexpr TextLiteral PatchPinReject =
    Loc("SoundGraphEditor.AssetDrop.PatchPin", "Patches cannot be placed on a pin");
constexpr TextLiteral NotInputReject =
    Loc("SoundGraphEditor.AssetDrop.NotInput", "Assets can only be placed on input pins");
constexpr TextLiteral WrongTypeReject =
    Loc("SoundGraphEditor.AssetDrop.WrongType", "This pin does not take this type of asset");
constexpr TextLiteral OneOnlyReject =
    Loc("SoundGraphEditor.AssetDrop.OneOnly", "This pin takes only one asset");
constexpr TextLiteral TooManyReject =
    Loc("SoundGraphEditor.AssetDrop.TooMany", "Too many assets for one array");
constexpr TextLiteral ConnectedReject =
    Loc("SoundGraphEditor.AssetDrop.Connected", "This pin is already connected");
constexpr TextLiteral UnreadableReject =
    Loc("SoundGraphEditor.AssetDrop.Unreadable", "The sound graph could not be read");

constexpr TextLiteral PatchFailedText =
    Loc("SoundGraphEditor.AssetDrop.PatchFailed", "The patch could not be added");

// 끄는 에셋의 종류다.
enum class DropKind : uint8 {
    Unsupported,
    Clip,
    WaveTableBank,
    Patch
};

DropKind KindOf(TypeRegistry& types, TypeId type) noexcept {
    const auto isType = [&types, type](TypeId base) noexcept {
        auto derived = types.IsA(type, base);
        return derived && derived.Value();
    };
    return isType(ObjectTypeIdOf<SoundClip>())         ? DropKind::Clip
           : isType(ObjectTypeIdOf<WaveTableBank>())   ? DropKind::WaveTableBank
           : isType(ObjectTypeIdOf<SoundGraphPatch>()) ? DropKind::Patch
                                                       : DropKind::Unsupported;
}

} // namespace

enum class SoundGraphAssetDropTarget::Action : uint8 {
    None,
    // 핀 값으로 넣거나 새 입력을 잇는다.
    OnPin,
    // 그래프 입력만 만든다.
    PlaceInput,
    // 노드 메뉴를 열어 고른 노드에 새 입력을 잇는다.
    OpenMenu,
    // 노드 메뉴를 열어 고른 노드의 핀 값으로 넣는다.
    OpenMenuForValue,
    PlacePatches
};

struct SoundGraphAssetDropTarget::Plan {
    Action action;
    // 받으면 할 일({Name}은 끄는 에셋), None이면 받지 않는 까닭이다.
    TextLiteral hint;
};

SoundGraphAssetDropTarget::SoundGraphAssetDropTarget(Allocator& allocator) noexcept
    : allocator_(allocator), assets_(allocator), menuAssets_(allocator) {
}

Result<void> SoundGraphAssetDropTarget::Start(const SoundGraphAssetDropArgs& args) noexcept {
    if (args.target.packages == nullptr || args.target.nodes == nullptr || !args.target.model ||
        args.canvas == nullptr || args.notifications == nullptr || args.asset.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = args;
    started_ = true;
    return Result<void>::Success();
}

void SoundGraphAssetDropTarget::Stop() noexcept {
    started_ = false;
    args_ = {};
    assets_.Clear();
    menuAssets_.Clear();
    checkedDrag_.Reset();
}

ui::DragOverReply SoundGraphAssetDropTarget::Judge(const GraphDropSpot& spot,
                                                   const ui::DragEvent& event) noexcept {
    auto* drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    if (!started_ || drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    const Plan plan = PlanDrop(spot, event, *drag);
    if (plan.action == Action::None) {
        drag->SetVerdict(ui::DragOverReply::Reject, Text(plan.hint));
        return ui::DragOverReply::Reject;
    }

    // 끌기의 기본 글이 에셋 이름이나 개수다.
    drag->SetVerdict(ui::DragOverReply::Accept,
                     Text::Format(plan.hint, {{"Name", drag->Label().Clone()}}));
    return ui::DragOverReply::Accept;
}

void SoundGraphAssetDropTarget::Leave(const ui::DragEvent& event) noexcept {
    if (auto* drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool SoundGraphAssetDropTarget::Drop(const GraphDropSpot& spot,
                                     const ui::DragEvent& event) noexcept {
    const auto* drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    if (!started_ || drag == nullptr) {
        return false;
    }

    // 끄는 사이 문서가 바뀌었을 수 있어 다시 판정한다.
    switch (PlanDrop(spot, event, *drag).action) {
    case Action::OnPin:
        return DropOnPin(*spot.pin, spot.graph);
    case Action::PlaceInput:
        return PlaceInput(spot.graph, spot.point);
    case Action::OpenMenu:
        return OpenMenu(spot, false, event.pointer.userId);
    case Action::OpenMenuForValue:
        return OpenMenu(spot, true, event.pointer.userId);
    case Action::PlacePatches:
        return PlacePatches(spot.graph, spot.point);
    default:
        return false;
    }
}

SoundGraphAssetDropTarget::Plan
SoundGraphAssetDropTarget::PlanDrop(const GraphDropSpot& spot, const ui::DragEvent& event,
                                    const AssetDragOperation& drag) noexcept {
    TypeRegistry& types = args_.target.packages->Registry().Types();
    DropKind kind = DropKind::Unsupported;
    assets_.Clear();
    for (const AssetDragItem& item : drag.Items()) {
        if (item.asset.IsNull()) {
            return {Action::None, FolderReject};
        }

        const DropKind each = KindOf(types, item.type);
        if (each == DropKind::Unsupported) {
            return {Action::None, TypeReject};
        }

        if (!assets_.IsEmpty() && each != kind) {
            return {Action::None, MixedReject};
        }

        kind = each;
        if (auto pushed = assets_.TryPushBack(item.asset.value); !pushed) {
            Log::Warning(LogEditorAudio, "The dragged assets could not be listed ({Error})",
                         ErrorCodeName(pushed.Error()));
            return {Action::None, UnreadableReject};
        }
    }

    if (kind == DropKind::Patch) {
        return PlanPatches(spot, event);
    }

    if (assets_.Size() > soundgraph::MaxSoundGraphArray) {
        return {Action::None, TooManyReject};
    }

    type_ = kind == DropKind::Clip ? SoundPinType::Clip : SoundPinType::WaveTableBank;
    if (spot.pin) {
        return PlanPin(*spot.pin, spot.graph);
    }

    // 함께 누르면 Alt를 먼저 본다(UE와 같다). 여럿이면 배열이라 노드에 보일 값 칸이 없어 Shift를
    // 보지 않는다.
    if (event.modifiers.alt) {
        return {Action::PlaceInput, InputHint};
    }

    if (assets_.Size() > 1) {
        return {Action::OpenMenu, ConnectManyHint};
    }

    return event.modifiers.shift ? Plan{Action::OpenMenuForValue, ValueHint}
                                 : Plan{Action::OpenMenu, ConnectHint};
}

SoundGraphAssetDropTarget::Plan
SoundGraphAssetDropTarget::PlanPatches(const GraphDropSpot& spot,
                                       const ui::DragEvent& event) noexcept {
    if (spot.pin) {
        return {Action::None, PatchPinReject};
    }

    // SoundGraph를 부르는 Patch는 없다.
    return args_.target.patch && CallsThisPatch(event) ? Plan{Action::None, RecursiveReject}
                                                       : Plan{Action::PlacePatches, PatchHint};
}

SoundGraphAssetDropTarget::Plan SoundGraphAssetDropTarget::PlanPin(const GraphPinRef& pin,
                                                                   Guid graph) noexcept {
    const soundgraph::SoundGraphPinRef at{graph, pin.node, pin.pin, pin.direction};
    SoundGraphPinDrop drop = SoundGraphPinDrop::NotInput;
    auto judged = ReadSoundGraph(
        args_.target, allocator_,
        SoundGraphReader::CreateLambda(
            [this, &at, &drop](const soundgraph::SoundGraphMemberEditContext& context) noexcept {
                auto done = soundgraph::JudgeSoundGraphPinDrop(context, at, Dropped());
                drop = done ? done.Value() : drop;
                return done ? Result<void>::Success() : Result<void>::Failure(done.Error());
            }));
    if (!judged) {
        return {Action::None, UnreadableReject};
    }

    switch (drop) {
    case SoundGraphPinDrop::SetValue:
        return {Action::OnPin, PinValueHint};
    case SoundGraphPinDrop::ConnectInput:
        return {Action::OnPin, PinInputHint};
    case SoundGraphPinDrop::WrongType:
        return {Action::None, WrongTypeReject};
    case SoundGraphPinDrop::OneOnly:
        return {Action::None, OneOnlyReject};
    case SoundGraphPinDrop::Connected:
        return {Action::None, ConnectedReject};
    default:
        return {Action::None, NotInputReject};
    }
}

bool SoundGraphAssetDropTarget::CallsThisPatch(const ui::DragEvent& event) noexcept {
    const AssetIndex* index = args_.target.packages->Index();
    const uint64 revision = index != nullptr ? index->Revision() : 0;
    if (checkedDrag_.Lock().Get() == event.operation.Get() && checkedRevision_ == revision) {
        return checkedResult_;
    }

    auto found = FindThisPatch();
    if (!found) {
        // 읽을 수 없는 Patch의 재귀는 자동 검사가 노드에 표시한다.
        Log::Warning(LogEditorAudio,
                     "The patches called by the dragged patches could not be listed ({Error})",
                     ErrorCodeName(found.Error()));
    }

    checkedDrag_ = WeakPtr<ui::DragOperation>(event.operation);
    checkedRevision_ = revision;
    checkedResult_ = found && found.Value();
    return checkedResult_;
}

Result<bool> SoundGraphAssetDropTarget::FindThisPatch() noexcept {
    const AssetIndex* index = args_.target.packages->Index();
    Array<AssetId> pending(allocator_);
    for (const Guid& asset : assets_) {
        if (auto pushed = pending.TryPushBack(AssetId{asset}); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    // 앞에서부터 보며 부르는 Patch를 뒤에 더한다.
    Array<const PackageDependencyEntry*> called(allocator_);
    for (usize at = 0; at < pending.Size(); ++at) {
        if (pending[at] == args_.asset) {
            return Result<bool>::Success(true);
        }

        called.Clear();
        auto listed =
            index != nullptr
                ? index->Dependencies(pending[at], DependencyKindBit(PackageDependencyKind::Build),
                                      called)
                : Result<void>::Success();
        if (!listed && listed.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(listed.Error());
        }

        for (const PackageDependencyEntry* entry : called) {
            bool seen = false;
            for (usize before = 0; before < pending.Size() && !seen; ++before) {
                seen = pending[before] == entry->asset;
            }

            if (!seen) {
                if (auto pushed = pending.TryPushBack(entry->asset); !pushed) {
                    return Result<bool>::Failure(pushed.Error());
                }
            }
        }
    }

    return Result<bool>::Success(false);
}

soundgraph::SoundGraphDroppedAssets SoundGraphAssetDropTarget::Dropped() const noexcept {
    return {type_, assets_.View()};
}

bool SoundGraphAssetDropTarget::DropOnPin(const GraphPinRef& pin, Guid graph) noexcept {
    const soundgraph::SoundGraphPinRef at{graph, pin.node, pin.pin, pin.direction};
    Guid input{};
    const bool dropped = EditSoundGraph(
        args_.target, allocator_, "place assets on a pin", Text(DropOnPinTitle),
        SoundGraphEditBuilder::CreateLambda(
            [this, &at, &input](const SoundGraphEditing& edit) noexcept {
                auto made = soundgraph::DropSoundAssetsOnPin(edit.context, at, Dropped(),
                                                             edit.layout, edit.ids, edit.commands);
                input = made ? made.Value() : Guid{};
                return made ? Result<void>::Success() : Result<void>::Failure(made.Error());
            }));
    if (dropped && !(input == Guid{})) {
        Select(input);
    }

    return dropped;
}

bool SoundGraphAssetDropTarget::PlaceInput(Guid graph, Vec2 point) noexcept {
    Guid node{};
    const bool placed = EditSoundGraph(
        args_.target, allocator_, "place an asset input", Text(DropOnGraphTitle),
        SoundGraphEditBuilder::CreateLambda(
            [this, graph, point, &node](const SoundGraphEditing& edit) noexcept {
                auto made = soundgraph::PlaceSoundAssetInput(
                    edit.context, Dropped(),
                    {.graph = graph, .position = point, .layout = &edit.layout, .pin = {}},
                    edit.ids, edit.commands);
                node = made ? made.Value() : Guid{};
                return made ? Result<void>::Success() : Result<void>::Failure(made.Error());
            }));
    if (placed) {
        Select(node);
    }

    return placed;
}

bool SoundGraphAssetDropTarget::OpenMenu(const GraphDropSpot& spot, bool setValue,
                                         uint32 user) noexcept {
    menuAssets_ = Move(assets_);
    menuType_ = type_;
    auto opened = args_.canvas->OpenNodeTypeMenu(
        spot.point,
        {.accepts = Delegate<bool(Name)>::CreateLambda([this](Name type) noexcept {
             const soundgraph::SoundGraphNodeRegistry& nodes = *args_.target.nodes;
             return soundgraph::TakesSoundGraphAssets(nodes.Registry(), nodes.Catalog().Domain(),
                                                      type, {menuType_, menuAssets_.View()});
         }),
         .chosen = Delegate<void(Name, Guid, Vec2)>::CreateLambda(
             [this, setValue](Name type, Guid graph, Vec2 point) noexcept {
                 PlaceNode(type, graph, point, setValue);
             })},
        user);
    if (!opened) {
        Log::Warning(LogEditorAudio,
                     "The node menu for the dropped assets could not be opened ({Error})",
                     ErrorCodeName(opened.Error()));
    }

    return opened.IsOk();
}

void SoundGraphAssetDropTarget::PlaceNode(Name type, Guid graph, Vec2 point,
                                          bool setValue) noexcept {
    // 창이 놓이면 캔버스가 모델을 잃어 메뉴와 함께 이 호출도 없어진다.
    Guid node{};
    const bool placed = EditSoundGraph(
        args_.target, allocator_, "place a node for an asset", Text(DropOnGraphTitle),
        SoundGraphEditBuilder::CreateLambda([&](const SoundGraphEditing& edit) noexcept {
            auto made = soundgraph::PlaceSoundAssetNode(
                edit.context, type, {menuType_, menuAssets_.View()}, setValue,
                {.graph = graph, .position = point, .layout = &edit.layout, .pin = {}}, edit.ids,
                edit.commands);
            node = made ? made.Value() : Guid{};
            return made ? Result<void>::Success() : Result<void>::Failure(made.Error());
        }));
    if (placed) {
        Select(node);
    }
}

bool SoundGraphAssetDropTarget::PlacePatches(Guid graph, Vec2 point) noexcept {
    EditorPackageSet& packages = *args_.target.packages;
    soundgraph::SoundGraphPatchSources patches(allocator_);
    AssetDiagnostic failure;
    auto gathered = GatherSoundGraphPatches(packages, assets_.View(), allocator_, patches, failure);
    Array<Guid> created(allocator_);
    bool placed = false;
    if (gathered) {
        placed = EditSoundGraph(
            args_.target, allocator_, "place patch nodes", Text(DropOnGraphTitle),
            SoundGraphEditBuilder::CreateLambda([&](const SoundGraphEditing& edit) noexcept {
                return soundgraph::PlaceSoundGraphPatches(
                    edit.context, assets_.View(), patches, args_.target.nodes->Names(),
                    {.graph = graph, .position = point, .layout = &edit.layout, .pin = {}},
                    edit.ids, edit.commands, created);
            }));
    } else {
        Log::Error(LogEditorAudio, "The dropped patch {Asset} could not be read ({Error})",
                   AssetId{failure.asset}, ErrorCodeName(gathered.Error()));
    }

    if (placed) {
        args_.canvas->SetSelection(created.View());
        return true;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(PatchFailedText);
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)args_.notifications->AddShowLogLink(info);
    (void)args_.notifications->Add(Move(info));
    return false;
}

void SoundGraphAssetDropTarget::Select(Guid node) noexcept {
    const Guid selected[] = {node};
    args_.canvas->SetSelection(selected);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
