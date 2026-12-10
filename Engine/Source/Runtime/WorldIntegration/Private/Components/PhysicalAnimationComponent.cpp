#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <PhysicsAssets/PhysicsAsset/PhysicalAnimationData.generated.h>
#include <World/Component.generated.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicalAnimationComponent.generated.h>
#include <WorldIntegration/Components/PhysicalAnimationComponent.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

// physical animation 컴포넌트다(Docs/Design/EngineRuntime 36.11절 — UE
// UPhysicalAnimationComponent, Engine/Private/PhysicsEngine/PhysicalAnimationComponent.cpp).
// CM14c1은 drive 목록·Apply·대기·drive 값·연결·물리 상태 통지다. instance 생성·목표는 CM14c2다.
namespace rocks {

namespace {

constexpr LogCategory LogPhysicalAnimation{"WorldIntegration.PhysicalAnimation"};

bool IsValidStrength(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

// 강도·최대 힘이 0 이상 유한인지다(UE는 검사하지 않는다 — 차이 4항).
bool IsValidData(const PhysicalAnimationData& data) noexcept {
    return IsValidStrength(data.orientationStrength) &&
           IsValidStrength(data.angularVelocityStrength) &&
           IsValidStrength(data.positionStrength) && IsValidStrength(data.velocityStrength) &&
           IsValidStrength(data.maxLinearForce) && IsValidStrength(data.maxAngularForce);
}

// UE SetLinearDriveParams·SetAngularDriveParams: 같은 값을 세 축(회전은 twist·swing·slerp)에 둔다.
void SetDriveParams(ConstraintDrive& drive, double stiffness, double damping,
                    double maxForce) noexcept {
    drive.stiffness = stiffness;
    drive.damping = damping;
    drive.maxForce = maxForce;
}

const PhysicalAnimationData* FindProfile(const PhysicsAssetBodyShared& body,
                                         Name profileName) noexcept {
    for (const PhysicalAnimationProfile& profile : body.physicalAnimationProfiles) {
        if (profile.profileName == profileName) {
            return &profile.data;
        }
    }

    return nullptr;
}

} // namespace

PhysicalAnimationComponent::PhysicalAnimationComponent(Allocator& allocator) noexcept
    : Component(allocator), drives_(allocator), instances_(allocator), pendingApplies_(allocator) {
    // UE 생성자(PA:44–54): Tick 켬, PrePhysics, 멈춤 중에도.
    PrimaryTick().tick = true;
    PrimaryTick().phase = TickPhase::PrePhysics;
    PrimaryTick().tickWhenPaused = true;
}

// --- 설정 ---

Result<void> PhysicalAnimationComponent::SetStrengthMultiplier(float multiplier) noexcept {
    // UE SetStrengthMultiplyer(PA:481–506): 음수는 UE가 조용히 무시한다 — Rocks는 거부한다.
    if (!IsValidStrength(multiplier)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    strengthMultiplier_ = multiplier;
    RefreshConstraintDrives();
    return Result<void>::Success();
}

Result<void> PhysicalAnimationComponent::SetSkeletalMeshComponent(ObjectHandle mesh) noexcept {
    // UE SetSkeletalMeshComponent(PA:83–95).
    if (!mesh.IsNull() && (!HasWorld() || !GetWorld().With<SkeletalMeshComponent>(
                                              mesh, [](SkeletalMeshComponent&) noexcept {}))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Disconnect();
    ReleaseInstances();
    drives_.Clear();
    instances_.Clear();
    pendingApplies_.Clear();
    needsUpdate_ = false;
    skeletalMeshComponent_ = WeakObjectRef<SkeletalMeshComponent>(mesh);
    if (awoken_ && IsRegistered()) {
        Connect();
    }

    return Result<void>::Success();
}

// --- drive 넣기 ---

Result<void> PhysicalAnimationComponent::ApplyPhysicalAnimationSettings(
    Name bodyName, const PhysicalAnimationData& data) noexcept {
    PendingApply call;
    call.kind = ApplyKind::Settings;
    call.bodyName = bodyName;
    call.data = data;
    return Apply(call);
}

Result<void> PhysicalAnimationComponent::ApplyPhysicalAnimationSettingsBelow(
    Name bodyName, const PhysicalAnimationData& data, bool includeSelf) noexcept {
    PendingApply call;
    call.kind = ApplyKind::SettingsBelow;
    call.bodyName = bodyName;
    call.data = data;
    call.includeSelf = includeSelf;
    return Apply(call);
}

Result<void> PhysicalAnimationComponent::ApplyPhysicalAnimationProfileBelow(
    Name bodyName, Name profileName, bool includeSelf, bool clearNotFound) noexcept {
    PendingApply call;
    call.kind = ApplyKind::ProfileBelow;
    call.bodyName = bodyName;
    call.profileName = profileName;
    call.includeSelf = includeSelf;
    call.clearNotFound = clearNotFound;
    return Apply(call);
}

Result<void> PhysicalAnimationComponent::Apply(const PendingApply& call) noexcept {
    if (call.kind != ApplyKind::ProfileBelow && !IsValidData(call.data)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ObjectHandle mesh = skeletalMeshComponent_.Handle();
    if (mesh.IsNull() || !HasWorld()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // 빌림 실패(메시가 사라짐)와 Apply 자체의 실패를 섞지 않도록 안쪽 결과는 따로 받는다.
    Result<void> applied = Result<void>::Success();
    auto borrowed = GetWorld().With<SkeletalMeshComponent>(
        mesh, [&](SkeletalMeshComponent& value) noexcept -> Result<void> {
            const PhysicsAssetShared* asset = value.GetPhysicsAsset();
            if (asset == nullptr) {
                // ERD120: 사본 전 부름은 인자 그대로 미룬다.
                if (!pendingApplies_.TryPushBack(call)) {
                    applied = Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                return Result<void>::Success();
            }

            applied = ApplyWithAsset(value, *asset, call);
            return Result<void>::Success();
        });
    if (!borrowed) {
        // 메시가 사라졌다(죽은 참조).
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return applied;
}

Result<void> PhysicalAnimationComponent::ApplyWithAsset(SkeletalMeshComponent& mesh,
                                                        const PhysicsAssetShared& asset,
                                                        const PendingApply& call) noexcept {
    const bool named = !call.bodyName.IsNone();
    if (named && asset.FindBodyIndex(call.bodyName) < 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (call.kind == ApplyKind::Settings) {
        // UE ApplyPhysicalAnimationSettings(PA:97–127): None은 사본에 없으니 아무것도 하지 않는다.
        if (!named) {
            return Result<void>::Success();
        }

        if (auto updated = UpdateDrive(call.bodyName, call.data); !updated) {
            return updated;
        }

        UpdatePhysicsEngine(mesh);
        return Result<void>::Success();
    }

    // UE ApplyPhysicalAnimationSettingsBelow(PA:129–147)·ApplyPhysicalAnimationProfileBelow
    // (PA:150–179): ForEachBodyBelow(skipCustomType 거짓)의 body마다 넣는다.
    Result<void> result = Result<void>::Success();
    bool changed = false;
    (void)mesh.ForEachBodyBelow(
        call.bodyName, call.includeSelf, false, [&](int32 body, PhysicsBodyHandle) noexcept {
            if (!result || body < 0 || static_cast<usize>(body) >= asset.bodies.Size()) {
                return;
            }

            const PhysicsAssetBodyShared& shared = asset.bodies[static_cast<usize>(body)];
            const PhysicalAnimationData* data = &call.data;
            const PhysicalAnimationData cleared;
            if (call.kind == ApplyKind::ProfileBelow) {
                data = FindProfile(shared, call.profileName);
                if (data == nullptr) {
                    if (!call.clearNotFound) {
                        return;
                    }

                    data = &cleared;
                }
            }

            result = UpdateDrive(shared.boneName, *data);
            changed = changed || result.IsOk();
        });
    if (changed) {
        UpdatePhysicsEngine(mesh);
    }

    return result;
}

Result<void> PhysicalAnimationComponent::UpdateDrive(Name bodyName,
                                                     const PhysicalAnimationData& data) noexcept {
    // UE UpdatePhysicalAnimationSettings: 같은 이름 항목을 덮고 없으면 끝에 더한다.
    for (PhysicalAnimationData& drive : drives_) {
        if (drive.bodyName == bodyName) {
            drive = data;
            drive.bodyName = bodyName;
            return Result<void>::Success();
        }
    }

    if (!drives_.TryPushBack(data)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    drives_[drives_.Size() - 1].bodyName = bodyName;
    return Result<void>::Success();
}

void PhysicalAnimationComponent::UpdatePhysicsEngine(SkeletalMeshComponent& mesh) noexcept {
    // UE UpdatePhysicsEngine(PA:388–395): 깨운 뒤 다음 Tick에 constraint를 갱신한다.
    mesh.WakeAllRigidBodies();
    needsUpdate_ = true;
}

void PhysicalAnimationComponent::ReplayPendingApplies(SkeletalMeshComponent& mesh) noexcept {
    const PhysicsAssetShared* asset = mesh.GetPhysicsAsset();
    if (pendingApplies_.IsEmpty() || asset == nullptr) {
        return;
    }

    // 다시 부르는 동안 목록이 바뀌지 않게 옮겨 둔다(사본이 있으니 다시 쌓이지 않는다).
    Array<PendingApply> calls = Move(pendingApplies_);
    for (const PendingApply& call : calls) {
        if (auto applied = ApplyWithAsset(mesh, *asset, call); !applied) {
            Log::Warning(LogPhysicalAnimation,
                         "Physical animation deferred apply of kind {Kind} failed: {Error}",
                         static_cast<uint32>(call.kind), ErrorCodeName(applied.Error()));
        }
    }
}

// --- 갱신 ---

void PhysicalAnimationComponent::UpdateInstances() noexcept {
    // UE UpdatePhysicsEngineImp(PA:397–479): instance 배열을 drive 수로 늘리고(줄이지 않는다 —
    // ERD118) constraint가 있는 항목에 drive 값을 다시 넣는다. 만들기는 CM14c2다.
    if (instances_.Size() < drives_.Size() && !instances_.TryResize(drives_.Size())) {
        Log::Warning(LogPhysicalAnimation,
                     "Physical animation could not grow its drive instances to {Count}",
                     drives_.Size());
        return;
    }

    needsUpdate_ = false;
    RefreshConstraintDrives();
}

void PhysicalAnimationComponent::RefreshConstraintDrives() noexcept {
    // constraint가 있는 instance마다 현재 drive 값과 배율을 다시 넣는다. instance가 drive보다
    // 적으면(아직 UpdateInstances 전) 있는 것만 갱신한다.
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    for (usize index = 0; scene != nullptr && index < instances_.Size(); ++index) {
        if (instances_[index].constraint.IsNull()) {
            continue;
        }

        auto applied = scene->SetConstraintDrives(instances_[index].constraint,
                                                  MotorDrives(drives_[index], strengthMultiplier_));
        if (!applied) {
            Log::Warning(LogPhysicalAnimation,
                         "Physical animation could not update the drive {Index}: {Error}",
                         static_cast<uint64>(index), ErrorCodeName(applied.Error()));
        }
    }
}

ConstraintDrives PhysicalAnimationComponent::MotorDrives(const PhysicalAnimationData& data,
                                                         float multiplier) noexcept {
    // 36.11절 SetMotorStrength(UE PA:356–386)와 UpdatePhysicsEngineImp의 프로필 설정.
    ConstraintDrives drives;
    const double scale = multiplier;
    ConstraintDrive* const linearDrives[] = {&drives.linearX, &drives.linearY, &drives.linearZ};
    for (ConstraintDrive* linear : linearDrives) {
        linear->positionDrive = true;
        linear->velocityDrive = true;
        if (data.isLocalSimulation) {
            // 선형은 월드 목표에서만 건다(UE — local이면 0).
            SetDriveParams(*linear, 0.0, 0.0, 0.0);
        } else {
            SetDriveParams(*linear, data.positionStrength * scale * LinearDriveScale,
                           data.velocityStrength * scale * LinearDriveScale,
                           data.maxLinearForce * scale);
        }
    }

    drives.slerp.positionDrive = true;
    drives.slerp.velocityDrive = true;
    ConstraintDrive* const angularDrives[] = {&drives.twist, &drives.swing, &drives.slerp};
    for (ConstraintDrive* angular : angularDrives) {
        SetDriveParams(*angular, data.orientationStrength * scale * AngularDriveScale,
                       data.angularVelocityStrength * scale * AngularDriveScale,
                       data.maxAngularForce * scale);
    }

    drives.positionTarget = Vec3d::Zero();
    drives.velocityTarget = Vec3d::Zero();
    drives.orientationTarget = Rotator<double>();
    drives.angularVelocityTarget = Vec3d::Zero();
    drives.angularMode = AngularDriveMode::Slerp;
    drives.linearAccelerationMode = true;
    drives.angularAccelerationMode = true;
    // 장면이 회전 Chaos 배율을 한 번 더 곱한다(ERD119).
    drives.solverValues = false;
    return drives;
}

PhysicsBodyHandle PhysicalAnimationComponent::AnchorBody(usize index) const noexcept {
    return index < instances_.Size() ? instances_[index].anchor : PhysicsBodyHandle{};
}

PhysicsConstraintHandle PhysicalAnimationComponent::DriveConstraint(usize index) const noexcept {
    return index < instances_.Size() ? instances_[index].constraint : PhysicsConstraintHandle{};
}

Transform PhysicalAnimationComponent::GetBodyTargetTransform(Name bodyName) const noexcept {
    // UE GetBodyTargetTransform(PA:181–211).
    if (!HasWorld()) {
        return Transform{};
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    for (usize index = 0; index < drives_.Size() && index < instances_.Size(); ++index) {
        if (drives_[index].bodyName != bodyName || instances_[index].anchor.IsNull() ||
            scene == nullptr) {
            continue;
        }

        if (auto read = scene->ReadKinematics(instances_[index].anchor); read) {
            Transform target;
            target.rotation = read.Value().rotation;
            target.translation = read.Value().location;
            return target;
        }
    }

    auto bone = GetWorld().With<SkeletalMeshComponent>(
        skeletalMeshComponent_.Handle(), [&](SkeletalMeshComponent& mesh) noexcept {
            const int32 index = mesh.BoneIndex(bodyName);
            if (index < 0) {
                return Transform{};
            }

            auto world = mesh.BoneWorldTransform(static_cast<uint32>(index));
            return world ? world.Value() : Transform{};
        });
    return bone ? bone.Value() : Transform{};
}

// --- 연결(UE InitializeComponent·BeginDestroy) ---

Result<void> PhysicalAnimationComponent::OnRegister() noexcept {
    if (auto registered = Component::OnRegister(); !registered) {
        return registered;
    }

    // 시작 뒤 다시 등록되면 다시 연결한다(UE는 InitializeComponent가 한 번뿐 — 차이 6항).
    if (awoken_) {
        Connect();
    }

    return Result<void>::Success();
}

Result<void> PhysicalAnimationComponent::OnAwake() noexcept {
    awoken_ = true;
    Connect();
    return Result<void>::Success();
}

void PhysicalAnimationComponent::OnUnregister() noexcept {
    Disconnect();
    ReleaseInstances();
    Component::OnUnregister();
}

void PhysicalAnimationComponent::Connect() noexcept {
    Disconnect();
    const ObjectHandle mesh = skeletalMeshComponent_.Handle();
    if (mesh.IsNull()) {
        return;
    }

    World* world = &GetWorld();
    const ObjectHandle self = Handle();
    auto connected = world->With<SkeletalMeshComponent>(
        mesh, [&](SkeletalMeshComponent& value) noexcept -> Result<void> {
            auto added = value.componentPhysicsStateChanged.TryAddLambda(
                [world, self](WeakObjectRef<PrimitiveComponent>,
                              ComponentPhysicsStateChange change) noexcept {
                    (void)world->With<PhysicalAnimationComponent>(
                        self, [change](PhysicalAnimationComponent& animation) noexcept {
                            animation.OnMeshPhysicsStateChanged(
                                change == ComponentPhysicsStateChange::Created);
                        });
                });
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            stateSubscription_ = added.Value();
            UpdatePhysicsEngine(value);
            return Result<void>::Success();
        });
    if (!connected) {
        // 구독이 없으면 메시 물리 상태가 다시 만들어질 때 constraint를 다시 만들지 못한다.
        Log::Warning(LogPhysicalAnimation,
                     "Physical animation #{Slot} could not connect to its skeletal mesh: {Error}",
                     self.slot, ErrorCodeName(connected.Error()));
        return;
    }

    connectedMesh_ = mesh;
    // 이 Tick이 메시 Tick 뒤다(UE AddPrerequisite — 36.11절).
    if (auto linked =
            world->AddTickPrerequisite(TickPoint{self}, TickPoint{mesh}, TickEdgeSource::Framework);
        !linked) {
        Log::Warning(LogPhysicalAnimation,
                     "Physical animation #{Slot} tick could not follow its skeletal mesh: {Error}",
                     self.slot, ErrorCodeName(linked.Error()));
    }
}

void PhysicalAnimationComponent::Disconnect() noexcept {
    const ObjectHandle mesh = connectedMesh_;
    if (mesh.IsNull() || !HasWorld()) {
        connectedMesh_ = {};
        stateSubscription_ = {};
        return;
    }

    World& world = GetWorld();
    // 메시가 이미 파괴·회수됐으면 떼기 실패는 조용히 넘긴다(대상이 없다).
    const DelegateHandle subscription = stateSubscription_;
    (void)world.With<SkeletalMeshComponent>(
        mesh, [subscription](SkeletalMeshComponent& value) noexcept {
            (void)value.componentPhysicsStateChanged.Remove(subscription);
        });
    if (auto removed = world.RemoveTickPrerequisite(TickPoint{Handle()}, TickPoint{mesh},
                                                    TickEdgeSource::Framework);
        !removed && removed.Error() != ErrorCode::StaleHandle &&
        removed.Error() != ErrorCode::NotFound) {
        Log::Warning(LogPhysicalAnimation,
                     "Physical animation could not release its skeletal mesh tick: {Error}",
                     ErrorCodeName(removed.Error()));
    }

    connectedMesh_ = {};
    stateSubscription_ = {};
}

void PhysicalAnimationComponent::ReleaseInstances() noexcept {
    // 36.11절: constraint 먼저, 그다음 anchor. World 철거 중이면 장면이 함께 사라지므로 비우기만
    // 한다.
    PhysicsScene* scene = HasWorld() && GetWorld().State() != WorldState::TearingDown
                              ? GetWorld().GetPhysicsScene()
                              : nullptr;
    for (DriveInstance& instance : instances_) {
        if (scene != nullptr && !instance.constraint.IsNull()) {
            scene->DestroyConstraint(instance.constraint);
        }

        if (scene != nullptr && !instance.anchor.IsNull()) {
            scene->DestroyBody(instance.anchor);
        }

        instance = DriveInstance{};
    }
}

void PhysicalAnimationComponent::OnMeshPhysicsStateChanged(bool created) noexcept {
    // 36.11절 물리 상태 통지(차이 2항): 파괴는 constraint·anchor를 놓고(drive 목록은 둔다), 생성은
    // 다음 Tick에 대기 Apply를 다시 부르고 drive 목록 그대로 다시 만든다.
    if (!created) {
        ReleaseInstances();
        return;
    }

    needsUpdate_ = true;
}

void PhysicalAnimationComponent::OnTick(const TickContext&) noexcept {
    // UE TickComponent(PA:346–354).
    const ObjectHandle mesh = skeletalMeshComponent_.Handle();
    if (mesh.IsNull()) {
        return;
    }

    (void)GetWorld().With<SkeletalMeshComponent>(
        mesh, [&](SkeletalMeshComponent& value) noexcept { ReplayPendingApplies(value); });
    if (needsUpdate_) {
        UpdateInstances();
    }
}

} // namespace rocks
