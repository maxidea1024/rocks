#include "SkeletalMeshScriptNames.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationStateChange.generated.h>
#include <AnimationGraph/AnimationStateChange.h>
#include <AnimationGraph/AnimationTransitionRequestOptions.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

// Sparks가 부르는 애니메이션 그래프 함수와 스크립트용 이벤트다(Docs/Design/AnimationGraph 20.2절).
// 규칙은 모두 같은 이름의 C++ 함수에 있고, 여기에서는 문자열을 이름으로 바꾼다.
namespace rocks {

namespace skeletal_mesh_graph_script {

constexpr LogCategory LogSkeletalMeshGraphScript{"WorldIntegration.SkeletalMeshGraphScript"};

template <typename T>
Result<void> SetParameter(SkeletalMeshComponent& mesh, StringView name, T value) noexcept {
    auto path = skeletal_mesh_script::InternName(mesh, name);
    return path ? mesh.SetAnimationParameter(path.Value(), value)
                : Result<void>::Failure(path.Error());
}

// name의 글자다. 할당하지 못하면 Warning을 내고 비어 있다.
Optional<String> TextOf(const SkeletalMeshComponent& mesh, Name name,
                        Allocator& allocator) noexcept {
    String text(allocator);
    if (auto copied = skeletal_mesh_script::CopyNameText(mesh, name, text); !copied) {
        Log::Warning(LogSkeletalMeshGraphScript,
                     "A name of skeletal mesh component #{Slot} is not returned to the script: "
                     "{Error}",
                     mesh.Handle().slot, ErrorCodeName(copied.Error()));
        return NullOpt;
    }

    return Optional<String>(Move(text));
}

} // namespace skeletal_mesh_graph_script

// --- 파라미터 ---

Result<void> SkeletalMeshComponent::ScriptSetAnimationParameterBool(StringView name,
                                                                    bool value) noexcept {
    return skeletal_mesh_graph_script::SetParameter(*this, name, value);
}

Result<void> SkeletalMeshComponent::ScriptSetAnimationParameterInt(StringView name,
                                                                   int32 value) noexcept {
    return skeletal_mesh_graph_script::SetParameter(*this, name, value);
}

Result<void> SkeletalMeshComponent::ScriptSetAnimationParameterFloat(StringView name,
                                                                     float value) noexcept {
    return skeletal_mesh_graph_script::SetParameter(*this, name, value);
}

Result<void> SkeletalMeshComponent::ScriptSetAnimationParameterVec2(StringView name,
                                                                    Vec2 value) noexcept {
    return skeletal_mesh_graph_script::SetParameter(*this, name, value);
}

Result<void> SkeletalMeshComponent::ScriptSetAnimationParameterVec3(StringView name,
                                                                    Vec3 value) noexcept {
    return skeletal_mesh_graph_script::SetParameter(*this, name, value);
}

Result<void> SkeletalMeshComponent::ScriptSetAnimationParameterName(StringView name,
                                                                    StringView value) noexcept {
    auto converted = skeletal_mesh_script::InternName(*this, value);
    return converted ? skeletal_mesh_graph_script::SetParameter(*this, name, converted.Value())
                     : Result<void>::Failure(converted.Error());
}

Optional<bool> SkeletalMeshComponent::ScriptAnimationParameterBool(StringView name) const noexcept {
    return AnimationParameterBool(skeletal_mesh_script::FindParameterPath(*this, name));
}

Optional<int32> SkeletalMeshComponent::ScriptAnimationParameterInt(StringView name) const noexcept {
    return AnimationParameterInt(skeletal_mesh_script::FindParameterPath(*this, name));
}

Optional<float>
SkeletalMeshComponent::ScriptAnimationParameterFloat(StringView name) const noexcept {
    return AnimationParameterFloat(skeletal_mesh_script::FindParameterPath(*this, name));
}

Optional<Vec2> SkeletalMeshComponent::ScriptAnimationParameterVec2(StringView name) const noexcept {
    return AnimationParameterVec2(skeletal_mesh_script::FindParameterPath(*this, name));
}

Optional<Vec3> SkeletalMeshComponent::ScriptAnimationParameterVec3(StringView name) const noexcept {
    return AnimationParameterVec3(skeletal_mesh_script::FindParameterPath(*this, name));
}

Optional<String>
SkeletalMeshComponent::ScriptAnimationParameterName(StringView name) const noexcept {
    const Optional<Name> value =
        AnimationParameterName(skeletal_mesh_script::FindParameterPath(*this, name));
    return value ? skeletal_mesh_graph_script::TextOf(*this, *value, slotLayers_.GetAllocator())
                 : Optional<String>();
}

// --- 레이어 ---

Result<void> SkeletalMeshComponent::ScriptSetAnimationLayer(
    StringView layer, const SoftObjectRef<AnimationGraph>& graph) noexcept {
    auto path = skeletal_mesh_script::InternName(*this, layer);
    return path ? SetAnimationLayer(path.Value(), graph) : Result<void>::Failure(path.Error());
}

Result<void> SkeletalMeshComponent::ScriptResetAnimationLayer(StringView layer) noexcept {
    auto path = skeletal_mesh_script::InternName(*this, layer);
    return path ? ResetAnimationLayer(path.Value()) : Result<void>::Failure(path.Error());
}

bool SkeletalMeshComponent::ScriptIsAnimationLayerLoadPending(StringView layer) const noexcept {
    const Name path = skeletal_mesh_script::FindName(*this, layer);
    return !path.IsNone() && IsAnimationLayerLoadPending(path);
}

// --- 상태 기계 ---

Optional<String>
SkeletalMeshComponent::ScriptCurrentAnimationState(StringView machine) const noexcept {
    const Optional<Name> state =
        CurrentAnimationState(skeletal_mesh_script::FindName(*this, machine));
    return state ? skeletal_mesh_graph_script::TextOf(*this, *state, slotLayers_.GetAllocator())
                 : Optional<String>();
}

Optional<float> SkeletalMeshComponent::ScriptAnimationStateWeight(StringView machine,
                                                                  StringView state) const noexcept {
    // 빈 이름은 지금 상태를 뜻하는 곳이 있으므로 모르는 이름을 넘기지 않는다.
    const Name name = skeletal_mesh_script::FindName(*this, state);
    return name.IsNone()
               ? Optional<float>()
               : AnimationStateWeight(skeletal_mesh_script::FindName(*this, machine), name);
}

Optional<float>
SkeletalMeshComponent::ScriptAnimationStateSeconds(StringView machine) const noexcept {
    const Optional<double> seconds =
        AnimationStateSeconds(skeletal_mesh_script::FindName(*this, machine));
    return seconds ? Optional<float>(static_cast<float>(*seconds)) : Optional<float>();
}

Result<void> SkeletalMeshComponent::ScriptRequestAnimationTransition(StringView name,
                                                                     float lifetime) noexcept {
    auto request = skeletal_mesh_script::InternName(*this, name);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    AnimationTransitionRequestOptions options;
    options.lifetime = lifetime;
    return RequestAnimationTransition(request.Value(), options);
}

void SkeletalMeshComponent::ScriptClearAnimationTransitionRequests(StringView name) noexcept {
    if (name.IsEmpty()) {
        ClearAnimationTransitionRequests();
        return;
    }

    // 모르는 이름의 요청은 있을 수 없다. 빈 이름으로 넘기면 전부 지운다.
    const Name known = skeletal_mesh_script::FindName(*this, name);
    if (!known.IsNone()) {
        ClearAnimationTransitionRequests(known);
    }
}

// --- 이벤트 ---

void SkeletalMeshComponent::BroadcastScriptStateChange(
    const AnimationStateChange& change) noexcept {
    if (!scriptAnimationStateChanged.IsBound()) {
        return;
    }

    Allocator& allocator = slotLayers_.GetAllocator();
    String machine(allocator);
    String previous(allocator);
    String next(allocator);
    auto copied = skeletal_mesh_script::CopyNameText(*this, change.machine, machine);
    if (copied) {
        copied = skeletal_mesh_script::CopyNameText(*this, change.previous, previous);
    }

    if (copied) {
        copied = skeletal_mesh_script::CopyNameText(*this, change.next, next);
    }

    if (!copied) {
        Log::Warning(skeletal_mesh_graph_script::LogSkeletalMeshGraphScript,
                     "A state change of skeletal mesh component #{Slot} is not sent to scripts: "
                     "{Error}",
                     Handle().slot, ErrorCodeName(copied.Error()));
        return;
    }

    World& world = GetWorld();
    const EventContext context{world.Objects(), world.Access(), Handle()};
    scriptAnimationStateChanged.Broadcast(context, machine, previous, next);
}

} // namespace rocks
