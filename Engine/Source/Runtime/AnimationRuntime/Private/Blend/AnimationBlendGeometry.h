#pragma once

#include <Animation/Blend/AnimationBlendValidation.h>
#include <AnimationRuntime/Blend/AnimationBlendLayout.h>
#include <Core/Math/MathUtility.h>

// 배치 만들기와 표본 찾기가 함께 쓰는 계산이다(Docs/Design/AnimationBlend 4.3, 4.4절).
namespace rocks::animation_blend_detail {

// 삼각형이나 선분에서 섞을 표본이다. 가중은 0 이상이고 합은 1이다.
struct BlendedSamples {
    static constexpr uint32 MaxCount = AnimationBlendTriangle::VertexCount;

    void Add(uint16 sample, double weight) noexcept {
        samples[count] = sample;
        weights[count] = weight;
        ++count;
    }

    uint16 samples[MaxCount] = {};
    double weights[MaxCount] = {};
    uint32 count = 0;
};

inline double Dot(Vec2d left, Vec2d right) noexcept {
    return left.x * right.x + left.y * right.y;
}

inline double Cross(Vec2d left, Vec2d right) noexcept {
    return left.x * right.y - left.y * right.x;
}

// 여러 선분 가운데 점에서 가장 가까운 곳을 찾는다. scale은 거리를 잴 때 축마다 곱하는 값이다.
// (1, 1)이면 범위로 나눈 좌표, 축의 폭이면 축의 원래 단위로 잰다.
class ClosestSegment {
public:
    ClosestSegment(Vec2d point, Vec2d scale) noexcept : point_(point), scale_(scale) {
    }

    // 거리가 같으면 먼저 넣은 선분이다.
    void Test(uint32 id, Vec2d start, Vec2d end) noexcept;

    uint32 Id() const noexcept {
        return id_;
    }

    // 선분의 시작에서 0, 끝에서 1이다.
    double Fraction() const noexcept {
        return fraction_;
    }

private:
    Vec2d point_;
    Vec2d scale_;
    double distance_ = NumericLimits<double>::Max();
    double fraction_ = 0.0;
    uint32 id_ = 0;
};

// 직선 위의 자리 offset에서 이웃한 두 표본을 섞는다. 양 끝을 넘으면 끝 표본이다.
BlendedSamples BlendOnLine(const AnimationBlendLayout& layout, double offset) noexcept;

// 삼각형들이 덮는 영역에서 point에 가장 가까운 곳의 표본을 섞는다. 영역 밖에서의 거리는
// outsideScale로 잰다. triangle은 검색의 시작점이고 끝난 곳으로 바뀐다.
//
// 계약: layout.triangles가 비어 있지 않다.
BlendedSamples BlendInTriangles(const AnimationBlendLayout& layout, Vec2d point, Vec2d outsideScale,
                                uint32& triangle) noexcept;

} // namespace rocks::animation_blend_detail
