#include "VirtualShadowVisualizeExpectation.h"

#include <Core/Math/MathUtility.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_visualize_expectation {

// 셰이더의 색이다(VirtualShadowVisualize.rsf).
constexpr Vec3d DetailColors[] = {Vec3d(0.92, 0.30, 0.28), Vec3d(0.95, 0.60, 0.20),
                                  Vec3d(0.93, 0.88, 0.25), Vec3d(0.45, 0.82, 0.30),
                                  Vec3d(0.25, 0.80, 0.75), Vec3d(0.30, 0.55, 0.95),
                                  Vec3d(0.55, 0.40, 0.90), Vec3d(0.90, 0.45, 0.75)};
constexpr uint32 DetailColorCount = 8;
constexpr Vec3d KeptColor(0.20, 0.75, 0.25);
constexpr Vec3d MovingColor(0.20, 0.45, 0.95);
constexpr Vec3d RedrawnColor(0.95, 0.20, 0.15);
constexpr Vec3d CoarserColor(0.95, 0.85, 0.15);
constexpr Vec3d MissingColor(0.60, 0.15, 0.75);
constexpr Vec3d UnreadColor(0.45, 0.45, 0.45);
constexpr double OddPage = 0.8;
constexpr double PageEdge = 0.35;
constexpr double EdgeTexels = 4.0;
constexpr double Grazing = 0.6;
// 화면의 점을 float로 담는 오차(2^-24의 네 배를 거리에 곱한다)다.
constexpr double PositionError = 4.0 / 16777216.0;
// RGBA8의 반올림과 식의 오차다.
constexpr int32 ChannelTolerance = 2;

uint32 Pack(const Vec3d& color) noexcept {
    const auto channel = [](double value) noexcept {
        return static_cast<uint32>(math::Clamp(value, 0.0, 1.0) * 255.0 + 0.5);
    };
    return channel(color.x) | channel(color.y) << 8 | channel(color.z) << 16 | 0xFF000000u;
}

bool IsSame(uint32 left, uint32 right) noexcept {
    for (uint32 shift = 0; shift < 32; shift += 8) {
        const int32 a = static_cast<int32>((left >> shift) & 0xFFu);
        const int32 b = static_cast<int32>((right >> shift) & 0xFFu);
        if (math::Abs(a - b) > ChannelTolerance) {
            return false;
        }
    }

    return true;
}

usize IndexOf(const IntVec2& pixel) noexcept {
    return static_cast<usize>(pixel.y * VirtualShadowMaskWorld::ViewWidth + pixel.x);
}

// 페이지 안의 자리에 곱하는 밝기다.
double PatternOf(const VirtualShadowVisualizeSource::Reading& reading) noexcept {
    constexpr double Last =
        static_cast<double>(render::virtual_shadow_layout::VirtualShadowPageTexels) - EdgeTexels;
    const Vec2d& texel = reading.texelInPage;
    if (texel.x < EdgeTexels || texel.y < EdgeTexels || texel.x >= Last || texel.y >= Last) {
        return PageEdge;
    }

    return ((reading.readPage.x + reading.readPage.y) & 1) != 0 ? OddPage : 1.0;
}

} // namespace virtual_shadow_visualize_expectation

VirtualShadowVisualizeExpectation::VirtualShadowVisualizeExpectation(
    Allocator& allocator, const VirtualShadowVisualizeSource& source) noexcept
    : source_(source), receiver_(source.World()), states_(allocator) {
}

bool VirtualShadowVisualizeExpectation::Compute(render::VirtualShadowVisualization mode) noexcept {
    states_.Clear();
    if (!states_.TryResize(VirtualShadowMaskWorld::ViewPixels)) {
        return false;
    }

    for (int32 y = 0; y < VirtualShadowMaskWorld::ViewHeight; ++y) {
        for (int32 x = 0; x < VirtualShadowMaskWorld::ViewWidth; ++x) {
            ComputePixel(mode, IntVec2(x, y));
        }
    }

    return true;
}

