#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>

// 프레임 생성 self-test(optical flow, 보간)가 같이 쓰는 그림이다(Docs/Design/Renderer 57.9절).
// 창보다 크게 만들어 두고 창이 보여 주는 자리를 옮기면 움직임의 정답을 아는 프레임 열이 된다.
//
// 사용 예:
//   frame_generation_test::Pattern pattern(allocator);
//   pattern.Build(1, windowSize, 0.0f, 0.4f);
//   const float value = pattern.At(x + offset.x, y + offset.y);
namespace sandbox::frame_generation_test {

// 그림을 옮길 수 있는 가장 먼 자리다.
inline constexpr rocks::IntVec2 LargestOffset(512, 256);

// 자리마다의 [0, 1) 난수다.
float LatticeValue(rocks::uint32 seed, rocks::uint32 x, rocks::uint32 y) noexcept;

// 창보다 큰 잡음 그림이다. 창은 이 그림의 offset 자리를 보여 준다.
class Pattern {
public:
    explicit Pattern(rocks::Allocator& allocator) noexcept : values_(allocator) {
    }

    // 그림의 밝기는 [low, low + range]다. 두 그림의 히스토그램을 다르게 만든다.
    bool Build(rocks::uint32 seed, rocks::IntVec2 window, float low, float range) noexcept;

    float At(rocks::int32 x, rocks::int32 y) const noexcept {
        return values_[static_cast<rocks::usize>(y) * static_cast<rocks::usize>(size_.x) +
                       static_cast<rocks::usize>(x)];
    }

private:
    rocks::IntVec2 size_;
    rocks::Array<float> values_;
};

} // namespace sandbox::frame_generation_test
