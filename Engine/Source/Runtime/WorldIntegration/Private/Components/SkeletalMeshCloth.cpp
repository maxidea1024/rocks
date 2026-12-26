#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <Task/WorkerScheduler.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include <AnimationRuntime/SkinningMatrices.h>
#include <Cloth/ClothTeleportCheck.h>
#include <World/Physics/PhysicsScene.h>

#include "SkeletalMeshAnimationCompositions.h"
#include "SkeletalMeshBoneQuery.h"
#include "SkeletalMeshClothHitch.h"
#include "SkeletalMeshClothInstance.h"
#include "SkeletalMeshClothSettings.h"
#include "SkeletalMeshClothSources.h"
#include "SkeletalMeshPreviewPose.h"

// SkeletalMeshComponent 천이다(Docs/Design/ClothSimulation 13.3절 — CX7b1b1·CX7b1b2a): 천 칸
// setter, 천 쓰임·진행 조건, 천 시작 항목 선언·등록·해제, 인스턴스 만들기·지우기, 문맥 채우기,
// 진행·되돌림, 결과 API, 돌지 않는 프레임, HardReset·bounds(CX7b1b2b), worker 작업·합류 항목
// (CX7b2 — 13.3.12절).
namespace rocks {

namespace {

constexpr LogCategory LogSkeletalMeshCloth{"WorldIntegration.SkeletalMeshCloth"};

// skinning 행렬(행 벡터 4×3의 열 셋)을 4×4 행렬로 편다(마지막 열 (0, 0, 0, 1)).
Mat4 ClothSkinningToMatrix(const SkinningMatrix& skinning) noexcept {
    Mat4 matrix;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < SkinningMatrixColumns; ++column) {
            matrix.m[row * 4 + column] = skinning.columns[column][row];
        }

        matrix.m[row * 4 + 3] = row == 3 ? 1.0f : 0.0f;
    }

    return matrix;
}

// leader 본 표가 비었는지다(13.5.2절 — UE 빈 LeaderBoneMap). Rocks 표는 본 수 길이라 leader에
// 로드 메시가 없음도 빈 표로 본다.
bool ClothLeaderBonesMissing(const SkeletalMeshComponent& follower,
                             const SkinnedMeshComponent& leader) noexcept {
    return follower.LeaderBoneMap().IsEmpty() || leader.LoadedSkinnedMesh() == nullptr;
}

// follower에 leader가 있고 그 본 표가 비었는지다. leader가 없거나 빌리지 못하면 거짓이다.
bool ClothLeaderBonesMissingFor(const SkeletalMeshComponent& follower) noexcept {
    const ObjectHandle leader = follower.LeaderPoseComponent();
    if (leader.IsNull() || !follower.HasWorld()) {
        return false;
    }

    auto missing = follower.GetWorld().With<SkinnedMeshComponent>(
        leader, [&follower](SkinnedMeshComponent& leaderMesh) noexcept {
            return ClothLeaderBonesMissing(follower, leaderMesh);
        });
    return missing && missing.Value();
}

} // namespace

SkeletalMeshComponent::~SkeletalMeshComponent() noexcept = default;

bool SkeletalMeshComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    if (!SkinnedMeshComponent::TryLocalBounds(local)) {
        return false;
    }

    if (clothInstance_) {
        local = UnionBoxSphereBounds(local, clothInstance_->Bounds());
    }

    return true;
}

ComponentBounds SkeletalMeshComponent::CalcBounds(const Transform& world) const noexcept {
    // 지역 bounds가 없는 갈래(위치 상자 포함·leader·사본 없음)다. 메시 bounds·위치 상자 합 뒤에 천
    // bounds를 월드에서 더한다(UE CalcBounds → AddClothingBounds — SMC:3466–3488,
    // SMCP:3123–3130). 인스턴스 bounds는 컴포넌트 공간이다.
    const ComponentBounds mesh = SkinnedMeshComponent::CalcBounds(world);
    if (!clothInstance_) {
        return mesh;
    }

    return UnionBoxSphereBounds(
        mesh, TransformBoxSphereBounds(clothInstance_->Bounds(), world.ToMatrix()));
}

