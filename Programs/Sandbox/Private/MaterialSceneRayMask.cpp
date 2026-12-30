#include "MaterialSceneRayMask.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

// 비교하는 픽셀과 구멍의 최소 수다. 적으면 장면이 비었다.
constexpr uint32 RayMaskMinimumPixels = 200;

double ChannelOf(const RayMaskSceneReadback::Frame& frame, int32 pixel, uint32 channel) noexcept {
    uint16 value = 0;
    platform::MemoryCopy(&value,
                         frame.color.Data() + static_cast<usize>(pixel) * 8 + usize{channel} * 2,
                         sizeof(value));
    return platform::PlatformMath::HalfToFloat(value);
}

// 래스터에서 마스크가 그린 픽셀이다. 광원이 없어 벽은 검다.
bool RasterSeesMask(const RayMaskSceneReadback& run, int32 pixel) noexcept {
    return ChannelOf(run.frames[RayMaskSceneRaster], pixel, 0) > 0.01;
}

// 법선 시각화에서 벽(법선 −X)이 아닌 픽셀이다. NaN도 벽이 아니다.
bool RaysSeeMask(const RayMaskSceneReadback& run, uint32 frame, int32 pixel) noexcept {
    const double error =
        math::Max(math::Max(math::Abs(ChannelOf(run.frames[frame], pixel, 0)),
                            math::Abs(ChannelOf(run.frames[frame], pixel, 1) - 0.5)),
                  math::Abs(ChannelOf(run.frames[frame], pixel, 2) - 0.5));
    return !(error < 0.01);
}

// 둘레 3 × 3이 모두 같은 픽셀이다. 구멍과 사각형의 경계를 뺀다.
bool IsRasterInterior(const RayMaskSceneReadback& run, int32 x, int32 y) noexcept {
    const bool center = RasterSeesMask(run, y * run.size + x);
    for (int32 offsetY = -1; offsetY <= 1; ++offsetY) {
        for (int32 offsetX = -1; offsetX <= 1; ++offsetX) {
            if (RasterSeesMask(run, (y + offsetY) * run.size + x + offsetX) != center) {
                return false;
            }
        }
    }

    return true;
}

bool MatchesRaster(const RayMaskSceneReadback& run, uint32 frame) noexcept {
    uint32 masked = 0;
    uint32 wrong = 0;
    for (int32 y = 1; y + 1 < run.size; ++y) {
        for (int32 x = 1; x + 1 < run.size; ++x) {
            if (!IsRasterInterior(run, x, y)) {
                continue;
            }

            const int32 pixel = y * run.size + x;
            const bool expected = RasterSeesMask(run, pixel);
            masked += expected ? 1u : 0u;
            wrong += RaysSeeMask(run, frame, pixel) == expected ? 0u : 1u;
        }
    }

    if (wrong != 0 || masked < RayMaskMinimumPixels) {
        printf("    frame %u: %u pixels differ from the raster, %u masked pixels\n", frame + 1,
               wrong, masked);
    }

    return wrong == 0 && masked >= RayMaskMinimumPixels;
}

// 래스터가 비운 구멍까지 막힌 면인가다. 사각형의 바깥은 두 프레임이 함께 정한다.
bool FillsTheHoles(const RayMaskSceneReadback& run, uint32 frame) noexcept {
    uint32 missing = 0;
    uint32 filled = 0;
    for (int32 y = 1; y + 1 < run.size; ++y) {
        for (int32 x = 1; x + 1 < run.size; ++x) {
            if (!IsRasterInterior(run, x, y)) {
                continue;
            }

            const int32 pixel = y * run.size + x;
            const bool seen = RaysSeeMask(run, frame, pixel);
            const bool drawn = RasterSeesMask(run, pixel);
            missing += drawn && !seen ? 1u : 0u;
            filled += !drawn && seen ? 1u : 0u;
        }
    }

    if (missing != 0 || filled < RayMaskMinimumPixels) {
        printf("    frame %u: %u masked pixels are missing, %u hole pixels are solid\n", frame + 1,
               missing, filled);
    }

    return missing == 0 && filled >= RayMaskMinimumPixels;
}

} // namespace

Mat4d RayMaskSceneTransform(uint32 object) noexcept {
    // 피치 90도인 사각형의 앞면이 카메라를 본다. 두 사각형의 법선은 벽과 다르다.
    const auto place = [](double scale, const Rotator<double>& rotation,
                          const Vec3d& position) noexcept {
        return Mat4d::Scale(Vec3d(scale, scale, 1.0)) * MakeRotation(rotation.ToQuaternion()) *
               Mat4d::Translation(position);
    };
    switch (object) {
    case RayMaskSceneWall:
        return place(16.0, Rotator<double>(90.0, 0.0, 0.0), Vec3d(550.0, 0.0, 0.0));
    case 1:
        return place(2.0, Rotator<double>(90.0, 25.0, 0.0), Vec3d(300.0, -130.0, 40.0));
    default:
        return place(2.0, Rotator<double>(65.0, 0.0, 0.0), Vec3d(300.0, 130.0, -40.0));
    }
}

void CheckRayMaskScene(const RayMaskSceneReadback& run, RayMaskSceneCheck check) noexcept {
    if (!run.traces) {
        return;
    }

    check(run.present && run.frames.Size() == RayMaskSceneFrames, "scene RM draws its frames");
    if (!run.present || run.frames.Size() != RayMaskSceneFrames) {
        return;
    }

    // (테이블, 아직 다 구하지 않은 테이블)의 수다.
    constexpr uint32 Expected[RayMaskSceneFrames][2] = {{0, 0}, {0, 0}, {1, 0},
                                                        {0, 0}, {1, 1}, {1, 0}};
    bool counts = true;
    // 앞의 두 프레임은 광선을 쏘지 않는다.
    for (uint32 frame = RayMaskSceneRays; frame < RayMaskSceneFrames; ++frame) {
        const RayMaskSceneReadback::Frame& drawn = run.frames[frame];
        const bool same = drawn.tables == Expected[frame][0] && drawn.waiting == Expected[frame][1];
        if (!same) {
            printf("    frame %u: %u opacity tables, %u waiting\n", frame + 1, drawn.tables,
                   drawn.waiting);
        }

        counts = counts && same;
    }

    check(counts, "scene RM shares one opacity table and evaluates it within the budget");
    check(MatchesRaster(run, RayMaskSceneRays),
          "scene RM rays pass through the holes that the raster leaves");
    check(FillsTheHoles(run, RayMaskSceneSolid),
          "scene RM rays see a solid surface without the opacity table");
    check(FillsTheHoles(run, RayMaskScenePartial),
          "scene RM rays see a solid surface until the opacity table is finished");
    check(MatchesRaster(run, RayMaskSceneFinished),
          "scene RM rays see the holes again when the opacity table is finished");
}

} // namespace sandbox