void VirtualShadowVisualizeExpectation::ComputePixel(render::VirtualShadowVisualization mode,
                                                     const IntVec2& pixel) noexcept {
    using namespace virtual_shadow_visualize_expectation;
    PixelState& state = states_[IndexOf(pixel)];
    state.compared = true;
    state.meaning = Meaning::Empty;
    const auto fill = [&state](uint32 color) noexcept {
        for (uint32& value : state.colors) {
            value = color;
        }
    };
    fill(Pack(Vec3d(0.0, 0.0, 0.0)));
    if (!(source_.World().PixelAt(pixel).depth > 0.0f)) {
        return;
    }

    VirtualShadowMaskReceiver::Surface surface;
    const bool lit = receiver_.LoadSurface(pixel, surface);
    const double facing =
        math::Abs(Dot(surface.normal, surface.position)) / surface.position.Length();
    const double shade = Grazing + (1.0 - Grazing) * facing;
    const VirtualShadowVisualizeSource::Choice choice =
        lit ? source_.Choose(pixel, surface) : VirtualShadowVisualizeSource::Choice{};
    if (choice.uncertain) {
        state.compared = false;
        return;
    }

    if (!choice.found) {
        state.meaning = Meaning::Unread;
        fill(Pack(UnreadColor * shade));
        return;
    }

    const Vec3d start = surface.position;
    const double error = PositionError * start.Length();
    for (uint32 place = 0; place < Places; ++place) {
        Meaning meaning = Meaning::Empty;
        if (place > 0) {
            const uint32 corner = place - 1;
            surface.position = start + Vec3d((corner & 1) != 0 ? error : -error,
                                             (corner & 2) != 0 ? error : -error,
                                             (corner & 4) != 0 ? error : -error);
        }

        state.colors[place] = Pack(ColorOf(mode, choice.light, surface, meaning) * shade);
        state.meaning = place == 0 ? meaning : state.meaning;
    }
}

Vec3d VirtualShadowVisualizeExpectation::ColorOf(render::VirtualShadowVisualization mode,
                                                 uint32 light,
                                                 const VirtualShadowMaskReceiver::Surface& surface,
                                                 Meaning& meaning) const noexcept {
    using namespace virtual_shadow_visualize_expectation;
    const VirtualShadowVisualizeSource::Reading reading = source_.Read(light, surface);
    if (!reading.found) {
        meaning = Meaning::Missing;
        return MissingColor;
    }

    if (mode == render::VirtualShadowVisualization::Detail) {
        meaning = Meaning::Detail;
        return DetailColors[reading.level % DetailColorCount] * PatternOf(reading);
    }

    if (reading.coarser > 0) {
        meaning = Meaning::Coarser;
        return CoarserColor;
    }

    switch (source_.Pages().DrawOf(reading.map, reading.mip, reading.page)) {
    case VirtualShadowMaskPages::Draw::Kept:
        meaning = Meaning::Kept;
        return KeptColor;
    case VirtualShadowMaskPages::Draw::Moving:
        meaning = Meaning::Moving;
        return MovingColor;
    case VirtualShadowMaskPages::Draw::Redrawn:
        break;
    }

    meaning = Meaning::Redrawn;
    return RedrawnColor;
}

uint32 VirtualShadowVisualizeExpectation::ColorAt(const IntVec2& pixel) const noexcept {
    const PixelState& state = states_[virtual_shadow_visualize_expectation::IndexOf(pixel)];
    return state.compared ? state.colors[0] : 0;
}

VirtualShadowVisualizeExpectation::Difference
VirtualShadowVisualizeExpectation::Compare(Span<const uint32> actual,
                                           const IntVec2& size) const noexcept {
    using namespace virtual_shadow_visualize_expectation;
    Difference result;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            // 그 화소의 가운데가 든 그리기 화소다.
            const IntVec2 pixel((2 * x + 1) * VirtualShadowMaskWorld::ViewWidth / (2 * size.x),
                                (2 * y + 1) * VirtualShadowMaskWorld::ViewHeight / (2 * size.y));
            const PixelState& state = states_[IndexOf(pixel)];
            if (!state.compared) {
                continue;
            }

            const uint32 color = actual[static_cast<usize>(y * size.x + x)];
            bool same = false;
            for (const uint32 accepted : state.colors) {
                same = same || IsSame(color, accepted);
            }

            ++result.pixels;
            ++result.counts[static_cast<uint32>(state.meaning)];
            if (!same) {
                if (result.different == 0) {
                    result.pixel = IntVec2(x, y);
                    result.actual = color;
                    result.expected = state.colors[0];
                }

                ++result.different;
            }
        }
    }

    return result;
}

} // namespace sandbox
