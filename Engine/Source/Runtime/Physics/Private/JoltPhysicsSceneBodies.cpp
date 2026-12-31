// Jolt 장면의 body다(Docs/Design/PhysicsModule 2장·7.1.1절): 준비·만들기·지우기, 위치·운동 종류·
// 자유도·충돌 설정, 운동 상태 읽기.
#include "JoltPhysicsScene.h"
#include "JoltConversions.h"
#include "JoltPhysicsSceneSupport.h"
#include "PhysicsLog.h"

#include <Core/Math/MathUtility.h>

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
// clang-format on

namespace rocks::physics {

namespace {

// 잠든 body 목록 용량 배수다: 한 step 사이에 칸 하나에서 지운 body와 새 body가 함께 잠들 수 있다.
constexpr usize DeactivationSlotsPerBody = 2;

// 원소 가운데 처음 deformable 원소의 삼각형 원천이다(없으면 null — 9.9.1절 PH9e2b1).
// Dynamic body의 ComplexAsSimple 쓰임이다(운동 규칙 원소 — 7.1.29절 PH6d1b): 없음, 단순 형상이
// 대신 시뮬레이션, 단순 형상이 없어 시뮬레이션 충돌 없음.
enum class ComplexAsSimpleUse : uint8 {
    None,
    SimpleShapes,
    NoSimulatedCollision,
};

ComplexAsSimpleUse ComplexAsSimpleUseOf(Span<const BodyShapeElement> elements) noexcept {
    usize ruled = 0;
    usize dynamicOnly = 0;
    for (const BodyShapeElement& element : elements) {
        ruled += element.motionRule != BodyElementMotionRule::None ? 1 : 0;
        dynamicOnly += element.motionRule == BodyElementMotionRule::DynamicOnly ? 1 : 0;
    }

    if (ruled == 0) {
        return ComplexAsSimpleUse::None;
    }

    return dynamicOnly == 0 ? ComplexAsSimpleUse::NoSimulatedCollision
                            : ComplexAsSimpleUse::SimpleShapes;
}

} // namespace

JoltPhysicsScene::PreparedBody::~PreparedBody() {
    // 형상 참조를 먼저 놓아야 쓰지 않는 공유 항목이 지워진다(7.1.30절).
    bodyMass.shape = nullptr;
    shape.inner = nullptr;
    ReleaseElementShapes(cache, elementShapes);
}

Result<void> JoltPhysicsScene::PrepareBody(const BodyCreateDesc& desc, PreparedBody& prepared,
                                           CreateWarnings& warnings) noexcept {
    if (!desc.worldTransform.IsValid() || desc.bodyIndex < NoBodyIndex) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BodyMassValues mass = MassValuesOf(desc.settings);
    if (!AreMassValuesValid(mass)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 재질 값은 Jolt 마찰·반발·밀도·질량에 바로 들어간다(7.1.31절 — 계약 위반은 크게 알린다).
    if (!IsValidBodyMaterial(desc.material)) {
        if (!warnings.material) {
            warnings.material = true;
            Log::Warning(LogPhysics,
                         "Physics body was not created: its physical material values are out of "
                         "range ({Code})",
                         DiagInvalidBodyMaterial);
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 형상과 칸에 둘 원소 값·부분 표·잎 형상을 먼저 만든다(Jolt body를 만든 뒤 할당이 실패하지
    // 않게). 부분은 루트 자신 하나다(7.1.22절).
    if (auto reserved = prepared.geometry.TryReserve(desc.geometry.Size()); !reserved) {
        return reserved;
    }

    for (const BodyShapeElement& element : desc.geometry) {
        (void)prepared.geometry.TryPushBack(element);
    }

    BodyPart root;
    root.component = desc.component;
    root.actor = desc.actor;
    root.bodyIndex = desc.bodyIndex;
    root.boneName = desc.boneName;
    root.multiBodyOverlap = desc.multiBodyOverlap;
    root.count = desc.geometry.Size();
    root.mass = mass;
    root.collisionEnabled = desc.collision.collisionEnabled;
    root.objectType = desc.collision.objectType;
    root.notifyContacts = desc.settings != nullptr && desc.settings->notifyRigidBodyCollision;
    root.material = desc.material;
    auto triangleMaterials = MakeTriangleMaterials(desc.triangleMaterials);
    if (!triangleMaterials) {
        if (triangleMaterials.Error() == ErrorCode::InvalidArgument && !warnings.triangleMaterial) {
            warnings.triangleMaterial = true;
            Log::Warning(LogPhysics,
                         "Physics body was not created: its triangle physical material values are "
                         "out of range ({Code})",
                         DiagInvalidBodyMaterial);
        }

        return Result<void>::Failure(triangleMaterials.Error());
    }

    root.triangleMaterials = Move(triangleMaterials.Value());
    auto triangleMasks = MakeTriangleMasks(desc.triangleMasks);
    if (!triangleMasks) {
        return Result<void>::Failure(triangleMasks.Error());
    }

    root.triangleMasks = Move(triangleMasks.Value());
    WarnCookedTrianglesWithoutSlots(desc.geometry, root.triangleMaterials);
    if (auto pushed = prepared.parts.TryPushBack(root); !pushed) {
        return pushed;
    }

    // 처음 만들기다(deformable 원소는 이때만 Warning — 9.9.1절 PH9e2b1). 묶음 안에서 바로 앞
    // deformable desc와 같은 소스면 같은 Warning이므로 조용히 만든다(13.2.2절 — 다른 소스·
    // deformable 아닌 desc는 그대로 알린다).
    const SharedPtr<TriangleMeshData> deformable = FirstDeformableSource(desc.geometry);
    BodyShapeOptions initial = shapeOptions_;
    initial.initialBuild = !deformable || deformable.Get() != warnings.deformableSource;
    auto shape = MakeBodyShape(desc.geometry, prepared.parts.View(), desc.worldTransform.scale,
                               initial, desc.motion, &prepared.elementShapes, &sharedShapes_);
    if (deformable) {
        warnings.deformableSource = deformable.Get();
    }

    if (!shape) {
        return Result<void>::Failure(shape.Error());
    }

    prepared.shape = shape.Value();
    prepared.bodyMass = ComputeBodyMass(prepared.shape.inner, prepared.elementShapes.View(),
                                        prepared.parts.View(), desc.worldTransform.scale);
    prepared.mass = mass;
    prepared.dof = ResolveDofLock(desc.settings, defaultDegreesOfFreedom_);
    auto responseSet = responseSets_.Acquire(desc.collision.responses);
    if (!responseSet) {
        if (responseSet.Error() == ErrorCode::CapacityExceeded && !warnings.responseSet) {
            warnings.responseSet = true;
            Log::Warning(LogPhysics,
                         "Physics scene ran out of collision response sets; the body was not "
                         "created ({Code})",
                         DiagResponseSetCapacity);
        }

        return Result<void>::Failure(responseSet.Error());
    }

    prepared.responseSet = responseSet.Value();
    prepared.hasResponseSet = true;
    return Result<void>::Success();
}

JPH::BodyCreationSettings JoltPhysicsScene::MakeBodyCreationSettings(const BodyCreateDesc& desc,
                                                                     const PreparedBody& prepared,
                                                                     uint32 index) const noexcept {
    JPH::BodyCreationSettings settings(
        prepared.bodyMass.shape, ToJoltPosition(desc.worldTransform.translation),
        ToJoltRotation(desc.worldTransform.rotation), ToJoltMotion(desc.motion),
        ObjectLayerFor(desc.collision, desc.motion, prepared.responseSet));
    // body 값(PH2b 몫 — 7.1.3절). Jolt 기본 감쇠 0.05에 맡기지 않는다. settings가 없으면
    // BodySettings 기본값(중력 켬, 선형 감쇠 DefaultLinearDamping, 각감쇠 0)이다.
    settings.mGravityFactor =
        desc.settings == nullptr || desc.settings->enableGravity ? 1.0f : 0.0f;
    settings.mLinearDamping =
        desc.settings != nullptr ? desc.settings->linearDamping : DefaultLinearDamping;
    settings.mAngularDamping = desc.settings != nullptr ? desc.settings->angularDamping : 0.0f;

    // CCD(6.5절 — UE bUseCCD).
    if (desc.settings != nullptr && desc.settings->continuousCollision) {
        settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
    }

    // 질량·관성은 UE 규칙으로 계산해 넣는다(7.1.15절 — Jolt 형상 기본 계산 대신).
    settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
    settings.mMassPropertiesOverride = prepared.bodyMass.properties;
    // 루트 재질 값이다(접촉 결합은 listener가 부분 재질로 다시 계산한다 — 7.1.31절 PH7a1).
    settings.mFriction = static_cast<float>(desc.material.friction);
    settings.mRestitution = static_cast<float>(desc.material.restitution);
    // 속도 상한·solver·그 밖(6.5절 표).
    settings.mMaxAngularVelocity = maxAngularVelocityRadians_;
    if (desc.settings != nullptr && desc.settings->overrideMaxAngularVelocity) {
        settings.mMaxAngularVelocity = static_cast<float>(
            static_cast<double>(desc.settings->maxAngularVelocity) * RadiansPerDegree);
    }

    settings.mMaxLinearVelocity = maxLinearVelocityMeters_;
    if (desc.settings != nullptr) {
        if (desc.settings->overrideSolverIterations) {
            settings.mNumPositionStepsOverride = desc.settings->positionIterations;
            settings.mNumVelocityStepsOverride = desc.settings->velocityIterations;
        }

        settings.mApplyGyroscopicForce = desc.settings->gyroscopicTorque;
        settings.mEnhancedInternalEdgeRemoval = desc.settings->smoothEdgeCollisions;
    }

    // 자유도 잠금(7.1.16절 — Dynamic만, 모두 잠긴 조합은 잠그지 않는다).
    if (desc.motion == BodyMotion::Dynamic) {
        settings.mAllowedDOFs = prepared.dof.allowed;
    }

    // gyroscopic 힘은 회전 축을 잠그면 끈다(Jolt ApplyGyroscopicForceInternal이 각속도를 축
    // 마스크로 거르지 않아 잠긴 축으로 샌다 — 7.1.16절 한계).
    if (prepared.dof.LocksRotation()) {
        settings.mApplyGyroscopicForce = false;
    }

    settings.mUserData = PackUserData(index, slots_[index].generation);
    // 원소 충돌 켬이 섞이면 manifold reduction을 끈다(원소별 probe — 7.1.21절).
    settings.mUseManifoldReduction = !prepared.shape.mixedCollision;
    return settings;
}

void JoltPhysicsScene::FillCreatedSlot(uint32 index, const BodyCreateDesc& desc,
                                       PreparedBody& prepared, JPH::BodyID created,
                                       JPH::ObjectLayer layer, CreateWarnings& warnings) noexcept {
    BodySlot& slot = slots_[index];
    slot.body = created;
    slot.component = desc.component;
    slot.actor = desc.actor;
    slot.motion = desc.motion;
    slot.live = true;
    slot.responseSet = prepared.responseSet;
    prepared.hasResponseSet = false;
    slot.geometry = Move(prepared.geometry);
    slot.deformableOrigin = FirstDeformableSource(slot.geometry.View());
    slot.elementShapes = Move(prepared.elementShapes);
    slot.parts = Move(prepared.parts);
    slot.parts[0].responseSet = slot.responseSet;
    if (slot.motion == BodyMotion::Dynamic) {
        warnings.cylinder = warnings.cylinder || WarnSimulatedCylinder(slot);
        warnings.triangleMesh = warnings.triangleMesh || WarnSimulatedTriangleMesh(slot);
        bool& complexWarned =
            ComplexAsSimpleUseOf(slot.geometry.View()) == ComplexAsSimpleUse::NoSimulatedCollision
                ? warnings.complexAsSimpleNoCollision
                : warnings.complexAsSimpleShapes;
        complexWarned = complexWarned || WarnComplexAsSimpleDynamic(slot);
    }

    slot.parts[0].layer = layer;
    slot.inner = prepared.shape.inner;
    slot.massShift = prepared.bodyMass.shift;
    slot.scale = desc.worldTransform.scale;
    slot.updateMassOnShapeChange =
        desc.settings == nullptr || desc.settings->updateMassWhenScaleChanges;
    slot.mass = prepared.mass;
    slot.massProperties = prepared.bodyMass.properties;
    slot.dof = prepared.dof;
    slot.dofConstraint = nullptr;
    if (desc.motion == BodyMotion::Dynamic) {
        ApplyDegreesOfFreedom(slot);
    }

    slot.pendingResult = false;
    slot.notifyContacts = desc.settings != nullptr && desc.settings->notifyRigidBodyCollision;
    slot.stepStartStamp = 0;
    if (slot.notifyContacts) {
        ++notifyBodies_;
    }

    // queuedTarget은 그대로 둔다: 지운 body의 항목이 목록에 남았을 수 있고(다음 step이 버린다), 그
    // 표지를 지우면 같은 칸 번호가 목록에 두 번 들어간다.
    slot.hasTarget = false;
    slot.movedLastStep = false;
}

Result<PhysicsBodyHandle> JoltPhysicsScene::CreateBody(const BodyCreateDesc& desc) noexcept {
    PhysicsBodyHandle handle;
    if (auto created =
            CreateBodies(Span<const BodyCreateDesc>(&desc, 1), Span<PhysicsBodyHandle>(&handle, 1));
        !created) {
        return Result<PhysicsBodyHandle>::Failure(created.Error());
    }

    return Result<PhysicsBodyHandle>::Success(handle);
}

Result<void> JoltPhysicsScene::CreateBodies(Span<const BodyCreateDesc> descs,
                                            Span<PhysicsBodyHandle> out) noexcept {
    AssertNotStepping();
    if (out.Size() != descs.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize count = descs.Size();
    if (count == 0) {
        return Result<void>::Success();
    }

    // 1. 준비: desc마다 검사·형상·질량·응답 묶음(칸은 그대로). 모든 desc를 먼저 보므로 값 오류가
    //    용량 오류보다 먼저다(13.2.2절). 끝나면(실패 포함) 마련한 것을 받은 차례의 거꾸로 놓는다 —
    //    응답 묶음 빈 칸(LIFO)·공유 형상 순서가 호출 전과 같게. 칸으로 옮긴 것은 마커가 꺼져 있어
    //    무동작이다(형상은 PreparedBody 소멸).
    Allocator& allocator = slots_.GetAllocator();
    Array<PreparedBody>& prepared = createPrepared_;
    struct PreparedReleaser {
        ResponseSetTable& sets;
        Array<PreparedBody>& bodies;

        ~PreparedReleaser() {
            for (usize index = bodies.Size(); index > 0; --index) {
                PreparedBody& body = bodies[index - 1];
                if (body.hasResponseSet) {
                    sets.Release(body.responseSet);
                    body.hasResponseSet = false;
                }
            }

            while (!bodies.IsEmpty()) {
                (void)bodies.TryPopBack();
            }
        }
    };

    const PreparedReleaser releaser{responseSets_, prepared};
    if (auto reserved = prepared.TryReserve(count); !reserved) {
        return reserved;
    }

    CreateWarnings warnings;
    for (usize index = 0; index < count; ++index) {
        // 용량을 앞에서 잡았다.
        (void)prepared.TryEmplaceBack(allocator, sharedShapes_);
        if (auto ready = PrepareBody(descs[index], prepared[index], warnings); !ready) {
            return ready;
        }
    }

    // 장면 body 용량(Jolt body 상한)과 칸·빈 칸 목록·활성 기록·임시 목록 용량을 모두 먼저 잡는다
    // (넣기 단계가 실패하지 않게).
    if (static_cast<uint64>(system_.GetNumBodies()) + count > system_.GetMaxBodies()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const usize oldSlots = slots_.Size();
    const usize reused = freeSlots_.Size() < count ? freeSlots_.Size() : count;
    const usize slotCount = oldSlots + (count - reused);
    CreateScratch& scratch = createScratch_;
    scratch.Clear();
    if (!scratch.indices.TryReserve(count) || !scratch.ids.TryReserve(count) ||
        !scratch.layers.TryReserve(count) || !scratch.awake.TryReserve(count) ||
        !scratch.awakeOrder.TryReserve(count) || !scratch.asleep.TryReserve(count) ||
        !freeSlots_.TryReserve(slotCount) || !slots_.TryReserve(slotCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto reserved = activations_.Reserve(slotCount * DeactivationSlotsPerBody); !reserved) {
        return reserved;
    }

    // 2. 넣기: 칸을 CreateBody 차례대로 받고(빈 칸은 목록 끝부터) Jolt body를 만든다(아직 넣지
    //    않음). Jolt가 거부하면(앞에서 본 용량이라 오지 않아야 한다 — 시험할 길이 없다) 만든 body와
    //    칸을 받은 차례의 거꾸로 되돌린다(Jolt 빈 ID 목록·장면 빈 칸 목록 순서가 호출 전과 같게).
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    for (usize index = 0; index < count; ++index) {
        uint32 slotIndex = 0;
        if (!freeSlots_.IsEmpty()) {
            slotIndex = freeSlots_.TryPopBack().Value();
        } else {
            (void)slots_.TryPushBack(BodySlot(allocator));
            slotIndex = static_cast<uint32>(slots_.Size() - 1);
        }

        (void)scratch.indices.TryPushBack(slotIndex);
        const JPH::BodyCreationSettings settings =
            MakeBodyCreationSettings(descs[index], prepared[index], slotIndex);
        JPH::Body* body = bodies.CreateBody(settings);
        if (body == nullptr) {
            for (usize made = scratch.ids.Size(); made > 0; --made) {
                bodies.DestroyBody(scratch.ids[made - 1]);
            }

            for (usize taken = scratch.indices.Size(); taken > 0; --taken) {
                if (scratch.indices[taken - 1] >= oldSlots) {
                    (void)slots_.TryPopBack();
                } else {
                    (void)freeSlots_.TryPushBack(scratch.indices[taken - 1]);
                }
            }

            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        const JPH::BodyID id = body->GetID();
        (void)scratch.ids.TryPushBack(id);
        (void)scratch.layers.TryPushBack(settings.mObjectLayer);
        const BodyCreateDesc& desc = descs[index];
        if (desc.motion == BodyMotion::Dynamic && desc.startAwake) {
            (void)scratch.awake.TryPushBack(id);
            (void)scratch.awakeOrder.TryPushBack(id);
        } else {
            (void)scratch.asleep.TryPushBack(id);
        }
    }

    // broadphase에 묶어 넣는다. AddBodiesPrepare가 배열 순서를 바꾸므로 깨움 방식별 목록을 넘기고,
    // 깨우기는 넣은 뒤 desc 차례 사본으로 따로 한다(Finalize의 깨우기는 섞인 차례라 활성 목록
    // 순서가 차례 CreateBody와 달라진다). 생성의 활성은 깨움 이벤트가 아니다(UE 생성 상태 —
    // 7.1.19절).
    activations_.SetRecordTransitions(false);
    if (!scratch.awake.IsEmpty()) {
        const int awakeCount = static_cast<int>(scratch.awake.Size());
        const JPH::BodyInterface::AddState state =
            bodies.AddBodiesPrepare(scratch.awake.Data(), awakeCount);
        bodies.AddBodiesFinalize(scratch.awake.Data(), awakeCount, state,
                                 JPH::EActivation::DontActivate);
        bodies.ActivateBodies(scratch.awakeOrder.Data(), awakeCount);
    }

    if (!scratch.asleep.IsEmpty()) {
        const int asleepCount = static_cast<int>(scratch.asleep.Size());
        const JPH::BodyInterface::AddState state =
            bodies.AddBodiesPrepare(scratch.asleep.Data(), asleepCount);
        bodies.AddBodiesFinalize(scratch.asleep.Data(), asleepCount, state,
                                 JPH::EActivation::DontActivate);
    }

    activations_.SetRecordTransitions(true);
    for (usize index = 0; index < count; ++index) {
        const uint32 slotIndex = scratch.indices[index];
        FillCreatedSlot(slotIndex, descs[index], prepared[index], scratch.ids[index],
                        scratch.layers[index], warnings);
        out[index] = PhysicsBodyHandle{slotIndex, slots_[slotIndex].generation};
    }

    return Result<void>::Success();
}

Result<void> JoltPhysicsScene::SetBodyIndex(PhysicsBodyHandle body, int32 index) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 루트 부분만 바꾼다(weld 부분은 늘 NoBodyIndex — 9.4절).
    BodyPart& root = slots_[body.index].parts[0];
    if (root.bodyIndex == NoBodyIndex || index < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    root.bodyIndex = index;
    return Result<void>::Success();
}

Result<int32> JoltPhysicsScene::BodyIndex(PhysicsBodyHandle body) const noexcept {
    const BodySlot* slot = FindSlot(body);
    if (slot == nullptr) {
        return Result<int32>::Failure(ErrorCode::StaleHandle);
    }

    return Result<int32>::Success(slot->parts[0].bodyIndex);
}

void JoltPhysicsScene::DestroyBody(PhysicsBodyHandle body) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return;
    }

    BodySlot& slot = slots_[body.index];
    // 구속을 body보다 먼저 뗀다(구속이 body를 가리킨다).
    DetachDofConstraint(slot);
    DetachBodyConstraints(body.index);
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    // 삭제의 비활성은 잠듦 이벤트가 아니다(세대 검사로 버려질 기록이 용량을 쓰지 않게 끈다).
    activations_.SetRecordTransitions(false);
    bodies.RemoveBody(slot.body);
    activations_.SetRecordTransitions(true);
    bodies.DestroyBody(slot.body);
    responseSets_.Release(slot.responseSet);
    slot.responseSet = 0;
    // weld 부분의 응답 묶음을 놓는다(루트 부분은 칸 것 — 7.1.24절).
    for (usize part = 1; part < slot.parts.Size(); ++part) {
        responseSets_.Release(slot.parts[part].responseSet);
    }

    slot.body = JPH::BodyID();
    slot.component = {};
    slot.actor = {};
    slot.live = false;
    // 끈 body도 지운다(RemoveBody는 broadphase 밖 body에 무동작 — 9.9.5절).
    slot.physicsDisabled = false;
    slot.pendingResult = false;
    if (slot.notifyContacts) {
        --notifyBodies_;
    }

    slot.notifyContacts = false;
    slot.inner = nullptr;
    // body·묶음 형상을 놓은 뒤라 쓰는 body가 없는 공유 항목이 지워진다(7.1.30절).
    ReleaseElementShapes(&sharedShapes_, slot.elementShapes);
    slot.geometry.Clear();
    slot.deformableOrigin = {};
    slot.parts.Clear();
    slot.hasTarget = false;
    slot.movedLastStep = false;
    slot.wakeEvent = WakeTransition::None;
    slot.queuedWakeEvent = false;
    DropPendingImpulse(slot);
    // 세대 0은 "없음"이라 건너뛴다.
    slot.generation = slot.generation + 1 == 0 ? 1 : slot.generation + 1;
    // CreateBody가 칸 수만큼 미리 잡았으므로 실패하지 않는다.
    (void)freeSlots_.TryPushBack(body.index);
}

void JoltPhysicsScene::SetBodyTransform(PhysicsBodyHandle body, const Transform& worldTransform,
                                        TeleportMode mode) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr || !worldTransform.IsValid()) {
        return;
    }

    BodySlot& slot = slots_[body.index];
    // scale이 바뀌면 형상부터 바꾼다(UE UpdateBodyScale — 7.1.5절, 비교는 UE Scale3D.Equals처럼
    // 성분마다 KindaSmallNumber 허용 오차). 실패(할당·Jolt 형상)하면 이전 형상을 두고 알린다.
    const Vec3d scaleChange = worldTransform.scale - slot.scale;
    const double tolerance = math::KindaSmallNumber<double>;
    if (math::Abs(scaleChange.x) > tolerance || math::Abs(scaleChange.y) > tolerance ||
        math::Abs(scaleChange.z) > tolerance) {
        const Span<const BodyShapeElement> rootGeometry(slot.geometry.Data(), slot.parts[0].count);
        if (auto replaced =
                ReplaceShape(slot, rootGeometry, worldTransform.scale, TriangleMeshReport::Quiet);
            !replaced) {
            Log::Warning(LogPhysics,
                         "Physics body #{Slot} kept its previous shape; rebuilding it for the new "
                         "scale failed: {Error} ({Code})",
                         body.index, ErrorCodeName(replaced.Error()), DiagBodyShapeRebuildFailed);
        }
    }

    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    const JPH::RVec3 position = ToJoltPosition(worldTransform.translation);
    const JPH::Quat rotation = ToJoltRotation(worldTransform.rotation);
    if (slot.motion == BodyMotion::Kinematic) {
        // 그 자리에서 옮긴다(질의가 바로 본다). step하는 장면의 물리적 이동은 시작 자세를 기록해
        // 다음 step이 MoveKinematic으로 속도를 준다(3.3절). teleport·step 없는 장면·물리 끈 body는
        // 속도 0(끈 body는 질의·step에 안 나와 순간이동과 같다 — 9.9.5절).
        if (simulates_ && mode == TeleportMode::None && !slot.physicsDisabled) {
            if (!slot.hasTarget) {
                // 목록에 한 번만 넣고, 다음 step에 움직임 목록에 옮길 용량도 함께 잡는다. 용량을
                // 잡지 못하면 넣은 항목을 뺀다(목록과 표지가 어긋나지 않게).
                bool queued = slot.queuedTarget;
                if (!queued && kinematicTargets_.TryPushBack(body.index)) {
                    queued =
                        static_cast<bool>(kinematicMoving_.TryReserve(kinematicTargets_.Size()));
                    if (!queued) {
                        (void)kinematicTargets_.TryPopBack();
                    }
                }

                if (!queued) {
                    // 목표를 기록하지 못하면 teleport로 둔다(속도 없이 도착 — 할당 실패 한정).
                    bodies.SetPositionAndRotation(slot.body, position, rotation,
                                                  JPH::EActivation::DontActivate);
                    bodies.SetLinearAndAngularVelocity(slot.body, JPH::Vec3::sZero(),
                                                       JPH::Vec3::sZero());
                    return;
                }

                slot.queuedTarget = true;
                slot.startPosition = bodies.GetPosition(slot.body);
                slot.startRotation = bodies.GetRotation(slot.body);
                slot.hasTarget = true;
            }

            slot.targetPosition = position;
            slot.targetRotation = rotation;
            // 고정 스텝 루프 안(Fixed hook)에서 준 목표는 그 스텝에 닿고, 루프 밖 목표는 남은
            // 스텝에 나눈다(3.3절 PMD34). 마지막에 준 쪽을 따른다.
            slot.targetSplits = !inFixedStepLoop_;
            bodies.SetPositionAndRotation(slot.body, position, rotation,
                                          JPH::EActivation::DontActivate);
            return;
        }

        slot.hasTarget = false;
        bodies.SetPositionAndRotation(slot.body, position, rotation,
                                      JPH::EActivation::DontActivate);
        bodies.SetLinearAndAngularVelocity(slot.body, JPH::Vec3::sZero(), JPH::Vec3::sZero());
        return;
    }

    // Static·Dynamic은 즉시 옮긴다(Dynamic 속도 유지 — 3.3절). 잠든 Dynamic은 깨운다(UE
    // SetGlobalPose가 잠든 입자를 깨운다 — ChaosEngineInterface.cpp:2559, Jolt는 Static이면
    // 무시한다).
    bodies.SetPositionAndRotation(slot.body, position, rotation, JPH::EActivation::Activate);
    // 자유도 구속은 옮긴 자세를 새 기준으로 다시 붙인다(PMD19 — teleport한 값을 유지한다, 축 bit
    // 잠금과 같다).
    if (slot.dofConstraint != nullptr) {
        DetachDofConstraint(slot);
        ApplyDegreesOfFreedom(slot);
    }
}

void JoltPhysicsScene::SetBodyMotion(PhysicsBodyHandle body, BodyMotion motion,
                                     bool wake) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return;
    }

    BodySlot& slot = slots_[body.index];
    // Static이 끼는 전환은 Mobility 변경이라 body를 다시 만든다(2.5절 — Jolt Static body는 운동
    // 속성이 없다).
    if (slot.motion == motion || slot.motion == BodyMotion::Static ||
        motion == BodyMotion::Static) {
        return;
    }

    // 앞선 전이를 옛 운동 종류로 옮긴다(Kinematic이 되면 깨움·잠듦 이벤트가 없다 — 7.1.19절).
    CollectWakeTransitions();
    // 대기 Kinematic 목표·정지 표지는 Kinematic에만 뜻이 있다(목록에 남은 칸은 다음 step이
    // 건너뛴다). 결과 목록 표지는 둔다: Dynamic이던 step의 자세가 아직 컴포넌트에 가지 않았을 수
    // 있다.
    slot.hasTarget = false;
    slot.movedLastStep = false;
    slot.motion = motion;
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    if (motion == BodyMotion::Kinematic) {
        // UE SetIsKinematic은 Kinematic 전환 때 속도를 0으로
        // 둔다(ChaosEngineInterface.cpp:536-541). Jolt Kinematic은 남은 속도로 계속 움직이므로
        // 반드시 지운다.
        bodies.SetMotionType(slot.body, JPH::EMotionType::Kinematic,
                             JPH::EActivation::DontActivate);
        bodies.SetLinearAndAngularVelocity(slot.body, JPH::Vec3::sZero(), JPH::Vec3::sZero());
        // 대기 충격량·프레임 힘을 버린다(Chaos Kinematic은 impulse velocity·힘을 적분하지 않는다 —
        // 7.1.17절). Jolt 누적 힘은 SetMotionType(Kinematic)이 지운다(Body.cpp:62-65). 쌓인 깨움·
        // 잠듦 이벤트도 버린다(Kinematic은 이벤트가 없다 — 7.1.19절).
        DropPendingImpulse(slot);
        slot.wakeEvent = WakeTransition::None;
        // ComplexAsSimple 메시는 다시 메시가 단순 역할이다(7.1.29절 PH6d1b).
        ApplyMotionRoles(slot);

        // Kinematic은 자유도를 막지 않는다(7.1.16절 — Jolt 허용 자유도는 MoveKinematic 속도도
        // 막는다).
        ApplyDegreesOfFreedom(slot);
        return;
    }

    // ComplexAsSimple 메시는 단순 형상이 시뮬레이션한다(7.1.29절 PH6d1b — 깨우기 전에 바꿔 질량도
    // 새 형상 값이다).
    ApplyMotionRoles(slot);
    // 전환의 깨움은 이벤트가 아니고 쌓인 이벤트를 지운다(UE SetInstanceSimulatePhysics →
    // WakeInstance — 7.1.19절).
    (void)WarnSimulatedCylinder(slot);
    (void)WarnSimulatedTriangleMesh(slot);
    (void)WarnComplexAsSimpleDynamic(slot);
    WithoutWakeEvents(slot, wake, [&]() noexcept {
        bodies.SetMotionType(slot.body, JPH::EMotionType::Dynamic,
                             wake ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
    });
    ApplyDegreesOfFreedom(slot);
}

bool JoltPhysicsScene::WarnComplexAsSimpleDynamic(const BodySlot& slot) const noexcept {
    const ComplexAsSimpleUse use = ComplexAsSimpleUseOf(slot.geometry.View());
    if (use == ComplexAsSimpleUse::None) {
        return false;
    }

    const auto index = static_cast<uint64>(&slot - slots_.Data());
    if (use == ComplexAsSimpleUse::NoSimulatedCollision) {
        Log::Warning(LogPhysics,
                     "Physics body #{Slot} simulates with ComplexAsSimple collision but has no "
                     "simple shapes; its triangle mesh does not simulate, so the body has no "
                     "simulated collision",
                     index);
        return true;
    }

    Log::Warning(LogPhysics,
                 "Physics body #{Slot} simulates with ComplexAsSimple collision; its simple shapes "
                 "simulate instead of the triangle mesh",
                 index);
    return true;
}

void JoltPhysicsScene::ApplyMotionRoles(BodySlot& slot) noexcept {
    bool ruled = false;
    for (const BodyShapeElement& element : slot.geometry) {
        ruled = ruled || element.motionRule != BodyElementMotionRule::None;
    }

    if (!ruled) {
        return;
    }

    // weld 부분도 루트 운동으로 다시 만든다(같은 body다).
    Array<BodyShapeElement> values(slots_.GetAllocator());
    Array<BodyPart> parts(slots_.GetAllocator());
    Result<void> applied = CopyParts(slot, IndexNone, nullptr, values, parts);
    if (applied) {
        applied = ApplyShape(slot, Move(values), Move(parts), slot.scale, ShapeChange::Motion);
    }

    if (!applied) {
        Log::Warning(LogPhysics,
                     "Physics body #{Slot} kept its previous shape; rebuilding it for the new "
                     "motion failed: {Error} ({Code})",
                     static_cast<uint64>(&slot - slots_.Data()), ErrorCodeName(applied.Error()),
                     DiagBodyShapeRebuildFailed);
    }
}

bool JoltPhysicsScene::WarnSimulatedCylinder(const BodySlot& slot) const noexcept {
    // 원기둥은 Jolt에서 가장 불안정한 형상이다(CylinderShape 4.3절 — 캡슐·convex를 권한다).
    // 시뮬레이션에 드는 원기둥만 본다(부분 충돌 켬과 원소 값의 교집합에 Physics — 질의·trigger
    // 원기둥은 아님).
    for (const BodyPart& part : slot.parts) {
        for (usize index = part.first; index < part.first + part.count; ++index) {
            const BodyShapeElement& element = slot.geometry[index];
            const CollisionEnabled effective =
                CollisionEnabledIntersection(part.collisionEnabled, element.collisionEnabled);
            if (element.kind == BodyGeometryKind::Cylinder &&
                CollisionEnabledHasPhysics(effective)) {
                Log::Warning(LogPhysics,
                             "Physics body #{Slot} simulates a cylinder element; cylinders are the "
                             "least stable simulated shape, prefer a capsule or convex hull",
                             static_cast<uint64>(&slot - slots_.Data()));
                return true;
            }
        }
    }

    return false;
}

bool JoltPhysicsScene::WarnSimulatedTriangleMesh(const BodySlot& slot) const noexcept {
    for (const ElementShape& element : slot.elementShapes) {
        if (element.kind == BodyGeometryKind::TriangleMesh && element.simpleQuery &&
            !slot.parts[element.part].detached) {
            Log::Warning(LogPhysics,
                         "Physics body #{Slot} simulates a triangle mesh element; triangle meshes "
                         "are meant for static or kinematic bodies and do not collide with other "
                         "triangle meshes",
                         static_cast<uint64>(&slot - slots_.Data()));
            return true;
        }
    }

    return false;
}

void JoltPhysicsScene::ApplyDegreesOfFreedom(BodySlot& slot) noexcept {
    const bool dynamic = slot.motion == BodyMotion::Dynamic;
    {
        JPH::BodyLockWrite lock(system_.GetBodyLockInterface(), slot.body);
        if (!lock.Succeeded() || lock.GetBody().IsStatic()) {
            return;
        }

        // 허용 자유도는 질량 속성과 함께 넣고(Jolt가 잠긴 축의 역질량·역관성을 0으로 둔다), 남은
        // 속도를 새 마스크로 거른다(SetMassProperties는 속도를 거르지 않는다 — Body.cpp:424의
        // 순서).
        JPH::MotionProperties* motion = lock.GetBody().GetMotionProperties();
        motion->SetMassProperties(dynamic ? slot.dof.allowed : JPH::EAllowedDOFs::All,
                                  slot.massProperties);
        motion->SetLinearVelocityClamped(motion->GetLinearVelocity());
        motion->SetAngularVelocityClamped(motion->GetAngularVelocity());
    }

    if (!dynamic || !slot.dof.constraint) {
        DetachDofConstraint(slot);
        return;
    }

    if (slot.dofConstraint != nullptr) {
        return;
    }

    // body 대 월드 6자유도 구속(월드 공간, 위치 = 지금 body 원점 — UE CreateDOFLock의 Pos2, X축 =
    // 법선). 기준은 붙이는 때의 자세다(만들 때·Dynamic 전환·teleport·형상 변경 — PMD19).
    JPH::SixDOFConstraintSettings constraint;
    constraint.mSpace = JPH::EConstraintSpace::WorldSpace;
    const JPH::Vec3 normal =
        slot.dof.lockAll ? JPH::Vec3::sAxisX() : ToJoltNormal(slot.dof.constraintNormal);
    constraint.mAxisX1 = normal;
    constraint.mAxisX2 = normal;
    constraint.mAxisY1 = normal.GetNormalizedPerpendicular();
    constraint.mAxisY2 = constraint.mAxisY1;
    if (slot.dof.lockAll) {
        for (int axis = 0; axis < static_cast<int>(JPH::SixDOFConstraintSettings::EAxis::Num);
             ++axis) {
            constraint.MakeFixedAxis(static_cast<JPH::SixDOFConstraintSettings::EAxis>(axis));
        }
    } else {
        if (slot.dof.lockNormalTranslation) {
            constraint.MakeFixedAxis(JPH::SixDOFConstraintSettings::EAxis::TranslationX);
        }

        if (slot.dof.lockPlaneRotation) {
            constraint.MakeFixedAxis(JPH::SixDOFConstraintSettings::EAxis::RotationY);
            constraint.MakeFixedAxis(JPH::SixDOFConstraintSettings::EAxis::RotationZ);
        }
    }

    {
        JPH::BodyLockWrite lock(system_.GetBodyLockInterface(), slot.body);
        if (!lock.Succeeded()) {
            return;
        }

        constraint.mPosition1 = lock.GetBody().GetPosition();
        constraint.mPosition2 = constraint.mPosition1;
        slot.dofConstraint = constraint.Create(JPH::Body::sFixedToWorld, lock.GetBody());
    }

    system_.AddConstraint(slot.dofConstraint.GetPtr());
}

void JoltPhysicsScene::DetachDofConstraint(BodySlot& slot) noexcept {
    if (slot.dofConstraint == nullptr) {
        return;
    }

    system_.RemoveConstraint(slot.dofConstraint.GetPtr());
    slot.dofConstraint = nullptr;
}

void JoltPhysicsScene::SetBodyCollision(PhysicsBodyHandle body,
                                        const ResolvedCollision& collision) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return;
    }

    BodySlot& slot = slots_[body.index];
    // 새 묶음을 먼저 얻고 층을 바꾼 뒤 옛 묶음을 놓는다(같은 묶음이면 같은 칸 — 7.1.6절). 새 묶음을
    // 얻지 못하면 옛 묶음 색인을 둔 채 나머지 bit(object type·참여 표지)만 바꾼다.
    uint32 responseSet = slot.responseSet;
    auto acquired = responseSets_.Acquire(collision.responses);
    if (acquired) {
        responseSet = acquired.Value();
    } else if (acquired.Error() == ErrorCode::CapacityExceeded) {
        Log::Warning(
            LogPhysics,
            "Physics scene ran out of collision response sets; the body keeps its previous "
            "responses ({Code})",
            DiagResponseSetCapacity);
    } else {
        Log::Warning(LogPhysics,
                     "Physics body collision responses were not updated: {Error}; the body keeps "
                     "its previous responses",
                     ErrorCodeName(acquired.Error()));
    }

    // broadphase 층이 바뀌면 Jolt가 body를 옮긴다. UE는 충돌 필터가 바뀌면 body를 늘 깨운다
    // (BodyInstance.cpp:1125-1126 — Static은 깨울 것이 없다). 루트 부분 값을 바꾸고 부분 층·body
    // 층(weld면 compound)을 다시 만든다(7.1.24절).
    const uint32 previousSet = slot.responseSet;
    slot.responseSet = responseSet;
    slot.parts[0].responseSet = responseSet;
    slot.parts[0].collisionEnabled = collision.collisionEnabled;
    slot.parts[0].objectType = collision.objectType;
    RefreshPartLayers(slot);
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    // 깨움 이벤트는 없고 쌓인 이벤트를 지운다(UE WakeUp_AssumesLocked — 7.1.19절). 물리 끈 body는
    // broadphase 밖이라 깨우지 않는다(9.9.5절).
    if (slot.motion != BodyMotion::Static && !slot.physicsDisabled) {
        WithoutWakeEvents(slot, true, [&]() noexcept { bodies.ActivateBody(slot.body); });
    }

    if (acquired) {
        responseSets_.Release(previousSet);
    }
}

Result<BodyKinematics> JoltPhysicsScene::ReadKinematics(PhysicsBodyHandle body) const noexcept {
    const BodySlot* slot = FindSlot(body);
    if (slot == nullptr) {
        return Result<BodyKinematics>::Failure(ErrorCode::StaleHandle);
    }

    const JPH::BodyInterface& bodies = system_.GetBodyInterface();
    BodyKinematics kinematics;
    kinematics.location = FromJoltPosition(bodies.GetPosition(slot->body));
    kinematics.rotation = FromJoltRotation(bodies.GetRotation(slot->body));
    kinematics.centerOfMass = FromJoltPosition(bodies.GetCenterOfMassPosition(slot->body));
    // UE는 rigid body(Dynamic·Kinematic)만 질량·관성을 낸다(GetMass_AssumesLocked).
    if (slot->motion != BodyMotion::Static) {
        kinematics.mass = static_cast<double>(slot->massProperties.mMass);
        kinematics.inertia = PrincipalInertia(slot->massProperties.mInertia);
    }
    kinematics.linearVelocity = FromJoltLinearVelocity(bodies.GetLinearVelocity(slot->body));
    kinematics.angularVelocityRadians =
        FromJoltAngularVelocity(bodies.GetAngularVelocity(slot->body));
    // 물리 끈 Dynamic은 깨어 있다고 읽는다(Chaos DisableParticle은 자기 island를 깨우고 잠듦 상태를
    // 바꾸지 않아 UE IsInstanceAwake가 참 — Jolt에서는 broadphase 밖이라 비활성이다, 9.9.5절).
    kinematics.awake = bodies.IsActive(slot->body) ||
                       (slot->physicsDisabled && slot->motion == BodyMotion::Dynamic);
    return Result<BodyKinematics>::Success(kinematics);
}

} // namespace rocks::physics
