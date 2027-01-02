#include "AnimationCompositionParentLink.h"

#include "../AssetObject.h"
#include "../AssetSources.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace animation_composition_parent_link {

// 끊긴 참조의 기록이 적는 부모의 자리다.
constexpr StringView ParentField = "parent";

// object가 든 에셋이다. 알 수 없으면 null이다.
AssetId AssetOrNull(EditorPackageSet& packages, ObjectHandle object) noexcept {
    const auto asset =
        object.IsNull() ? Result<AssetId>::Success({}) : AssetOfObject(packages, object);
    return asset ? asset.Value() : AssetId{};
}

} // namespace animation_composition_parent_link

void AnimationCompositionParentLink::Clear() noexcept {
    isChild_ = false;
    parent_ = {};
    asset_ = {};
    substitutions_.Clear();
    unused_.Clear();
    clips_.Clear();
    firsts_.Clear();
}

Result<void> AnimationCompositionParentLink::Read(EditorPackageSet& packages, ObjectHandle handle,
                                                  const AnimationComposition& composition,
                                                  AssetSources& sources) noexcept {
    Clear();
#if ROCKS_WITH_EDITOR_DATA
    using namespace animation_composition_parent_link;
    parent_ = composition.parent.Handle();
    if (parent_.IsNull()) {
        return FindMissingParent(packages, handle);
    }

    isChild_ = true;
    asset_ = AssetOrNull(packages, parent_);
    auto done = ReadSubstitutions(packages, composition, sources);
    done = done ? sources.Add(packages, parent_) : Move(done);
    if (!done) {
        return done;
    }

    // 풀리지 않는 부모는 합칠 때 문제로 알린다. 여기의 실패는 할당뿐이다.
    (void)ReadObject<AnimationComposition>(packages.Registry(), packages.Access(), parent_,
                                           [&](const AnimationComposition& parent) noexcept {
                                               done = ReadParent(packages, parent, sources);
                                               return Result<void>::Success();
                                           });
    return done;
#else
    (void)packages;
    (void)handle;
    (void)composition;
    (void)sources;
    return Result<void>::Success();
#endif
}

Result<void> AnimationCompositionParentLink::FindMissingParent(EditorPackageSet& packages,
                                                               ObjectHandle handle) noexcept {
    const auto package = packages.Registry().GetOutermost(packages.Access(), handle);
    const EditorPackageInfo* const info =
        package ? packages.FindByPackage(package.Value()) : nullptr;
    if (info == nullptr || packages.FirstUnresolved(*info) == nullptr) {
        return Result<void>::Success();
    }

    Array<EditorUnresolvedReference> missing(allocator_);
    if (auto listed = packages.ListUnresolved(*info, missing); !listed) {
        return listed;
    }

    for (const EditorUnresolvedReference& reference : missing) {
        if (reference.object == handle &&
            reference.location.View() == animation_composition_parent_link::ParentField) {
            isChild_ = true;
            asset_ = reference.record.target;
        }
    }

    return Result<void>::Success();
}

Result<void>
AnimationCompositionParentLink::ReadSubstitutions(EditorPackageSet& packages,
                                                  const AnimationComposition& composition,
                                                  AssetSources& sources) noexcept {
    auto done = Result<void>::Success();
#if ROCKS_WITH_EDITOR_DATA
    for (usize at = 0; done && at < composition.substitutions.Size(); ++at) {
        const AnimationCompositionSubstitution& item = composition.substitutions[at];
        const ObjectHandle target = item.target.Handle();
        done = substitutions_.TryPushBack(
            {.source = item.source.asset,
             .target = animation_composition_parent_link::AssetOrNull(packages, target)});
        done = done ? sources.Add(packages, target) : Move(done);
    }
#else
    (void)packages;
    (void)composition;
    (void)sources;
#endif
    return done;
}

Result<void> AnimationCompositionParentLink::ReadParent(EditorPackageSet& packages,
                                                        const AnimationComposition& parent,
                                                        AssetSources& sources) noexcept {
    Array<AssetId> clips(allocator_);
    auto done = Result<void>::Success();
    for (const ObjectHandle clip : parent.clips.View()) {
        done =
            done ? clips.TryPushBack(animation_composition_parent_link::AssetOrNull(packages, clip))
                 : Move(done);
        done = done ? sources.Add(packages, clip) : Move(done);
    }

    for (const AnimationCompositionSlotTrack& track : parent.slotTracks) {
        done = done ? firsts_.TryPushBack(static_cast<uint32>(clips_.Size())) : Move(done);
        for (const AnimationCompositionSegment& segment : track.segments) {
            done = done ? clips_.TryPushBack(segment.clip < clips.Size() ? clips[segment.clip]
                                                                         : AssetId{})
                        : Move(done);
        }
    }

    done = done ? firsts_.TryPushBack(static_cast<uint32>(clips_.Size())) : Move(done);
    for (const Substitution& item : substitutions_) {
        // 같은 source가 둘이면 한 번만 적는다.
        if (!clips.Contains(item.source) && !unused_.Contains(item.source)) {
            done = done ? unused_.TryPushBack(item.source) : Move(done);
        }
    }

    return done;
}

bool AnimationCompositionParentLink::HasSubstitution(AssetId source) const noexcept {
    for (const Substitution& item : substitutions_) {
        if (item.source == source) {
            return true;
        }
    }

    return false;
}

AssetId AnimationCompositionParentLink::ParentClip(uint32 track, uint32 segment) const noexcept {
    if (static_cast<usize>(track) + 1 >= firsts_.Size()) {
        return {};
    }

    const usize at = static_cast<usize>(firsts_[track]) + segment;
    return at < firsts_[track + 1] ? clips_[at] : AssetId{};
}

} // namespace rocks::editor
