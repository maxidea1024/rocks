// Jolt 장면의 재질이다(Docs/Design/PhysicsModule 7.1.15절): 접촉에 쓸 부분·삼각형 재질 고르기,
// 마찰·반발 결합, 재질 바꾸기.
#include "JoltPhysicsScene.h"
#include "JoltPhysicsSceneSupport.h"
#include "PhysicsLog.h"

#include <Core/Math/IntersectionDistance.h>

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/Shape/ScaleHelpers.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
// clang-format on

namespace rocks::physics {

namespace {

constexpr uint32 HitCorners = TriangleMeshIndicesPerTriangle;

// 맞은 삼각형의 꼭짓점이다. origin(Jolt 월드 위치)에서 본 상대 위치(m)이고 차례는 원소 삼각형의
// 모서리 차례다. 잎이 삼각형 메시가 아니면 거짓이다.
bool HitTriangle(const JPH::Body& body, const JPH::SubShapeID& subShape, const JPH::RVec3& origin,
                 Vec3d (&corners)[HitCorners]) noexcept {
    // 거울상 배율이면 Jolt가 뒤의 두 꼭짓점을 바꿔 준다.
    JPH::SubShapeID path = subShape;
    const JPH::TransformedShape leaf = LeafTransformedShapeAt(body.GetTransformedShape(), path);
    if (leaf.mShape->GetSubType() != JPH::EShapeSubType::Mesh) {
        return false;
    }

    JPH::Shape::SupportingFace face;
    leaf.GetSupportingFace(path, JPH::Vec3::sAxisY(), origin, face);
    if (face.size() != HitCorners) {
        return false;
    }

    const bool swapped = JPH::ScaleHelpers::IsInsideOut(leaf.GetShapeScale());
    const uint32 order[HitCorners] = {0, swapped ? 2u : 1u, swapped ? 1u : 2u};
    for (uint32 corner = 0; corner < HitCorners; ++corner) {
        const JPH::Vec3 position = face[order[corner]];
        corners[corner] =
            Vec3d(static_cast<double>(position.GetX()), static_cast<double>(position.GetY()),
                  static_cast<double>(position.GetZ()));
    }

    return true;
}

// 원점에 가장 가까운 삼각형 위 점의 무게중심 좌표다. 0 이상이고 합이 1이다. 접촉점은 고른 삼각형을
// 1 cm까지 벗어날 수 있다(4.5.1절). 넓이가 없는 삼각형이면 거짓이다.
bool OriginWeights(const Vec3d (&corners)[HitCorners], Vec3d& weights) noexcept {
    const Vec3d first = corners[1] - corners[0];
    const Vec3d second = corners[2] - corners[0];
    const Vec3d normal = Cross(first, second);
    const double area = Dot(normal, normal);
    if (!(area > 0.0) || !math::IsFinite(area)) {
        return false;
    }

    const auto closest =
        TryClosestPoint(Triangle<double>(corners[0], corners[1], corners[2]), Vec3d::Zero());
    if (!closest) {
        return false;
    }

    // 최근접점은 삼각형 위라 자르기는 반올림만 다룬다.
    const Vec3d offset = closest.Value() - corners[0];
    weights.y = math::Max(Dot(Cross(offset, second), normal) / area, 0.0);
    weights.z = math::Max(Dot(Cross(first, offset), normal) / area, 0.0);
    weights.x = math::Max(1.0 - weights.y - weights.z, 0.0);
    const double sum = weights.x + weights.y + weights.z;
    if (!(sum > 0.0) || !math::IsFinite(sum)) {
        return false;
    }

    weights = weights * (1.0 / sum);
    return true;
}

// 삼각형 triangle의 세 모서리 UV를 weights로 섞는다.
void BlendUvs(const TriangleUvData& uvs, uint32 channel, uint32 triangle, const Vec3d& weights,
              double& u, double& v) noexcept {
    const double parts[HitCorners] = {weights.x, weights.y, weights.z};
    u = 0.0;
    v = 0.0;
    for (uint32 corner = 0; corner < HitCorners; ++corner) {
        const Vec2& uv = uvs.At(channel, triangle, corner);
        u += parts[corner] * static_cast<double>(uv.x);
        v += parts[corner] * static_cast<double>(uv.y);
    }
}

} // namespace

const BodyMaterial*
JoltPhysicsScene::ContactMaterial(const JPH::Body& body,
                                  const JPH::SubShapeID& subShape) const noexcept {
    const JPH::uint64 userData = body.GetUserData();
    const BodySlot* slot = FindSlot({UserDataIndex(userData), UserDataGeneration(userData)});
    if (slot == nullptr || slot->parts.IsEmpty()) {
        return nullptr;
    }

    // 부분이 하나면 부분을 찾으러 하위 형상을 따라 내려가지 않는다(모든 접촉·step마다 부른다).
    const uint32 found = slot->parts.Size() == 1 ? 0 : ContactPart(body, subShape);
    const BodyPart& part = slot->parts[found < slot->parts.Size() ? found : 0];
    // 합친 manifold는 첫 하위 형상 하나라 UE의 constraint 재질 하나와 같다(7.1.32절 PH7b2).
    return &PartMaterialAt(part, *body.GetShape(), subShape);
}

const BodyMaterial& JoltPhysicsScene::PartMaterialAt(const BodyPart& part, const JPH::Shape& root,
                                                     const JPH::SubShapeID& subShape) noexcept {
    // 삼각형이면 그 슬롯 재질이다(UE face 재질). 표가 없거나 범위 밖이면 부분 재질이다.
    uint16 triangleSlot = 0;
    if (part.triangleMaterials && TriangleSlotAt(root, subShape, triangleSlot) &&
        triangleSlot < part.triangleMaterials->slots.Size()) {
        return part.triangleMaterials->slots[triangleSlot];
    }

    return part.material;
}

const TriangleUvData* JoltPhysicsScene::HitTriangleUvs(const BodySlot& slot, const JPH::Shape& root,
                                                       const JPH::SubShapeID& subShape,
                                                       uint32& triangle) noexcept {
    ElementTag tag;
    if (!UnpackElementUserData(ElementUserDataAt(root, subShape), tag) ||
        tag.index >= slot.geometry.Size() || !slot.geometry[tag.index].triangleUvs) {
        return nullptr;
    }

    const TriangleUvData& uvs = *slot.geometry[tag.index].triangleUvs;
    const int32 face = FaceIndexAt(root, subShape);
    if (face < 0 || static_cast<uint32>(face) >= uvs.triangleCount) {
        return nullptr;
    }

    triangle = static_cast<uint32>(face);
    return &uvs;
}

bool JoltPhysicsScene::HitTriangleWeights(const JPH::Body& body, const JPH::SubShapeID& subShape,
                                          const Vec3d& point, Vec3d& weights) noexcept {
    // 맞은 점을 원점으로 두어 큰 좌표에서도 정밀도가 남는다.
    Vec3d corners[HitCorners];
    return HitTriangle(body, subShape, ToJoltPosition(point), corners) &&
           OriginWeights(corners, weights);
}

Result<Vec2> JoltPhysicsScene::FindHitUv(const HitResult& hit, uint32 uvChannel) const noexcept {
    AssertNotStepping();
    if (hit.faceIndex < 0 || hit.elementIndex < 0) {
        return Result<Vec2>::Failure(ErrorCode::InvalidArgument);
    }

    const BodySlot* slot = FindSlot(hit.body);
    if (slot == nullptr) {
        return Result<Vec2>::Failure(ErrorCode::StaleHandle);
    }

    const auto element = static_cast<usize>(hit.elementIndex);
    const auto triangle = static_cast<uint32>(hit.faceIndex);
    const TriangleUvData* uvs =
        element < slot->geometry.Size() ? slot->geometry[element].triangleUvs.Get() : nullptr;
    if (uvs == nullptr || uvChannel >= uvs->channelCount || triangle >= uvs->triangleCount) {
        return Result<Vec2>::Failure(ErrorCode::NotFound);
    }

    // 질의한 때에 UV가 없었거나 넓이가 없는 삼각형이다.
    if (hit.triangleWeights == Vec3::Zero()) {
        return Result<Vec2>::Failure(ErrorCode::InvalidArgument);
    }

    double u = 0.0;
    double v = 0.0;
    BlendUvs(*uvs, uvChannel, triangle, Vec3d(hit.triangleWeights), u, v);
    return Result<Vec2>::Success(Vec2(static_cast<float>(u), static_cast<float>(v)));
}

const BodyMaterial* JoltPhysicsScene::MaskMaterialAt(const BodySlot& slot, const BodyPart& part,
                                                     const JPH::Body& body,
                                                     const JPH::SubShapeID& subShape,
                                                     const Vec3d& point) noexcept {
    if (!part.triangleMasks) {
        return nullptr;
    }

    const JPH::Shape& root = *body.GetShape();
    const Array<SharedPtr<const TriangleMaterialMask>>& slots = part.triangleMasks->slots;
    uint16 triangleSlot = 0;
    if (!TriangleSlotAt(root, subShape, triangleSlot) || triangleSlot >= slots.Size() ||
        !slots[triangleSlot] || !slots[triangleSlot]->mask) {
        return nullptr;
    }

    const TriangleMaterialMask& mask = *slots[triangleSlot];
    uint32 triangle = 0;
    const TriangleUvData* uvs = HitTriangleUvs(slot, root, subShape, triangle);
    const uint32 channel = mask.mask->uvChannel;
    Vec3d weights;
    if (uvs == nullptr || channel >= uvs->channelCount ||
        !HitTriangleWeights(body, subShape, point, weights)) {
        return nullptr;
    }

    double u = 0.0;
    double v = 0.0;
    BlendUvs(*uvs, channel, triangle, weights, u, v);
    return mask.MaterialAt(u, v);
}

Result<SharedPtr<const TriangleMaterialTable>>
JoltPhysicsScene::MakeTriangleMaterials(Span<const BodyMaterial> materials) const noexcept {
    using TableResult = Result<SharedPtr<const TriangleMaterialTable>>;
    if (materials.IsEmpty()) {
        return TableResult::Success(SharedPtr<const TriangleMaterialTable>());
    }

    for (const BodyMaterial& material : materials) {
        if (!IsValidBodyMaterial(material)) {
            return TableResult::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto made =
        SharedPtr<TriangleMaterialTable>::TryMake(slots_.GetAllocator(), slots_.GetAllocator());
    if (!made) {
        return TableResult::Failure(made.Error());
    }

    if (auto copied = made.Value()->slots.TryAppend(materials); !copied) {
        return TableResult::Failure(copied.Error());
    }

    return TableResult::Success(SharedPtr<const TriangleMaterialTable>(Move(made.Value())));
}

Result<SharedPtr<const TriangleMaskTable>> JoltPhysicsScene::MakeTriangleMasks(
    Span<const SharedPtr<const TriangleMaterialMask>> masks) const noexcept {
    using TableResult = Result<SharedPtr<const TriangleMaskTable>>;
    if (masks.IsEmpty()) {
        return TableResult::Success(SharedPtr<const TriangleMaskTable>());
    }

    auto made = SharedPtr<TriangleMaskTable>::TryMake(slots_.GetAllocator(), slots_.GetAllocator());
    if (!made) {
        return TableResult::Failure(made.Error());
    }

    if (auto copied = made.Value()->slots.TryAppend(masks); !copied) {
        return TableResult::Failure(copied.Error());
    }

    return TableResult::Success(SharedPtr<const TriangleMaskTable>(Move(made.Value())));
}

void JoltPhysicsScene::CombineContactMaterials(const BodyMaterial* first,
                                               const BodyMaterial* second,
                                               JPH::ContactSettings& settings) const noexcept {
    if (first == nullptr && second == nullptr) {
        return;
    }

    if (first == nullptr || second == nullptr) {
        const BodyMaterial& only = first != nullptr ? *first : *second;
        settings.mCombinedFriction = static_cast<float>(only.friction);
        settings.mCombinedRestitution = static_cast<float>(only.restitution);
        return;
    }

    // 기본 재질(원천 에셋 없음)은 장면 결합 설정이다(Rocks 확장 — UE 5.8 기본 재질은 늘 Average,
    // 장면 기본값이 Average면 같다). 두 방식 가운데 큰 값을 쓴다(UE ChooseCombineMode — Average <
    // Min < Multiply < Max).
    const auto frictionMode = [&](const BodyMaterial& material) noexcept {
        return material.source.IsNull() ? defaultFrictionCombine_ : material.frictionCombineMode;
    };
    const auto restitutionMode = [&](const BodyMaterial& material) noexcept {
        return material.source.IsNull() ? defaultRestitutionCombine_
                                        : material.restitutionCombineMode;
    };
    const auto larger = [](CombineMode a, CombineMode b) noexcept {
        return static_cast<uint8>(a) < static_cast<uint8>(b) ? b : a;
    };
    settings.mCombinedFriction =
        CombineValues(larger(frictionMode(*first), frictionMode(*second)),
                      static_cast<float>(first->friction), static_cast<float>(second->friction));
    settings.mCombinedRestitution = CombineValues(
        larger(restitutionMode(*first), restitutionMode(*second)),
        static_cast<float>(first->restitution), static_cast<float>(second->restitution));
}

void JoltPhysicsScene::SetBodyTriangleMaterials(PhysicsBodyHandle body, ObjectHandle part,
                                                Span<const BodyMaterial> materials) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr || part.IsNull()) {
        return;
    }

    BodySlot& slot = slots_[body.index];
    usize index = 0;
    while (index < slot.parts.Size() && slot.parts[index].component != part) {
        ++index;
    }

    if (index == slot.parts.Size()) {
        return;
    }

    // 같은 표면 바꾸지 않는다(재질 변경마다 부른다).
    const SharedPtr<const TriangleMaterialTable>& current = slot.parts[index].triangleMaterials;
    const usize currentCount = current ? current->slots.Size() : 0;
    if (currentCount == materials.Size()) {
        bool same = true;
        for (usize at = 0; at < currentCount && same; ++at) {
            same = current->slots[at] == materials[at];
        }

        if (same) {
            return;
        }
    }

    auto table = MakeTriangleMaterials(materials);
    if (!table) {
        Log::Warning(LogPhysics,
                     "Physics body #{Slot} kept its previous triangle physical materials: {Error} "
                     "({Code})",
                     static_cast<uint64>(body.index), ErrorCodeName(table.Error()),
                     DiagInvalidBodyMaterial);
        return;
    }

    // 접촉 값만이다(형상·질량은 그대로 — UE UpdatePhysicalMaterials).
    slot.parts[index].triangleMaterials = Move(table.Value());
}

void JoltPhysicsScene::SetBodyTriangleMasks(
    PhysicsBodyHandle body, ObjectHandle part,
    Span<const SharedPtr<const TriangleMaterialMask>> masks) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr || part.IsNull()) {
        return;
    }

    BodySlot& slot = slots_[body.index];
    usize index = 0;
    while (index < slot.parts.Size() && slot.parts[index].component != part) {
        ++index;
    }

    if (index == slot.parts.Size()) {
        return;
    }

    // 마스크는 만든 뒤 바뀌지 않으므로 포인터가 모두 같으면 같은 표다.
    const SharedPtr<const TriangleMaskTable>& current = slot.parts[index].triangleMasks;
    const usize currentCount = current ? current->slots.Size() : 0;
    bool same = currentCount == masks.Size();
    for (usize at = 0; at < currentCount && same; ++at) {
        same = current->slots[at].Get() == masks[at].Get();
    }

    if (same) {
        return;
    }

    auto table = MakeTriangleMasks(masks);
    if (!table) {
        Log::Warning(LogPhysics,
                     "Physics body #{Slot} kept its previous physical material masks: {Error}",
                     static_cast<uint64>(body.index), ErrorCodeName(table.Error()));
        return;
    }

    slot.parts[index].triangleMasks = Move(table.Value());
}

