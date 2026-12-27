// Jolt 장면의 재질이다(Docs/Design/PhysicsModule 7.1.15절): 접촉에 쓸 부분·삼각형 재질 고르기,
// 마찰·반발 결합, 재질 바꾸기.
#include "JoltPhysicsScene.h"
#include "JoltPhysicsSceneSupport.h"
#include "PhysicsLog.h"

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
// clang-format on

namespace rocks::physics {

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
