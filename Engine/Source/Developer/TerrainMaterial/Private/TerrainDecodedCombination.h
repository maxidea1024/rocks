#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Terrain/Render/TerrainCombinationKind.h>

namespace rocks {

// 읽은 지형 조합 레시피 값이다(Docs/Design/Terrain 14.5.1절). 두 배열은 같은 길이이고 같은 번호가
// 한 layer다.
struct TerrainDecodedCombination {
    explicit TerrainDecodedCombination(Allocator& allocator) noexcept
        : names(allocator), weightmapIndices(allocator) {
    }

    // EncodeTerrainMaterialCombination의 글을 읽는다(this는 비어 있다). 오류: 그 함수가 냈을 글과
    // byte가 다르면(순서, 대소문자, escape, 앞의 0, 마커의 자리 등) InvalidArgument, 할당 실패.
    Result<void> Read(Allocator& allocator, StringView value) noexcept;

    Array<String> names;
    Array<uint32> weightmapIndices;
    TerrainCombinationKind kind = TerrainCombinationKind::Heightmap;
};

} // namespace rocks