bool SkeletalMeshComponent::TryBoundsFromAssets(const Transform& world,
                                                ComponentAssetBoundsSource& source,
                                                ComponentBounds& bounds) const noexcept {
    if (!SkinnedMeshComponent::TryBoundsFromAssets(world, source, bounds)) {
        return false;
    }

    if (clothInstance_) {
        bounds = UnionBoxSphereBounds(
            bounds, TransformBoxSphereBounds(clothInstance_->Bounds(), world.ToMatrix()));
    }

    return true;
}

Result<void> SkeletalMeshComponent::SetClothVelocityScale(float scale) noexcept {
    if (!component_checks::InRange(scale, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    ChangeField(&SkeletalMeshComponent::AssignClothVelocityScale, scale);
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetClothBlendWeight(float weight) noexcept {
    if (!math::IsFinite(weight)) {
        return component_checks::Invalid();
    }

    ChangeField(&SkeletalMeshComponent::AssignClothBlendWeight, weight);
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetClothMaxDistanceScale(float scale) noexcept {
    if (!component_checks::InRange(scale, 0.0f, MaxClothScale)) {
        return component_checks::Invalid();
    }

    clothMaxDistanceScale_ = scale;
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetClothGeometryScale(float scale) noexcept {
    if (!component_checks::InRange(scale, 0.0f, MaxClothScale)) {
        return component_checks::Invalid();
    }

    StoreOnly(clothRecreateWaits_, &SkeletalMeshComponent::AssignClothGeometryScale, scale);
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetTeleportDistanceThreshold(float threshold) noexcept {
    if (!math::IsFinite(threshold)) {
        return component_checks::Invalid();
    }

    ChangeField(&SkeletalMeshComponent::AssignTeleportDistanceThreshold, threshold);
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetTeleportRotationThreshold(float threshold) noexcept {
    if (!math::IsFinite(threshold)) {
        return component_checks::Invalid();
    }

    ChangeField(&SkeletalMeshComponent::AssignTeleportRotationThreshold, threshold);
    return Result<void>::Success();
}

bool SkeletalMeshComponent::HasActiveClothing() const noexcept {
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (mesh == nullptr) {
        return false;
    }

    for (const SkinnedMeshLodInfo& lod : mesh->lods) {
        if (!lod.clothDataIndices.IsEmpty()) {
            return true;
        }
    }

    return false;
}

bool SkeletalMeshComponent::HasActiveClothingForLod(int32 lod) const noexcept {
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    return mesh != nullptr && lod >= 0 && static_cast<usize>(lod) < mesh->lods.Size() &&
           !mesh->lods[static_cast<usize>(lod)].clothDataIndices.IsEmpty();
}

bool SkeletalMeshComponent::CanSimulateClothing() const noexcept {
    // UE CanSimulateClothing(SMC:868–889). 전용 서버 판정은 World 네트워크 모드 때(1.3절).
    // 천 자산 판정을 CVar 앞에 둔다(결과는 같다 — 천 없는 메시는 설정 snapshot 없는 World에서도
    // 돈다).
    if (LoadedSkinnedMesh() == nullptr || !allowClothActors_ || !HasActiveClothing() ||
        !skeletal_mesh_cloth_settings::ClothEnabledVar.Get()) {
        return false;
    }

    const int32 threshold = skeletal_mesh_cloth_settings::LodThresholdVar.Get();
    const int32 lod = PredictedLod();
    return threshold < 0 || (lod >= 0 && lod <= threshold);
}

bool SkeletalMeshComponent::ShouldRunClothTick() const noexcept {
    // UE ShouldRunClothTick(SMC:848–866).
    return !clothingSimulationSuspended_ && CanSimulateClothing() &&
           HasActiveClothingForLod(PredictedLod());
}

Mat4d SkeletalMeshComponent::RootBoneWorldMatrix() const noexcept {
    const Mat4d world = WorldMatrix();
    const Span<const Transform3f> bones = ComponentSpaceTransforms();
    return bones.IsEmpty() ? world : bones[0].ToTransform3d().ToMatrix() * world;
}

void SkeletalMeshComponent::RegisterClothTickPrerequisite() noexcept {
    if (!HasWorld()) {
        return;
    }

    // 0번 → 주 Tick(UE SMC:807), 1번 → 0번(13.3.12절), 2번 → 1번(UE ClothEndTickFunction 선행).
    const TickPoint pairs[][2] = {
        {TickPoint{Handle(), TickFunctionHook(ClothStartTickFunction)},
         TickPoint{Handle(), TickHook::Update}},
        {TickPoint{Handle(), TickFunctionHook(ClothPhysicsTickFunction)},
         TickPoint{Handle(), TickFunctionHook(ClothStartTickFunction)}},
        {TickPoint{Handle(), TickFunctionHook(ClothEndTickFunction)},
         TickPoint{Handle(), TickFunctionHook(ClothPhysicsTickFunction)}},
    };
    for (const auto& pair : pairs) {
        if (auto added = GetWorld().AddTickPrerequisite(pair[0], pair[1]); !added) {
            Log::Warning(LogSkeletalMeshCloth,
                         "Skeletal mesh component #{Slot} could not order its cloth tick: {Error}",
                         Handle().slot, ErrorCodeName(added.Error()));
        }
    }
}

bool SkeletalMeshComponent::ShouldWaitForClothInTickFunction() const noexcept {
    return waitForParallelClothTask_ || skeletal_mesh_cloth_settings::WaitForTaskVar.Get();
}

void SkeletalMeshComponent::SetClothTickFunctionRegistered(uint8 function, TickPhase phase,
                                                           bool wanted) noexcept {
    World& world = GetWorld();
    if (wanted == world.IsTickFunctionRegistered(Handle(), function)) {
        return;
    }

    if (!wanted) {
        (void)world.UnregisterTickFunction(Handle(), function);
        return;
    }

    // 설정은 주 Tick을 따른다(UE SetupActorComponentTickFunction — ActorComponent.cpp:1739–1753).
    TickFunctionSettings settings;
    settings.phase = phase;
    settings.priority = PrimaryTick().priority;
    settings.intervalSeconds = PrimaryTick().intervalSeconds;
    settings.tickWhenPaused = PrimaryTick().tickWhenPaused;
    auto added = world.RegisterTickFunction(Handle(), function, settings);
    // 시작 전이면 NotReady다(OnRegisterTickFunctions가 다시 판정한다).
    if (!added && added.Error() != ErrorCode::NotReady) {
        Log::Warning(
            LogSkeletalMeshCloth,
            "Skeletal mesh component #{Slot} could not register its cloth tick {Function}: "
            "{Error}",
            Handle().slot, function, ErrorCodeName(added.Error()));
    }
}

void SkeletalMeshComponent::UpdateClothTickRegistration() noexcept {
    if (!HasWorld()) {
        return;
    }

    // UE UpdateClothTickRegisteredState(SMC:891–898). UE kill switch UseEndTickWait는 들이지
    // 않는다(13.3.12절 등록).
    const bool wanted = IsTickEnabled() && ShouldRunClothTick();
    SetClothTickFunctionRegistered(ClothStartTickFunction, TickPhase::PrePhysics, wanted);
    SetClothTickFunctionRegistered(ClothPhysicsTickFunction, TickPhase::PostPhysics, wanted);
    SetClothTickFunctionRegistered(ClothEndTickFunction, TickPhase::PreRender,
                                   wanted && !ShouldWaitForClothInTickFunction());
}

void SkeletalMeshComponent::OnRegisterTickFunctions() noexcept {
    SkinnedMeshComponent::OnRegisterTickFunctions();
    UpdateClothTickRegistration();
}

void SkeletalMeshComponent::OnTickEnabledChanged(bool enabled) noexcept {
    SkinnedMeshComponent::OnTickEnabledChanged(enabled);
    // 끌 때 셋을 모두 해제한다(UE SMC:748–758). 켤 때는 다음 주 Tick 판정이 등록한다.
    if (!enabled && HasWorld()) {
        const uint8 functions[] = {ClothStartTickFunction, ClothPhysicsTickFunction,
                                   ClothEndTickFunction};
        for (const uint8 function : functions) {
            if (GetWorld().IsTickFunctionRegistered(Handle(), function)) {
                (void)GetWorld().UnregisterTickFunction(Handle(), function);
            }
        }
    }
}

void SkeletalMeshComponent::OnTickFunction(uint8 function, const TickContext& context) noexcept {
    SkinnedMeshComponent::OnTickFunction(function, context);
    const float delta = static_cast<float>(context.deltaSeconds);
    if (function == ClothStartTickFunction) {
        TickClothing(delta);
    } else if (function == ClothPhysicsTickFunction) {
        TickClothPhysics(delta);
    } else if (function == ClothEndTickFunction) {
        // UE ClothEndTickFunction(SMCP:105–112): 합류만 한다.
        JoinClothTask();
    }
}

Result<void> SkeletalMeshComponent::RecreateClothingActors() noexcept {
    ReleaseAllClothingResources();
    if (!IsRegistered()) {
        return Result<void>::Success();
    }

    return CreateClothingActors();
}

void SkeletalMeshComponent::RecreateClothingActorsForLifetime() noexcept {
    ReleaseAllClothingResources();
    if (auto created = CreateClothingActors(); !created) {
        Log::Error(LogSkeletalMeshCloth,
                   "Skeletal mesh component #{Slot} could not create its clothing simulation: "
                   "{Error}",
                   Handle().slot, ErrorCodeName(created.Error()));
    }
}

Result<void> SkeletalMeshComponent::CreateClothingActors() noexcept {
    // UE RecreateClothingActors(SMCP:3132–3205)의 지우기 뒤 부분이다.
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (mesh == nullptr || !HasWorld()) {
        return Result<void>::Success();
    }

    // UE bShouldSimulatePhysics ∧ 물리 장면: 편집 World가 아니고 물리 장면이 있다.
    World& world = GetWorld();
    PhysicsScene* scene = world.GetPhysicsScene();
    if (world.Kind() == WorldKind::Editor || scene == nullptr || !allowClothActors_ ||
        !SkeletalMeshClothInstance::UsesCloth(*mesh) ||
        !skeletal_mesh_cloth_settings::ClothEnabledVar.Get()) {
        return Result<void>::Success();
    }

    Log::Info(LogSkeletalMeshCloth,
              "Recreating clothing actors for skeletal mesh component #{Slot} with {Cloths} "
              "clothing data",
              Handle().slot, mesh->cloth.Size());
    Allocator& allocator = clothData_.GetAllocator();
    clothData_.Clear();
    for (usize index = 0; index < mesh->cloth.Size(); ++index) {
        if (!clothData_.TryEmplaceBack(allocator)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    auto made = UniquePtr<SkeletalMeshClothInstance>::TryMake(
        allocator, allocator, LoadedSkinnedMeshShared(), scene->MaxPhysicsDeltaTime());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    clothInstance_ = Move(made.Value());
    InvalidateBounds();
    // 초기화 갈래 문맥(delta 0, 본 행렬 항등)으로 천을 더한다(UE 인스턴스 생성자).
    FillClothContext(0.0f, true);
    if (auto created = clothInstance_->Create(); !created) {
        clothInstance_.Reset();
        return created;
    }

    WritebackClothingSimulationData();
    // 새 인스턴스의 빈 외부 목록을 다음 진행 전에 채운다(CXD42 — UE는 걸지 않는다).
    UpdateClothTransform(TeleportMode::None);
    return Result<void>::Success();
}

ClothSimulationInteractor*
SkeletalMeshComponent::GetClothingSimulationInteractor(Name clothingDataName) noexcept {
    if (!clothInstance_) {
        return nullptr;
    }

    // Rocks는 인스턴스가 하나라 UE의 여러 시뮬레이션 종류 Warning은 없다(CXD2).
    ClothSimulationInteractor& interactor = clothInstance_->Interactor();
    if (!clothingDataName.IsNone() &&
        interactor.GetClothingInteractor(clothingDataName) == nullptr) {
        return nullptr;
    }

    return &interactor;
}

void SkeletalMeshComponent::ReleaseAllClothingResources() noexcept {
    // 진행 중 작업과 합류한다(되돌림 포함 — UE SMCP:3226). 외부 충돌은 인스턴스와 함께
    // 사라진다(13.4.5절). 결과는 그대로 둔다(UE와 같다).
    JoinClothTask();
    if (clothInstance_) {
        clothInstance_.Reset();
        InvalidateBounds();
    }
}

void SkeletalMeshComponent::FillClothContext(float delta, bool initialization) noexcept {
    SkeletalMeshClothInstance& instance = *clothInstance_;
    SkeletalMeshClothContext& context = instance.Context();
    // 초기화 채우기는 LOD를 두지 않는다(UE CurrentOwnerLODIndex — 13.3.5절 8). 진행하지 않는 LOD면
    // 나머지를 채우지 않는다(UE bForceTeleportResetOnly).
    if (!initialization) {
        context.lod = PredictedLod();
        if (!instance.ShouldSimulateLod(context.lod)) {
            return;
        }
    }

    // 본 transform과 본 행렬(UE FillBoneTransforms·FillRefToLocals — CXD32·CXD46). follower의
    // 자기 pose는 leader pose 사본이라 그대로 쓴다. leader 본 표가 비면 UE처럼 메시 본 수만큼 단위
    // transform이다(13.5.2절).
    const SkinnedMeshShared& mesh = instance.Mesh();
    const Span<const Transform3f> bones = ComponentSpaceTransforms();
    context.boneTransforms.Clear();
    context.boneMatrices.Clear();
    bool bonesFilled = false;
    if (ClothLeaderBonesMissingFor(*this)) {
        // 기본 생성이 단위 transform이다.
        bonesFilled = static_cast<bool>(context.boneTransforms.TryResize(mesh.bones.BoneCount()));
    } else {
        bonesFilled = static_cast<bool>(context.boneTransforms.TryAppend(bones));
    }

    if (!bonesFilled || !context.boneMatrices.TryResize(bones.Size())) {
        context.boneTransforms.Clear();
        context.boneMatrices.Clear();
    }

    const int32 lod = PredictedLod();
    const usize inverseBindBytes = bones.Size() * sizeof(Mat4);
    if (!initialization && !context.boneMatrices.IsEmpty() && lod >= 0 &&
        static_cast<usize>(lod) < mesh.lods.Size() &&
        mesh.inverseBindMatrices.Size() == inverseBindBytes &&
        mesh.bones.RawBoneCount() == bones.Size()) {
        const Array<uint16>& required = mesh.lods[static_cast<usize>(lod)].requiredBones;
        Array<SkinningMatrix> skinning(clothData_.GetAllocator());
        if (skinning.TryResize(required.Size())) {
            ComputeSkinningMatrices(mesh.bones, bones, mesh.inverseBindMatrices.View(),
                                    required.View(), BoneVisibilityStates(), skinning.View());
            for (usize index = 0; index < required.Size(); ++index) {
                context.boneMatrices[required[index]] = ClothSkinningToMatrix(skinning[index]);
            }
        }
    }

    context.componentToWorld = Transform(WorldQuaternion(), WorldLocation(), WorldScale3D());
    context.gravity = Vec3(0.0f, 0.0f, static_cast<float>(GetWorld().GravityZ()));
    // hitch 처리(UE FillDeltaSeconds·FillTeleportMode — 4.3절, 13.3.6절 4).
    const float maxDelta = instance.MaxPhysicsDelta();
    context.deltaTime = math::Min(delta, maxDelta);
    context.teleportMode = ClothHitchTeleportMode(
        clothTeleportMode_, delta, maxDelta,
        skeletal_mesh_cloth_settings::MaxDeltaTimeTeleportMultiplierVar.Get());
    context.velocityScale = ClothHitchVelocityScale(
        context.teleportMode, clothVelocityScale_,
        skeletal_mesh_cloth_settings::MaxVelocityScaleVar.Get(), delta, maxDelta);
    context.maxDistanceScale = clothMaxDistanceScale_;
    context.geometryScale = clothGeometryScale_;
    if (context.boneTransforms.IsEmpty()) {
        Log::Warning(LogSkeletalMeshCloth,
                     "Attempting to fill a clothing simulation context for a skeletal mesh "
                     "component that has zero bones (Comp: #{Slot}).",
                     Handle().slot);
    }
}

void SkeletalMeshComponent::CheckClothTeleport() noexcept {
    namespace settings = skeletal_mesh_cloth_settings;
    const Mat4d current = RootBoneWorldMatrix();
    ClothTeleportThresholds thresholds;
    thresholds.resetAfterTeleport = resetAfterTeleport_;
    thresholds.distanceSquared = ClothTeleportDistanceSquared(teleportDistanceThreshold_);
    thresholds.cosine = ClothTeleportCosine(teleportRotationThreshold_);
    ClothTeleportOverride cvars;
    cvars.enabled = settings::TeleportOverrideVar.Get();
    cvars.resetAfterTeleport = settings::ResetAfterTeleportVar.Get();
    cvars.distance = settings::TeleportDistanceThresholdVar.Get();
    cvars.rotationDegrees = settings::TeleportRotationThresholdVar.Get();
    clothTeleportMode_ =
        ClothCalculateTeleport(clothTeleportMode_, current, prevRootBoneMatrix_, thresholds, cvars);
    prevRootBoneMatrix_ = current;
}

void SkeletalMeshComponent::UpdateClothSimulationContext(float delta) noexcept {
    // UE SMC:2701–2743 차례다(13.4.1절 소비).
    CheckClothTeleport();
    bool mustUpdateCollisions = forceCollisionUpdate_;
    const bool hardReset = clothTeleportMode_ == ClothTeleportMode::HardReset;
    // 원천 알림 칸은 자기 표지와 같은 표지다(UE delegate가 UpdateClothTransform을 부른다).
    const bool notified = TakeClothCollisionSourceNotices();
    if (pendingClothTransformUpdate_ || notified) {
        pendingClothTransformUpdate_ = false;
        // teleport 이동이면 이번 진행도 teleport한다(UE :2709–2720).
        if (pendingClothTeleport_ == TeleportMode::TeleportPhysics &&
            clothTeleportMode_ < ClothTeleportMode::Teleport) {
            clothTeleportMode_ = ClothTeleportMode::Teleport;
        } else if (pendingClothTeleport_ == TeleportMode::ResetPhysics &&
                   clothTeleportMode_ < ClothTeleportMode::TeleportAndReset) {
            clothTeleportMode_ = ClothTeleportMode::TeleportAndReset;
        }

        mustUpdateCollisions = true;
    }

    if (mustUpdateCollisions) {
        UpdateClothTransformImp();
    }

    FillClothContext(delta, false);
    if (hardReset) {
        // solver를 지금 문맥으로 다시 만든다(UE HardResetSimulation — 13.3.5절). 실패는 만들기
        // 오류와 같다(인스턴스를 버린다 — CXD31).
        if (auto reset = clothInstance_->HardReset(); !reset) {
            Log::Error(LogSkeletalMeshCloth,
                       "Skeletal mesh component #{Slot} could not reset its clothing simulation: "
                       "{Error}",
                       Handle().slot, ErrorCodeName(reset.Error()));
            ReleaseAllClothingResources();
        }
    }

    // interactor 명령을 한다(UE SyncClothingInteractor — SMC:2731–2739, 13.6.7절). 진행하지 않는
    // LOD면 다음까지 남는다. 실패는 HardReset 실패와 같다(CXD31).
    if (clothInstance_ && clothInstance_->ShouldSimulateLod(clothInstance_->Context().lod)) {
        if (auto synced = clothInstance_->SyncInteractor(); !synced) {
            Log::Error(LogSkeletalMeshCloth,
                       "Skeletal mesh component #{Slot} could not apply its clothing interactor "
                       "commands: {Error}",
                       Handle().slot, ErrorCodeName(synced.Error()));
            ReleaseAllClothingResources();
        }
    }

    pendingClothTeleport_ = TeleportMode::None;
    clothTeleportMode_ = ClothTeleportMode::None;
}

void SkeletalMeshComponent::WritebackClothingSimulationData() noexcept {
    if (!clothInstance_) {
        return;
    }

    // leader가 있으면 leader pose와 자기 leader 본 표로 되돌린다(UE override component — 13.5.2절).
    // leader 본 표가 비면 결과를 모두 비운다. leader를 빌리지 못하면 leader가 없는 것으로 본다.
    bool invalidReferenceBone = false;
    bool writtenFromLeader = false;
    const ObjectHandle leader = LeaderPoseComponent();
    if (!leader.IsNull() && HasWorld()) {
        auto written = GetWorld().With<SkinnedMeshComponent>(
            leader, [this](SkinnedMeshComponent& leaderMesh) noexcept {
                if (ClothLeaderBonesMissing(*this, leaderMesh)) {
                    clothInstance_->ClearResults(clothData_.View());
                    return false;
                }

                return clothInstance_->Writeback(leaderMesh.ComponentSpaceTransforms(),
                                                 LeaderBoneMap(), clothData_.View());
            });
        if (written) {
            writtenFromLeader = true;
            invalidReferenceBone = written.Value();
        }
    }

    if (!writtenFromLeader) {
        invalidReferenceBone =
            clothInstance_->Writeback(ComponentSpaceTransforms(), {}, clothData_.View());
    }

    // 기준 본이 범위 밖이면 인스턴스마다 처음 한 번 Warning이다(UE ChaosClothingSimulation.cpp:
    // 736–741). 결과가 바뀌면 bounds를 다시 잰다(13.3.10절).
    if (invalidReferenceBone && clothInstance_->MarkInvalidReferenceBoneReported()) {
        Log::Warning(LogSkeletalMeshCloth,
                     "Failed to write back clothing simulation data for component #{Slot} as bone "
                     "transforms are invalid.",
                     Handle().slot);
    }

    // 렌더 갱신이 같은 결과를 처음 싣는 packet과 teleport를 가린다(14.3절).
    ++clothResultRevision_;
    clothResultTeleported_ = clothInstance_->TakeResultsDiscontinuous();
    InvalidateBounds();
}

void SkeletalMeshComponent::TickClothing(float delta) noexcept {
    // 1번이 돌지 않은 프레임의 넘김 표지가 남지 않게 먼저 끈다(13.3.12절 물리 섞기).
    if (clothInstance_) {
        clothInstance_->SetStartDeferred(false);
    }

    if (LoadedSkinnedMesh() == nullptr || !clothInstance_ ||
        !skeletal_mesh_cloth_settings::ClothEnabledVar.Get()) {
        return;
    }

    // 물리 섞기 중이면 end physics 마무리 뒤 1번 항목이 시작한다(UE SMC:808 선행 — CXD14).
    if (IsEndPhysicsRegistered()) {
        clothInstance_->SetStartDeferred(true);
        return;
    }

    RunClothTick(delta);
}

void SkeletalMeshComponent::TickClothPhysics(float delta) noexcept {
    if (clothInstance_ && clothInstance_->StartDeferred()) {
        clothInstance_->SetStartDeferred(false);
        RunClothTick(delta);
    }

    // 기다림 켬으로 시작한 작업은 여기서 합류한다(UE DontCompleteUntil — SMCP:3782–3788).
    if (clothInstance_ && clothInstance_->CompletionPending() && clothInstance_->JoinsInTick()) {
        JoinClothTask();
    }
}

void SkeletalMeshComponent::RunClothTick(float delta) noexcept {
    if (LoadedSkinnedMesh() == nullptr || !clothInstance_ ||
        !skeletal_mesh_cloth_settings::ClothEnabledVar.Get()) {
        return;
    }

    // 보일 때만 진행한다(UE bShouldTick — 최근 렌더 여부는 렌더 입력 전이라 늘 거짓, 13.3.7절 2).
    const rocks::VisibilityBasedPoseTick option = VisibilityBasedPoseTick();
    const bool alwaysTicks =
        option == rocks::VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones ||
        option == rocks::VisibilityBasedPoseTick::AlwaysTickPose;
    if (!alwaysTicks) {
        ForceClothNextUpdateTeleportAndReset();
        return;
    }

    // UE UpdateClothStateAndSimulate(SMCP:3755–3790). delta 0 진행은 NaN을 내므로 건너뛴다.
    if (disableClothSimulation_ || delta == 0.0f) {
        return;
    }

    // 앞 작업이 남아 있으면 먼저 끝낸다(UE SMCP:3776).
    JoinClothTask();
    UpdateClothSimulationContext(delta);
    // HardReset 실패는 인스턴스를 버린다(13.3.6절 6).
    if (clothInstance_) {
        StartClothSimulation();
    }
}

void SkeletalMeshComponent::StartClothSimulation() noexcept {
    SkeletalMeshClothInstance& instance = *clothInstance_;
    const bool step = instance.PrepareStep();
    // 어느 갈래든 되돌림은 합류 자리에서 한다(CXD36).
    instance.BeginCompletion(ShouldWaitForClothInTickFunction());
    if (!step) {
        return;
    }

    WorkerScheduler* scheduler = GetWorld().GcScheduler();
    if (skeletal_mesh_cloth_settings::UseWorkerThreadVar.Get() && scheduler != nullptr) {
        auto submitted = instance.Submit(*scheduler);
        if (submitted) {
            return;
        }

        // 인스턴스마다 처음 한 번 Warning, 그 뒤는 Debug다(넘친 scheduler에서 매 프레임 쏟아지지
        // 않게 — CXD38).
        if (instance.MarkSubmitFailureReported()) {
            Log::Warning(LogSkeletalMeshCloth,
                         "Skeletal mesh component #{Slot} could not submit its clothing task: "
                         "{Error}; simulating on the game thread",
                         Handle().slot, ErrorCodeName(submitted.Error()));
        } else {
            Log::Debug(LogSkeletalMeshCloth,
                       "Skeletal mesh component #{Slot} could not submit its clothing task: "
                       "{Error}; simulating on the game thread",
                       Handle().slot, ErrorCodeName(submitted.Error()));
        }
    }

    // UE UseTaskThread 0 갈래와 같다(작업이 게임 스레드에서 돈다).
    instance.RunStep();
}

void SkeletalMeshComponent::JoinClothTask() noexcept {
    // 묶인 follower는 leader 작업부터 합류한다(UE HandleExistingParallelClothSimulation 재귀 —
    // 13.5.3절). leader pose는 고리를 막으므로 되불림은 없다.
    if (bindClothToLeader_ && HasWorld()) {
        (void)GetWorld().With<SkeletalMeshComponent>(
            LeaderPoseComponent(),
            [](SkeletalMeshComponent& leader) noexcept { leader.JoinClothTask(); });
    }

    if (!clothInstance_ || !clothInstance_->CompletionPending()) {
        return;
    }

    const SkeletalMeshClothJoin joined = clothInstance_->Join();
    if (joined.notRun != ErrorCode::None) {
        Log::Warning(LogSkeletalMeshCloth,
                     "Skeletal mesh component #{Slot} clothing task did not run: {Error}",
                     Handle().slot, ErrorCodeName(joined.notRun));
    }

    if (joined.writeback) {
        WritebackClothingSimulationData();
    }
}

void SkeletalMeshComponent::WaitForExistingParallelClothSimulation() noexcept {
    JoinClothTask();
}

void SkeletalMeshComponent::UpdateClothWhenNotTicking(float delta) noexcept {
    // 멈춤·CVar 꺼짐이면 진행하지 않지만 기준 본이 움직이므로 결과 공간을 지금 pose로 맞춘다.
    // 그 밖에는 다음 진행을 teleport·reset으로 한다(UE SMC:2051–2075). CVar는 인스턴스가 있을 때만
    // 읽는다(없으면 두 갈래 모두 결과가 없다 — 천 없는 메시는 설정 snapshot 없는 World에서도 돈다).
    if (clothingSimulationSuspended_ ||
        (clothInstance_ && !skeletal_mesh_cloth_settings::ClothEnabledVar.Get())) {
        // 진행 중 작업이 읽는 문맥을 채우기 전에 합류한다(UE는 합류하지 않는다 — CXD37).
        JoinClothTask();
        if (clothInstance_) {
            FillClothContext(delta, false);
        }

        WritebackClothingSimulationData();
        return;
    }

    ForceClothNextUpdateTeleportAndReset();
}

Span<const ClothSimResult> SkeletalMeshComponent::GetCurrentClothingData() noexcept {
    if (!waitForParallelClothTask_ && !skeletal_mesh_cloth_settings::WaitForTaskVar.Get()) {
        Log::Warning(LogSkeletalMeshCloth,
                     "Use of SkeletalMeshComponent::GetCurrentClothingData requires that property "
                     "waitForParallelClothTask be set to true");
        ChangeField(&SkeletalMeshComponent::AssignWaitForParallelClothTask, true);
        return {};
    }

    return clothInstance_ ? Span<const ClothSimResult>(clothData_.View())
                          : Span<const ClothSimResult>{};
}

bool SkeletalMeshComponent::GetClothSimulatedPosition(uint32 dataIndex, uint32 vertex,
                                                      Vec3& out) noexcept {
    if (LoadedSkinnedMesh() == nullptr) {
        return false;
    }

    const Span<const ClothSimResult> data = GetCurrentClothingData();
    if (dataIndex >= data.Size() || vertex >= data[dataIndex].positions.Size()) {
        return false;
    }

    out = data[dataIndex].positions[vertex];
    return true;
}

} // namespace rocks
