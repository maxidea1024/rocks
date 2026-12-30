#include "SkeletalMeshScriptNames.h"

#include <AnimationRuntime/Attributes/AnimationAttributeSearch.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Object/ObjectHandle.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

// 보이는 자세의 애니메이션 속성을 읽는 함수다(Docs/Design/AnimationRuntime 10.5절).
namespace rocks {

namespace skeletal_mesh_attributes {

constexpr LogCategory LogSkeletalMeshAttributes{"WorldIntegration.SkeletalMeshAttributes"};

const AnimationAttributeValue* Find(const SkeletalMeshComponent& mesh, StringView bone,
                                    StringView attribute, AnimationAttributeType type,
                                    AnimationAttributeLookup lookup) noexcept {
    return mesh.FindAnimationAttribute(skeletal_mesh_script::FindName(mesh, bone),
                                       skeletal_mesh_script::FindName(mesh, attribute), type,
                                       lookup);
}

template <typename T>
Optional<T> ValueOf(const AnimationAttributeValue* value) noexcept {
    return value != nullptr ? Optional<T>(value->Get<T>()) : Optional<T>();
}

} // namespace skeletal_mesh_attributes

const AnimationAttributeValue*
SkeletalMeshComponent::FindAnimationAttribute(Name bone, Name attribute,
                                              AnimationAttributeType type,
                                              AnimationAttributeLookup lookup) const noexcept {
    const SkeletalMeshPoseView shown = PoseView();
    // 속성이 없는 메시는 본의 이름을 찾지 않는다.
    if (!shown.IsReady() || shown.attributes == nullptr || shown.attributes->IsEmpty() ||
        bone.IsNone() || attribute.IsNone()) {
        return nullptr;
    }

    const int32 index = shown.mesh->bones.FindBone(bone);
    return index >= 0 ? rocks::FindAnimationAttribute(*shown.attributes, shown.mesh->bones,
                                                      {static_cast<uint16>(index), attribute, type},
                                                      lookup)
                      : nullptr;
}

// --- Sparks ---

Optional<float> SkeletalMeshComponent::ScriptAnimationAttributeFloat(
    StringView bone, StringView attribute, AnimationAttributeLookup lookup) const noexcept {
    return skeletal_mesh_attributes::ValueOf<float>(skeletal_mesh_attributes::Find(
        *this, bone, attribute, AnimationAttributeType::Float, lookup));
}

Optional<int32>
SkeletalMeshComponent::ScriptAnimationAttributeInt(StringView bone, StringView attribute,
                                                   AnimationAttributeLookup lookup) const noexcept {
    return skeletal_mesh_attributes::ValueOf<int32>(skeletal_mesh_attributes::Find(
        *this, bone, attribute, AnimationAttributeType::Int, lookup));
}

Optional<Vec3> SkeletalMeshComponent::ScriptAnimationAttributeVector(
    StringView bone, StringView attribute, AnimationAttributeLookup lookup) const noexcept {
    return skeletal_mesh_attributes::ValueOf<Vec3>(skeletal_mesh_attributes::Find(
        *this, bone, attribute, AnimationAttributeType::Vector, lookup));
}

Optional<Quat> SkeletalMeshComponent::ScriptAnimationAttributeQuaternion(
    StringView bone, StringView attribute, AnimationAttributeLookup lookup) const noexcept {
    return skeletal_mesh_attributes::ValueOf<Quat>(skeletal_mesh_attributes::Find(
        *this, bone, attribute, AnimationAttributeType::Quaternion, lookup));
}

Optional<Transform3f> SkeletalMeshComponent::ScriptAnimationAttributeTransform(
    StringView bone, StringView attribute, AnimationAttributeLookup lookup) const noexcept {
    return skeletal_mesh_attributes::ValueOf<Transform3f>(skeletal_mesh_attributes::Find(
        *this, bone, attribute, AnimationAttributeType::Transform, lookup));
}

Optional<String> SkeletalMeshComponent::ScriptAnimationAttributeText(
    StringView bone, StringView attribute, AnimationAttributeLookup lookup) const noexcept {
    const AnimationAttributeValue* const value = skeletal_mesh_attributes::Find(
        *this, bone, attribute, AnimationAttributeType::Text, lookup);
    if (value == nullptr) {
        return NullOpt;
    }

    const AnimationAttributeText& shared = value->Get<AnimationAttributeText>();
    String text(slotLayers_.GetAllocator());
    if (shared) {
        if (auto copied = text.TryAssign(shared->View()); !copied) {
            Log::Warning(skeletal_mesh_attributes::LogSkeletalMeshAttributes,
                         "An animation attribute of skeletal mesh component #{Slot} is not "
                         "returned to the script: {Error}",
                         Handle().slot, ErrorCodeName(copied.Error()));
            return NullOpt;
        }
    }

    return Optional<String>(Move(text));
}

} // namespace rocks
