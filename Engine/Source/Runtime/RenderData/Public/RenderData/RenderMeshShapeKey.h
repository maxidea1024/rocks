#pragma once

#include <Base/Types.h>
#include <Core/Hash/TypeHash.h>

namespace rocks::render {

// 메시의 거리장과 카드가 무엇인지 가리키는 열쇠다(Docs/Design/Renderer 53.14.6절). 열쇠가 같은
// 메시는 거리장과 카드의 내용이 같다는 약속이고, 렌더러는 그 둘을 한 벌만 갖는다. 한 에셋의 LOD들이
// 저마다 렌더 메시라서 쓴다. 비어 있으면(IsNull) 나누지 않는다.
//
// 사용 예(게임 lane — 같은 에셋의 LOD마다 같은 값을 넣는다):
//   mesh.shapeKey = {{asset.value.high, asset.value.low}, {object.registry, slotAndGeneration}};
struct RenderMeshShapeKey {
    // 에셋 id와, 읽은 판을 가르는 값이다. 다시 읽은 에셋은 판이 달라야 한다. 렌더러는 뜻을 보지
    // 않고 같은지만 견준다.
    uint64 asset[2] = {};
    uint64 version[2] = {};

    constexpr bool IsNull() const noexcept {
        return asset[0] == 0 && asset[1] == 0;
    }

    constexpr bool operator==(const RenderMeshShapeKey&) const noexcept = default;
};

} // namespace rocks::render

namespace rocks {

template <>
struct Hash<render::RenderMeshShapeKey> {
    uint64 operator()(const render::RenderMeshShapeKey& key) const noexcept {
        return HashCombine(HashCombine(MixHash(key.asset[0]), MixHash(key.asset[1])),
                           HashCombine(MixHash(key.version[0]), MixHash(key.version[1])));
    }
};

} // namespace rocks
