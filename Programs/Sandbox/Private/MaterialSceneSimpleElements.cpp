#include "MaterialSceneSimpleElements.h"

#include <Core/Math/Color.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <stdio.h>
#include <string.h>

// 장면 X(단순 요소 일반 경로 — Docs/Design/Renderer 39.5a절 RS13a) 요소·CPU 참조다.
namespace sandbox {

namespace {

using rocks::render::RenderSimpleColor;
using rocks::render::RenderSimpleLine;
using rocks::render::RenderSimplePoint;

constexpr rocks::uint32 SimpleRed = RenderSimpleColor(230, 30, 30);
constexpr rocks::uint32 SimpleGreen = RenderSimpleColor(30, 220, 40);
constexpr rocks::uint32 SimpleBlue = RenderSimpleColor(40, 60, 235);
constexpr rocks::uint32 SimpleYellow = RenderSimpleColor(240, 220, 20);
constexpr rocks::uint32 SimpleMagenta = RenderSimpleColor(220, 30, 210);
// 두께 5 선과 크기 6 점이다.
constexpr float SimpleThickLine = 5.0f;
constexpr float SimplePointSize = 6.0f;

const RenderSimpleLine WorldLines[] = {
    // 상자 뒤(가운데 |y| < 80이 가려진다).
    {rocks::Vec3d(500.0, -120.0, 10.0), rocks::Vec3d(500.0, 120.0, 10.0), SimpleRed, 0.0f},
    // 상자 앞.
    {rocks::Vec3d(300.0, -120.0, -20.0), rocks::Vec3d(300.0, 120.0, -20.0), SimpleGreen, 0.0f},
    // 상자 앞 두께 5.
    {rocks::Vec3d(300.0, -120.0, 30.0), rocks::Vec3d(300.0, 120.0, 30.0), SimpleBlue,
     SimpleThickLine}};
const RenderSimplePoint WorldPoints[] = {
    {rocks::Vec3d(300.0, 80.0, 0.0), SimpleMagenta, SimplePointSize}};
const RenderSimpleLine ForegroundLines[] = {
    // 상자 뒤지만 Foreground라 늘 보인다.
    {rocks::Vec3d(500.0, -120.0, -10.0), rocks::Vec3d(500.0, 120.0, -10.0), SimpleYellow, 0.0f}};

// sprite(39.5c절 RS13c): 상자 앞(x 300) 아래쪽이라 위쪽 절반이 상자 앞면에 걸치고 선 표본과 겹치지
// 않는다. 색은 선 파랑과 다른 파랑이다.
const rocks::Vec3d SpritePosition(300.0, 0.0, -48.0);
// world 반 크기(x 300 — 거리 200 cm, 90° 시야 256 픽셀에서 32 × 32 픽셀)다.
constexpr float SpriteHalfSize = 25.0f;
constexpr rocks::uint32 SpriteBlue = RenderSimpleColor(30, 90, 250);
constexpr float SpriteMaskReference = 0.5f;
// 표본은 sprite 가운데에서 가로 ±8 픽셀(텍셀 경계 안쪽), 세로 12 픽셀 위(상자 앞면)다. 비교 기준은
// 같은 줄 sprite 오른쪽 밖 22 픽셀(상자 앞면 안)이다.
constexpr rocks::int32 SpriteSampleX = 8;
constexpr rocks::int32 SpriteSampleUp = 12;
constexpr rocks::int32 SpriteReferenceX = 22;
constexpr rocks::uint8 TexelOpaque = 255;

// 삼각형(39.5d절 RS13d1): 꼭짓점 하나는 상자 앞(x 320), 둘은 상자 안(x 440)이다. 화면에서 선 표본·
// 점·sprite, 상자 뒤 빨간 선의 가려진 표본(세로 +3)과 겹치지 않는다(가로 ±27 픽셀, 세로 +9..+15
// 픽셀). 표본은 무게 중심 좌표로 고른 앞 점 (x 338)과 상자 안 점(x 416)이다.
constexpr rocks::uint32 SimpleOrange = RenderSimpleColor(250, 140, 20);
const rocks::render::RenderSimpleTriangle WorldTriangles[] = {
    rocks::render::RenderSimpleTriangle::Solid(rocks::Vec3d(320.0, 0.0, 15.0),
                                               rocks::Vec3d(440.0, -70.0, 40.0),
                                               rocks::Vec3d(440.0, 70.0, 40.0), SimpleOrange)};
// 그룹 가림 표본(39.5f절)이다: 상자 위 빈 자리에서 앞(x 300)과 뒤(x 340)가 겹친다. 표본은 앞
// 삼각형의 무게 중심이고, 뒤 삼각형도 그 픽셀을 덮는다.
constexpr rocks::uint32 SimpleTeal = RenderSimpleColor(20, 170, 160);
constexpr rocks::uint32 SimplePurple = RenderSimpleColor(120, 40, 200);
const rocks::render::RenderSimpleTriangle GroupTriangles[] = {
    rocks::render::RenderSimpleTriangle::Solid(rocks::Vec3d(300.0, -60.0, 65.0),
                                               rocks::Vec3d(300.0, 60.0, 65.0),
                                               rocks::Vec3d(300.0, 0.0, 110.0), SimpleTeal),
    rocks::render::RenderSimpleTriangle::Solid(rocks::Vec3d(340.0, -60.0, 70.0),
                                               rocks::Vec3d(340.0, 60.0, 70.0),
                                               rocks::Vec3d(340.0, 0.0, 125.0), SimplePurple),
    // 얇은 메시처럼 1 mm 떨어진 앞뒤다. 뒤엣것이 나중이라, 가리는 삼각형끼리의 여유가 크면 비친다.
    rocks::render::RenderSimpleTriangle::Solid(rocks::Vec3d(300.0, 70.0, 65.0),
                                               rocks::Vec3d(300.0, 130.0, 65.0),
                                               rocks::Vec3d(300.0, 100.0, 110.0), SimpleTeal),
    rocks::render::RenderSimpleTriangle::Solid(rocks::Vec3d(300.1, 65.0, 60.0),
                                               rocks::Vec3d(300.1, 135.0, 60.0),
                                               rocks::Vec3d(300.1, 100.0, 120.0), SimplePurple)};
const rocks::Vec3d GroupSamplePoints[] = {rocks::Vec3d(300.0, 0.0, 80.0),
                                          rocks::Vec3d(300.0, 100.0, 80.0)};
constexpr double TriangleFrontWeight = 0.85;
constexpr double TriangleHiddenWeight = 0.2;

// 삼각형 위 점(첫 꼭짓점 무게 weight, 나머지 둘은 같은 무게)이다.
rocks::Vec3d TrianglePoint(double weight) noexcept {
    const rocks::render::RenderSimpleTriangle& triangle = WorldTriangles[0];
    const double other = (1.0 - weight) * 0.5;
    return triangle.a * weight + triangle.b * other + triangle.c * other;
}

constexpr rocks::uint32 TexelChannels = 4;

// 선 위 표본 매개변수다(가림 경계 |y| = 80에서 6 픽셀 넘게 떨어진다).
constexpr double SampleParameters[] = {0.05, 0.25, 0.5, 0.75, 0.95};
// 장면 색 허용 오차(선형)다.
constexpr double SimpleColorTolerance = 0.02;
// 1픽셀 선은 래스터 규칙으로 한 픽셀 어긋날 수 있어 이웃(반경 1)을 본다.
constexpr rocks::int32 SimpleNeighborhood = 1;
// 두께·크기 안쪽·바깥쪽 거리(픽셀)다.
constexpr rocks::int32 ThickInside = 2;
constexpr rocks::int32 ThickOutside = 4;
constexpr rocks::int32 PointInside = 2;
constexpr rocks::int32 PointOutside = 5;
constexpr rocks::uint32 ChannelBits = 8;

// sRGB 8비트 색의 채널 하나를 선형 값으로 바꾼다(Core 정확 decode — 셰이더 SrgbToLinear와 같은 식).
double ChannelOf(rocks::uint32 color, rocks::uint32 channel) noexcept {
    const rocks::Color encoded(static_cast<rocks::uint8>(color & 0xFFu),
                               static_cast<rocks::uint8>((color >> ChannelBits) & 0xFFu),
                               static_cast<rocks::uint8>((color >> (2 * ChannelBits)) & 0xFFu));
    const rocks::LinearColor linear = rocks::LinearColor::FromSRGB(encoded);
    return channel == 0 ? linear.r : channel == 1 ? linear.g : linear.b;
}

double HalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

// 픽셀 (x, y)가 color(선형)인가다(밖은 거짓).
bool PixelIs(const rocks::Array<rocks::uint8>& image, rocks::IntVec2 size, rocks::int32 x,
             rocks::int32 y, rocks::uint32 color) noexcept {
    if (x < 0 || y < 0 || x >= size.x || y >= size.y) {
        return false;
    }

    const rocks::usize pixel = static_cast<rocks::usize>(y) * size.x + x;
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        if (rocks::math::Abs(HalfAt(image, pixel * 4 + channel) - ChannelOf(color, channel)) >
            SimpleColorTolerance) {
            return false;
        }
    }

