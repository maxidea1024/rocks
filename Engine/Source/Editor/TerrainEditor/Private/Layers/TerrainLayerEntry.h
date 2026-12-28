#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Color.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Terrain/Layers/TerrainLayerBlendMethod.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// Target Layers 목록의 칠 layer 하나다(Docs/Design/Terrain 8.10.5절). TerrainLayerList가 채우고
// 패널의 줄이 보인다.
struct TerrainLayerEntry {
    // World의 이름과 그 글자다.
    Name layer{};
    String name{TerrainAllocator()};
    // 목록에 정한 layer info다. 지워진 에셋일 수도 있다.
    AssetId layerInfo{};
    // layer info를 읽었다. 거짓이면 정하지 않았거나 에셋이 없다. 아래 섞기 값은 참일 때만 뜻이
    // 있다.
    bool hasLayerInfo = false;
    TerrainLayerBlendMethod blendMethod = TerrainLayerBlendMethod::None;
    // 섞기 묶음의 이름이다. PremultipliedAlphaBlending만 묶음을 쓰므로 나머지는 비어 있다.
    String blendGroup{TerrainAllocator()};
    // Layer Usage 보기에서 그 layer를 보이는 색이다.
    LinearColor usageColor{1, 1, 1, 1};
    // 고른 edit layer에서 빼기로 섞는다.
    bool isSubtractive = false;
    // 지형의 머티리얼이 이 이름을 쓴다.
    bool isInMaterial = false;
    // 이 이름을 쓰는 첫 머티리얼이다(TerrainMaterialLayers의 차례). isInMaterial이 거짓이면
    // null이다.
    AssetId material{};
    // 목록에 보인다. 거르기에 걸리면 거짓이다.
    bool isShown = true;

    // other와 같은 섞기 묶음인지다. 한쪽을 칠하면 다른 쪽이 줄어들 수 있다.
    bool BlendsWith(const TerrainLayerEntry& other) const noexcept {
        // 묶음 이름의 비교는 World의 이름과 같다(ASCII 대소문자를 가리지 않는다).
        return hasLayerInfo && other.hasLayerInfo && blendMethod != TerrainLayerBlendMethod::None &&
               blendMethod == other.blendMethod &&
               EqualsIgnoringAsciiCase(blendGroup.View(), other.blendGroup.View());
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
