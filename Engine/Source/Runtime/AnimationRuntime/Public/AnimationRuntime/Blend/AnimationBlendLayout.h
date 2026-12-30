#pragma once

#include <Animation/Blend/AnimationBlendAxis.h>
#include <Animation/Blend/AnimationBlendDiagonal.h>
#include <Animation/Blend/AnimationBlendSample.h>
#include <AnimationRuntime/Blend/AnimationBlendGridPoint.h>
#include <AnimationRuntime/Blend/AnimationBlendTriangle.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

// 표본의 배치에서 미리 계산한 보간 자료다(UE FBlendSpaceData·GridSamples —
// Docs/Design/AnimationBlend 4장). 표본이 한 직선 위에 있으면 line, 아니면 triangles를 쓴다. 격자로
// 보간하면 grid도 채운다. BuildAnimationBlendLayout으로 만들고 그 뒤 바꾸지 않는다.
//
// 좌표는 축마다 범위로 나눈 값(0에서 1)이다.
//
// 수명: 할당기는 이 값보다 오래 살아야 한다. 스레드: 만든 뒤에는 여러 스레드가 동시에 읽어도 된다.
struct AnimationBlendLayout {
    // 직선 위의 표본 하나다. offset은 직선을 따라 잰 자리다. 한 축에만 퍼져 있으면 그 축의
    // 좌표이고, 비스듬한 직선이면 시작에서 0, 끝에서 1이다.
    struct LinePoint {
        double offset = 0.0;
        uint16 sample = 0;
    };

    // 둘레의 변 하나다.
    struct PerimeterEdge {
        uint16 triangle = 0;
        uint16 edge = 0;
    };

    explicit AnimationBlendLayout(Allocator& allocator) noexcept
        : positions(allocator), line(allocator), triangles(allocator), perimeter(allocator),
          grid(allocator), mergedSamples(allocator) {
    }

    // 표본 번호 순서다.
    Array<Vec2d> positions;
    // offset 순서다. 표본이 하나면 하나, triangles를 쓰면 비어 있다.
    Array<LinePoint> line;
    // 입력 p의 offset은 dot(p − lineOrigin, lineStep)이다.
    Vec2d lineOrigin;
    Vec2d lineStep;
    Array<AnimationBlendTriangle> triangles;
    Array<PerimeterEdge> perimeter;
    // x가 먼저 커지는 순서로 gridCounts[0] × gridCounts[1]개다. 격자를 쓰지 않으면 비어 있다.
    Array<AnimationBlendGridPoint> grid;
    // 축마다 격자점의 수다. 표본이 퍼져 있지 않은 축은 1이다.
    uint32 gridCounts[2] = {1, 1};
    // 표본마다 대신 쓸 표본이다. 같은 클립의 같은 한 장을 쓰는 표본은 가장 작은 번호 하나로 합치고,
    // 나머지는 자기 번호다.
    Array<uint16> mergedSamples;
};

// samples의 배치에서 out을 만든다. ReadAnimationBlendData가 부른다.
//
// 계약(ROCKS_ASSERT): axes와 samples는 ValidateAnimationBlend를 통과한 값이다. 결과는 표본의 순서와
// 상관없이 같은 배치다. 비용은 표본 수의 제곱보다 빨리 늘므로 재생 중에는 부르지 않는다.
// 오류: 할당 실패. 실패하면 out은 그대로다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
BuildAnimationBlendLayout(Span<const AnimationBlendAxis> axes,
                          Span<const AnimationBlendSample> samples, bool useGrid,
                          AnimationBlendDiagonal diagonal, AnimationBlendLayout& out) noexcept;

// 입력에서 표본 가중을 구한다(UE GetSamplesFromBlendInput). out은 가중이 큰 순서이고, 가중이 같으면
// 표본 번호 순서다. 늘 하나 이상 있다.
//
// 인자: input은 축 값이고 범위 밖이어도 된다(ClampAnimationBlendInput). triangle은 지난 호출이 남긴
// 검색의 시작점이다. 처음에는 0을 넣는다. 어떤 값을 넣어도 결과는 같고 비용만 다르다. 직선이나
// 격자를 쓰는 배치에서는 보지도 바꾸지도 않는다.
// 계약: layout은 axes로 만든 것이고 input은 유한하다. 할당하지 않는다.
//
// 사용 예:
//   uint32 triangle = 0;
//   AnimationBlendWeights weights;
//   FindAnimationBlendWeights(data.axes.View(), data.layout, Vec2d(speed, angle), triangle,
//   weights);
ROCKS_ANIMATIONRUNTIME_API void FindAnimationBlendWeights(Span<const AnimationBlendAxis> axes,
                                                          const AnimationBlendLayout& layout,
                                                          Vec2d input, uint32& triangle,
                                                          AnimationBlendWeights& out) noexcept;

} // namespace rocks