    return true;
}

bool NeighborhoodHas(const rocks::Array<rocks::uint8>& image, rocks::IntVec2 size, rocks::int32 x,
                     rocks::int32 y, rocks::uint32 color) noexcept {
    for (rocks::int32 dy = -SimpleNeighborhood; dy <= SimpleNeighborhood; ++dy) {
        for (rocks::int32 dx = -SimpleNeighborhood; dx <= SimpleNeighborhood; ++dx) {
            if (PixelIs(image, size, x + dx, y + dy, color)) {
                return true;
            }
        }
    }

    return false;
}

// world 점의 픽셀이다(viewport — y 아래).
rocks::IntVec2 PixelOf(const rocks::render::RenderView& view, const rocks::Vec3d& world) noexcept {
    const rocks::Vec3d relative = world - view.cameraLocation;
    const rocks::Vec4d clip = view.translatedWorldToClip.TransformVector4(
        rocks::Vec4d(relative.x, relative.y, relative.z, 1.0));
    const double x = (clip.x / clip.w * 0.5 + 0.5) * view.renderSize.x + view.viewRectMin.x;
    const double y = (clip.y / clip.w * -0.5 + 0.5) * view.renderSize.y + view.viewRectMin.y;
    return rocks::IntVec2(static_cast<rocks::int32>(rocks::math::Floor(x)),
                          static_cast<rocks::int32>(rocks::math::Floor(y)));
}

// 카메라 → 점 광선이 점 앞에서 상자에 닿는가다(slab).
bool OccludedByCube(const rocks::Vec3d& camera, const rocks::Vec3d& point) noexcept {
    const rocks::Vec3d direction = point - camera;
    double near = 0.0;
    double far = 1.0;
    const double origin[3] = {camera.x, camera.y, camera.z};
    const double delta[3] = {direction.x, direction.y, direction.z};
    const double center[3] = {SimpleSceneCubeCenter.x, SimpleSceneCubeCenter.y,
                              SimpleSceneCubeCenter.z};
    for (int axis = 0; axis < 3; ++axis) {
        const double low = center[axis] - SimpleSceneCubeHalf;
        const double high = center[axis] + SimpleSceneCubeHalf;
        if (rocks::math::Abs(delta[axis]) < 1.0e-12) {
            if (origin[axis] < low || origin[axis] > high) {
                return false;
            }

            continue;
        }

        double t0 = (low - origin[axis]) / delta[axis];
        double t1 = (high - origin[axis]) / delta[axis];
        if (t0 > t1) {
            const double swap = t0;
            t0 = t1;
            t1 = swap;
        }

        near = rocks::math::Max(near, t0);
        far = rocks::math::Min(far, t1);
    }

    return near < far && near < 1.0;
}

} // namespace

