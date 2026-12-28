#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPolyteLine.h"
#include "TerrainPolyteSkirtSides.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Terrain/Polyte/TerrainPolyteSettings.h>
#include <Terrain/Polyte/TerrainPolyteSource.h>

namespace rocks {

// component 하나의 메시 격자다(Docs/Design/Terrain 16.4절). 렌더 텍스처와 같은 mip 규칙(2.4절)으로
// LOD의 높이, 법선, 구멍 weight를 읽고 정점의 줄을 정한다.
//
// 사용 예:
//   TerrainPolyteGrid grid(allocator);
//   if (auto loaded = grid.Load(settings, source, sides); !loaded) { return loaded; }
//   const float height = grid.Height(0, 0);
class TerrainPolyteGrid {
public:
    explicit TerrainPolyteGrid(Allocator& allocator) noexcept
        : linesX_(allocator), linesY_(allocator), heights_(allocator), holes_(allocator) {
    }

    // 앞 내용을 버리고 채운다. 입력은 ValidateTerrainPolyteSources가 받은 것이어야 한다. 오류: 할당
    // 실패.
    Result<void> Load(const TerrainPolyteSettings& settings, const TerrainPolyteSource& source,
                      const TerrainPolyteSkirtSides& sides) noexcept;

    Span<const TerrainPolyteLine> LinesX() const noexcept {
        return linesX_.View();
    }

    Span<const TerrainPolyteLine> LinesY() const noexcept {
        return linesY_.View();
    }

    // 구멍을 칠한 component인지다. 거짓이면 HoleWeight는 늘 0이다.
    bool HasHoles() const noexcept {
        return !holes_.IsEmpty();
    }

    // 줄 x, y가 만나는 점의 로컬 높이다. skirt 줄은 바깥으로 내려가는 비탈을 이어 간 높이에서
    // skirtDepth를 더 내린다.
    float Height(int32 x, int32 y) const noexcept;

    // 로컬 단위 법선이다. skirt 줄은 가장자리의 값이다.
    Vec3 Normal(int32 x, int32 y) const noexcept;

    uint8 HoleWeight(int32 x, int32 y) const noexcept;

private:
    Result<void> MakeLines(int32 subsectionSizeQuads, bool hasSkirtBefore, bool hasSkirtAfter,
                           Array<TerrainPolyteLine>& out) const noexcept;
    usize TexelByte(int32 x, int32 y) const noexcept;
    float TexelHeight(int32 x, int32 y) const noexcept;

    TerrainPolyteSettings settings_;
    Array<TerrainPolyteLine> linesX_;
    Array<TerrainPolyteLine> linesY_;
    Array<uint8> heights_;
    Array<uint8> holes_;
    usize mipOffset_ = 0;
    int32 mipTexels_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
