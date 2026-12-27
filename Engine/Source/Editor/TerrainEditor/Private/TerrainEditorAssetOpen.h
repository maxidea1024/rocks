#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

namespace editor {
class EditorWorldServices;
} // namespace editor

// 연 에셋 패키지, 그 대표 에셋(이름이 빈 자식), 그 패키지 집합이다.
struct TerrainEditorOpenedAsset {
    EditorPackageSet* set = nullptr;
    ObjectHandle package{};
    ObjectHandle representative{};
};

// 편집 World 서비스로 asset 패키지를 열고(열린 패키지면 찾기만 한다) 대표 에셋을 찾는다. 칠
// layer 소스·충돌 소스가 같이 쓴다. 오류: OpenAsset의 오류(열린 World 없음 NotReady 등), 패키지
// 집합 없음 NotReady, 대표 에셋 찾기(FindChild)의 오류.
Result<TerrainEditorOpenedAsset> TerrainEditorOpenAsset(editor::EditorWorldServices& services,
                                                        const AssetId& asset) noexcept;

// 대표 에셋을 원하는 클래스로 풀지 못한 오류를 알린다: 다른 클래스(TypeMismatch)는 "그 에셋이
// 아니다"라 InvalidArgument이고 나머지는 그대로다.
inline ErrorCode TerrainEditorAssetClassError(ErrorCode error) noexcept {
    return error == ErrorCode::TypeMismatch ? ErrorCode::InvalidArgument : error;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