rocks::Span<const rocks::render::RenderSimpleLine> SimpleSceneWorldLines() noexcept {
    return WorldLines;
}

rocks::Span<const rocks::render::RenderSimplePoint> SimpleSceneWorldPoints() noexcept {
    return WorldPoints;
}

rocks::Span<const rocks::render::RenderSimpleLine> SimpleSceneForegroundLines() noexcept {
    return ForegroundLines;
}

rocks::Span<const rocks::render::RenderSimpleTriangle> SimpleSceneWorldTriangles() noexcept {
    return WorldTriangles;
}

rocks::Span<const rocks::render::RenderSimpleTriangle> SimpleSceneGroupTriangles() noexcept {
    return GroupTriangles;
}

void FillSimpleSceneSpriteTexels(rocks::uint8 (&texels)[SimpleSceneSpriteTextureBytes]) noexcept {
    for (rocks::uint32 y = 0; y < SimpleSceneSpriteTextureSize; ++y) {
        for (rocks::uint32 x = 0; x < SimpleSceneSpriteTextureSize; ++x) {
            rocks::uint8* texel = texels + (y * SimpleSceneSpriteTextureSize + x) * TexelChannels;
            texel[0] = TexelOpaque;
            texel[1] = TexelOpaque;
            texel[2] = TexelOpaque;
            texel[3] = x < SimpleSceneSpriteTextureSize / 2 ? TexelOpaque : 0;
        }
    }
}

