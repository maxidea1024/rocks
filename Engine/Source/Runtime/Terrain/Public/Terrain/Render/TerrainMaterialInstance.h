#pragma once

#include <AssetRuntime/DerivedAssetUse.h>
#include <Object/AssetId.h>
#include <World/Materials/SceneMaterialRef.h>

namespace rocks {

// 지형 component가 그리는 머티리얼 하나다(Docs/Design/Terrain 14.7.2절 — UE
// ULandscapeComponent::MaterialInstances의 원소). 원본 머티리얼의 지형 조합을 부모로 하는 런타임
// 머티리얼이고, 그 component의 weightmap과 layer 채널을 값으로 갖는다.
struct TerrainMaterialInstance {
    // 조합의 원본 머티리얼이다. null이면 엔진 기본 머티리얼로 그린다.
    AssetId source;
    // 조합을 쓰는 동안 쥔다(에디터의 저장하지 않은 조합 — 쿠킹 게임에서는 빈 값이다).
    DerivedAssetUse use;
    // World의 런타임 머티리얼이다(사용자 하나). source가 있는데 null이면 조합을 얻지 못해 엔진 기본
    // 머티리얼로 그리는 것이고, 다음에 값을 보낼 때 다시 해 본다.
    RuntimeMaterialId material;

    bool IsMissing() const noexcept {
        return !source.IsNull() && material.IsNull();
    }
};

} // namespace rocks
