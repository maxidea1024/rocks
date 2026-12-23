#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>

namespace rocks {

class TerrainToolTarget;

// weight 파일을 가져오거나 내보낼 수 있는 칠 layer 하나다(Docs/Design/Terrain 8.10.6절 TN8e2).
struct TerrainFileLayer {
    // 구멍의 파일 이름과 명령줄의 이름이다. text는 내부 이름(EngineTerrainHoleLayerName)이다.
    static constexpr StringView VisibilityName = "Visibility";

    // 칠한 양이 아니라 구멍인지다. 화면의 이름은 "Visibility"다.
    bool IsVisibility() const noexcept {
        return layerInfo == EngineTerrainHoleLayerId;
    }

    Name name;
    // 정하지 않았으면 null이고, 파일을 쓸 수 없다.
    AssetId layerInfo;
    // name의 글이다. 도구 설정은 이것으로 찾는다.
    String text{TerrainAllocator()};
};

// 대상 지형의 칠 layer를 목록의 순서로 out에 담고, 마지막에 구멍을 넣는다. 지형이 없으면 비어 있다.
// 오류: 이름 테이블이 없으면 NotReady, 할당 실패 OutOfMemory. 오류면 out은 비어 있다.
//
// 사용 예:
//   Array<TerrainFileLayer> layers(allocator);
//   if (auto read = CollectTerrainFileLayers(target, layers); !read) { ... }
Result<void> CollectTerrainFileLayers(const TerrainToolTarget& target,
                                      Array<TerrainFileLayer>& out) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