rocks::render::RenderSimpleSprite
SimpleSceneSprite(rocks::render::RenderTextureRef texture) noexcept {
    rocks::render::RenderSimpleSprite sprite;
    sprite.position = SpritePosition;
    sprite.texture = texture;
    sprite.sizeX = SpriteHalfSize;
    sprite.sizeY = SpriteHalfSize;
    sprite.color = SpriteBlue;
    sprite.maskReference = SpriteMaskReference;
    return sprite;
}

void CheckSimpleScene(const SimpleSceneReadback& run, SimpleSceneCheck check) noexcept {
    check(run.present, "scene X reads back");
    if (!run.present) {
        return;
    }

    const char* const names[2] = {"Forward+", "Deferred"};
    for (rocks::uint32 path = 0; path < 2; ++path) {
        const rocks::render::RenderView& view = path == 0 ? run.forwardView : run.deferredView;
        const rocks::Array<rocks::uint8>& image = path == 0 ? run.forwardColor : run.deferredColor;
        rocks::uint32 visible = 0;
        rocks::uint32 occluded = 0;
        rocks::uint32 mismatches = 0;
        const auto checkLine = [&](const RenderSimpleLine& line, bool foreground) noexcept {
            for (const double t : SampleParameters) {
                const rocks::Vec3d point = line.start + (line.end - line.start) * t;
                const rocks::IntVec2 pixel = PixelOf(view, point);
                const bool hidden = !foreground && OccludedByCube(view.cameraLocation, point);
                const bool drawn = NeighborhoodHas(image, run.size, pixel.x, pixel.y, line.color);
                visible += hidden ? 0u : 1u;
                occluded += hidden ? 1u : 0u;
                if (drawn == hidden) {
                    if (mismatches < 4) {
                        printf("    scene X %s line sample (%.0f, %.0f, %.0f) at (%d, %d): %s\n",
                               names[path], point.x, point.y, point.z, pixel.x, pixel.y,
                               hidden ? "drawn though occluded" : "missing");
                    }

                    ++mismatches;
                }
            }
        };
        for (const RenderSimpleLine& line : WorldLines) {
            checkLine(line, false);
        }

        for (const RenderSimpleLine& line : ForegroundLines) {
            checkLine(line, true);
        }

        // 두께 5 선(가로 — 화면 수직은 y): 가운데에서 ±2 픽셀은 선 색, ±4 픽셀은 아니다.
        const RenderSimpleLine& thick = WorldLines[2];
        const rocks::IntVec2 center = PixelOf(view, (thick.start + thick.end) * 0.5);
        const bool thickInside =
            PixelIs(image, run.size, center.x, center.y - ThickInside, thick.color) &&
            PixelIs(image, run.size, center.x, center.y + ThickInside, thick.color);
        const bool thickOutside =
            !PixelIs(image, run.size, center.x, center.y - ThickOutside, thick.color) &&
            !PixelIs(image, run.size, center.x, center.y + ThickOutside, thick.color);
        // 점(크기 6): 가운데 ±2 픽셀은 점 색, ±5 픽셀은 아니다.
        const RenderSimplePoint& point = WorldPoints[0];
        const rocks::IntVec2 dot = PixelOf(view, point.position);
        const bool pointInside =
            PixelIs(image, run.size, dot.x - PointInside, dot.y - PointInside, point.color) &&
            PixelIs(image, run.size, dot.x + PointInside, dot.y + PointInside, point.color);
        const bool pointOutside =
            !PixelIs(image, run.size, dot.x - PointOutside, dot.y, point.color) &&
            !PixelIs(image, run.size, dot.x + PointOutside, dot.y, point.color);
        printf("    scene X %s: visible samples %u, occluded samples %u, mismatches %u, thick %s, "
               "point %s\n",
               names[path], visible, occluded, mismatches,
               thickInside && thickOutside ? "ok" : "wrong",
               pointInside && pointOutside ? "ok" : "wrong");
        check(visible >= 15 && occluded >= 3 && mismatches == 0,
              "scene X simple element lines are occluded by scene depth (World) or drawn on top "
              "(Foreground)");
        check(thickInside && thickOutside, "scene X thick simple element line has its width");
        check(pointInside && pointOutside, "scene X simple element point has its size");

        // sprite: 왼쪽 반은 sprite 색, 오른쪽 반은 버려져 밖 상자 픽셀과 같다.
        const rocks::IntVec2 sprite = PixelOf(view, SpritePosition);
        const rocks::int32 row = sprite.y - SpriteSampleUp;
        const bool spriteLeft = PixelIs(image, run.size, sprite.x - SpriteSampleX, row, SpriteBlue);
        bool spriteRight = row >= 0 && sprite.x + SpriteReferenceX < run.size.x;
        for (rocks::uint32 channel = 0; spriteRight && channel < 3; ++channel) {
            const rocks::usize inside =
                static_cast<rocks::usize>(row) * run.size.x + sprite.x + SpriteSampleX;
            const rocks::usize outside =
                static_cast<rocks::usize>(row) * run.size.x + sprite.x + SpriteReferenceX;
            spriteRight =
                rocks::math::Abs(HalfAt(image, inside * 4 + channel) -
                                 HalfAt(image, outside * 4 + channel)) <= SimpleColorTolerance;
        }

        spriteRight =
            spriteRight && !PixelIs(image, run.size, sprite.x + SpriteSampleX, row, SpriteBlue);
        printf("    scene X %s sprite: opaque half %s, masked half %s\n", names[path],
               spriteLeft ? "ok" : "wrong", spriteRight ? "ok" : "wrong");
        check(spriteLeft, "scene X sprite draws its opaque texels with the sprite color");
        check(spriteRight, "scene X sprite discards its texels below the mask reference");

        // 삼각형: 상자 앞 표본은 삼각형 색, 상자 안 표본은 가려진다.
        const rocks::Vec3d front = TrianglePoint(TriangleFrontWeight);
        const rocks::Vec3d hidden = TrianglePoint(TriangleHiddenWeight);
        const bool frontOk = !OccludedByCube(view.cameraLocation, front) &&
                             OccludedByCube(view.cameraLocation, hidden);
        const rocks::IntVec2 frontPixel = PixelOf(view, front);
        const rocks::IntVec2 hiddenPixel = PixelOf(view, hidden);
        const bool triangleFront =
            frontOk && PixelIs(image, run.size, frontPixel.x, frontPixel.y, SimpleOrange);
        const bool triangleHidden =
            !NeighborhoodHas(image, run.size, hiddenPixel.x, hiddenPixel.y, SimpleOrange);
        printf("    scene X %s triangle: front %s, hidden %s\n", names[path],
               triangleFront ? "ok" : "wrong", triangleHidden ? "ok" : "wrong");
        check(triangleFront && triangleHidden,
              "scene X simple element triangle is occluded by scene depth where it is behind");
    }
}

