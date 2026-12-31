#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPreviewTree.h"

#include "../../EditorAnimationLog.h"
#include "AnimationGraphPreviewLayers.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationPathTarget.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphNames.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorFramework/Shell/AppliedAssetReader.h>
#include <NodeGraph/GraphNameOrder.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace animation_graph_preview_tree {

bool IsSameParameter(const AnimationGraphPreviewParameter& left,
                     const AnimationGraphPreviewParameter& right) noexcept {
    return left.name == right.name && left.type == right.type && left.isPin == right.isPin &&
           left.toolTip.IsIdentical(right.toolTip);
}

bool IsSameGroup(const AnimationGraphPreviewGroup& left,
                 const AnimationGraphPreviewGroup& right) noexcept {
    if (left.scope != right.scope || left.parent != right.parent ||
        left.isReadable != right.isReadable || left.isShown != right.isShown ||
        left.label.View() != right.label.View() || !(left.place == right.place) ||
        !(left.graph == right.graph) || !(left.defaultGraph == right.defaultGraph) ||
        left.isLayer != right.isLayer || left.isRecursive != right.isRecursive ||
        !(left.pins == right.pins) || left.parameters.Size() != right.parameters.Size()) {
        return false;
    }

    for (usize index = 0; index < left.parameters.Size(); ++index) {
        if (!IsSameParameter(left.parameters[index], right.parameters[index])) {
            return false;
        }
    }

    return true;
}

// 할당 실패만 남긴다. 다른 오류는 그 그래프를 읽을 수 없는 것이다.
Result<void> KeepOutOfMemory(const Result<void>& result) noexcept {
    return !result && result.Error() == ErrorCode::OutOfMemory
               ? Result<void>::Failure(ErrorCode::OutOfMemory)
               : Result<void>::Success();
}

} // namespace animation_graph_preview_tree

AnimationGraphPreviewTree::AnimationGraphPreviewTree(Allocator& allocator) noexcept
    : allocator_(allocator), groups_(allocator), transitions_(allocator), seen_(allocator) {
}

AnimationGraphPreviewTree::~AnimationGraphPreviewTree() noexcept = default;

