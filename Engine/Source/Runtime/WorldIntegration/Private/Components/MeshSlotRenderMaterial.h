#pragma once

#include <Material/MaterialBase.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

// 메시 슬롯 머티리얼(hard 참조 handle)의 렌더 몫 에셋 id다(Docs/Design/EngineRuntime 30.3절·
// 38.5절 — StaticMesh·skinned 메시 로드 사본이 같이 쓴다). 머티리얼은 Asset이라 대표 에셋이면 그
// id, handle이 null이거나 풀 수 없으면 null id다. registry 소유 스레드에서 부른다.
inline AssetId MeshSlotRenderMaterialAsset(ObjectRegistry& registry,
                                           ObjectHandle material) noexcept {
    if (material.IsNull()) {
        return AssetId{};
    }

    auto resolved = registry.Resolve<MaterialBase>(registry.OwnerAccess(), material);
    auto value =
        resolved ? resolved.Value().Get() : Result<MaterialBase*>::Failure(resolved.Error());
    return value ? value.Value()->Id() : AssetId{};
}

} // namespace rocks