void JoltPhysicsScene::SetBodyMaterial(PhysicsBodyHandle body, ObjectHandle part,
                                       const BodyMaterial& material) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr || part.IsNull()) {
        return;
    }

    if (!IsValidBodyMaterial(material)) {
        Log::Warning(LogPhysics,
                     "Physics body #{Slot} kept its previous physical material; the new values are "
                     "out of range ({Code})",
                     static_cast<uint64>(body.index), DiagInvalidBodyMaterial);
        return;
    }

    BodySlot& slot = slots_[body.index];
    usize index = 0;
    while (index < slot.parts.Size() && slot.parts[index].component != part) {
        ++index;
    }

    if (index == slot.parts.Size() || slot.parts[index].material == material) {
        return;
    }

    // 밀도·질량 거듭제곱이 바뀌면 형상을 다시 만들고 질량을 다시 계산한다(UE
    // UpdatePhysicalMaterials → UpdateMassProperties). 접촉 값만 바뀌면 값만 바꾼다(다음 접촉부터
    // listener가 쓴다).
    const BodyMaterial& previous = slot.parts[index].material;
    Result<void> applied = Result<void>::Success();
    if (previous.density != material.density ||
        previous.raiseMassToPower != material.raiseMassToPower) {
        Array<BodyShapeElement> values(slots_.GetAllocator());
        Array<BodyPart> parts(slots_.GetAllocator());
        applied = CopyParts(slot, IndexNone, nullptr, values, parts);
        if (applied) {
            parts[index].material = material;
            applied =
                ApplyShape(slot, Move(values), Move(parts), slot.scale, ShapeChange::Material);
        }
    } else {
        slot.parts[index].material = material;
        // 접촉 값이 부분마다 다르면 manifold reduction을 끈다(RefreshPartLayers).
        RefreshPartLayers(slot);
    }

    if (!applied) {
        Log::Warning(
            LogPhysics,
            "Physics body #{Slot} kept its previous physical material; rebuilding its shape "
            "failed: {Error} ({Code})",
            static_cast<uint64>(body.index), ErrorCodeName(applied.Error()),
            DiagBodyShapeRebuildFailed);
        return;
    }

    if (index == 0) {
        JPH::BodyInterface& bodies = system_.GetBodyInterface();
        bodies.SetFriction(slot.body, static_cast<float>(material.friction));
        bodies.SetRestitution(slot.body, static_cast<float>(material.restitution));
    }
}

} // namespace rocks::physics
