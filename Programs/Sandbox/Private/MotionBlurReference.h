#pragma once

#include "PostTestImages.h"

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Renderer/PostMotionBlur.h>

// motion blur pass의 CPU 참조다(Docs/Design/Renderer 51.6.5·51.6.6절 PP3b — 셰이더
// /Engine/Private/PostProcess/MotionBlur/). pass마다 앞 pass의 readback을 입력으로 받아 texel
// 하나를 계산하므로 오차가 쌓이지 않는다. 비교와 고르기의 순서는 셰이더와 같다.
namespace sandbox::motion_blur_test {

using post_test::Image;

// 직교 좌표 벡터다.
struct Vector {
    float x = 0.0f;
    float y = 0.0f;

    float Length() const noexcept;
};

// 펴진 velocity 한 픽셀이다.
struct FlatPixel {
    float reach = 0.0f;
    // [−π, π]다.
    float angle = 0.0f;
    float depth = 0.0f;
    // 렌즈 왜곡으로 고른 픽셀이 이웃과의 경계에 아주 가까운가다(장치마다 갈릴 수 있다).
    bool edge = false;
};

struct FlattenSource {
    const Image* depth = nullptr;
    const Image* velocity = nullptr;
    rocks::IntVec2 rectMin;
    rocks::Vec4 depthTransform;
    rocks::Mat4d clipToPrevClip = rocks::Mat4d::Identity();
    const rocks::render::MotionBlurPlan* plan = nullptr;
    // 색이 렌즈 왜곡한 화면이면 그 LUT다(54.8절 TS5c). 아니면 null이다.
    const Image* lut = nullptr;
};

FlatPixel FlattenReference(const FlattenSource& source, rocks::int32 x, rocks::int32 y) noexcept;

// 펴진 velocity 텍스처의 texel이다.
FlatPixel LoadFlat(const Image& flat, rocks::int32 x, rocks::int32 y) noexcept;

// 타일 하나의 움직임 범위(색 픽셀)다. 방향이 하나면 second는 0이다.
struct TileRange {
    Vector smallest;
    Vector largest;
    Vector second;
};

struct TileImages {
    const Image* range0 = nullptr;
    // 방향이 하나면 null이다.
    const Image* range1 = nullptr;
};

TileRange LoadTile(const TileImages& tiles, rocks::int32 x, rocks::int32 y) noexcept;

TileRange ReduceReference(const Image& flat, const rocks::render::MotionBlurPlan& plan,
                          rocks::int32 x, rocks::int32 y) noexcept;

// 넓힌 타일이다. edge는 이 타일 가운데가 어떤 이웃의 사각형 가장자리에 아주 가까운가다(장치마다
// 갈릴 수 있다).
struct SpreadTile {
    TileRange range;
    bool edge = false;
};

SpreadTile SpreadReference(const TileImages& tiles, const rocks::render::MotionBlurPlan& plan,
                           rocks::int32 x, rocks::int32 y) noexcept;

struct FilterSource {
    const Image* color = nullptr;
    rocks::IntVec2 rectMin;
    const Image* flat = nullptr;
    TileImages tiles;
    bool propagateAlpha = false;
    const rocks::render::MotionBlurPlan* plan = nullptr;
};

// 색 타일의 등급(0–4)이다.
rocks::uint32 TileClassReference(const FilterSource& source, rocks::int32 x,
                                 rocks::int32 y) noexcept;

// 흐린 결과의 8 × 8 group 하나를 out(64 픽셀, 행 우선)에 계산한다. 사각형 밖 픽셀은 0이다.
struct FilterGroup {
    float pixels[64][4];
};

void FilterReference(const FilterSource& source, rocks::int32 groupX, rocks::int32 groupY,
                     FilterGroup& out) noexcept;

} // namespace sandbox::motion_blur_test
