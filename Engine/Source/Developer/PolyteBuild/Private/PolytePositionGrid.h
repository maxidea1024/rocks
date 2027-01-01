#pragma once

#include <Core/Result.h>
#include <PolyteBuild/PolyteClusterSet.h>

// 메시(조립 메시면 부품마다와, 바탕과 거친 단계) 전체가 함께 쓰는 위치
// 격자다(Docs/Design/Polyte 3.2절, UE CalculateQuantizedPositionsUniformGrid). 격자가 하나이므로 두
// cluster가 함께 쓰는 정점은 늘 같은 자리로 풀린다.
namespace rocks::polyte_build {

inline constexpr int32 MinGridPrecision = -20;
inline constexpr int32 MaxGridPrecision = 43;

struct GridCell {
    int32 axis[3] = {};
};

class PositionGrid {
public:
    PositionGrid() noexcept = default;
    explicit PositionGrid(int32 precision) noexcept;

    int32 Precision() const noexcept {
        return precision_;
    }

    // 가장 가까운 격자점이다(반은 위로).
    GridCell CellOf(const Vec3& position) const noexcept;

    // 디코더가 돌려주는 위치다.
    float Coordinate(int32 cell) const noexcept {
        return static_cast<float>(cell) * spacing_;
    }

    // 상자의 모든 점이 int에 들고 축마다 21 bit로 상자 안을 셀 수 있다.
    bool Fits(const Vec3& boxMin, const Vec3& boxMax) const noexcept;

private:
    int32 precision_ = 0;
    double scale_ = 1.0;
    float spacing_ = 1.0f;
};

// requested(자동이면 PolyteAutoPositionPrecision)에 finer를 더한 데서 시작해 모든 cluster가 들
// 때까지 낮춘다. finer는 clusters가 몇 배(2의 지수)로 크게 놓이는지다. 자동은 가장 자세한 cluster의
// 반 대각선 길이의 기하 평균에서 정하고 1/16 cm보다 거칠게 고르지 않는다. 오류:
// MinGridPrecision에서도 들지 않으면 Overflow.
Result<PositionGrid> ChoosePositionGrid(Span<const PolyteCluster> clusters, int32 requested,
                                        int32 finer = 0) noexcept;

// 변환이 길이를 stretch배까지 늘릴 때 격자를 더 촘촘하게 할 bit 수다: ceil(log2(stretch)).
int32 FinerPrecision(float stretch) noexcept;

} // namespace rocks::polyte_build
