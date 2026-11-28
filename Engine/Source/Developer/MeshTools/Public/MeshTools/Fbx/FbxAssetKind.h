#pragma once

#include <Base/Types.h>

namespace rocks {

// 확장자가 같은 세 종류의 임포터가 선언할 주 출력이다.
enum class FbxAssetKind : uint8 {
    StaticMesh,
    SkeletalMesh,
    Animation
};

} // namespace rocks
