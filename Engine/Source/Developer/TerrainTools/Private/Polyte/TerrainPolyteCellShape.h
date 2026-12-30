#pragma once

#include <Base/Types.h>

namespace rocks {

// 구멍이 지나는 quad 하나에서 남는 다각형이다(Docs/Design/Terrain 16.4절 — UE
// GenerateMarchingSquaresGeometry). 모서리 번호는 (0, 0), (0, 1), (1, 1), (1, 0)의 차례이고 변 k는
// 모서리 k와 (k + 1) % 4를 잇는다. 이 차례가 앞면의 감는 방향이다.
//
// UE는 weight가 문턱과 같은 모서리에서 넓이 없는 삼각형을 만들고 나중에 뺀다. 여기서는 그 점을
// 처음부터 한 번만 넣는다.
class TerrainPolyteCellShape {
public:
    static constexpr int32 CornerCount = 4;
    static constexpr int32 MaxPointCount = 6;

    // weights는 모서리 넷의 구멍 weight다. TerrainHoleWeightThreshold보다 크면 구멍이다.
    static TerrainPolyteCellShape Cut(const uint8 (&weights)[CornerCount]) noexcept;

    // 자르지 않은 quad다.
    static TerrainPolyteCellShape Full() noexcept;

    // 다각형의 점 수다. 남는 넓이가 없으면 0이고 아니면 3 이상이다. 첫 점에서 부채꼴로 나누면
    // 넓이 없는 삼각형이 없다. 자르지 않은 quad의 대각선은 heightmap 경로와 같이 모서리 0과 2다.
    int32 PointCount() const noexcept {
        return count_;
    }

    // point번 점이 변을 자른 자리인지다. 아니면 모서리다.
    bool IsCut(int32 point) const noexcept {
        return points_[point] >= CornerCount;
    }

    // point번 점의 모서리 번호이거나 잘린 변의 번호다.
    int32 Index(int32 point) const noexcept {
        return points_[point] % CornerCount;
    }

private:
    void Add(int32 point) noexcept {
        points_[count_++] = static_cast<uint8>(point);
    }

    uint8 points_[MaxPointCount] = {};
    int32 count_ = 0;
};

} // namespace rocks
