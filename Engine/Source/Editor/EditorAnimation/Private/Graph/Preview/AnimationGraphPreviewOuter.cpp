#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPreviewOuter.h"

#include "../../AssetReference.h"
#include "../../EditorAnimationLog.h"
#include "../AnimationGraphAssetMatch.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace animation_graph_preview_outer {

// 실행 취소 목록에 보이는 이름이다.
constexpr StringView ChooseGraphTitle = "Set Preview In";
constexpr StringView ChooseLayerTitle = "Set Preview Layer";

} // namespace animation_graph_preview_outer

AnimationGraphPreviewOuter::AnimationGraphPreviewOuter(Allocator& allocator) noexcept
    : allocator_(allocator), choices_(allocator) {
}

AnimationGraphPreviewOuter::~AnimationGraphPreviewOuter() noexcept = default;

Result<void>
AnimationGraphPreviewOuter::Start(const AnimationGraphPreviewOuterArgs& args) noexcept {
    if (args.packages == nullptr || args.nodes == nullptr || args.edits == nullptr ||
        args.document == nullptr || args.asset.IsNull() || args.object.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args_.packages != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = args;
    return Result<void>::Success();
}

void AnimationGraphPreviewOuter::Stop() noexcept {
    if (content_) {
        content_->tree.Stop();
    }

    args_ = {};
}

// --- 읽기 ---

bool AnimationGraphPreviewOuter::NeedsRead() const noexcept {
    if (args_.packages == nullptr) {
        return false;
    }

    const EditorPackageSet& packages = *args_.packages;
    if (reads_ == 0 ||
        !SameEditorPackageContent(seen_, StampEditorPackage(packages, args_.asset))) {
        return true;
    }

    if (graph_.IsNull()) {
        return false;
    }

    if (openError_ != ErrorCode::None) {
        return !SameEditorPackageContent(failed_, StampEditorPackage(packages, graph_));
    }

    return content_ && content_->tree.NeedsRead(true);
}

void AnimationGraphPreviewOuter::Read() noexcept {
    if (args_.packages == nullptr) {
        return;
    }

    ++reads_;
    seen_ = StampEditorPackage(*args_.packages, args_.asset);
    const AssetId oldGraph = graph_;
    const Name oldLayer = layer_;
    ReadSettings();

    Array<Name> choices(allocator_);
    const Array<Name>& collected = choices;
    AnimationGraphOuterState state = AnimationGraphOuterState::Alone;
    layerGroup_ = 0;
    if (!graph_.IsNull()) {
        Result<void> read = Result<void>::Success();
        if (!content_ || !(contentGraph_ == graph_)) {
            auto made = MakeContent(graph_);
            if (made) {
                content_ = Move(made.Value());
                contentGraph_ = graph_;
            } else {
                content_.Reset();
                contentGraph_ = {};
                read = Result<void>::Failure(made.Error());
            }
        }

        read = read ? ReadContent(*content_, graph_) : Move(read);
        read = read ? Collect(content_->tree, choices) : Move(read);
        const ErrorCode error = read ? ErrorCode::None : read.Error();
        if (error != openError_ && error != ErrorCode::None) {
            Log::Warning(LogEditorAnimation,
                         "The animation graph {Outer} chosen to preview {Asset} in could not be "
                         "read ({Error})",
                         graph_, args_.asset, ErrorCodeName(error));
        }

        openError_ = error;
        failed_ = StampEditorPackage(*args_.packages, graph_);
        state = read ? Judge(collected.View(), layerGroup_) : AnimationGraphOuterState::Unreadable;
    }

    if (!(oldGraph == graph_) || !(oldLayer == layer_) || state != state_ ||
        !(choices == choices_)) {
        ++revision_;
    }

    state_ = state;
    choices_ = Move(choices);
}

void AnimationGraphPreviewOuter::ReadSettings() noexcept {
    const auto read =
        ReadObject<AnimationGraph>(args_.packages->Registry(), args_.packages->Access(),
                                   args_.object, [this](const AnimationGraph& graph) noexcept {
                                       graph_ = graph.previewOuterGraph.asset;
                                       layer_ = graph.previewLayer;
                                       return Result<void>::Success();
                                   });
    if (!read) {
        Log::Error(
            LogEditorAnimation,
            "The preview settings of the animation graph {Asset} could not be read ({Error})",
            args_.asset, ErrorCodeName(read.Error()));
    }
}

Result<UniquePtr<AnimationGraphPreviewOuter::Content>>
AnimationGraphPreviewOuter::MakeContent(AssetId graph) const noexcept {
    auto made = UniquePtr<Content>::TryMake(allocator_, allocator_);
    if (!made) {
        return made;
    }

    Content& content = *made.Value();
    const auto started = content.tree.Start({.packages = args_.packages,
                                             .nodes = args_.nodes,
                                             .applied = args_.applied,
                                             .values = &content.values,
                                             .layers = &content.layers,
                                             .asset = graph});
    return started ? Move(made) : Result<UniquePtr<Content>>::Failure(started.Error());
}

Result<void> AnimationGraphPreviewOuter::ReadContent(Content& content, AssetId graph) noexcept {
    if (args_.packages->Find(graph) == nullptr) {
        if (const auto opened = args_.packages->Open(graph); !opened) {
            return Result<void>::Failure(opened.Error());
        }
    }

    if (content.tree.NeedsRead(true)) {
        // 고른 그래프는 바깥 그래프가 의존하지 않는다.
        content.layers.OpenChosen(*args_.packages);
        content.tree.Read(true);
        if (const Optional<ContentHash>& program = content.tree.Program()) {
            content.values.NoteProgram(*program);
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphPreviewOuter::Collect(const AnimationGraphPreviewTree& tree,
                                                 Array<Name>& out) const noexcept {
    // 묶음마다 그 안에 이 그래프를 넣으면 순환이 되는지다. 바깥 묶음이 늘 앞에 있다.
    Array<bool> isInside(allocator_);
    const Span<const AnimationGraphPreviewGroup> groups = tree.Groups();
    for (usize index = 0; index < groups.Size(); ++index) {
        const AnimationGraphPreviewGroup& group = groups[index];
        const bool isOuterInside = index != 0 && isInside[group.parent];
        if (index != 0 && group.isLayer && !isOuterInside) {
            if (auto added = out.TryPushBack(group.path); !added) {
                return added;
            }
        }

        bool isUsed = isOuterInside;
        if (!isUsed) {
            const auto calls =
                CallsAnimationGraph(*args_.packages, args_.asset, group.graph, allocator_);
            if (!calls) {
                return Result<void>::Failure(calls.Error());
            }

            isUsed = calls.Value();
        }

        if (auto added = isInside.TryPushBack(isUsed); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

AnimationGraphOuterState AnimationGraphPreviewOuter::Judge(Span<const Name> choices,
                                                           uint32& group) const noexcept {
    const Span<const AnimationGraphPreviewGroup> groups = content_->tree.Groups();
    if (groups.IsEmpty() || !groups[0].isReadable) {
        return AnimationGraphOuterState::Unreadable;
    }

    if (!content_->tree.Program()) {
        return AnimationGraphOuterState::NoProgram;
    }

    if (layer_.IsNone()) {
        return AnimationGraphOuterState::NoLayer;
    }

    // 0번은 Layer 노드의 묶음이 아니다.
    uint32 found = 0;
    for (uint32 index = 1; found == 0 && index < groups.Size(); ++index) {
        found = groups[index].isLayer && groups[index].path == layer_ ? index : 0;
    }

    if (found == 0) {
        return AnimationGraphOuterState::NoLayer;
    }

    for (const Name choice : choices) {
        if (choice == layer_) {
            group = found;
            return AnimationGraphOuterState::Ready;
        }
    }

    return AnimationGraphOuterState::Recursive;
}

bool AnimationGraphPreviewOuter::IsAroundLayer(uint32 group) const noexcept {
    if (layerGroup_ == 0) {
        return false;
    }

    const Span<const AnimationGraphPreviewGroup> groups = content_->tree.Groups();
    uint32 around = groups[layerGroup_].parent;
    while (around != 0 && around != group) {
        around = groups[around].parent;
    }

    return around == group;
}

bool AnimationGraphPreviewOuter::HasPin(Name name) const noexcept {
    return layerGroup_ != 0 && content_->tree.Groups()[layerGroup_].pins.Contains(name);
}

// --- 고르기 ---

bool AnimationGraphPreviewOuter::CanEdit() const noexcept {
    return args_.packages != nullptr && !args_.document->IsReadOnly();
}

bool AnimationGraphPreviewOuter::CanUse(AssetId graph) const noexcept {
    if (args_.packages == nullptr || graph.IsNull()) {
        return false;
    }

    EditorPackageSet& packages = *args_.packages;
    if (!CanReferenceAsset(packages, args_.asset, graph) ||
        !UsesAnimationSkeleton(packages, graph,
                               ReadAnimationGraphSkeleton(packages, args_.object))) {
        return false;
    }

    // 자기 자신도 부르는 것으로 센다.
    const auto calls = CallsAnimationGraph(packages, args_.asset, graph, allocator_);
    return calls && !calls.Value();
}

Result<void> AnimationGraphPreviewOuter::ChooseGraph(AssetId graph) noexcept {
    if (!CanEdit()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    if (graph.IsNull()) {
        return Write({}, {});
    }

    // 함께 적을 Layer를 정하려면 고른 그래프를 먼저 읽어야 한다.
    UniquePtr<Content> made;
    if (!content_ || !(contentGraph_ == graph)) {
        auto content = MakeContent(graph);
        if (!content) {
            return Result<void>::Failure(content.Error());
        }

        made = Move(content.Value());
    }

    Content& content = made ? *made : *content_;
    Array<Name> choices(allocator_);
    Result<void> read = ReadContent(content, graph);
    read = read ? Collect(content.tree, choices) : Move(read);
    if (!read) {
        return read;
    }

    const Name first = choices.IsEmpty() ? Name{} : choices[0];
    if (auto written = Write(graph, choices.Contains(layer_) ? layer_ : first); !written) {
        if (!made) {
            // 지금 보이는 것의 트리를 새로 읽었다. 묶음의 번호도 맞춘다.
            Read();
        }

        return written;
    }

    if (made) {
        content_ = Move(made);
        contentGraph_ = graph;
    }

    // 다음 프레임이 앞의 그래프를 새 내용으로 재생하지 않게 바로 맞춘다.
    Read();
    return Result<void>::Success();
}

Result<void> AnimationGraphPreviewOuter::ChooseLayer(Name layer) noexcept {
    return CanEdit() ? Write(graph_, layer) : Result<void>::Failure(ErrorCode::PermissionDenied);
}

Result<void> AnimationGraphPreviewOuter::Write(AssetId graph, Name layer) noexcept {
    using namespace animation_graph_preview_outer;
    const TypeSchema& schema = GeneratedType<AnimationGraph>::Schema();
    const Guid fields[] = {detail::FindDeclaredFieldId(schema, "previewOuterGraph"),
                           detail::FindDeclaredFieldId(schema, "previewLayer")};
    // 처리기에 담을 수 있는 크기를 넘으므로 가리켜 넘긴다. EditFields가 돌아오기 전에 쓰인다.
    const struct {
        EditorPackageSet* packages;
        AssetId graph;
        Name layer;
    } change{args_.packages, graph, layer};
    CommandHeader header;
    header.document = args_.document->Id();
    const CommandResult result = args_.edits->EditFields(
        header, Span<const ObjectHandle>(&args_.object, 1), fields,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda([&change](ObjectHandle object,
                                                                             uint32) noexcept {
            auto written = WriteObject<AnimationGraph>(
                change.packages->Registry(), change.packages->Access(), object,
                [&change](AnimationGraph& value) noexcept {
                    auto assigned = value.previewOuterGraph.TryAssign(change.graph, {});
                    value.previewLayer = assigned ? change.layer : value.previewLayer;
                    return assigned;
                });
            return written ? Result<bool>::Success(true) : Result<bool>::Failure(written.Error());
        }),
        graph == graph_ ? ChooseLayerTitle : ChooseGraphTitle);
    if (result.IsSuccess()) {
        return Result<void>::Success();
    }

    Log::Warning(LogEditorAnimation,
                 "The preview settings of the animation graph {Asset} were not changed: {Status} "
                 "({Error})",
                 args_.asset, CommandStatusName(result.status), ErrorCodeName(result.error));
    return Result<void>::Failure(result.error == ErrorCode::None ? ErrorCode::PermissionDenied
                                                                 : result.error);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