Result<void> AnimationGraphPreviewTree::Start(const AnimationGraphPreviewTreeArgs& args) noexcept {
    if (args.packages == nullptr || args.nodes == nullptr || args.values == nullptr ||
        args.asset.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args_.packages != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = args;
    return Result<void>::Success();
}

void AnimationGraphPreviewTree::Stop() noexcept {
    args_ = {};
    seen_.Clear();
}

AnimationGraphPreviewTree::Seen AnimationGraphPreviewTree::Look(AssetId asset) const noexcept {
    return {.stamp = args_.applied != nullptr ? args_.applied->StampApplied(asset)
                                              : StampEditorPackage(*args_.packages, asset),
            .isOpen = args_.packages->Find(asset) != nullptr};
}

AnimationGraphPreviewTree::Seen AnimationGraphPreviewTree::LookOwn() const noexcept {
    // 창의 그래프는 적용하지 않은 편집도 본다.
    return args_.object.IsNull()
               ? Look(args_.asset)
               : Seen{.stamp = StampEditorPackage(*args_.packages, args_.asset), .isOpen = true};
}

bool AnimationGraphPreviewTree::NeedsRead(bool readsCalls) const noexcept {
    if (args_.packages == nullptr) {
        return false;
    }

    if (reads_ == 0 || readsCalls != readCalls_ ||
        (args_.layers != nullptr && args_.layers->Revision() != seenLayers_)) {
        return true;
    }

    const Seen own = LookOwn();
    if (own.isOpen != own_.isOpen || !SameEditorPackageContent(own_.stamp, own.stamp)) {
        return true;
    }

    for (const Seen& seen : seen_) {
        const Seen now = Look(seen.stamp.id);
        if (now.isOpen != seen.isOpen || !SameEditorPackageContent(seen.stamp, now.stamp)) {
            return true;
        }
    }

    return false;
}

const AnimationGraphPreviewParameter*
AnimationGraphPreviewTree::Find(uint32 scope, Name name, AnimationValueType type) const noexcept {
    for (const AnimationGraphPreviewGroup& group : groups_) {
        if (group.scope != scope) {
            continue;
        }

        for (const AnimationGraphPreviewParameter& parameter : group.parameters) {
            if (parameter.name == name && parameter.type == type) {
                return &parameter;
            }
        }
    }

    return nullptr;
}

uint32 AnimationGraphPreviewTree::FindLayer(const AnimationGraphLayerPlace& place) const noexcept {
    for (uint32 index = 1; index < groups_.Size(); ++index) {
        if (groups_[index].isLayer && groups_[index].place == place) {
            return index;
        }
    }

    return 0;
}

void AnimationGraphPreviewTree::Read(bool readsCalls) noexcept {
    if (args_.packages == nullptr) {
        return;
    }

    ++reads_;
    readCalls_ = readsCalls;
    seenLayers_ = args_.layers != nullptr ? args_.layers->Revision() : 0;
    own_ = LookOwn();
    Reading reading(allocator_);
    reading.readsCalls = readsCalls;
    Array<String> transitions(allocator_);
    if (readsCalls) {
        args_.values->BeginScopes();
    }

    Result<void> read = ReadAll(reading);
    if (readsCalls) {
        args_.values->EndScopes();
    }

    if (read) {
        read = CollectTransitions(reading, transitions);
    }

    // 실패해도 본 것으로 적는다. 프레임마다 같은 실패를 되풀이하지 않는다.
    seen_.Clear();
    for (const Source& source : reading.sources) {
        if (source.asset == args_.asset) {
            continue;
        }

        if (auto added = seen_.TryPushBack(Look(source.asset)); !added && read) {
            read = Move(added);
        }
    }

    if (!read) {
        Log::Error(LogEditorAnimation,
                   "The preview parameters of the animation graph {Asset} could not be read "
                   "({Error})",
                   args_.asset, ErrorCodeName(read.Error()));
        return;
    }

    // 안쪽 묶음은 늘 바깥 묶음의 뒤에 있다.
    for (usize index = reading.groups.Size(); index-- > 0;) {
        AnimationGraphPreviewGroup& group = reading.groups[index];
        // Layer 노드에는 그래프를 고르는 줄이 늘 있다.
        group.isShown =
            group.isShown || group.isLayer || !group.isReadable || !group.parameters.IsEmpty();
        if (index != 0 && group.isShown) {
            reading.groups[group.parent].isShown = true;
        }
    }

    shapeRevision_ += IsSameShape(reading.groups.View()) ? 0 : 1;
    groups_ = Move(reading.groups);
    // ReadAll이 0번 그래프를 가장 먼저 읽는다.
    program_ = reading.sources[0].program;
    transitions_ = Move(transitions);
}

Result<void> AnimationGraphPreviewTree::ReadAll(Reading& reading) noexcept {
    auto source = Open(reading, args_.asset);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    AnimationGraphPreviewGroup own(allocator_);
    own.graph = args_.asset;
    own.defaultGraph = args_.asset;
    if (auto added = reading.groups.TryPushBack(Move(own)); !added) {
        return added;
    }

    return Fill(reading, source.Value());
}

Result<uint32> AnimationGraphPreviewTree::Open(Reading& reading, AssetId asset) noexcept {
    using namespace animation_graph_preview_tree;
    const uint32 count = static_cast<uint32>(reading.sources.Size());
    for (uint32 index = 0; index < count; ++index) {
        if (reading.sources[index].asset == asset) {
            return Result<uint32>::Success(index);
        }
    }

    Source source(allocator_);
    source.asset = asset;
    const auto object = asset == args_.asset && !args_.object.IsNull()
                            ? Result<ObjectHandle>::Success(args_.object)
                            : FindApplied(asset);
    const Result<void> read =
        object
            ? ReadObject<AnimationGraph>(args_.packages->Registry(), args_.packages->Access(),
                                         object.Value(),
                                         [&](const AnimationGraph& graph) noexcept {
                                             return ReadSource(graph, reading.readsCalls, source);
                                         })
            : Result<void>::Failure(object.Error());
    if (auto kept = KeepOutOfMemory(read); !kept) {
        return Result<uint32>::Failure(kept.Error());
    }

    source.isReadable = read.IsOk();
    auto added = reading.sources.TryPushBack(Move(source));
    return added ? Result<uint32>::Success(count) : Result<uint32>::Failure(added.Error());
}

Result<ObjectHandle> AnimationGraphPreviewTree::FindApplied(AssetId asset) noexcept {
    ObjectHandle package;
    if (args_.applied != nullptr) {
        auto applied = args_.applied->OpenApplied(asset);
        if (!applied) {
            return applied;
        }

        package = applied.Value();
    }

    if (package.IsNull()) {
        const EditorPackageInfo* const opened = args_.packages->Find(asset);
        if (opened == nullptr) {
            return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        }

        package = opened->package;
    }

    return args_.packages->Registry().FindChild(args_.packages->Access(), package, StringView());
}

Result<void> AnimationGraphPreviewTree::ReadSource(const AnimationGraph& graph, bool readsCalls,
                                                   Source& out) const noexcept {
    if (!graph.program.IsEmpty()) {
        out.program = ContentHasher::Hash(graph.program.View());
    }

    for (const AnimationGraphParameter& parameter : graph.parameters) {
        AnimationGraphPreviewParameter read;
        read.name = parameter.name;
        read.type = parameter.type;
        read.defaultValue = parameter.defaultValue;
        read.toolTip = parameter.tooltip.Clone();
        if (auto added = out.parameters.TryPushBack(Move(read)); !added) {
            return added;
        }
    }

    if (auto named = CollectAnimationGraphNames(graph.document, args_.nodes->Catalog(),
                                                AnimationGraphNameKind::TransitionRequest,
                                                allocator_, out.transitions);
        !named) {
        return named;
    }

    return readsCalls
               ? CollectAnimationCallNodes(graph.document, *args_.nodes, allocator_, out.calls)
               : Result<void>::Success();
}

Result<void> AnimationGraphPreviewTree::Fill(Reading& reading, uint32 source) noexcept {
    const uint32 at = static_cast<uint32>(reading.groups.Size() - 1);
    // 안쪽을 읽는 동안 두 배열이 옮겨질 수 있다.
    {
        const Source& read = reading.sources[source];
        AnimationGraphPreviewGroup& group = reading.groups[at];
        group.isReadable = read.isReadable;
        if (!read.isReadable) {
            // 앞서 본 파라미터를 잊지 않는다. 다시 읽으면 이름을 바꾼 것을 안다.
            return Result<void>::Success();
        }

        for (const AnimationGraphPreviewParameter& parameter : read.parameters) {
            AnimationGraphPreviewParameter copy;
            copy.name = parameter.name;
            copy.type = parameter.type;
            copy.defaultValue = parameter.defaultValue;
            copy.toolTip = parameter.toolTip.Clone();
            if (auto added = group.parameters.TryPushBack(Move(copy)); !added) {
                return added;
            }
        }

        if (auto followed = FollowNames(group); !followed) {
            return followed;
        }
    }

    if (auto opened = reading.open.TryPushBack(reading.sources[source].asset); !opened) {
        return opened;
    }

    for (usize index = 0; index < reading.sources[source].calls.Size(); ++index) {
        const AnimationGraphCallNode& read = reading.sources[source].calls[index];
        if (!read.isUsed || read.graph.IsNull() || NameTextEquals(read.name.View(), StringView())) {
            continue;
        }

        AnimationGraphCallNode call(allocator_);
        call.place = read.place;
        call.graph = read.graph;
        call.isLayer = read.isLayer;
        Result<void> added = call.name.TryAssign(read.name.View());
        if (added) {
            added = call.pins.TryAppend(read.pins.View());
        }

        if (added) {
            added = AddCall(reading, at, call);
        }

        if (!added) {
            return added;
        }
    }

    (void)reading.open.TryPopBack();
    return Result<void>::Success();
}

Result<void> AnimationGraphPreviewTree::AddCall(Reading& reading, uint32 parent,
                                                const AnimationGraphCallNode& call) noexcept {
    // 자기를 다시 부르거나 상한을 넘은 것은 컴파일이 진단한다.
    if (reading.open.Contains(call.graph) || reading.open.Size() > AnimationMaxCallDepth ||
        reading.groups.Size() >= AnimationMaxGraphUnits) {
        return Result<void>::Success();
    }

    NamePool& names = args_.nodes->Names();
    const auto name = names.TryIntern(call.name.View());
    const auto path =
        name ? JoinAnimationPath(names, allocator_, reading.groups[parent].path, name.Value())
             : Result<Name>::Failure(name.Error());
    if (!path) {
        // 이름으로 쓸 수 없는 글이면 컴파일이 진단한다.
        return path.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(path.Error())
                                                      : Result<void>::Success();
    }

    const AnimationGraphLayerPlace place{.outer = reading.groups[parent].scope,
                                         .node = call.place.node};
    AssetId chosen =
        call.isLayer && args_.layers != nullptr ? args_.layers->Chosen(place) : AssetId{};
    bool isRecursive = false;
    if (!chosen.IsNull()) {
        const auto calls = CallsOpen(reading, chosen);
        if (!calls) {
            return Result<void>::Failure(calls.Error());
        }

        isRecursive = calls.Value();
        chosen = isRecursive || chosen == call.graph ? AssetId{} : chosen;
    }

    const auto scope = args_.values->UseScope({.outer = place.outer,
                                               .node = place.node,
                                               .graph = call.graph,
                                               .chosen = chosen,
                                               .name = name.Value(),
                                               .isLayer = call.isLayer});
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    AnimationGraphPreviewGroup group(allocator_);
    group.scope = scope.Value();
    group.parent = parent;
    group.path = path.Value();
    group.place = place;
    group.graph = chosen.IsNull() ? call.graph : chosen;
    group.defaultGraph = call.graph;
    group.isLayer = call.isLayer;
    group.isRecursive = isRecursive;
    Result<void> copied = group.label.TryAssign(call.name.View());
    copied = copied ? group.pins.TryAppend(call.pins.View()) : Move(copied);
    if (!copied) {
        return copied;
    }

    const auto source = Open(reading, group.graph);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    const usize at = reading.groups.Size();
    if (auto added = reading.groups.TryPushBack(Move(group)); !added) {
        return added;
    }

    if (auto filled = Fill(reading, source.Value()); !filled) {
        return filled;
    }

    for (AnimationGraphPreviewParameter& parameter : reading.groups[at].parameters) {
        parameter.isPin = call.pins.Contains(parameter.name);
    }

    // 고른 그래프는 따로 로드하므로 이름도 그것의 프로그램으로 안다. 안쪽까지 읽은 뒤다.
    const Optional<ContentHash>& program = reading.sources[source.Value()].program;
    if (!chosen.IsNull() && program) {
        args_.values->NoteProgram(*program, scope.Value());
    }

    return Result<void>::Success();
}

Result<bool> AnimationGraphPreviewTree::CallsOpen(Reading& reading, AssetId graph) noexcept {
    // 앞에서부터 보며 부르는 그래프를 뒤에 더한다.
    Array<AssetId> pending(allocator_);
    Result<void> added = pending.TryPushBack(graph);
    for (usize at = 0; added && at < pending.Size(); ++at) {
        if (reading.open.Contains(pending[at])) {
            return Result<bool>::Success(true);
        }

        const auto source = Open(reading, pending[at]);
        if (!source) {
            return Result<bool>::Failure(source.Error());
        }

        for (const AnimationGraphCallNode& call : reading.sources[source.Value()].calls) {
            // 컴파일은 결과에 이어진 노드만 넣는다.
            if (call.isUsed && !call.graph.IsNull() && !pending.Contains(call.graph)) {
                added = added ? pending.TryPushBack(call.graph) : Move(added);
            }
        }
    }

    return added ? Result<bool>::Success(false) : Result<bool>::Failure(added.Error());
}

Result<void>
AnimationGraphPreviewTree::FollowNames(const AnimationGraphPreviewGroup& group) noexcept {
    Array<AnimationCallValue> parameters(allocator_);
    for (const AnimationGraphPreviewParameter& parameter : group.parameters) {
        if (auto added = parameters.TryPushBack(
                AnimationCallValue{.name = parameter.name, .type = parameter.type});
            !added) {
            return added;
        }
    }

    const Array<AnimationCallValue>& read = parameters;
    return args_.values->Follow(read.View(), group.scope);
}

Result<void> AnimationGraphPreviewTree::CollectTransitions(const Reading& reading,
                                                           Array<String>& out) const noexcept {
    for (const Source& source : reading.sources) {
        for (const String& name : source.transitions) {
            bool isKnown = false;
            for (const String& known : out) {
                isKnown = isKnown || NameTextEquals(known.View(), name.View());
            }

            if (isKnown) {
                continue;
            }

            String copy(allocator_);
            Result<void> added = copy.TryAssign(name.View());
            if (added) {
                added = out.TryPushBack(Move(copy));
            }

            if (!added) {
                return added;
            }
        }
    }

    algo::Sort(out.View(), [](const String& left, const String& right) noexcept {
        return nodegraph::CompareNameText(left.View(), right.View()) < 0;
    });
    return Result<void>::Success();
}

bool AnimationGraphPreviewTree::IsSameShape(
    Span<const AnimationGraphPreviewGroup> groups) const noexcept {
    if (groups.Size() != groups_.Size()) {
        return false;
    }

    for (usize index = 0; index < groups.Size(); ++index) {
        if (!animation_graph_preview_tree::IsSameGroup(groups_[index], groups[index])) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
