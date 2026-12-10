#pragma once

#include <Collision/BodyMaterial.h>
#include <Core/Error.h>
#include <Material/MaterialPhysicalMaterial.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicalMaterial.h>

namespace rocks {

// 메시 슬롯 머티리얼(hard 참조 handle)의 물리 재질 값을 out에 쓴다(Docs/Design/PhysicsModule
// 7.1.32절 PH7b1b·9.9.1절 PH9e2b2 — StaticMesh·skinned 메시 로드 사본이 같이 쓴다, UE
// UMaterialInterface::GetPhysicalMaterial). 머티리얼·물리 재질이 없으면 기본 재질이고 None이다.
// 쓸 수 없으면(다른 클래스·범위 밖 값) out은 기본 재질이고 그 오류를 돌려준다(호출자가 슬롯 번호와
// 함께 Warning PhysMaterialUnresolved를 남긴다). registry 소유 스레드에서 부른다.
//
// 사용 예:
//   BodyMaterial value;
//   if (const ErrorCode error = ReadMeshSlotBodyMaterial(registry, slot.material.Handle(), value);
//       error != ErrorCode::None) { Log::Warning(...); }
inline ErrorCode ReadMeshSlotBodyMaterial(ObjectRegistry& registry, ObjectHandle material,
                                          BodyMaterial& out) noexcept {
    out = BodyMaterial{};
    if (material.IsNull()) {
        return ErrorCode::None;
    }

    auto physical = ResolveMaterialPhysicalMaterial(registry, registry.OwnerAccess(), material);
    if (!physical) {
        return physical.Error();
    }

    if (physical.Value().IsNull()) {
        return ErrorCode::None;
    }

    BodyMaterial read;
    if (auto made =
            ReadPhysicalBodyMaterial(registry, registry.OwnerAccess(), physical.Value(), read);
        !made) {
        return made.Error();
    }

    out = read;
    return ErrorCode::None;
}

} // namespace rocks
