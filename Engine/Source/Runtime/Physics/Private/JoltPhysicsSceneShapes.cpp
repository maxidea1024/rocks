// Jolt 장면의 body 형상이다(Docs/Design/PhysicsModule 7.1.1절): 형상 바꾸기, 변형 메시의 정점과
// 높이 필드 바꾸기, 용접, 부분 찾기.
#include "JoltPhysicsScene.h"
#include "JoltConversions.h"
#include "JoltPhysicsSceneSupport.h"
#include "PhysicsLog.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyLock.h>
// clang-format on

namespace rocks::physics {

Result<void> JoltPhysicsScene::SetBodyGeometry(PhysicsBodyHandle body,
                                               Span<const BodyShapeElement> geometry) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    BodySlot& slot = slots_[body.index];
    // 새 deformable 원천(칸에 없고 처음 원천도 아닌 삼각형 원천)이면 처음 만들기처럼 진단을
    // 남긴다(9.9.1절 PH9e2b1 — 버린 삼각형을 조용히 넘기지 않는다). 같은 원천을 다시 넣으면
    // 조용하다(정점을 바꾼 뒤에도 — 칸 원소는 장면이 만든 사본이다).
    TriangleMeshReport report = TriangleMeshReport::Quiet;
    for (const BodyShapeElement& element : geometry) {
        if (!element.deformable || !element.triangles) {
            continue;
        }

        bool known = element.triangles.Get() == slot.deformableOrigin.Get();
        for (const BodyShapeElement& current : slot.geometry) {
            known = known || current.triangles.Get() == element.triangles.Get();
        }

        if (!known) {
            report = TriangleMeshReport::Warn;
            break;
        }
    }

    auto replaced = ReplaceShape(slot, geometry, slot.scale, report);
    if (replaced) {
        slot.deformableOrigin = FirstDeformableSource(geometry);
    }

    return replaced;
}

