#include <Cloth/ClothSolver.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

#include "ClothSolverInternal.h"

namespace rocks {

namespace {

// usedBoneIndices가 모두 frame.boneMatrices 안을 가리키는지 본다(9.2.8절 — 길이 ≤ 최대 번호는
// InvalidArgument).
Result<void> ValidateClothBoneMatrices(const ClothingSimulationView& data,
                                       const ClothSolverFrame& frame) noexcept {
    for (const int32 bone : data.usedBoneIndices) {
        if (bone < 0 || static_cast<usize>(bone) >= frame.boneMatrices.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

// AddCloth 실패 때 입자 배열을 더하기 전 길이로 되돌린다(줄이기는 실패하지 않는다).
template <usize VectorCount, usize ScalarCount>
void ShrinkClothArrays(Array<Vec3>* const (&vectors)[VectorCount],
                       Array<float>* const (&scalars)[ScalarCount], usize base) noexcept {
    for (Array<Vec3>* values : vectors) {
        (void)values->TryResize(base);
    }

    for (Array<float>* values : scalars) {
        (void)values->TryResize(base);
    }
}

// UE 시간 스텝 smoothing 비율이다(prev + (dt − prev) × 0.1f — ChaosClothingSimulation.cpp:579–583).
constexpr float ClothTimeStepSmoothingRate = 0.1f;

// 10.2.1절·12.2.1절: frame 문맥 값 검사다(UE는 검사하지 않는다).
bool ValidClothContextValues(const ClothSolverFrame& frame) noexcept {
    return static_cast<uint8>(frame.teleportMode) <=
               static_cast<uint8>(ClothTeleportMode::HardReset) &&
           math::IsFinite(frame.velocityScale) && frame.velocityScale >= 0.0f &&
           math::IsFinite(frame.maxRelativeVelocity) && frame.maxRelativeVelocity >= 0.0f &&
           math::IsFinite(frame.globalMaxLinearVelocity) && frame.globalMaxLinearVelocity >= 0.0f &&
           math::IsFinite(frame.globalMaxLinearAcceleration) &&
           frame.globalMaxLinearAcceleration >= 0.0f &&
           math::IsFinite(frame.globalMaxAngularVelocity) &&
           frame.globalMaxAngularVelocity >= 0.0f &&
           math::IsFinite(frame.globalMaxAngularAcceleration) &&
           frame.globalMaxAngularAcceleration >= 0.0f && math::IsFinite(frame.windVelocity.x) &&
           math::IsFinite(frame.windVelocity.y) && math::IsFinite(frame.windVelocity.z) &&
           math::IsFinite(frame.windAdaptation) &&
           math::IsFinite(frame.triangleIntersectionMaxDelta);
}

void SwapClothArrays(Array<Vec3>& a, Array<Vec3>& b) noexcept {
    Array<Vec3> held = Move(a);
    a = Move(b);
    b = Move(held);
}

template <typename Element>
void SwapClothExternalArrays(Array<Element>& a, Array<Element>& b) noexcept {
    Array<Element> held = Move(a);
    a = Move(b);
    b = Move(held);
}

// 11.7.2절·11.7.4절·11.7.5절: Update 자리의 외부 형상 목록을 작업 배열에 만들고, 활성 천의 외부
// 입자 용량과 CCD 작업 배열 용량을 잡은 뒤 지금 목록과 맞바꾼다. 실패하면 지금 목록과 입자 값은
// 그대로다(작업 배열·용량만 바뀐다).
Result<void> PrepareClothExternalCollisions(ClothSolverState& state,
                                            const ClothSolverFrame& frame) noexcept {
    Array<ClothCollisionShape>& shapes = state.externalBuildShapes;
    Array<cloth_convex::ClothConvexFaces>& convexes = state.externalBuildConvexes;
    if (frame.externalCollisions != nullptr) {
        // 배율은 상태 solver 배율이다(delta > 0 Step은 frame 값과 같음을 보았고, delta 0 Step은
        // frame 배율을 읽지 않는다 — 9.8.2절).
        if (auto built = cloth_solver::BuildClothExternalShapes(
                *frame.externalCollisions, state.solverScale, shapes, convexes);
            !built) {
            return built;
        }
    } else {
        shapes.Clear();
        convexes.Clear();
    }

    for (ClothSolverCloth& cloth : state.cloths) {
        if (cloth.activeLod == ClothNoLod) {
            continue;
        }

        if (auto reserved = cloth_solver::ReserveClothExternalParticles(cloth, shapes.Size());
            !reserved) {
            return reserved;
        }
    }

    usize planeCapacity = 0;
    for (const cloth_convex::ClothConvexFaces& convex : convexes) {
        if (convex.planes.Size() > planeCapacity) {
            planeCapacity = convex.planes.Size();
        }
    }

    if (planeCapacity > state.ccdHits.Capacity()) {
        if (auto reserved = state.ccdHits.TryReserve(planeCapacity); !reserved) {
            return reserved;
        }
    }

    SwapClothExternalArrays(state.externalShapes, shapes);
    SwapClothExternalArrays(state.externalConvexes, convexes);
    return Result<void>::Success();
}

} // namespace

ClothSolver::ClothSolver(Allocator& allocator) noexcept : allocator_(&allocator) {
}

ClothSolver::~ClothSolver() noexcept = default;

namespace cloth_solver {

Result<void> ValidateClothAdd(const ClothingSimulationView& data,
                              const ClothSolverFrame& frame) noexcept {
    if (data.lods.Size() == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto bones = ValidateClothBoneMatrices(data, frame); !bones) {
        return bones;
    }

    // 9.8.2절: solver 공간 값을 검사한다(천이 있는 solver와 같은지는 호출자가 본다 — CXD24).
    if (!ValidComponentToWorld(frame) || !ValidSolverSpace(frame) ||
        !ValidReferenceBone(data, frame)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<uint32> AddClothToState(ClothSolverState& state, Allocator& allocator,
                               const ClothingSimulationView& data, const ClothSolverFrame& frame,
                               const ClothCollisionData* collision,
                               const ClothSolverCloth* previous) noexcept {
    if (state.cloths.Size() >= NumericLimits<uint32>::Max()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    // 천 LOD마다 구간 길이와 sim 삼각형 목록을 먼저 만든다(실패하면 solver는 그대로다).
    ClothSolverCloth cloth(allocator);
    cloth.data = data;
    // 13.6.1절·13.6.3절: 실행 중 설정은 데이터 설정에서 시작하고, 다시 더하면 앞 천 값을 잇는다
    // (backstop 켜기는 참으로 돌아간다 — UE backstop 생성자).
    cloth.config = previous != nullptr ? previous->config : *data.config;
    if (previous != nullptr) {
        cloth.fluidDensity = previous->fluidDensity;
        cloth.windVelocity = previous->windVelocity;
    }

    // 만들기 자리 값은 자기 충돌 두께만 실행 중 설정이다(UE SelfCollisionThickness — Animatable
    // 아님). 구속의 있음은 데이터 설정이다.
    ClothConfig buildConfig = *data.config;
    buildConfig.selfCollisionThickness = cloth.config.selfCollisionThickness;
    // 11.2.3절: 충돌 형상 목록(배율은 이 frame의 컴포넌트 scale·solver 배율)이다.
    if (collision != nullptr) {
        if (auto built = BuildClothCollisionShapes(*collision, frame.componentToWorld.scale,
                                                   frame.solverScale, cloth.collisionShapes,
                                                   cloth.collisionConvexes);
            !built) {
            return Result<uint32>::Failure(built.Error());
        }
    }

    // 11.6.7절: CCD convex 교차 후보 배열 용량을 이 천의 convex 평면 수 최댓값 이상으로 잡는다.
    usize planeCapacity = 0;
    for (const cloth_convex::ClothConvexFaces& convex : cloth.collisionConvexes) {
        if (convex.planes.Size() > planeCapacity) {
            planeCapacity = convex.planes.Size();
        }
    }

    if (planeCapacity > state.ccdHits.Capacity()) {
        if (auto reserved = state.ccdHits.TryReserve(planeCapacity); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }
    }

    if (auto particles = InitClothCollisionParticles(cloth); !particles) {
        return Result<uint32>::Failure(particles.Error());
    }

    if (auto reserved = cloth.lods.TryReserve(data.lods.Size()); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    const usize base = state.x.Size();
    usize total = base;
    for (const ClothingLod& source : data.lods) {
        auto emplaced = cloth.lods.TryEmplaceBack(allocator);
        if (!emplaced) {
            return Result<uint32>::Failure(emplaced.Error());
        }

        ClothSolverLod& lod = *emplaced.Value();
        const usize count = source.simMesh.positions.Size();
        if (count > NumericLimits<uint32>::Max() - total) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }

        lod.count = static_cast<uint32>(count);
        total += count;
        if (auto built = BuildSimTriangles(source.simMesh, lod.triangles); !built) {
            return Result<uint32>::Failure(built.Error());
        }
    }

    Array<Vec3>* const vectorArrays[] = {&state.x,
                                         &state.v,
                                         &state.p,
                                         &state.animPositions,
                                         &state.oldAnimPositions,
                                         &state.interpolatedAnimPositions,
                                         &state.animNormals,
                                         &state.oldAnimNormals,
                                         &state.interpolatedAnimNormals,
                                         &state.animVelocities,
                                         &state.normals};
    Array<float>* const scalarArrays[] = {&state.m, &state.invM};
    for (Array<Vec3>* values : vectorArrays) {
        if (auto reserved = values->TryReserve(total); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }
    }

    for (Array<float>* values : scalarArrays) {
        if (auto reserved = values->TryReserve(total); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }
    }

    if (auto reserved = state.cloths.TryReserve(state.cloths.Size() + 1); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    // 용량을 확보했으므로 아래 크기 늘리기·추가는 할당하지 않는다. 그래도 실패하면 줄여 되돌린다
    // (줄이기는 실패하지 않는다).
    Result<void> grown = Result<void>::Success();
    for (Array<Vec3>* values : vectorArrays) {
        if (grown) {
            grown = values->TryResize(total);
        }
    }

    for (Array<float>* values : scalarArrays) {
        if (grown) {
            grown = values->TryResize(total);
        }
    }

    if (!grown) {
        ShrinkClothArrays(vectorArrays, scalarArrays, base);
        return Result<uint32>::Failure(grown.Error());
    }

    // 첫 천이면 frame 값이 solver 공간이 되고, 아니면 저장값과 같다(호출자 보장 — AddCloth가
    // 검사하고 RebuildCloths는 지금 값을 넣는다).
    const Transform3f componentToSolver =
        ComponentToSolver(frame.componentToWorld, frame.solverOrigin, frame.solverScale);
    // 입자는 LOD 역순으로 더한다(UE FClothingSimulationCloth::Add — 9.2.4절 1).
    usize offset = base;
    for (usize index = cloth.lods.Size(); index > 0; --index) {
        ClothSolverLod& lod = cloth.lods[index - 1];
        const ClothSimMesh& mesh = data.lods[index - 1].simMesh;
        lod.offset = static_cast<uint32>(offset);
        offset += lod.count;
        if (lod.count == 0) {
            continue;
        }

        SkinLod(data, mesh, frame, componentToSolver,
                Span<Vec3>(state.animPositions.Data() + lod.offset, lod.count),
                Span<Vec3>(state.animNormals.Data() + lod.offset, lod.count));
        ResetStartPose(state, lod);
        ComputeLodNormals(state, lod);
        SetLodMass(state, lod, *data.config, mesh);
    }

    // 구속은 모든 입자가 시작 pose·질량을 가진 뒤 LOD 순서로 만든다(9.4.3절). 실패하면 입자 배열을
    // 되돌린다(구속은 버릴 cloth 안에 있다).
    for (usize index = 0; index < cloth.lods.Size(); ++index) {
        ClothSolverLod& lod = cloth.lods[index];
        if (lod.count == 0) {
            continue;
        }

        if (auto built =
                BuildLodConstraints(state, lod, buildConfig, data.lods[index].simMesh, allocator);
            !built) {
            ShrinkClothArrays(vectorArrays, scalarArrays, base);
            return Result<uint32>::Failure(built.Error());
        }
    }

    const uint32 clothIndex = static_cast<uint32>(state.cloths.Size());
    const bool firstCloth = clothIndex == 0;
    if (auto pushed = state.cloths.TryPushBack(Move(cloth)); !pushed) {
        ShrinkClothArrays(vectorArrays, scalarArrays, base);
        return Result<uint32>::Failure(pushed.Error());
    }

    // 천이 있으면 frame 원점은 지금 원점과 같다(호출자 보장). 지난 원점도 같게 두어 첫 진행 전의
    // delta 0 Update 자리가 입자를 옮기지 않는다(10.2.5절).
    // 11.7.3절: UE AddCloth는 외부 범위를 지워 기존 천의 외부 범위가 다음 Update에서 다시
    // 만들어진다(바뀜 — 시작 pose).
    for (uint32 index = 0; index < clothIndex; ++index) {
        state.cloths[index].externalRangeReset = true;
    }

    state.solverOrigin = frame.solverOrigin;
    state.oldSolverOrigin = frame.solverOrigin;
    state.solverScale = frame.solverScale;
    if (firstCloth) {
        state.componentRotation = frame.componentToWorld.rotation;
        // 13.6.2절: 반복 설정은 첫 천의 공유 설정이다(다시 더하기는 호출자가 앞 값을 넣는다).
        state.sharedConfig = *data.sharedConfig;
    }

    return Result<uint32>::Success(clothIndex);
}

} // namespace cloth_solver

Result<uint32> ClothSolver::AddCloth(const ClothingSimulationView& data,
                                     const ClothSolverFrame& frame,
                                     const ClothCollisionData* collision) noexcept {
    if (auto valid = cloth_solver::ValidateClothAdd(data, frame); !valid) {
        return Result<uint32>::Failure(valid.Error());
    }

    // 9.8.2절: 천이 있으면 같은 원점·배율이어야 한다(CXD24).
    if (state_ && state_->cloths.Size() != 0 &&
        (!(frame.solverOrigin == state_->solverOrigin) ||
         frame.solverScale != state_->solverScale)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (!state_) {
        auto created = UniquePtr<ClothSolverState>::TryMake(*allocator_, *allocator_);
        if (!created) {
            return Result<uint32>::Failure(created.Error());
        }

        state_ = Move(created.Value());
    }

    return cloth_solver::AddClothToState(*state_, *allocator_, data, frame, collision, nullptr);
}

Result<void> ClothSolver::SetActiveLod(uint32 cloth, int32 lod) noexcept {
    if (!state_ || cloth >= state_->cloths.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ClothSolverCloth& target = state_->cloths[cloth];
    if (lod != ClothNoLod && (lod < 0 || static_cast<usize>(lod) >= target.lods.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    target.activeLod = lod;
    return Result<void>::Success();
}

Result<void> ClothSolver::Step(const ClothSolverFrame& frame) noexcept {
    const float delta = frame.deltaTime;
    if (!math::IsFinite(delta) || delta < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 9.6.2절(CXD22): 배율은 유한하고 meshScale > 0, maxDistanceScale ≥ 0이어야 한다.
    if (!math::IsFinite(frame.meshScale) || !(frame.meshScale > 0.0f) ||
        !math::IsFinite(frame.maxDistanceScale) || frame.maxDistanceScale < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!ValidClothContextValues(frame)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 9.8.2절: delta 0 Step은 solver 원점·배율을 읽지 않는다(UE는 진행하지 않는 프레임에 지역
    // 공간을 바꾸지 않는다).
    if (!cloth_solver::ValidComponentToWorld(frame) ||
        (delta > 0.0f && !cloth_solver::ValidSolverSpace(frame))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 11.7.1절: 외부 목록 검사는 모든 Step에서 한다.
    if (frame.externalCollisions != nullptr &&
        !cloth_solver::ValidExternalCollisions(*frame.externalCollisions)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!state_) {
        return Result<void>::Success();
    }

    ClothSolverState& state = *state_;
    // CXD24: 배율은 solver 수명 동안 상수다(UE도 같다). 원점은 진행 Step이 옮긴다(10.2.2절).
    if (delta > 0.0f && state.cloths.Size() != 0 && frame.solverScale != state.solverScale) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 활성 천만 skin하므로 활성 천의 본만 본다(9.2.8절). 기준 공간은 모든 천에서 잡는다(9.8.3절).
    for (const ClothSolverCloth& cloth : state.cloths) {
        if (!cloth_solver::ValidReferenceBone(cloth.data, frame)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (cloth.activeLod == ClothNoLod) {
            continue;
        }

        if (auto bones = ValidateClothBoneMatrices(cloth.data, frame); !bones) {
            return bones;
        }

        // 11.3.3절: 충돌 형상이 읽는 본 transform도 IsValid여야 한다.
        if (!cloth_solver::ValidCollisionBones(cloth, frame)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 9.8.3절 Update 자리: delta > 0이거나 어느 천이든 LOD가 바뀐 Step이다(UE Update(0)도 모든 천을
    // 갱신한다). 그 밖의 Step은 상태를 바꾸지 않는다(UE Simulate_AnyThread 조기 반환).
    bool updateSite = delta > 0.0f;
    for (const ClothSolverCloth& cloth : state.cloths) {
        updateSite = updateSite || cloth.activeLod != cloth.steppedLod;
    }

    // 11.7.2절: Update 자리마다 외부 목록을 다시 넣는다(실패하면 상태를 바꾸기 전에 끝난다).
    if (updateSite) {
        if (auto prepared = PrepareClothExternalCollisions(state, frame); !prepared) {
            return prepared;
        }
    }

    state.lastIterationCount = 0;
    state.lastSubstepCount = 0;
    if (!updateSite) {
        return Result<void>::Success();
    }

    // 10.2.2절: 진행 Step은 delta를 smoothing하고 reset·teleport·원점·관성 비율을 정한다. LOD가
    // 바뀐 delta 0 Step(UE Update(0))은 원점·관성 비율·천 표지를 그대로 두고 delta 0으로 갱신한다.
    float solverDelta = 0.0f;
    if (delta > 0.0f) {
        const float previous = state.deltaTime;
        solverDelta = frame.timeStepSmoothing
                          ? previous + (delta - previous) * ClothTimeStepSmoothingRate
                          : delta;
        const bool needsReset =
            frame.teleportMode >= ClothTeleportMode::TeleportAndReset || !state.simulated;
        const bool needsTeleport = frame.teleportMode > ClothTeleportMode::None;
        state.solverOrigin = frame.solverOrigin;
        state.componentRotation = frame.componentToWorld.rotation;
        // 12.2.1절: solver 바람(UE SetWindVelocity — × WorldScale, float)·적응 값·끔 표지다.
        state.windVelocity = frame.windVelocity * cloth_solver::ClothWorldScale;
        state.windAdaptation = frame.windAdaptation;
        state.pointBasedWindDisablesAerodynamics = frame.pointBasedWindDisablesAerodynamics;
        state.triangleIntersectionMaxDelta = frame.triangleIntersectionMaxDelta;
        if (needsReset) {
            state.oldSolverOrigin = frame.solverOrigin;
        }

        state.velocityScale = needsReset ? 1.0
                                         : static_cast<double>(frame.velocityScale) *
                                               static_cast<double>(solverDelta) /
                                               static_cast<double>(delta);
        for (ClothSolverCloth& cloth : state.cloths) {
            cloth.needsReset = cloth.needsReset || needsReset;
            cloth.needsTeleport = cloth.needsTeleport || needsTeleport;
        }
    }

    state.deltaTime = solverDelta;

    // 지난 skin 값을 보관한다(UE는 solver 배열 전체를 맞바꾼다 — 9.2.5절 1).
    SwapClothArrays(state.oldAnimPositions, state.animPositions);
    SwapClothArrays(state.oldAnimNormals, state.animNormals);

    const Transform3f componentToSolver = cloth_solver::ComponentToSolver(
        frame.componentToWorld, state.solverOrigin, state.solverScale);
    for (ClothSolverCloth& cloth : state.cloths) {
        cloth_solver::UpdateClothScales(cloth, frame, delta > 0.0f);
        const Transform3d oldReference = cloth.referenceSpace;
        cloth_solver::CaptureReferenceSpace(cloth, frame);

        // 10.2.3절 2의 3: 활성·진행 LOD가 둘 다 없으면 천 표지를 지우지 않는다(UE 조기 반환).
        if (cloth.activeLod == ClothNoLod) {
            if (cloth.steppedLod != ClothNoLod) {
                cloth.steppedLod = ClothNoLod;
                cloth.needsReset = false;
                cloth.needsTeleport = false;
            }

            continue;
        }

        // 11.3.2절: 충돌 변환은 기준 공간을 잡은 뒤·skin 앞이다(UE collider Update). 없음 LOD 천은
        // 건너뛴다(다시 켜는 Step은 늘 reset이라 덮는다).
        cloth_solver::UpdateCollisionTransforms(cloth, frame, componentToSolver);
        // 11.7.4절 1–3: 외부 충돌 입자(바뀌면 다시 채우고 시작 pose)다.
        cloth_solver::UpdateExternalCollisions(cloth, state.externalShapes, frame,
                                               componentToSolver);
        const usize lodIndex = static_cast<usize>(cloth.activeLod);
        const ClothSolverLod& lod = cloth.lods[lodIndex];
        cloth_solver::SkinLod(cloth.data, cloth.data.lods[lodIndex].simMesh, frame,
                              componentToSolver,
                              Span<Vec3>(state.animPositions.Data() + lod.offset, lod.count),
                              Span<Vec3>(state.animNormals.Data() + lod.offset, lod.count));
        // 10.5절: LOD가 바뀌면 진행한 LOD에서 얹고(UE WrapDeformLOD), 얹을 수 없으면(없음 → M,
        // 두 단계 이상, 전환 자료 없음) 천 reset이다. 얹은 뒤에도 문맥 reset이면 시작 pose가
        // 이긴다.
        if (cloth.activeLod != cloth.steppedLod &&
            !cloth_solver::WrapClothLod(state, cloth, cloth.steppedLod, cloth.activeLod)) {
            cloth.needsReset = true;
        }

        cloth.steppedLod = cloth.activeLod;

        // 10.2.3절 2의 6: reset·teleport·설정 갈래다. reset·teleport는 UE 기본 공간(기준 본)이다.
        cloth_solver::ClothReferenceMotion motion;
        Transform3d previousReference = oldReference;
        if (cloth.needsReset) {
            previousReference = cloth.referenceSpace;
            motion.linearScale = Vec3(1.0f, 1.0f, 1.0f);
            motion.angularScale = 1.0f;
            cloth.appliedLinearVelocity = Vec3d(0.0, 0.0, 0.0);
            cloth.appliedAngularVelocity = Vec3d(0.0, 0.0, 0.0);
            cloth_solver::ResetStartPose(state, lod);
            cloth_solver::ResetCollisionStartPose(cloth);
        } else if (cloth.needsTeleport) {
            cloth.appliedLinearVelocity = Vec3d(0.0, 0.0, 0.0);
            cloth.appliedAngularVelocity = Vec3d(0.0, 0.0, 0.0);
        } else {
            // 13.6.1절: 공간·가상 힘 모델은 interactor가 바꾸지 않아 사본에서도 데이터 값이다.
            const ClothConfig& config = cloth.config;
            motion.space = config.velocityScaleSpace;
            motion.linearScale = config.linearVelocityScale;
            motion.angularScale = config.angularVelocityScale;
            cloth_solver::SetReferenceClamps(config, frame, motion);
            motion.fictitiousModel = config.fictitiousForcesModel;
            motion.fictitiousAngularScale = config.fictitiousAngularScale;
        }

        cloth_solver::SetReferenceVelocityScale(state, cloth, previousReference, motion);
        if (cloth.needsReset || cloth.needsTeleport) {
            cloth.appliedLinearVelocity = Vec3d(0.0, 0.0, 0.0);
            cloth.appliedAngularVelocity = Vec3d(0.0, 0.0, 0.0);
        }

        cloth.gravity = cloth_solver::ClothGravity(cloth.config, frame);
        cloth.needsReset = false;
        cloth.needsTeleport = false;
    }

    // 10.2.5절: 그룹 변환·원점 이동을 입자와 지난 skin에 건다(delta 0 Update 자리도 — UE
    // Update(0)).
    cloth_solver::ApplyPreSimulationTransforms(state, frame.maxRelativeVelocity);

    // 12.3.6절(CXD26)·12.5.12절(CXD29): 자기 충돌 구 쌍 목록이나 엉킴 풀기 교차 수 버퍼를 늘리지
    // 못한 substep이 있으면 Step을 끝까지 마친 뒤 OutOfMemory다.
    bool allocationFailure = false;
    if (solverDelta > 0.0f && state.cloths.Size() != 0) {
        // 반복·substep 수는 solver 실행 중 반복 설정이다(13.6.2절 — 첫 천의 공유 설정에서 시작).
        // delta는 smoothing 값이다.
        const ClothSharedConfig& shared = state.sharedConfig;
        const uint32 substepCount = cloth_solver::SubstepCount(shared);
        const uint32 iterationCount =
            cloth_solver::IterationCount(shared, solverDelta, frame.timeDependentIterations);
        const float substepDelta = solverDelta / static_cast<float>(substepCount);
        for (uint32 substep = 0; substep < substepCount; ++substep) {
            float alpha = static_cast<float>(substep + 1) / static_cast<float>(substepCount);
            alpha = alpha < 0.0f ? 0.0f : (alpha < 1.0f ? alpha : 1.0f);
            // 11.3.6절: 충돌 보간 비율은 float 누적 시간이다(UE MTime += Dt 뒤 (MTime − Time) / Δ).
            state.evolutionTime += substepDelta;
            const float collisionAlpha = (state.evolutionTime - state.time) / solverDelta;
            for (ClothSolverCloth& cloth : state.cloths) {
                if (cloth.activeLod == ClothNoLod) {
                    continue;
                }

                cloth_solver::UpdateCollisionKinematics(cloth, collisionAlpha, substepDelta);
                ClothSolverLod& lod = cloth.lods[static_cast<usize>(cloth.activeLod)];
                cloth_solver::InterpolateAnimation(state, lod, alpha);
                if (auto advanced = cloth_solver::AdvanceOneTimeStep(state, cloth, lod,
                                                                     substepDelta, iterationCount);
                    !advanced) {
                    allocationFailure = true;
                }
            }
        }

        state.time = state.evolutionTime;
        state.lastIterationCount = iterationCount;
        state.lastSubstepCount = substepCount;
    }

    for (const ClothSolverCloth& cloth : state.cloths) {
        if (cloth.activeLod != ClothNoLod) {
            cloth_solver::ComputeLodNormals(state, cloth.lods[static_cast<usize>(cloth.activeLod)]);
        }
    }

    // UE Solver::Update 끝(OldLocalSpaceLocation = LocalSpaceLocation — :2290)과 첫 진행 표시다.
    state.oldSolverOrigin = state.solverOrigin;
    if (delta > 0.0f) {
        state.simulated = true;
    }

    if (allocationFailure) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

uint32 ClothSolver::ClothCount() const noexcept {
    return state_ ? static_cast<uint32>(state_->cloths.Size()) : 0;
}

int32 ClothSolver::ActiveLod(uint32 cloth) const noexcept {
    if (!state_ || cloth >= state_->cloths.Size()) {
        return ClothNoLod;
    }

    return state_->cloths[cloth].activeLod;
}

BoxSphereBounds<double> ClothSolver::CalculateBounds() const noexcept {
    BoxSphereBounds<double> bounds;
    if (!state_) {
        return bounds;
    }

    const ClothSolverState& state = *state_;
    bounds.origin = state.solverOrigin;
    const float largest = NumericLimits<float>::Max();
    Vec3 low(largest, largest, largest);
    Vec3 high(-largest, -largest, -largest);
    bool any = false;
    // UE GrowToInclude: Min(a, b) = a ≤ b ? a : b, Max(a, b) = a ≥ b ? a : b.
    const auto lower = [](float a, float b) noexcept { return a <= b ? a : b; };
    const auto higher = [](float a, float b) noexcept { return a >= b ? a : b; };
    for (const ClothSolverCloth& cloth : state.cloths) {
        if (cloth.steppedLod == ClothNoLod) {
            continue;
        }

        const ClothSolverLod& lod = cloth.lods[static_cast<usize>(cloth.steppedLod)];
        for (usize index = lod.offset; index < lod.offset + lod.count; ++index) {
            const Vec3& x = state.x[index];
            low = Vec3(lower(low.x, x.x), lower(low.y, x.y), lower(low.z, x.z));
            high = Vec3(higher(high.x, x.x), higher(high.y, x.y), higher(high.z, x.z));
            any = true;
        }
    }

    if (!any) {
        return bounds;
    }

    // Chaos TAABB::Center·Extents(float)다.
    const Vec3 size = high - low;
    const Vec3 center = size * 0.5f + low;
    float squaredRadius = 0.0f;
    for (const ClothSolverCloth& cloth : state.cloths) {
        if (cloth.steppedLod == ClothNoLod) {
            continue;
        }

        const ClothSolverLod& lod = cloth.lods[static_cast<usize>(cloth.steppedLod)];
        for (usize index = lod.offset; index < lod.offset + lod.count; ++index) {
            const Vec3 offset = state.x[index] - center;
            const float lengthSquared =
                offset.x * offset.x + offset.y * offset.y + offset.z * offset.z;
            squaredRadius = higher(squaredRadius, lengthSquared);
        }
    }

    // UE FBoxSphereBounds(L + s × c, s × FVector(크기 × 0.5f), s × √r²): float 벡터 × double 배율은
    // double로 곱해 float로 좁힌다(UE TVector<float>::operator*).
    const double scale = state.solverScale;
    const Vec3 scaledCenter(static_cast<float>(static_cast<double>(center.x) * scale),
                            static_cast<float>(static_cast<double>(center.y) * scale),
                            static_cast<float>(static_cast<double>(center.z) * scale));
    bounds.origin = state.solverOrigin + Vec3d(static_cast<double>(scaledCenter.x),
                                               static_cast<double>(scaledCenter.y),
                                               static_cast<double>(scaledCenter.z));
    const Vec3 half = size * 0.5f;
    bounds.boxExtent =
        Vec3d(static_cast<double>(half.x) * scale, static_cast<double>(half.y) * scale,
              static_cast<double>(half.z) * scale);
    bounds.sphereRadius = static_cast<double>(math::Sqrt(squaredRadius)) * scale;
    return bounds;
}

Span<const Vec3> ClothSolver::Positions(uint32 cloth) const noexcept {
    const int32 lodIndex = ActiveLod(cloth);
    if (lodIndex == ClothNoLod) {
        return {};
    }

    const ClothSolverLod& lod = state_->cloths[cloth].lods[static_cast<usize>(lodIndex)];
    return Span<const Vec3>(state_->x.Data() + lod.offset, lod.count);
}

Span<const Vec3> ClothSolver::Normals(uint32 cloth) const noexcept {
    const int32 lodIndex = ActiveLod(cloth);
    if (lodIndex == ClothNoLod) {
        return {};
    }

    const ClothSolverLod& lod = state_->cloths[cloth].lods[static_cast<usize>(lodIndex)];
    return Span<const Vec3>(state_->normals.Data() + lod.offset, lod.count);
}

Span<const float> ClothSolver::Masses(uint32 cloth) const noexcept {
    const int32 lodIndex = ActiveLod(cloth);
    if (lodIndex == ClothNoLod) {
        return {};
    }

    const ClothSolverLod& lod = state_->cloths[cloth].lods[static_cast<usize>(lodIndex)];
    return Span<const float>(state_->m.Data() + lod.offset, lod.count);
}

Span<const float> ClothSolver::InverseMasses(uint32 cloth) const noexcept {
    const int32 lodIndex = ActiveLod(cloth);
    if (lodIndex == ClothNoLod) {
        return {};
    }

    const ClothSolverLod& lod = state_->cloths[cloth].lods[static_cast<usize>(lodIndex)];
    return Span<const float>(state_->invM.Data() + lod.offset, lod.count);
}

uint32 ClothSolver::LastIterationCount() const noexcept {
    return state_ ? state_->lastIterationCount : 0;
}

uint32 ClothSolver::LastSubstepCount() const noexcept {
    return state_ ? state_->lastSubstepCount : 0;
}

float ClothSolver::LastDeltaTime() const noexcept {
    return state_ ? state_->deltaTime : ClothInitialDeltaTime;
}

} // namespace rocks
