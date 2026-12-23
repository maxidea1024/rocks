#pragma once

#include "PostTestImages.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Renderer/PostVisualizeColorGrading.h>

// 색 보정 가시화(Docs/Design/Renderer 51.8.7절 PP5b)의 CPU 참조다. 셰이더와 같은 규칙을 double로
// 다시 계산한다.
namespace sandbox::color_scope_test {

class Reference {
public:
    explicit Reference(rocks::Allocator& allocator) noexcept
        : parade_(allocator), vector_(allocator), histogram_(allocator) {
    }

    // color의 모든 픽셀을 센다. 메모리가 모자라면 거짓이다.
    bool Count(const post_test::Image& color,
               const rocks::render::ColorScopeLayout& layout) noexcept;

    // 그림을 겹친 픽셀의 rgba다. covered는 그림이나 눈금 판이 덮은 픽셀인가다.
    void Pixel(const post_test::Image& color, rocks::int32 x, rocks::int32 y, float (&out)[4],
               bool& covered) const noexcept;

    // 가장 많은 픽셀이 든 vector scope 칸의 수다.
    rocks::uint32 LargestVectorCount() const noexcept;

private:
    void CountParade(rocks::int32 column, rocks::uint32 channel, float value) noexcept;
    void ParadeSample(rocks::int32 x, rocks::int32 y, double (&sum)[3]) const noexcept;
    void VectorSample(rocks::int32 x, rocks::int32 y, double (&sum)[3]) const noexcept;
    void HistogramSample(rocks::int32 x, rocks::int32 y, double (&sum)[3]) const noexcept;

    rocks::render::ColorScopeLayout layout_;
    rocks::Array<rocks::uint32> parade_;
    rocks::Array<rocks::uint32> vector_;
    rocks::Array<rocks::uint32> histogram_;
    rocks::uint32 largest_[3] = {};
};

} // namespace sandbox::color_scope_test