Result<void> JoltPhysicsScene::ReplaceDeformableVertices(PhysicsBodyHandle body,
                                                         Span<const Vec3d> vertices) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    BodySlot& slot = slots_[body.index];
    // 부분 하나이고 deformable 삼각형 메시가 정확히 하나인 body만 받는다(9.9.1절 PH9e2b1,
    // DynamicMesh 2.3절).
    if (slot.parts.Size() != 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize target = IndexNone;
    for (usize index = 0; index < slot.geometry.Size(); ++index) {
        if (!slot.geometry[index].deformable) {
            continue;
        }

        if (target != IndexNone) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        target = index;
    }

    if (target == IndexNone) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BodyShapeElement& current = slot.geometry[target];
    if (current.kind != BodyGeometryKind::TriangleMesh || !current.triangles ||
        current.triangles->vertices.Size() != vertices.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Vec3d& point : vertices) {
        if (!math::IsFinite(point.x) || !math::IsFinite(point.y) || !math::IsFinite(point.z)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 삼각형 집합(index·슬롯)은 그대로 두고 정점만 바꾼 새 원천이다(장면 원소 값 — 호출자 원천은
    // 그대로다).
    Allocator& allocator = slots_.GetAllocator();
    auto mesh = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
    if (!mesh) {
        return Result<void>::Failure(mesh.Error());
    }

    TriangleMeshData& data = *mesh.Value();
    if (auto copied = data.vertices.TryAppend(vertices); !copied) {
        return copied;
    }

    if (auto copied = data.indices.TryAppend(current.triangles->indices.View()); !copied) {
        return copied;
    }

    if (auto copied = data.materialSlots.TryAppend(current.triangles->materialSlots.View());
        !copied) {
        return copied;
    }

    Array<BodyShapeElement> values(allocator);
    Array<BodyPart> parts(allocator);
    if (auto copied = CopyParts(slot, IndexNone, nullptr, values, parts); !copied) {
        return copied;
    }

    values[target].triangles = Move(mesh.Value());
    // 앞 정점으로 만든 형상이다.
    values[target].prepared.Reset();
    return ApplyShape(slot, Move(values), Move(parts), slot.scale, ShapeChange::Deform);
}

Result<void> JoltPhysicsScene::ReplaceHeightfield(PhysicsBodyHandle body, ObjectHandle part,
                                                  usize elementIndex,
                                                  SharedPtr<HeightfieldData> data) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // Release는 실행 중 heightfield를 만들지 않는다(12.5절 — 쿠킹 형상만 쓴다).
    if constexpr (!RuntimeShapeBuilding) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    BodySlot& slot = slots_[body.index];
    const usize partIndex = QueryPartIndex(slot, part);
    if (partIndex == IndexNone) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const BodyPart& owner = slot.parts[partIndex];
    if (elementIndex >= owner.count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize index = owner.first + elementIndex;
    const BodyShapeElement& current = slot.geometry[index];
    if (current.kind != BodyGeometryKind::Heightfield || !current.heightfield) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Jolt 형상을 제자리에서 고치지 않고 다시 만든다(12.4절 — compound 자식 경계가 낡고, 제자리
    // 수정은 질의와 경합한다). data 검사와 Warning은 처음 만들 때와 같은 곳(MakeHeightfield)이
    // 한다.
    Array<BodyShapeElement> values(slots_.GetAllocator());
    Array<BodyPart> parts(slots_.GetAllocator());
    if (auto copied = CopyParts(slot, IndexNone, nullptr, values, parts); !copied) {
        return copied;
    }

    // 쿠킹 형상은 옛 표본이라 뗀다(새 원천으로 만든다).
    values[index].heightfield = Move(data);
    values[index].cooked = {};
    return ApplyShape(slot, Move(values), Move(parts), slot.scale, ShapeChange::Deform);
}

Result<void> JoltPhysicsScene::CopyParts(const BodySlot& slot, usize skip,
                                         const Span<const BodyShapeElement>* replaceRoot,
                                         Array<BodyShapeElement>& values,
                                         Array<BodyPart>& parts) const noexcept {
    usize total = 0;
    for (usize index = 0; index < slot.parts.Size(); ++index) {
        if (index != skip) {
            total += index == 0 && replaceRoot != nullptr ? replaceRoot->Size()
                                                          : slot.parts[index].count;
        }
    }

    if (auto reserved = values.TryEnsureCapacity(values.Size() + total); !reserved) {
        return reserved;
    }

    if (auto reserved = parts.TryEnsureCapacity(parts.Size() + slot.parts.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < slot.parts.Size(); ++index) {
        if (index == skip) {
            continue;
        }

        BodyPart part = slot.parts[index];
        const Span<const BodyShapeElement> source =
            index == 0 && replaceRoot != nullptr
                ? *replaceRoot
                : Span<const BodyShapeElement>(slot.geometry.Data() + part.first, part.count);
        part.first = values.Size();
        part.count = source.Size();
        for (const BodyShapeElement& element : source) {
            (void)values.TryPushBack(element);
        }

        (void)parts.TryPushBack(part);
    }

    return Result<void>::Success();
}

Result<void> JoltPhysicsScene::ReplaceShape(BodySlot& slot, Span<const BodyShapeElement> geometry,
                                            const Vec3d& scale,
                                            TriangleMeshReport deformableReport) noexcept {
    // 새 값을 다 만든 뒤 바꾼다(실패하면 이전 형상·값을 둔다). geometry가 slot.geometry 자신일 수
    // 있어 사본을 먼저 만든다. weld 부분은 그대로 잇는다.
    Array<BodyShapeElement> values(slots_.GetAllocator());
    Array<BodyPart> parts(slots_.GetAllocator());
    if (auto copied = CopyParts(slot, IndexNone, &geometry, values, parts); !copied) {
        return copied;
    }

    return ApplyShape(slot, Move(values), Move(parts), scale, ShapeChange::Resize,
                      deformableReport);
}

Result<void> JoltPhysicsScene::ApplyShape(BodySlot& slot, Array<BodyShapeElement>&& values,
                                          Array<BodyPart>&& parts, const Vec3d& scale,
                                          ShapeChange change,
                                          TriangleMeshReport deformableReport) noexcept {
    Array<ElementShape> elementShapes(slots_.GetAllocator());
    // 실패하면 새로 나눈 형상 항목을 놓는다(형상을 쥔 지역 값보다 나중에 소멸 — 7.1.30절).
    const ElementShapeReleaser releaser(sharedShapes_, elementShapes);
    parts[0].mass = slot.mass;
    BodyShapeOptions options = shapeOptions_;
    options.initialBuild = deformableReport == TriangleMeshReport::Warn;
    auto shape = MakeBodyShape(values.View(), parts.View(), scale, options, slot.motion,
                               &elementShapes, &sharedShapes_);
    if (!shape) {
        return Result<void>::Failure(shape.Error());
    }

    const BodyMass bodyMass =
        ComputeBodyMass(shape.Value().inner, elementShapes.View(), parts.View(), scale);
    // 정점 교체는 질량 중심을 옮기지 않는다(아래 Deform 갈래가 constraint frame을 다시 맞추지 않는
    // 근거 — 삼각형 메시는 질량이 0이고 나머지 원소는 그대로다).
    ROCKS_ASSERT(change != ShapeChange::Deform || bodyMass.shift == slot.massShift);
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    if (change == ShapeChange::Resize) {
        // UE UpdateBodyScale: 형상을 바꾸고 깨운다(BodyInstance.cpp:2545-2575). Jolt는 Static을
        // 깨우지 않는다. 형상 변경의 깨움은 이벤트가 아니고 쌓인 이벤트를 지운다(UE UpdateBodyScale
        // → WakeUp_AssumesLocked — 7.1.19절).
        WithoutWakeEvents(slot, true, [&]() noexcept {
            bodies.SetShape(slot.body, bodyMass.shape.GetPtr(), false, JPH::EActivation::Activate);
        });
    } else {
        // UE Weld·UnWeld는 깨우지 않는다(형상 교체와 PostShapeChange뿐 — 7.1.22절). 운동 규칙
        // 원소의 교체도 운동 전환의 일부라 깨움은 전환이 정한다(7.1.29절 PH6d1b). 재질 교체도
        // 깨우지 않는다(7.1.31절). 정점 교체는 UE UpdateTriMeshVertices처럼 깨우지 않는다(9.9.1절
        // PH9e2b1).
        bodies.SetShape(slot.body, bodyMass.shape.GetPtr(), false, JPH::EActivation::DontActivate);
    }

    // 질량은 Jolt 기본 계산 대신 UE 규칙으로 넣는다(7.1.15절): 크기 변경은
    // updateMassWhenScaleChanges일 때, weld·unweld와 운동 규칙 교체는 늘(UE PostShapeChange →
    // UpdateMassProperties — 시뮬레이션할 형상이 바뀌었다). 정점 교체는 다시 계산하지 않는다(UE
    // UpdateTriMeshVertices — 9.9.1절 PH9e2b1).
    const bool updateMass = change == ShapeChange::Resize ? slot.updateMassOnShapeChange
                                                          : change != ShapeChange::Deform;
    if (updateMass && slot.motion != BodyMotion::Static) {
        JPH::BodyLockWrite lock(system_.GetBodyLockInterface(), slot.body);
        if (lock.Succeeded()) {
            slot.massProperties = bodyMass.properties;
            lock.GetBody().GetMotionProperties()->SetMassProperties(
                slot.motion == BodyMotion::Dynamic ? slot.dof.allowed : JPH::EAllowedDOFs::All,
                slot.massProperties);
        }
    }

    // 형상이 바뀌면 질량 중심이 옮겨질 수 있다(질량 중심 이동 × scale) — 구속은 body 변경을
    // 모르므로 다시 붙인다(Jolt Constraint.h:162-166). 정점 교체는 질량 중심을 다시 계산하지
    // 않으므로(위 질량 규칙) 다시 붙이지 않는다 — 다시 붙이면 기준 자세가 지금 자세로 바뀌어 잠긴
    // 축 오차가 쌓인다.
    if (slot.dofConstraint != nullptr && change != ShapeChange::Deform) {
        DetachDofConstraint(slot);
        ApplyDegreesOfFreedom(slot);
    }

    slot.geometry = Move(values);
    slot.parts = Move(parts);
    // 옛 원소 형상은 옛 묶음 형상(slot.inner)을 바꾼 뒤 놓는다 — 그래야 쓰지 않게 된 공유 항목이
    // 지워진다(같은 원천은 새 형상이 이미 다시 쥐어 남는다, 7.1.30절).
    Array<ElementShape> previous = Move(slot.elementShapes);
    slot.elementShapes = Move(elementShapes);
    slot.inner = shape.Value().inner;
    ReleaseElementShapes(&sharedShapes_, previous);
    slot.massShift = bodyMass.shift;
    // 붙은 constraint frame에 질량 중심 이동을 알린다(8.3절). 정점 교체는 질량 중심이
    // 그대로라(메시는 질량이 0이고 다른 원소는 바뀌지 않는다 — 9.9.1절 PH9e2b1) 다시 맞추지
    // 않는다(warm start 유지).
    if (change != ShapeChange::Deform) {
        SyncConstraintCenters(static_cast<uint32>(&slot - slots_.Data()));
    }
    slot.scale = scale;
    // 운동 전환의 교체는 전환이 알린다(재질·정점 교체는 형상 역할이 그대로라 알리지 않는다).
    if (slot.motion == BodyMotion::Dynamic && change != ShapeChange::Motion &&
        change != ShapeChange::Material && change != ShapeChange::Deform) {
        (void)WarnSimulatedTriangleMesh(slot);
        (void)WarnComplexAsSimpleDynamic(slot);
    }

    // 부분이 바뀌면 부분 층·body 층(compound)·알림 표지를 다시 만든다(7.1.24절).
    RefreshPartLayers(slot);
    return Result<void>::Success();
}

Result<void> JoltPhysicsScene::WeldBody(PhysicsBodyHandle root,
                                        const BodyWeldDesc& child) noexcept {
    AssertNotStepping();
    if (FindSlot(root) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    BodySlot& slot = slots_[root.index];
    if (!IsValidBodyMaterial(child.material)) {
        Log::Warning(LogPhysics,
                     "Physics body #{Slot} did not weld a child: its physical material values are "
                     "out of range ({Code})",
                     static_cast<uint64>(root.index), DiagInvalidBodyMaterial);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (child.component.IsNull() || child.component == slot.parts[0].component ||
        child.geometry.IsEmpty() || !child.relative.IsValid() ||
        !AreMassValuesValid(MassValuesOf(child.settings))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 같은 컴포넌트가 이미 부분이면 그 부분을 새 값으로 바꾼다(UE SetWeldedBodyTransform =
    // UnWeld + Weld — 맨 뒤로 간다).
    usize existing = IndexNone;
    for (usize index = 1; index < slot.parts.Size(); ++index) {
        if (slot.parts[index].component == child.component) {
            existing = index;
        }
    }

    Array<BodyShapeElement> values(slots_.GetAllocator());
    Array<BodyPart> parts(slots_.GetAllocator());
    if (auto copied = CopyParts(slot, existing, nullptr, values, parts); !copied) {
        return copied;
    }

    if (parts.Size() >= BodyWeldMaxParts ||
        values.Size() + child.geometry.Size() > BodyGeometryMaxElements) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 삼각형 재질 표를 먼저 만든다(실패하면 응답 묶음을 얻지 않는다).
    auto childTriangles = MakeTriangleMaterials(child.triangleMaterials);
    if (!childTriangles) {
        if (childTriangles.Error() == ErrorCode::InvalidArgument) {
            Log::Warning(
                LogPhysics,
                "Physics body #{Slot} did not weld a child: its triangle physical material "
                "values are out of range ({Code})",
                static_cast<uint64>(root.index), DiagInvalidBodyMaterial);
        }

        return Result<void>::Failure(childTriangles.Error());
    }

    auto childMasks = MakeTriangleMasks(child.triangleMasks);
    if (!childMasks) {
        return Result<void>::Failure(childMasks.Error());
    }

    // 부분 응답 묶음을 얻는다(실패하면 아무것도 바꾸지 않는다 — 7.1.24절).
    auto responseSet = responseSets_.Acquire(child.responses);
    if (!responseSet) {
        if (responseSet.Error() == ErrorCode::CapacityExceeded) {
            Log::Warning(LogPhysics,
                         "Physics scene ran out of collision response sets; the part was not "
                         "welded ({Code})",
                         DiagResponseSetCapacity);
        }

        return Result<void>::Failure(responseSet.Error());
    }

    const uint32 replacedSet = existing != IndexNone ? slot.parts[existing].responseSet : 0;
    BodyPart part;
    part.component = child.component;
    part.actor = child.actor;
    part.mass = MassValuesOf(child.settings);
    part.objectType = child.objectType;
    part.responseSet = responseSet.Value();
    part.notifyContacts = child.settings != nullptr && child.settings->notifyRigidBodyCollision;
    part.first = values.Size();
    part.count = child.geometry.Size();
    part.relative = child.relative;
    part.welded = true;
    part.collisionEnabled = child.collisionEnabled;
    part.material = child.material;
    part.triangleMaterials = Move(childTriangles.Value());
    part.triangleMasks = Move(childMasks.Value());
    WarnCookedTrianglesWithoutSlots(child.geometry, part.triangleMaterials);
    if (auto reserved = values.TryEnsureCapacity(values.Size() + child.geometry.Size());
        !reserved) {
        responseSets_.Release(responseSet.Value());
        return reserved;
    }

    for (const BodyShapeElement& element : child.geometry) {
        (void)values.TryPushBack(element);
    }

    Result<void> applied = parts.TryPushBack(part);
    if (applied) {
        applied = ApplyShape(slot, Move(values), Move(parts), slot.scale, ShapeChange::Weld);
    }

    // 실패면 새 묶음을, 성공이면 바꾼 부분의 옛 묶음을 놓는다.
    responseSets_.Release(applied ? replacedSet : responseSet.Value());
    return applied;
}

void JoltPhysicsScene::UnweldBody(PhysicsBodyHandle root, ObjectHandle child) noexcept {
    AssertNotStepping();
    if (FindSlot(root) == nullptr || child.IsNull()) {
        return;
    }

    BodySlot& slot = slots_[root.index];
    for (usize index = 1; index < slot.parts.Size(); ++index) {
        if (slot.parts[index].component != child) {
            continue;
        }

        Array<BodyShapeElement> values(slots_.GetAllocator());
        Array<BodyPart> parts(slots_.GetAllocator());
        const uint32 removedSet = slot.parts[index].responseSet;
        auto applied = CopyParts(slot, index, nullptr, values, parts);
        if (applied) {
            applied = ApplyShape(slot, Move(values), Move(parts), slot.scale, ShapeChange::Weld);
        }

        // 뺀 부분의 응답 묶음을 놓는다(7.1.24절).
        if (applied) {
            responseSets_.Release(removedSet);
        }

        if (!applied) {
            Log::Warning(LogPhysics,
                         "Physics body #{Slot} turned off a part it could not remove; rebuilding "
                         "its shape without the part failed: {Error} ({Code})",
                         root.index, ErrorCodeName(applied.Error()), DiagBodyShapeRebuildFailed);
            DetachPart(slot, index);
        }

        return;
    }
}

void JoltPhysicsScene::DetachPart(BodySlot& slot, usize index) noexcept {
    // 뗀 컴포넌트는 곧 자기 body를 만든다. 남은 원소가 함께 부딪치지 않게, 할당하지 않고 끈다.
    BodyPart& part = slot.parts[index];
    part.detached = true;
    part.collisionEnabled = CollisionEnabled::NoCollision;
    part.notifyContacts = false;
    RefreshPartLayers(slot);
    RebuildMass(slot, slot.mass);
}

const JoltPhysicsScene::BodyPart& JoltPhysicsScene::PartOf(const BodySlot& slot,
                                                           uint32 part) noexcept {
    return part < slot.parts.Size() ? slot.parts[part] : slot.parts[0];
}

usize JoltPhysicsScene::QueryPartIndex(const BodySlot& slot, ObjectHandle part) noexcept {
    if (part.IsNull()) {
        return 0;
    }

    for (usize index = 0; index < slot.parts.Size(); ++index) {
        if (slot.parts[index].component == part && !slot.parts[index].detached) {
            return index;
        }
    }

    return IndexNone;
}

} // namespace rocks::physics
