// Jolt 장면의 원소 단위 필터다(Docs/Design/PhysicsModule 7.1.1절): 질의와 시뮬레이션에서 원소의
// 충돌 설정과 부분 레이어를 본다.
#include "JoltPhysicsScene.h"

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
// clang-format on

namespace rocks::physics {

namespace {

// object 층 참여 bit의 body 충돌 켬이다(원소 값과 교집합을 낼 때 — 7.1.21절).
CollisionEnabled LayerCollisionEnabled(JPH::ObjectLayer layer) noexcept {
    const uint32 participation = ObjectLayerParticipation(layer);
    const bool query = (participation & LayerParticipationQuery) != 0;
    if ((participation & LayerParticipationPhysics) != 0) {
        return query ? CollisionEnabled::QueryAndPhysics : CollisionEnabled::PhysicsOnly;
    }

    if ((participation & LayerParticipationProbe) != 0) {
        return query ? CollisionEnabled::QueryAndProbe : CollisionEnabled::ProbeOnly;
    }

    return query ? CollisionEnabled::QueryOnly : CollisionEnabled::NoCollision;
}

// 시뮬레이션 필터 단계 형상의 원소 표지다(7.1.30절). 표지가 있으면 그것, 표지 없는 잎(공유
// hull·메시 안쪽 — 감싸기가 먼저 벗겨진 dispatch 단계)이면 body 루트에서 하위 형상 경로로 찾은
// 감싸기 표지다. compound·감싸기 단계(아직 잎이 아님)는 거짓이다(다음 단계로 미룬다).
bool SimStageTag(const JPH::Body& body, const JPH::Shape& shape, const JPH::SubShapeID& subShape,
                 ElementTag& tag) noexcept {
    if (UnpackElementUserData(shape.GetUserData(), tag)) {
        return true;
    }

    const JPH::EShapeType type = shape.GetType();
    if (type == JPH::EShapeType::Compound || type == JPH::EShapeType::Decorated) {
        return false;
    }

    return UnpackElementUserData(ElementUserDataAt(*body.GetShape(), subShape), tag);
}

// Jolt 삼각형 면 잎(메시·heightfield)이다 — 둘끼리는 충돌 함수가 없다.
bool IsTriangleSurface(const JPH::Shape& shape) noexcept {
    const JPH::EShapeSubType subType = shape.GetSubType();
    return subType == JPH::EShapeSubType::Mesh || subType == JPH::EShapeSubType::HeightField;
}

} // namespace

bool JoltPhysicsScene::ElementQueryFilter::ShouldCollide(const JPH::Shape* shape2,
                                                         const JPH::SubShapeID&) const {
    // body 값의 질의 켬은 층 필터가 이미 봤다 — 원소 값만 본다(교집합의 질의 = 둘 다 질의).
    ElementTag tag;
    if (!UnpackElementUserData(shape2->GetUserData(), tag)) {
        return true;
    }

    if (!CollisionEnabledHasQuery(tag.enabled)) {
        return false;
    }

    // 질의 역할(UE 형상 SimpleCollision·ComplexCollision 표지 — 7.1.29절): complex 질의는 complex
    // 역할, 단순 질의는 단순 역할 잎만 맞는다.
    if (params_.traceComplex ? !tag.complexQuery : !tag.simpleQuery) {
        return false;
    }

    // 부분이 둘 이상인 body는 무시 목록·제외를 부분마다 본다(body 필터가 미룬다 — 7.1.22절).
    const JPH::uint64 userData = scene_.system_.GetBodyInterfaceNoLock().GetUserData(mBodyID2);
    const BodySlot* slot = scene_.FindSlot({UserDataIndex(userData), UserDataGeneration(userData)});
    if (slot == nullptr || slot->parts.Size() <= 1) {
        return true;
    }

    // 부분 층으로 채널·응답을 다시 판정한다(compound body — 7.1.24절).
    const BodyPart& part = PartOf(*slot, tag.part);
    if (!layerFilter_.ShouldCollide(part.layer)) {
        return false;
    }

    return !scene_.IsExcludedPart(part, params_, exclusion_);
}

bool JoltPhysicsScene::ElementQueryFilter::ShouldCollide(const JPH::Shape*, const JPH::SubShapeID&,
                                                         const JPH::Shape* shape2,
                                                         const JPH::SubShapeID& subShape2) const {
    return ShouldCollide(shape2, subShape2);
}

bool JoltPhysicsScene::ElementSimFilter::ShouldCollide(
    const JPH::Body& body1, const JPH::Shape* shape1, const JPH::SubShapeID& subShape1,
    const JPH::Body& body2, const JPH::Shape* shape2, const JPH::SubShapeID& subShape2) const {
    if (!scene_.ElementSimulates(body1, shape1) || !scene_.ElementSimulates(body2, shape2)) {
        return false;
    }

    // Jolt는 메시·heightfield끼리 충돌을 만들지 않는다(CollisionDispatch 미지원 쌍 — UE Chaos도
    // trimesh끼리·trimesh와 heightfield가 없다, 7.1.29절·12.3절). 동적 body의 메시는 만들 때
    // Warning을 남겼다.
    if (IsTriangleSurface(*shape1) && IsTriangleSurface(*shape2)) {
        return false;
    }

    // compound body(weld)는 두 잎의 부분 층 응답 쌍을 본다(UE 형상 filter data — 7.1.24절).
    // 아직 잎이 아닌 단계(compound 형상 자체)는 다음 단계로 미룬다. Jolt dispatch는 상대가 표지
    // 없는 단계일 때 감싸기를 먼저 벗기므로 두 표지가 한 호출에 같이 오지 않을 수 있다 — 표지 없는
    // 잎은 루트 경로로 감싸기 표지를 찾는다(7.1.30절).
    if (!IsCompoundLayer(body1.GetObjectLayer()) && !IsCompoundLayer(body2.GetObjectLayer())) {
        return true;
    }

    ElementTag tag1;
    ElementTag tag2;
    if (!SimStageTag(body1, *shape1, subShape1, tag1) ||
        !SimStageTag(body2, *shape2, subShape2, tag2)) {
        return true;
    }

    return scene_.layerPairs_.ShouldCollide(scene_.PartLayer(body1, tag1.part),
                                            scene_.PartLayer(body2, tag2.part));
}

JPH::ObjectLayer JoltPhysicsScene::PartLayer(const JPH::Body& body, uint32 part) const noexcept {
    const JPH::ObjectLayer layer = body.GetObjectLayer();
    if (!IsCompoundLayer(layer)) {
        return layer;
    }

    const JPH::uint64 userData = body.GetUserData();
    const BodySlot* slot = FindSlot({UserDataIndex(userData), UserDataGeneration(userData)});
    return slot != nullptr && part < slot->parts.Size() ? slot->parts[part].layer : layer;
}

bool JoltPhysicsScene::ElementEffective(const JPH::Body& body, JPH::uint64 shapeUserData,
                                        CollisionEnabled& effective) const noexcept {
    ElementTag tag;
    if (!UnpackElementUserData(shapeUserData, tag)) {
        return false;
    }

    effective =
        CollisionEnabledIntersection(LayerCollisionEnabled(PartLayer(body, tag.part)), tag.enabled);
    return true;
}

bool JoltPhysicsScene::IsProbeElement(const JPH::Body& body,
                                      const JPH::SubShapeID& subShape) const noexcept {
    CollisionEnabled effective = CollisionEnabled::NoCollision;
    return ElementEffective(body, ElementUserDataAt(*body.GetShape(), subShape), effective) &&
           CollisionEnabledHasProbe(effective);
}

bool JoltPhysicsScene::ElementSimulates(const JPH::Body& body,
                                        const JPH::Shape* shape) const noexcept {
    // 단순 역할이 없는 원소(complex 전용 삼각형 메시)는 시뮬레이션하지 않는다(UE trimesh는
    // ComplexAsSimple일 때만 시뮬레이션 — 7.1.29절).
    ElementTag tag;
    if (UnpackElementUserData(shape->GetUserData(), tag) && !tag.simpleQuery) {
        return false;
    }

    CollisionEnabled effective = CollisionEnabled::NoCollision;
    if (!ElementEffective(body, shape->GetUserData(), effective)) {
        return true;
    }

    return CollisionEnabledHasPhysics(effective) || CollisionEnabledHasProbe(effective);
}

void JoltPhysicsScene::RefreshPartLayers(BodySlot& slot) noexcept {
    bool notify = false;
    bool changed = false;
    bool simulates = false;
    bool mixed = false;
    bool firstEnabled = true;
    CollisionEnabled reference = CollisionEnabled::NoCollision;
    for (usize index = 0; index < slot.parts.Size(); ++index) {
        BodyPart& part = slot.parts[index];
        const uint32 responseSet = index == 0 ? slot.responseSet : part.responseSet;
        const JPH::ObjectLayer layer =
            ObjectLayerFor(part.collisionEnabled, part.objectType, slot.motion, responseSet);
        changed = changed || layer != part.layer;
        part.layer = layer;
        notify = notify || part.notifyContacts;
        simulates = simulates || ObjectLayerMotion(layer) != LayerMotion::QueryOnly;
        // 잎의 실효 충돌 켬(부분 값 ∩ 원소 값)이 섞이면 manifold reduction을 끈다(7.1.21·
        // 7.1.24절 — 합친 manifold의 하위 형상 ID 하나로 부분별 probe가 섞이지 않게).
        for (usize element = part.first; element < part.first + part.count; ++element) {
            const CollisionEnabled effective = CollisionEnabledIntersection(
                part.collisionEnabled, slot.geometry[element].collisionEnabled);
            if (firstEnabled) {
                reference = effective;
                firstEnabled = false;
            }

            mixed = mixed || effective != reference;
        }

        // 부분 접촉 재질(마찰·반발·결합 방식)이 다르면 합친 manifold가 한 부분 재질로 결합하지
        // 않게 reduction을 끈다(7.1.31절 PH7a1 — UE는 형상 쌍마다 구속이다). 부분이 둘 이상이면
        // 늘 끈다: Jolt는 법선이 같은 manifold를 거리와 상관없이 합치고 하위 형상 ID 하나만 남겨
        // 떠 있는 weld 자식의 접촉과 루트의 충격량이 한 부분으로 보고된다(7.1.24절 — PH10 리뷰).
        mixed = mixed || index > 0;
        const BodyMaterial& first = slot.parts[0].material;
        mixed = mixed || part.material.friction != first.friction ||
                part.material.restitution != first.restitution ||
                part.material.frictionCombineMode != first.frictionCombineMode ||
                part.material.restitutionCombineMode != first.restitutionCombineMode ||
                part.material.source != first.source;
    }

    // compound 층: 시뮬레이션하는 부분이 없으면 QueryOnly 묶음이다(쌍 필터·broadphase가 바로
    // 거른다).
    const LayerMotion group = !simulates                          ? LayerMotion::QueryOnly
                              : slot.motion == BodyMotion::Static ? LayerMotion::Static
                                                                  : LayerMotion::Moving;
    const JPH::ObjectLayer bodyLayer =
        slot.parts.Size() > 1 ? MakeCompoundLayer(group) : slot.parts[0].layer;
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    if (bodies.GetObjectLayer(slot.body) != bodyLayer) {
        bodies.SetObjectLayer(slot.body, bodyLayer);
        changed = true;
    }

    if (bodies.GetUseManifoldReduction(slot.body) == mixed) {
        bodies.SetUseManifoldReduction(slot.body, !mixed);
    }

    // 층이 바뀌면 접촉 cache를 버린다(Jolt는 cache가 맞으면 narrowphase·SimShapeFilter를 건너뛴다 —
    // PhysicsSystem.cpp:1098-1099, compound 쌍은 잎 단계에서만 걸러진다).
    if (changed) {
        bodies.InvalidateContactCache(slot.body);
    }

    if (slot.notifyContacts != notify) {
        notifyBodies_ = notify ? notifyBodies_ + 1 : notifyBodies_ - 1;
        slot.notifyContacts = notify;
    }
}

} // namespace rocks::physics
