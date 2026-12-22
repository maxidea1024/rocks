#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Hash/TypeHash.h>
#include <Object/AssetId.h>

// 장면에 그릴 머티리얼을 가리키는 값이다(Docs/Design/Terrain 14.4.1절 TNR1c1). 머티리얼 에셋이거나,
// 실행 중에 값을 바꾸는 런타임 머티리얼이다(UE UMaterialInterface* 자리에
// UMaterialInstanceDynamic이 들어가는 것에 대응).
namespace rocks {

// 런타임 머티리얼 하나의 번호다. 만든 World 안에서만 쓴다. 다른 World의 번호는 그 World의 입구
// (RenderMaterialScene, 메시 component, 지형 접점)가 NotFound로 거부한다. 지운 뒤 같은 slot을 다시
// 써도 세대가 달라 옛 번호가 새 머티리얼을 가리키지 않는다.
struct RuntimeMaterialId {
    SlotHandle slot;
    // 만든 저장소의 번호다(프로세스 안에서 겹치지 않는다).
    uint32 store = 0;

    constexpr bool IsNull() const noexcept {
        return slot.generation == 0;
    }

    bool operator==(const RuntimeMaterialId&) const noexcept = default;
};

// 머티리얼 에셋 또는 런타임 머티리얼이다. 둘 가운데 하나만 채운다(둘 다 비면 머티리얼 없음).
// AssetId를 받는 자리에 그대로 쓰도록 두 값에서 암시로 만든다.
//
// 사용 예:
//   connection.UseMaterial(rockMaterial);        // AssetId
//   connection.UseMaterial(runtimeMaterialId);   // RuntimeMaterialId
//   if (material.IsRuntime()) { ... material.runtime ... }
struct SceneMaterialRef {
    AssetId asset;
    RuntimeMaterialId runtime;

    constexpr SceneMaterialRef() noexcept = default;

    constexpr SceneMaterialRef(AssetId value) noexcept : asset(value) {
    }

    constexpr SceneMaterialRef(RuntimeMaterialId value) noexcept : runtime(value) {
    }

    constexpr bool IsRuntime() const noexcept {
        return !runtime.IsNull();
    }

    constexpr bool IsNull() const noexcept {
        return asset.IsNull() && runtime.IsNull();
    }

    bool operator==(const SceneMaterialRef&) const noexcept = default;
};

template <>
struct Hash<RuntimeMaterialId> {
    uint64 operator()(const RuntimeMaterialId& value) const noexcept {
        return HashCombine(MixHash(value.store),
                           (static_cast<uint64>(value.slot.generation) << 32) | value.slot.index);
    }
};

template <>
struct Hash<SceneMaterialRef> {
    uint64 operator()(const SceneMaterialRef& value) const noexcept {
        return value.IsRuntime() ? Hash<RuntimeMaterialId>{}(value.runtime)
                                 : Hash<Guid>{}(value.asset.value);
    }
};

} // namespace rocks