namespace {

// 표시 바이트(sRGB) 차 허용이다(장치 부호화 반올림 — 채널 ±1, 어두운 색은 두 번 반올림 ±2).
constexpr rocks::int32 DisplayExactTolerance = 1;
constexpr rocks::int32 DisplayDarkTolerance = 2;
constexpr float OccludedScale = 0.5f;

bool DisplayIs(const rocks::Array<rocks::uint8>& image, rocks::IntVec2 size, rocks::int32 x,
               rocks::int32 y, rocks::uint8 r, rocks::uint8 g, rocks::uint8 b,
               rocks::int32 tolerance) noexcept {
    if (x < 0 || y < 0 || x >= size.x || y >= size.y) {
        return false;
    }

    const rocks::uint8* pixel = image.Data() + (static_cast<rocks::usize>(y) * size.x + x) * 4;
    return rocks::math::Abs(static_cast<rocks::int32>(pixel[0]) - r) <= tolerance &&
           rocks::math::Abs(static_cast<rocks::int32>(pixel[1]) - g) <= tolerance &&
           rocks::math::Abs(static_cast<rocks::int32>(pixel[2]) - b) <= tolerance;
}

bool DisplayNeighborhoodHas(const rocks::Array<rocks::uint8>& image, rocks::IntVec2 size,
                            rocks::IntVec2 center, rocks::Color color,
                            rocks::int32 tolerance) noexcept {
    for (rocks::int32 dy = -SimpleNeighborhood; dy <= SimpleNeighborhood; ++dy) {
        for (rocks::int32 dx = -SimpleNeighborhood; dx <= SimpleNeighborhood; ++dx) {
            if (DisplayIs(image, size, center.x + dx, center.y + dy, color.r, color.g, color.b,
                          tolerance)) {
                return true;
            }
        }
    }

    return false;
}

rocks::Color ColorOf(rocks::uint32 packed) noexcept {
    return rocks::Color(static_cast<rocks::uint8>(packed & 0xFFu),
                        static_cast<rocks::uint8>((packed >> ChannelBits) & 0xFFu),
                        static_cast<rocks::uint8>((packed >> (2 * ChannelBits)) & 0xFFu));
}

// 가려진 편집 선의 표시 색(선형 × 0.5 → sRGB)이다.
rocks::Color DarkOf(rocks::uint32 packed) noexcept {
    const rocks::LinearColor linear = rocks::LinearColor::FromSRGB(ColorOf(packed));
    return rocks::LinearColor(linear.r * OccludedScale, linear.g * OccludedScale,
                              linear.b * OccludedScale, 1.0f)
        .ToSRGB();
}

} // namespace

