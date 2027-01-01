#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

// 연 에셋 패키지, 그 대표 에셋(이름이 빈 자식), 그 패키지 집합이다. 편집 World 서비스로 연 것과
// 패키지 집합으로 바로 연 것을 같은 코드로 읽게 한다(Docs/Design/Terrain 14.7.5절).
struct TerrainOpenedAsset {
    EditorPackageSet* set = nullptr;
    ObjectHandle package{};
    ObjectHandle representative{};
};

// 대표 에셋을 원하는 클래스로 풀지 못한 오류를 알린다: 다른 클래스(TypeMismatch)는 "그 에셋이
// 아니다"라 InvalidArgument이고 나머지는 그대로다.
constexpr ErrorCode TerrainAssetClassError(ErrorCode error) noexcept {
    return error == ErrorCode::TypeMismatch ? ErrorCode::InvalidArgument : error;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
