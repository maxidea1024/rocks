#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainTools/World/TerrainOpenedAsset.h>

namespace rocks {

namespace editor {
class EditorWorldServices;
} // namespace editor

// 편집 World 서비스로 asset 패키지를 열고(열린 패키지면 찾기만 한다) 대표 에셋을 찾는다. 칠
// layer 소스·충돌 소스가 같이 쓴다. 오류: OpenAsset의 오류(열린 World 없음 NotReady 등), 패키지
// 집합 없음 NotReady, 대표 에셋 찾기(FindChild)의 오류.
Result<TerrainOpenedAsset> TerrainEditorOpenAsset(editor::EditorWorldServices& services,
                                                  const AssetId& asset) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
