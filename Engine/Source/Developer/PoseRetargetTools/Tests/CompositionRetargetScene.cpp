#include "CompositionRetargetScene.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationCompositionSubstitution.generated.h>
#include <Core/Move.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>

namespace rocks::clip_retarget_test {

AnimationComposition* AddAttack(ClipRetargetBatchScene& scene) noexcept {
    (void)scene.AddClip("Walk", 4);
    (void)scene.AddClip("Idle", 3);
    const StringView clips[] = {"Walk", "Idle"};
    return scene.AddComposition("Attack", clips);
}

void AddOldAttack(ClipRetargetBatchScene& scene) noexcept {
    AnimationComposition* const old = scene.AddComposition("Attack_Dwarf", {});
    if (scene.ready) {
        old->rateScale = OldRate;
        scene.SetSkeleton("Attack_Dwarf", scene.Find("DwarfSkeleton").asset);
    }
}

void AddTrack(ClipRetargetBatchScene& scene, AnimationComposition& composition,
              StringView slot) noexcept {
    AnimationCompositionSlotTrack track(scene.Memory());
    track.slot = scene.assets.Intern(slot);
    scene.ready = scene.ready &&
                  track.segments.TryAppend(composition.slotTracks[0].segments.View()).IsOk() &&
                  composition.slotTracks.TryPushBack(Move(track)).IsOk();
}

AnimationComposition* AddChild(ClipRetargetBatchScene& scene, StringView name, StringView parent,
                               StringView from, StringView to) noexcept {
    AnimationComposition* const child = scene.AddComposition(name, {});
    if (child == nullptr) {
        return nullptr;
    }

    // 자식은 연결만 저장한다.
    child->slotTracks.Clear();
    child->sections.Clear();
    const ObjectHandle owner = scene.Find(name).asset;
    const AssetId source = scene.Id(from);
    const ObjectHandle base = scene.Find(parent).asset;
    const ObjectHandle target = scene.Find(to).asset;
    ObjectRegistry& registry = scene.assets.registry;
    const ObjectAccessContext& access = scene.assets.access;
    scene.ready =
        scene.ready && asset_test::WithBorrow<AnimationComposition>(
                           registry, owner, [&](AnimationComposition& value) noexcept {
                               auto& items = value.substitutions;
                               return registry.SetReference(access, owner, value.parent, base) &&
                                      registry.AddElement(access, owner, items) &&
                                      items[0].source.TryAssign(source, StringView()) &&
                                      registry.SetElementReference(access, owner, items, 0,
                                                                   items[0].target, target);
                           });
    return child;
}

void AddSlot(ClipRetargetBatchScene& scene, Skeleton& skeleton, StringView group,
             StringView slot) noexcept {
    const Name name = scene.assets.Intern(group);
    const Name added = scene.assets.Intern(slot);
    for (AnimationSlotGroup& known : skeleton.slotGroups) {
        if (known.name == name) {
            scene.ready = scene.ready && known.slots.TryPushBack(added).IsOk();
            return;
        }
    }

    AnimationSlotGroup made(scene.Memory());
    made.name = name;
    scene.ready = scene.ready && made.slots.TryPushBack(added).IsOk() &&
                  skeleton.slotGroups.TryPushBack(Move(made)).IsOk();
}

} // namespace rocks::clip_retarget_test