void CheckSimpleSceneComposite(const SimpleSceneReadback& normal,
                               const SimpleSceneReadback& composite, SimpleSceneMode mode,
                               SimpleSceneCheck check) noexcept {
    check(normal.present && composite.present, "scene X composite runs read back");
    if (!normal.present || !composite.present) {
        return;
    }

    const bool editor = mode == SimpleSceneMode::Editor;
    const bool gameView = mode == SimpleSceneMode::EditorOnGameView;
    const char* const label = editor ? "editor" : gameView ? "editor on game view" : "debug";
    if (gameView) {
        check(composite.editorPasses == 0 && composite.debugPasses == 0,
              "scene X has no editor composite pass in a game view");
    } else {
        check(editor ? composite.editorPasses == 2 : composite.debugPasses == 2,
              "scene X composites the simple elements once per view");
    }

    check(composite.groupDepthPasses == (editor ? 2u : 0u),
          "scene X adds a group depth pass only for views with a group occluder");
    const char* const names[2] = {"Forward+", "Deferred"};
    for (rocks::uint32 path = 0; path < 2; ++path) {
        const rocks::render::RenderView& view =
            path == 0 ? composite.forwardView : composite.deferredView;
        const rocks::Array<rocks::uint8>& display =
            path == 0 ? composite.forwardDisplay : composite.deferredDisplay;
        const rocks::Array<rocks::uint8>& normalDisplay =
            path == 0 ? normal.forwardDisplay : normal.deferredDisplay;
        rocks::uint32 exact = 0;
        rocks::uint32 dithered = 0;
        rocks::uint32 mismatches = 0;
        rocks::uint32 toneMapped = 0;
        const auto checkLine = [&](const RenderSimpleLine& line, bool foreground) noexcept {
            const rocks::Color color = ColorOf(line.color);
            for (const double t : SampleParameters) {
                const rocks::Vec3d point = line.start + (line.end - line.start) * t;
                const rocks::IntVec2 pixel = PixelOf(view, point);
                // UE와 같다(렌더러 개정 485): 가려진 World는 두 수집 모두 버리고, 장면 뒤
                // Foreground는 편집 수집만 어둡게 dither하고 디버그 수집은 그대로 그린다.
                const bool behind = OccludedByCube(view.cameraLocation, point);
                const bool hidden = !foreground && behind;
                const bool dimmed = foreground && behind && editor;
                const bool drawn = DisplayNeighborhoodHas(display, composite.size, pixel, color,
                                                          DisplayExactTolerance);
                bool ok = false;
                if (gameView) {
                    ok = !drawn;
                } else if (dimmed) {
                    const bool dark = DisplayNeighborhoodHas(
                        display, composite.size, pixel, DarkOf(line.color), DisplayDarkTolerance);
                    ok = dark && !drawn;
                    dithered += ok ? 1u : 0u;
                } else if (!hidden) {
                    ok = drawn;
                    exact += drawn ? 1u : 0u;
                    // 일반 run의 같은 자리는 tone map을 받아 입력 sRGB와 다르다(39.4절 (d)).
                    toneMapped += !DisplayNeighborhoodHas(normalDisplay, normal.size, pixel, color,
                                                          DisplayExactTolerance)
                                      ? 1u
                                      : 0u;
                } else {
                    ok = !drawn;
                }

                if (!ok) {
                    if (mismatches < 4) {
                        printf("    scene X %s %s sample (%.0f, %.0f, %.0f) at (%d, %d) %s\n",
                               label, names[path], point.x, point.y, point.z, pixel.x, pixel.y,
                               hidden ? "(occluded)" : "(visible)");
                    }

                    ++mismatches;
                }
            }
        };
        for (const RenderSimpleLine& line : WorldLines) {
            checkLine(line, false);
        }

        for (const RenderSimpleLine& line : ForegroundLines) {
            checkLine(line, true);
        }

        // sprite: 합성은 왼쪽 반이 입력 sRGB 그대로, 오른쪽 반은 버려져 밖 픽셀과 같다.
        const rocks::IntVec2 sprite = PixelOf(view, SpritePosition);
        const rocks::int32 row = sprite.y - SpriteSampleUp;
        const rocks::Color spriteColor = ColorOf(SpriteBlue);
        const bool spriteLeft =
            DisplayIs(display, composite.size, sprite.x - SpriteSampleX, row, spriteColor.r,
                      spriteColor.g, spriteColor.b, DisplayExactTolerance);
        bool spriteRight = row >= 0 && sprite.x + SpriteReferenceX < composite.size.x;
        if (spriteRight) {
            const rocks::uint8* reference =
                display.Data() +
                (static_cast<rocks::usize>(row) * composite.size.x + sprite.x + SpriteReferenceX) *
                    4;
            spriteRight = DisplayIs(display, composite.size, sprite.x + SpriteSampleX, row,
                                    reference[0], reference[1], reference[2], DisplayDarkTolerance);
        }

        const bool spriteOk = gameView ? !spriteLeft && spriteRight : spriteLeft && spriteRight;
        // 삼각형: 앞 표본은 입력 sRGB 그대로(게임 view는 없음), 가려진 표본은 그 색이 아니다.
        const rocks::Color orange = ColorOf(SimpleOrange);
        const rocks::IntVec2 frontPixel = PixelOf(view, TrianglePoint(TriangleFrontWeight));
        const rocks::IntVec2 hiddenPixel = PixelOf(view, TrianglePoint(TriangleHiddenWeight));
        const bool triangleFront = DisplayIs(display, composite.size, frontPixel.x, frontPixel.y,
                                             orange.r, orange.g, orange.b, DisplayExactTolerance);
        const bool triangleHidden = !DisplayNeighborhoodHas(display, composite.size, hiddenPixel,
                                                            orange, DisplayExactTolerance);
        const bool triangleOk = (gameView ? !triangleFront : triangleFront) && triangleHidden;
        // 그룹 가림(39.5f절): 편집 run은 켠 집합이라 앞 색, 디버그 run은 끈 집합이라 나중 색이다.
        const rocks::Color groupColor = ColorOf(editor ? SimpleTeal : SimplePurple);
        for (const rocks::Vec3d& sample : GroupSamplePoints) {
            const rocks::IntVec2 groupPixel = PixelOf(view, sample);
            const bool groupDrawn =
                DisplayIs(display, composite.size, groupPixel.x, groupPixel.y, groupColor.r,
                          groupColor.g, groupColor.b, DisplayExactTolerance);
            printf("    scene X %s %s group triangles at y %.0f: %s\n", label, names[path],
                   sample.y, groupDrawn ? "expected color" : "other color");
            check(gameView ? !groupDrawn : groupDrawn,
                  editor     ? "scene X group occluder keeps the front triangle"
                  : gameView ? "scene X draws no editor foreground triangle in a game view"
                             : "scene X foreground triangles without an occluder keep the later "
                               "one");
        }

        check(triangleOk, gameView ? "scene X draws no editor triangle in a game view"
                                   : "scene X composites the triangle with scene depth occlusion");
        printf("    scene X %s %s: exact %u, tone mapped in normal %u, dithered %u, mismatches %u, "
               "passes editor %u debug %u, sprite %s, triangle %s\n",
               label, names[path], exact, toneMapped, dithered, mismatches, composite.editorPasses,
               composite.debugPasses, spriteOk ? "ok" : "wrong", triangleOk ? "ok" : "wrong");
        check(spriteOk, gameView ? "scene X draws no editor sprite in a game view"
                                 : "scene X composites the sprite with its mask");
        check(mismatches == 0, gameView ? "scene X draws no editor simple element in a game view"
                                        : "scene X composite matches the scene depth occlusion");
        if (!gameView) {
            // 합성은 모든 보이는 표본이 입력 그대로다. 일반 경로는 tone map이 거의 항등인 색(밝은
            // 채도 색 일부)을 빼면 다르다 — 절반 이상 달라야 합성이 tone map을 우회한 것이다. 편집
            // 수집은 장면 뒤 Foreground 표본을 dither하므로(렌더러 개정 485) 그만큼 정확 표본이
            // 준다.
            check(exact + dithered >= 15 && toneMapped * 2 >= exact,
                  "scene X composite colors bypass tone mapping");
        }

        if (editor) {
            check(dithered >= 3, "scene X editor composite dithers occluded foreground lines");
        }
    }
}

} // namespace sandbox
