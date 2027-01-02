#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>

namespace rocks {

// 층이 만드는 메시의 머티리얼이다.
enum class HlodLayerMaterials : uint8 {
    // 소스의 머티리얼을 그대로 쓴다.
    Source,
    // 새로 굽는다.
    Baked,
    // 등록한 빌더가 정하므로 알 수 없다.
    Unknown
};

// 부모 사슬의 층 하나다(CheckHlodLayerChain).
struct HlodLayerLink {
    AssetId layer;
    HlodLayerMaterials materials = HlodLayerMaterials::Source;
};

} // namespace rocks
