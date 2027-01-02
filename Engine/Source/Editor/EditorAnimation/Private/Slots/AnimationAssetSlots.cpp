#include "AnimationAssetSlots.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraphTools/AnimationGraphSlots.h>
#include <AnimationTools/ChildAnimationComposition.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace animation_asset_slots {

Result<void> ReadCompositionSlots(EditorPackageSet& packages, ObjectHandle object,
                                  AnimationAssetSlots& out) noexcept {
    Array<AnimationCompositionDiagnostic> issues(out.slots.GetAllocator());
    auto read = ReadMergedAnimationComposition(
        packages.Registry(), packages.Access(), object,
        AnimationCompositionReader::CreateLambda(
            [&out](const AnimationComposition& value) noexcept {
                out.skeleton = value.skeleton.Handle();
                auto done = Result<void>::Success();
                for (usize at = 0; done && at < value.slotTracks.Size(); ++at) {
                    const Name slot = value.slotTracks[at].slot;
                    done = slot.IsNone() ? Move(done) : out.slots.TryPushBack(slot);
                }

                return done;
            }),
        &issues);
    for (const AnimationCompositionDiagnostic& issue : issues) {
        out.isIncomplete = out.isIncomplete || issue.issue == AnimationCompositionIssue::Parent;
    }

    // 부모를 쓸 수 없어도 자식을 저장할 수 있다. 창이 문제를 알린다.
    return out.isIncomplete ? Result<void>::Success() : Move(read);
}

} // namespace animation_asset_slots

bool UsesAnimationSlots(TypeId type) noexcept {
    return type == ObjectTypeIdOf<AnimationComposition>() ||
           type == ObjectTypeIdOf<AnimationGraph>();
}

Result<void> AddAnimationSlotName(const NamePool& names, StringView text,
                                  Array<Name>& slots) noexcept {
    const auto name = names.TryFind(text);
    if (!name) {
        return name.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                   : Result<void>::Failure(name.Error());
    }

    return name.Value().IsNone() ? Result<void>::Success() : slots.TryPushBack(name.Value());
}

Result<void> ReadAnimationAssetSlots(EditorPackageSet& packages, ObjectHandle object, TypeId type,
                                     AnimationAssetSlots& out) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const NamePool* const names = registry.Names();
    if (!UsesAnimationSlots(type) || names == nullptr) {
        return Result<void>::Failure(names == nullptr ? ErrorCode::NotReady
                                                      : ErrorCode::InvalidArgument);
    }

    if (type == ObjectTypeIdOf<AnimationComposition>()) {
        return animation_asset_slots::ReadCompositionSlots(packages, object, out);
    }

    return ReadObject<AnimationGraph>(
        registry, packages.Access(), object, [&](const AnimationGraph& value) noexcept {
            out.skeleton = value.skeleton.Handle();
            AnimationGraphSlots found(out.slots.GetAllocator());
            auto done = ReadAnimationGraphSlots(value.document, *names, found);
            out.isIncomplete = found.hasUnreadable;
            for (usize at = 0; done && at < found.names.Size(); ++at) {
                done = AddAnimationSlotName(*names, found.names[at].View(), out.slots);
            }

            return done;
        });
}

} // namespace rocks::editor
