#pragma once

#include "TerrainSplineStep.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <TerrainTools/Spline/TerrainSplineIndices.h>

namespace rocks {

class TerrainSplineLinks;

// 고른 것이 놓인, 갈라지지 않는 길 하나다(Docs/Design/Terrain 8.12.6절 — UE LinearControlPoints,
// LinearSegments). 처음과 끝, 앞과 다음으로 고른 것을 옮기는 순서다.
//
// - 마지막에 고른 점(점이 없으면 마지막에 고른 segment의 끝)에서 양쪽으로 간다. 셋 이상이 이어진
//   점(갈림길)에서 멈춘다. 그 점은 길에 없지만 거기까지 간 segment는 있다.
// - 갈림길이나 홀로 있는 점에서 시작하면 그 점과 이어진 segment 모두다.
// - 방향은 고른 것과 무관하다: 길에서 번호가 가장 작은 segment를 시작에서 끝으로 지난다. 고리면
//   그 segment가 처음이고 그 시작 점이 처음 점이다.
//
// 사용 예:
//   TerrainSplinePath path;
//   if (path.Build(links, chosen)) { const uint32 next = path.Find(chosen,
//   TerrainSplineStep::Next); }
class TerrainSplinePath final {
public:
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    // chosen의 번호는 links의 것이어야 한다. 고른 것이 없으면 빈 길이다. 오류: 할당 실패(비어
    // 있다).
    Result<void> Build(const TerrainSplineLinks& links,
                       const TerrainSplineIndices& chosen) noexcept;

    const TerrainSplineIndices& Members() const noexcept {
        return members_;
    }

    // step으로 고를 것의 번호다. segment를 하나라도 골랐으면 segment, 아니면 점이다. 없으면
    // None이다: 고른 것이 한 길에 있지 않거나, 길의 끝이거나, 이미 고른 것(앞과 다음으로 옮길
    // 때는 고른 것이라도 된다)이다. chosen은 Build에 준 것이어야 한다.
    uint32 Find(const TerrainSplineIndices& chosen, TerrainSplineStep step) const noexcept;

private:
    Result<void> Walk(const TerrainSplineLinks& links, uint32 seed) noexcept;

    TerrainSplineIndices members_;
    // 고른 것이 모두 길에 있다.
    bool holdsChosen_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
