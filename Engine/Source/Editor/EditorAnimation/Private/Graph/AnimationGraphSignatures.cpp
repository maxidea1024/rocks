#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphSignatures.h"

#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphSignature.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

AnimationGraphSignatures::AnimationGraphSignatures(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), view_(allocator) {
}

AnimationGraphSignatures::~AnimationGraphSignatures() noexcept = default;

Result<void> AnimationGraphSignatures::Read(EditorPackageSet& packages, AssetId graph,
                                            ObjectHandle object,
                                            const AnimationDocumentNodeRegistry& nodes) noexcept {
    if (names_ != &nodes.Names()) {
        Clear();
        names_ = &nodes.Names();
    }

    auto made = UniquePtr<AnimationGraphSignature>::TryMake(allocator_, allocator_);
    Result<void> read =
        made ? ReadAnimationGraphSignature(packages.Registry(), packages.Access(), object, graph,
                                           nodes, allocator_, *made.Value())
             : Result<void>::Failure(made.Error());
    if (read) {
        read = Keep(graph, Move(made.Value()));
    }

    if (!read) {
        // 옛 서명으로 컴파일하면 적용한 그래프와 맞지 않는 결과가 나온다.
        Remove(graph);
    }

    return read;
}

Result<void>
AnimationGraphSignatures::Keep(AssetId graph,
                               UniquePtr<AnimationGraphSignature>&& signature) noexcept {
    const usize found = Find(graph);
    if (found != IndexNone) {
        view_[found].signature = signature.Get();
        entries_[found] = Entry{Move(signature), ++lastRevision_};
        return Result<void>::Success();
    }

    // 둘 가운데 하나만 늘어나지 않게 자리를 먼저 잡는다.
    if (auto reserved = view_.TryEnsureCapacity(view_.Size() + 1); !reserved) {
        return reserved;
    }

    const AnimationGraphSignature* const kept = signature.Get();
    if (auto added = entries_.TryPushBack(Entry{Move(signature), ++lastRevision_}); !added) {
        return added;
    }

    return view_.TryPushBack({.graph = graph, .signature = kept});
}

void AnimationGraphSignatures::Remove(AssetId graph) noexcept {
    const usize found = Find(graph);
    if (found == IndexNone) {
        return;
    }

    (void)view_.TryRemoveAt(found);
    (void)entries_.TryRemoveAt(found);
}

void AnimationGraphSignatures::Clear() noexcept {
    view_.Clear();
    entries_.Clear();
    names_ = nullptr;
}

Span<const AnimationGraphAppliedSignature>
AnimationGraphSignatures::View(const AnimationDocumentNodeRegistry& nodes) const noexcept {
    return names_ == &nodes.Names() ? view_.View() : Span<const AnimationGraphAppliedSignature>();
}

Result<void> AnimationGraphSignatures::Resolve(EditorPackageSet& packages, AssetId graph,
                                               AssetId caller,
                                               const AnimationDocumentNodeRegistry& nodes,
                                               AnimationGraphSignature& out) const noexcept {
    const EditorPackageInfo* const package = packages.Find(graph);
    if (package == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto object = packages.Registry().FindChild(packages.Access(), package->package, StringView());
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto read = ReadAnimationGraphSignature(packages.Registry(), packages.Access(), object.Value(),
                                            caller, nodes, allocator_, out);
    return read ? UseAppliedAnimationSignature(View(nodes), graph, out) : Move(read);
}

uint64 AnimationGraphSignatures::RevisionOf(AssetId graph) const noexcept {
    const usize found = Find(graph);
    return found != IndexNone ? entries_[found].revision : 0;
}

usize AnimationGraphSignatures::Find(AssetId graph) const noexcept {
    for (usize index = 0; index < view_.Size(); ++index) {
        if (view_[index].graph == graph) {
            return index;
        }
    }

    return IndexNone;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
