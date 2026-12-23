#pragma once

#include "PostTestImages.h"

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Renderer/PostVisualizeMotion.h>

// 움직임 가시화 PS 둘의 CPU 참조다(Docs/Design/Renderer 51.6.8절 PP3d·PP3e — 셰이더
// /Engine/Private/PostProcess/VisualizeMotionBlur.rsf·VisualizeReprojection.rsf). 비교와 고르기의
// 순서는 셰이더와 같다.
namespace sandbox::visualize_motion_test {

using post_test::Image;

struct Source {
    const Image* depth = nullptr;
    // null이면 모두 카메라 움직임이다.
    const Image* velocity = nullptr;
    rocks::IntVec2 rectMin;
    rocks::IntVec2 rectSize;
    rocks::Mat4d clipToPrevClip = rocks::Mat4d::Identity();
    bool orthographic = false;
};

struct Motion {
    // 이전 자리에서 지금 자리로 온 viewport UV 벡터다.
    rocks::Vec2 delta;
    bool written = false;
    float deviceZ = 0.0f;
};

struct MotionBlurPixel {
    rocks::Vec3 color;
    // 화살표·점이 덮은 정도다(시험이 화살표를 실제로 보았는지 센다).
    float arrow = 0.0f;
    bool written = false;
    // 하늘이라 격자가 float 정밀도보다 잘다(격자를 켠 비교에서 뺀다).
    bool sky = false;
};

// x, y는 출력(size) 픽셀이다.
MotionBlurPixel MotionBlurReference(const Source& source,
                                    const rocks::render::MotionBlurVisualization& visualization,
                                    rocks::IntVec2 size, rocks::int32 x, rocks::int32 y) noexcept;

struct ReprojectionPixel {
    float color[4] = {};
    bool written = false;
};

// color는 출력과 같은 크기, previous는 이전 프레임 크기다.
ReprojectionPixel ReprojectionReference(const Source& source, const Image& color,
                                        const Image& previous, rocks::int32 x,
                                        rocks::int32 y) noexcept;

} // namespace sandbox::visualize_motion_test
