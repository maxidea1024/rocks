#include "PoseRetargetAnimationLog.h"
#include "RetargetVariantsShared.h"

#include <AnimationGraph/AnimationNodeInputs.h>
#include <Core/Text/NamePool.h>
#include <PoseRetargetAnimation/PoseRetargetComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationTickPrerequisites.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PoseRetargetInput)

// 에셋을 읽고 프로필을 켜는 것은 PoseRetargetComponentAsset.cpp에 있다.
namespace rocks {

PoseRetargetComponent::PoseRetargetComponent(Allocator& allocator) noexcept
    : Component(allocator), retarget_(allocator), gameValues_(allocator), profiles_(allocator) {
}

PoseRetargetComponent::~PoseRetargetComponent() noexcept = default;

void PoseRetargetComponent::SetSourceMesh(WeakObjectRef<SkeletalMeshComponent> mesh) noexcept {
    sourceMesh = mesh;
    // 다음에 줄 때까지 옛 메시의 자세를 붙들지 않는다.
    input_.source = {};
    input_.hasSource = false;
}

void PoseRetargetComponent::SetTargetMesh(WeakObjectRef<SkeletalMeshComponent> mesh) noexcept {
    targetMesh = mesh;
}

void PoseRetargetComponent::SetGround(WeakObjectRef<SceneComponent> ground) noexcept {
    ground_ = ground;
}

// --- 게임 값 ---

Result<void> PoseRetargetComponent::SetGameValue(const RetargetGameValue& value) noexcept {
    if (value.name == Name{} || !value.IsUsable()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (RetargetGameValue* const known = FindGameValue(value.name)) {
        *known = value;
        return Result<void>::Success();
    }

    return gameValues_.TryPushBack(value);
}

bool PoseRetargetComponent::ClearGameValue(Name name) noexcept {
    RetargetGameValue* const value = FindGameValue(name);
    return value != nullptr &&
           gameValues_.TryRemoveAtSwap(static_cast<usize>(value - gameValues_.begin())).IsOk();
}

void PoseRetargetComponent::ClearGameValues() noexcept {
    gameValues_.Clear();
}

RetargetGameValue* PoseRetargetComponent::FindGameValue(Name name) noexcept {
    for (RetargetGameValue& value : gameValues_) {
        if (value.name == name) {
            return &value;
        }
    }

    return nullptr;
}

void PoseRetargetComponent::SetDrawsRetarget(bool draws) noexcept {
    drawsRetarget = draws;
}

// --- 그래프에 주기 ---

bool PoseRetargetComponent::GivesTo(const SkeletalMeshComponent& mesh) const noexcept {
    const ObjectHandle target = targetMesh.Handle();
    return (target.IsNull() || target == mesh.Handle()) && sourceMesh.Handle() != mesh.Handle();
}

void PoseRetargetComponent::ProvideAnimationInputs(const SkeletalMeshComponent& mesh,
                                                   AnimationNodeInputs& out) noexcept {
    isGiven_ = false;
    if (!GivesTo(mesh)) {
        return;
    }

    World& world = GetWorld();
    input_.source = {};
    input_.hasSource =
        !sourceMesh.Handle().IsNull() &&
        world
            .With<SkeletalMeshComponent>(sourceMesh.Handle(),
                                         [&](const SkeletalMeshComponent& source) noexcept {
                                             input_.source = source.PoseView();
                                         })
            .IsOk();
    input_.gameValues = gameValues_.View();
    input_.ground = {};
    if (!ground_.Handle().IsNull()) {
        (void)world.With<SceneComponent>(
            ground_.Handle(), [&](const SceneComponent& ground) noexcept {
                input_.ground = ground_.Handle();
                input_.groundToWorld = ground.WorldTransformOrComponents().ToTransform3d();
            });
    }

    const bool isTaken = out.Find<PoseRetargetInput>() != nullptr;
    isGiven_ = out.Add(input_);
    if (!isGiven_) {
        WarnUnused(mesh, isTaken ? "another component gives it values first"
                                 : "its components give too many kinds of input");
    }
}

void PoseRetargetComponent::ProvideTickPrerequisites(const SkeletalMeshComponent&,
                                                     AnimationTickPrerequisites& out) noexcept {
    // 메시는 ProvideAnimationInputs 바로 뒤에 묻는다.
    if (!isGiven_) {
        return;
    }

    if (input_.hasSource) {
        (void)out.Add(sourceMesh.Handle());
    }

    (void)out.Add(input_.ground);
}

void PoseRetargetComponent::WarnUnused(const SkeletalMeshComponent& mesh,
                                       const char* reason) noexcept {
    if (warnedUnused_) {
        return;
    }

    warnedUnused_ = true;
    Log::Warning(LogPoseRetargetAnimation,
                 "The values of pose retarget component #{Component} are not used by skeletal mesh "
                 "component #{Mesh}: {Reason}",
                 Handle().slot, mesh.Handle().slot, reason);
}

// --- Sparks ---

Result<Name> PoseRetargetComponent::InternName(StringView name) const noexcept {
    NamePool* const names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
    return names != nullptr ? names->TryIntern(name)
                            : Result<Name>::Failure(ErrorCode::Unsupported);
}

Result<void> PoseRetargetComponent::ScriptSetProfiles(const Array<String>& profiles) noexcept {
    Array<Name> names(profiles_.GetAllocator());
    for (const String& profile : profiles) {
        const auto name = InternName(profile.View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto added = names.TryPushBack(name.Value()); !added) {
            return added;
        }
    }

    return SetProfiles(names.View());
}

Result<void> PoseRetargetComponent::ScriptSetGameNumber(StringView name, double value) noexcept {
    const auto known = InternName(name);
    return known ? SetGameValue(RetargetGameValue::Number(known.Value(), value))
                 : Result<void>::Failure(known.Error());
}

Result<void> PoseRetargetComponent::ScriptSetGameBool(StringView name, bool value) noexcept {
    const auto known = InternName(name);
    return known ? SetGameValue(RetargetGameValue::Bool(known.Value(), value))
                 : Result<void>::Failure(known.Error());
}

Result<void> PoseRetargetComponent::ScriptSetGameVector(StringView name,
                                                        const Vec3d& value) noexcept {
    const auto known = InternName(name);
    return known ? SetGameValue(RetargetGameValue::Vector(known.Value(), value))
                 : Result<void>::Failure(known.Error());
}

Result<void> PoseRetargetComponent::ScriptSetGameRotation(StringView name,
                                                          const Quatd& value) noexcept {
    const auto known = InternName(name);
    return known ? SetGameValue(RetargetGameValue::Rotation(known.Value(), value))
                 : Result<void>::Failure(known.Error());
}

bool PoseRetargetComponent::ScriptClearGameValue(StringView name) noexcept {
    const NamePool* const names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
    if (names == nullptr) {
        return false;
    }

    const auto known = names->TryFind(name);
    return known && ClearGameValue(known.Value());
}

} // namespace rocks
