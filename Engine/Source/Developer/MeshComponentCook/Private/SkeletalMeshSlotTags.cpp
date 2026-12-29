// 슬롯 레이어의 레벨 태그 hook이다(Docs/Design/AnimationComposition 13.17.5절).
#include <MeshComponentCook/SkeletalMeshSlotTags.h>

#include <AnimationTools/AnimationSlotTag.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include <Object/ObjectRegistry.h>
#include <WorldIntegration/Components/AnimationSlotLayer.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks {

namespace skeletal_mesh_slot_tags {

Result<void> CollectSlotTags(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle node, LevelNodeTagSink& sink) noexcept {
    NamePool* const names = registry.Names();
    auto borrow = registry.Resolve<SkeletalMeshComponent>(access, node);
    auto component =
        borrow ? borrow.Value().Get() : Result<SkeletalMeshComponent*>::Failure(borrow.Error());
    if (!component || names == nullptr) {
        return Result<void>::Failure(!component ? component.Error() : ErrorCode::InvalidArgument);
    }

    bool hasSlot = false;
    for (const AnimationSlotLayer& layer : component.Value()->SlotLayers()) {
        if (layer.slot.IsNone()) {
            continue;
        }

        const auto text = names->Acquire(layer.slot);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (auto added = sink.Add(AnimationSlotLayerTagKey, text.Value().View()); !added) {
            return added;
        }

        hasSlot = true;
    }

    return hasSlot ? Result<void>::Success()
                   : sink.Add(AnimationSlotLayerTagKey, NoAnimationSlotTagValue);
}

constexpr LevelNodeTagsHook SlotTagsHook{&CollectSlotTags};

} // namespace skeletal_mesh_slot_tags

Result<void> RegisterSkeletalMeshSlotTags(AssetTypeHookTable& table,
                                          Array<AssetTypeHookRegistration>& tokens) noexcept {
    auto registered = RegisterLevelNodeTags(table, GeneratedType<SkeletalMeshComponent>::Id(),
                                            skeletal_mesh_slot_tags::SlotTagsHook);
    return registered ? tokens.TryPushBack(Move(registered.Value()))
                      : Result<void>::Failure(registered.Error());
}

} // namespace rocks
