#include <Animation/AnimationClip.generated.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationCompositionChange.generated.h>
#include <WorldIntegration/Components/AnimationCompositionChange.h>
#include <WorldIntegration/Components/AnimationCompositionChangeKind.generated.h>
#include <WorldIntegration/Components/AnimationCompositionNotStartedReason.generated.h>
#include <WorldIntegration/Components/AnimationCompositionScriptStatus.generated.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/ClipEventPhase.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshClipEvent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include "SkeletalMeshAnimationCompositions.h"

// Sparks가 부르는 컴포지션 함수와 스크립트용 이벤트다(Docs/Design/AnimationComposition 6.11절).
namespace rocks {

namespace skeletal_mesh_composition_script {

constexpr LogCategory LogSkeletalMeshCompositionScript{
    "WorldIntegration.SkeletalMeshCompositionScript"};

// text의 이름이다. 빈 글자는 빈 이름이다. 오류: World에 없으면 Unsupported, 이름 pool의 오류.
Result<Name> InternName(const SkeletalMeshComponent& mesh, StringView text) noexcept {
    if (text.IsEmpty()) {
        return Result<Name>::Success(Name{});
    }

    NamePool* names = mesh.HasWorld() ? mesh.GetWorld().Objects().Names() : nullptr;
    return names != nullptr ? names->TryIntern(text)
                            : Result<Name>::Failure(ErrorCode::Unsupported);
}

// name의 글자를 out에 쓴다. 빈 이름은 빈 글자다. 오류: World에 없으면 Unsupported, 할당 실패.
Result<void> CopyNameText(const SkeletalMeshComponent& mesh, Name name, String& out) noexcept {
    if (name.IsNone()) {
        return out.TryAssign({});
    }

    NamePool* names = mesh.HasWorld() ? mesh.GetWorld().Objects().Names() : nullptr;
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto lease = names->Acquire(name);
    return lease ? out.TryAssign(lease.Value().View()) : Result<void>::Failure(lease.Error());
}

// seconds만 준 블렌드다(곡선은 Hermite).
Optional<AnimationCompositionBlendOverride> BlendOf(const Optional<float>& seconds) noexcept {
    if (!seconds) {
        return NullOpt;
    }

    AnimationCompositionBlendOverride blend;
    blend.time = *seconds;
    return blend;
}

} // namespace skeletal_mesh_composition_script

Result<AnimationCompositionHandle> SkeletalMeshComponent::ScriptPlayAnimationComposition(
    const SoftObjectRef<AnimationComposition>& composition, float playRate,
    StringView startSection) noexcept {
    auto section = skeletal_mesh_composition_script::InternName(*this, startSection);
    if (!section) {
        return Result<AnimationCompositionHandle>::Failure(section.Error());
    }

    AnimationCompositionPlayOptions options;
    options.playRate = playRate;
    options.startSection = section.Value();
    return PlayAnimationComposition(composition, options);
}

Result<AnimationCompositionHandle> SkeletalMeshComponent::ScriptPlayAnimationCompositionFrom(
    const SoftObjectRef<AnimationComposition>& composition, float playRate, float startPosition,
    bool stopOthersInGroup, Optional<float> blendInTime) noexcept {
    AnimationCompositionPlayOptions options;
    options.playRate = playRate;
    options.startPosition = startPosition;
    options.stopOthersInGroup = stopOthersInGroup;
    options.blendIn = skeletal_mesh_composition_script::BlendOf(blendInTime);
    return PlayAnimationComposition(composition, options);
}

Result<AnimationCompositionHandle> SkeletalMeshComponent::ScriptPlayClipInSlot(
    const SoftObjectRef<AnimationClip>& clip, StringView slot, float blendInTime,
    float blendOutTime, float playRate, float loopCount, float blendOutTriggerTime,
    float startPosition) noexcept {
    auto name = skeletal_mesh_composition_script::InternName(*this, slot);
    if (!name) {
        return Result<AnimationCompositionHandle>::Failure(name.Error());
    }

    ClipInSlotOptions options;
    options.blendIn.time = blendInTime;
    options.blendOut.time = blendOutTime;
    options.playRate = playRate;
    options.loopCount = loopCount;
    options.blendOutTriggerTime = blendOutTriggerTime;
    options.startPosition = startPosition;
    return PlayClipInSlot(clip, name.Value(), options);
}

Result<void>
SkeletalMeshComponent::ScriptStopAnimationComposition(AnimationCompositionHandle handle,
                                                      Optional<float> blendOutTime) noexcept {
    return StopAnimationComposition(handle,
                                    skeletal_mesh_composition_script::BlendOf(blendOutTime));
}

Result<void> SkeletalMeshComponent::ScriptStopAnimationCompositionsInGroup(
    StringView slotGroup, Optional<float> blendOutTime) noexcept {
    auto group = skeletal_mesh_composition_script::InternName(*this, slotGroup);
    return group ? StopAnimationCompositionsInGroup(
                       group.Value(), skeletal_mesh_composition_script::BlendOf(blendOutTime))
                 : Result<void>::Failure(group.Error());
}

Result<void>
SkeletalMeshComponent::ScriptStopAllAnimationCompositions(Optional<float> blendOutTime) noexcept {
    return StopAllAnimationCompositions(skeletal_mesh_composition_script::BlendOf(blendOutTime));
}

Result<void>
SkeletalMeshComponent::ScriptJumpToAnimationCompositionSection(AnimationCompositionHandle handle,
                                                               StringView section) noexcept {
    auto name = skeletal_mesh_composition_script::InternName(*this, section);
    return name ? JumpToAnimationCompositionSection(handle, name.Value())
                : Result<void>::Failure(name.Error());
}

Result<void> SkeletalMeshComponent::ScriptSetNextAnimationCompositionSection(
    AnimationCompositionHandle handle, StringView section, StringView next) noexcept {
    auto name = skeletal_mesh_composition_script::InternName(*this, section);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto nextName = skeletal_mesh_composition_script::InternName(*this, next);
    return nextName ? SetNextAnimationCompositionSection(handle, name.Value(), nextName.Value())
                    : Result<void>::Failure(nextName.Error());
}

Optional<AnimationCompositionScriptStatus> SkeletalMeshComponent::ScriptFindAnimationComposition(
    AnimationCompositionHandle handle) const noexcept {
    const Optional<AnimationCompositionStatus> found = FindAnimationComposition(handle);
    if (!found) {
        return NullOpt;
    }

    AnimationCompositionScriptStatus status(slotLayers_.GetAllocator());
    if (auto copied =
            skeletal_mesh_composition_script::CopyNameText(*this, found->section, status.section);
        !copied) {
        Log::Warning(skeletal_mesh_composition_script::LogSkeletalMeshCompositionScript,
                     "Animation {Asset} status is not returned to the script: {Error}",
                     found->asset, ErrorCodeName(copied.Error()));
        return NullOpt;
    }

    status.loading = found->loading;
    status.position = found->position;
    status.playRate = found->playRate;
    status.paused = found->paused;
    status.reachedEnd = found->reachedEnd;
    status.weight = found->weight;
    status.blendingOut = found->phase != AnimationCompositionBlendPhase::In;
    return Optional<AnimationCompositionScriptStatus>(Move(status));
}

Optional<AnimationCompositionHandle>
SkeletalMeshComponent::ScriptActiveAnimationComposition(StringView slotGroup) const noexcept {
    // 찾기만 하고 이름을 만들지 않는다. 없는 이름의 그룹에는 재생도 없다.
    NamePool* names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
    if (names == nullptr) {
        return NullOpt;
    }

    auto group = names->TryFind(slotGroup);
    const AnimationCompositionHandle active =
        group ? ActiveAnimationComposition(group.Value()) : AnimationCompositionHandle{};
    return active.IsNull() ? Optional<AnimationCompositionHandle>{}
                           : Optional<AnimationCompositionHandle>(active);
}

void SkeletalMeshComponent::BroadcastScriptClipEvent(const SkeletalMeshClipEvent& event) noexcept {
    if (!scriptClipEvent.IsBound()) {
        return;
    }

    String name(slotLayers_.GetAllocator());
    String type(slotLayers_.GetAllocator());
    auto copied = skeletal_mesh_composition_script::CopyNameText(*this, event.name, name);
    if (copied) {
        copied = skeletal_mesh_composition_script::CopyNameText(*this, event.type, type);
    }

    if (!copied) {
        Log::Warning(skeletal_mesh_composition_script::LogSkeletalMeshCompositionScript,
                     "A clip event of skeletal mesh component #{Slot} is not sent to scripts: "
                     "{Error}",
                     Handle().slot, ErrorCodeName(copied.Error()));
        return;
    }

    World& world = GetWorld();
    const EventContext context{world.Objects(), world.Access(), Handle()};
    scriptClipEvent.Broadcast(context, name, type, event);
}

void SkeletalMeshComponent::BroadcastScriptCompositionChange(
    const AnimationCompositionChange& change) noexcept {
    if (!scriptAnimationCompositionChanged.IsBound()) {
        return;
    }

    String section(slotLayers_.GetAllocator());
    if (auto copied =
            skeletal_mesh_composition_script::CopyNameText(*this, change.section, section);
        !copied) {
        Log::Warning(skeletal_mesh_composition_script::LogSkeletalMeshCompositionScript,
                     "Animation {Asset} change is not sent to scripts: {Error}", change.composition,
                     ErrorCodeName(copied.Error()));
        return;
    }

    World& world = GetWorld();
    const EventContext context{world.Objects(), world.Access(), Handle()};
    scriptAnimationCompositionChanged.Broadcast(context, change, section);
}

} // namespace rocks
