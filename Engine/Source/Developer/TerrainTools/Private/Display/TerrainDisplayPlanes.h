#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainSelection;
struct TerrainComponentEditData;
struct TerrainContributionTarget;

} // namespace rocks

namespace rocks::terrain {

// 표시 텍스처의 두 채널을 채우는 정점 평면(정점 (CSQ + 1)²개, 행 우선, 0–255)을 만든다(Docs/
// Design/Terrain 7.8.3절). 임시 저장소와 높이 테이블을 다시 쓰려고 객체로 둔다.
//
// 사용 예:
//   if (auto read = planes.ReadRegion(selection, sectionBase, quads, weights.View()); !read) { ...
//   }
//
// 스레드: 게임 스레드 전용이다.
class TerrainDisplayPlanes final {
public:
    // sectionBase부터 quads + 1줄의 선택 영역 값이다. 오류: TerrainSelection::ReadRegion의 오류,
    // 할당 실패.
    Result<void> ReadRegion(const TerrainSelection& selection, IntVec2 sectionBase, int32 quads,
                            Span<uint8> out) noexcept;

    // 편집 소스에서 target의 기여를 만든다. 돌려주는 값은 0이 아닌 정점이 있는지다. 거짓이면 out은
    // 정해지지 않은 값이다(edit layer나 평면이 없을 때 포함). 오류: 할당 실패.
    Result<bool> ReadContribution(const TerrainComponentEditData& data,
                                  const TerrainContributionTarget& target,
                                  Span<uint8> out) noexcept;

private:
    Result<void> MakeHeightTable() noexcept;

    Array<float> region_{TerrainAllocator()};
    // |높이 − 32768|마다의 기여다(처음 쓸 때 만든다).
    Array<uint8> heightTable_{TerrainAllocator()};
};

} // namespace rocks::terrain

#endif // ROCKS_WITH_EDITOR_DATA
