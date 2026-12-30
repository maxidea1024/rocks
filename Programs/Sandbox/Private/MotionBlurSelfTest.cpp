#include "MotionBlurSelfTest.h"

#include "MotionBlurReference.h"
#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/LensDistortion.h>
#include <Renderer/LensDistortionGpu.h>
#include <Renderer/PostMotionBlur.h>
#include <Renderer/PostMotionBlurGpu.h>
#include <Renderer/RenderView.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using motion_blur_test::FilterGroup;
using motion_blur_test::FilterSource;
using motion_blur_test::FlatPixel;
using motion_blur_test::FlattenSource;
using motion_blur_test::SpreadTile;
using motion_blur_test::TileImages;
using motion_blur_test::TileRange;
using motion_blur_test::Vector;
using post_test::Image;

uint32 failures = 0;
const char* backendName = "";
const char* caseName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s motion blur (%s): %s\n", backendName, caseName, what);
    }
}

constexpr IntVec2 VelocitySize(186, 122);
constexpr IntVec2 UpsampledSize(279, 183);
// velocity 표지다(쓰지 않은 픽셀 — 카메라 움직임으로 채운다).
constexpr float VelocityMarker = 65504.0f;
constexpr float NearPlane = 10.0f;
constexpr float OrthoRange = 2000.0f;
constexpr uint32 ClassCount = 5;
// 문턱에 아주 가까워 장치마다 갈릴 수 있는 texel의 한도다.
constexpr uint32 TileMismatchLimit = 2;
constexpr float FilterMismatchLimit = 0.01f;

enum class Scene : uint8 {
    // 움직임이 다른 판 셋이다.
    Moving,
    // 카메라도 물체도 멈췄다.
    Still,
    // 움직이는 장면이고 색이 하나다.
    Constant
};

struct Case {
    const char* label;
    Scene scene;
    int32 quality;
    int32 directions;
    // 가장 긴 흐림(화면 폭의 %)이다. 색 폭의 절반에 곱해 타일 셋을 넘으면 그리기로 넓힌다.
    float max;
    bool separable;
    bool halfRes;
    bool upsampled;
    bool alpha;
    bool cameraMotion;
    bool orthographic;
    // 깊이·velocity와 색의 view 사각형 최솟점이다.
    IntVec2 rectMin;
    // 색이 렌즈 왜곡한 화면이다(54.8절 TS5c).
    bool lens = false;
};

constexpr Case Cases[] = {{"one direction", Scene::Moving, 4, 1, 40.0f, false, true, false, false,
                           true, false, IntVec2(0, 0)},
                          {"one direction, full resolution, offset rectangles", Scene::Moving, 3, 1,
                           40.0f, false, false, false, false, true, false, IntVec2(8, 5)},
                          {"long blur is drawn", Scene::Moving, 4, 1, 100.0f, false, true, false,
                           false, true, false, IntVec2(0, 0)},
                          {"two directions", Scene::Moving, 4, 2, 40.0f, false, true, false, false,
                           true, false, IntVec2(0, 0)},
                          {"two directions, long blur, separable, alpha", Scene::Moving, 2, 2,
                           100.0f, true, true, false, true, true, false, IntVec2(4, 6)},
                          {"upsampled color without camera motion", Scene::Moving, 4, 1, 30.0f,
                           false, true, true, false, false, false, IntVec2(0, 0)},
                          {"orthographic, lowest quality", Scene::Moving, 1, 1, 40.0f, false, true,
                           false, false, true, true, IntVec2(0, 0)},
                          {"constant color, two directions", Scene::Constant, 4, 2, 100.0f, false,
                           true, false, true, true, false, IntVec2(0, 0)},
                          {"constant color, one direction", Scene::Constant, 4, 1, 40.0f, false,
                           true, true, true, true, false, IntVec2(0, 0)},
                          {"still scene", Scene::Still, 4, 2, 40.0f, true, true, false, false, true,
                           false, IntVec2(2, 3)},
                          {"lens distortion", Scene::Moving, 4, 1, 40.0f, false, true, false, false,
                           true, false, IntVec2(8, 5), true},
                          {"lens distortion, upsampled color without camera motion", Scene::Moving,
                           4, 1, 30.0f, false, true, true, false, false, false, IntVec2(0, 0),
                           true}};

struct Outputs {
    explicit Outputs(Allocator& allocator) noexcept
        : depth(allocator), velocity(allocator), color(allocator), flat(allocator),
          tiles{Image(allocator), Image(allocator)}, spread{Image(allocator), Image(allocator)},
          blurred(allocator), lut(allocator) {
    }

    Image depth;
    Image velocity;
    Image color;
    Image flat;
    Image tiles[2];
    Image spread[2];
    Image blurred;
    Image lut;
};

// 판 하나의 화면 자리(비율)와 view 깊이(cm), 부호화 velocity다.
struct Board {
    float left;
    float top;
    float right;
    float bottom;
    float depth;
    float velocityX;
    float velocityY;
};

// 뒤의 판이 앞을 덮는다. velocity는 1/1024 단위라 half로 줄여도 그대로다.
constexpr Board Boards[] = {
    {0.10f, 0.20f, 0.40f, 0.50f, 200.0f, 226.0f / 1024.0f, 24.0f / 1024.0f},
    {0.70f, 0.10f, 0.92f, 0.60f, 300.0f, 0.0f, 0.0f},
    {0.60f, 0.70f, 0.95f, 0.95f, 420.0f, -90.0f / 1024.0f, -61.0f / 1024.0f},
    {0.35f, 0.42f, 0.55f, 0.80f, 120.0f, -31.0f / 1024.0f, 317.0f / 1024.0f}};
constexpr float BackgroundDepth = 800.0f;
// 이 위(화면 비율)는 하늘(device Z 0)이다.
constexpr float SkyHeight = 0.08f;
constexpr float ConstantColor[4] = {2.5f, 0.75f, 0.125f, 1.0f};

float DeviceZ(const Case& entry, float depth) noexcept {
    return entry.orthographic ? 1.0f - depth / OrthoRange : NearPlane / depth;
}

Vec4 DepthTransform(const Case& entry) noexcept {
    Mat4d viewToClip = Mat4d::Identity();
    if (entry.orthographic) {
        viewToClip.At(2, 2) = -1.0 / OrthoRange;
        viewToClip.At(3, 2) = 1.0;
    } else {
        viewToClip.At(2, 2) = 0.0;
        viewToClip.At(3, 2) = NearPlane;
        viewToClip.At(2, 3) = 1.0;
        viewToClip.At(3, 3) = 0.0;
    }

    return render::ComputeInvDeviceZToWorldZTransform(viewToClip);
}

// 카메라가 조금 옆으로 움직인 현재 → 이전 clip 행렬이다. 가까울수록 더 움직인다.
Mat4d CameraMotion(const Case& entry) noexcept {
    Mat4d matrix = Mat4d::Identity();
    if (entry.scene != Scene::Still) {
        matrix.At(3, 0) = 0.055;
        matrix.At(3, 1) = -0.021;
        matrix.At(2, 0) = 0.12;
        matrix.At(2, 3) = 0.03;
    }

    return matrix;
}

bool BuildSurfaces(const Case& entry, Outputs& out) noexcept {
    const IntVec2 extent(entry.rectMin.x + VelocitySize.x + 3, entry.rectMin.y + VelocitySize.y);
    if (!out.depth.Resize(extent, false) || !out.velocity.Resize(extent, true)) {
        return false;
    }

    for (int32 y = 0; y < extent.y; ++y) {
        for (int32 x = 0; x < extent.x; ++x) {
            const int32 localX = x - entry.rectMin.x;
            const int32 localY = y - entry.rectMin.y;
            const bool inside = localX >= 0 && localY >= 0 && localX < VelocitySize.x;
            const float u = (static_cast<float>(localX) + 0.5f) / VelocitySize.x;
            const float v = (static_cast<float>(localY) + 0.5f) / VelocitySize.y;
            float depth = BackgroundDepth;
            float velocityX = VelocityMarker;
            float velocityY = 0.0f;
            for (const Board& board : Boards) {
                if (u >= board.left && u < board.right && v >= board.top && v < board.bottom) {
                    depth = board.depth;
                    velocityX = entry.scene == Scene::Still ? 0.0f : board.velocityX;
                    velocityY = entry.scene == Scene::Still ? 0.0f : board.velocityY;
                }
            }

            // 면을 조금 울퉁불퉁하게 한다. 사각형 밖은 읽으면 드러나는 값이다.
            depth *= 1.0f + 0.004f * static_cast<float>((localX * 7 + localY * 3 + 1000) % 5);
            const bool sky = v < SkyHeight && depth > BackgroundDepth * 0.5f;
            const float deviceZ = sky && !entry.orthographic ? 0.0f : DeviceZ(entry, depth);
            out.depth.Set(x, y, 0, inside ? deviceZ : 1.0f);
            out.velocity.Set(x, y, 0, inside ? velocityX : 1.5f);
            out.velocity.Set(x, y, 1, inside ? velocityY : 1.5f);
            out.velocity.Set(x, y, 2, 0.0f);
            out.velocity.Set(x, y, 3, 0.0f);
        }
    }

    return true;
}

bool BuildColor(const Case& entry, IntVec2 size, Outputs& out) noexcept {
    const IntVec2 extent(entry.rectMin.x + size.x, entry.rectMin.y + size.y + 2);
    if (!out.color.Resize(extent, true)) {
        return false;
    }

    for (int32 y = 0; y < extent.y; ++y) {
        for (int32 x = 0; x < extent.x; ++x) {
            const int32 localX = x - entry.rectMin.x;
            const int32 localY = y - entry.rectMin.y;
            const bool inside = localX >= 0 && localY >= 0 && localY < size.y;
            // half로 줄여도 그대로인 값의 넓은 무늬다.
            const int32 checker = ((localX + 1024) / 12 + (localY + 1024) / 9) % 3;
            const float ramp = static_cast<float>((localX + localY + 1024) % 64) / 64.0f;
            const float pattern[4] = {checker == 0 ? 3.0f : 0.25f, 0.5f + ramp,
                                      checker == 1 ? 1.5f : 0.125f, checker == 2 ? 0.0f : 1.0f};
            for (uint32 channel = 0; channel < 4; ++channel) {
                const float value =
                    entry.scene == Scene::Constant ? ConstantColor[channel] : pattern[channel];
                out.color.Set(x, y, channel, inside ? value : 50.0f);
            }
        }
    }

    return true;
}

struct Context {
    Allocator& allocator;
    render::ShaderSet& set;
    const render::MotionBlurShaders& opened;
    const render::LensDistortionShaders& lens;
    const render::MotionBlurPlan& plan;
    const Case& entry;
    Outputs& out;
};

void CheckRejected(const Context& context, render::RenderGraph& graph, render::PipelineCache& cache,
                   const render::MotionBlurInputs& inputs) noexcept {
    render::MotionBlurPlan empty = context.plan;
    empty.maxSampleCount = 0;
    render::MotionBlurInputs bad[5] = {inputs, inputs, inputs, inputs, inputs};
    bad[0].plan = nullptr;
    bad[1].plan = &empty;
    bad[2].velocity = render::GraphTexture{};
    bad[3].sceneDepth = render::GraphTexture{};
    bad[4].viewRectMin = IntVec2(-1, 0);
    bool rejected = true;
    for (const render::MotionBlurInputs& entry : bad) {
        auto added = render::AddMotionBlurPasses(graph, cache, context.set, context.opened, entry);
        rejected &= !added && added.Error() == ErrorCode::InvalidArgument;
    }

    Check(rejected, "incomplete motion blur inputs are rejected with InvalidArgument");
}

void CheckRejectedFilter(const Context& context, render::RenderGraph& graph,
                         render::PipelineCache& cache, const render::MotionBlurInputs& inputs,
                         render::GraphTexture flat, const render::MotionBlurTiles& tiles) noexcept {
    render::MotionBlurInputs bad[2] = {inputs, inputs};
    bad[0].sceneColor = render::GraphTexture{};
    bad[1].colorExtent.x = inputs.colorRectMin.x + context.plan.colorSize.x - 1;
    bool rejected = true;
    for (const render::MotionBlurInputs& entry : bad) {
        auto added = render::AddMotionBlurFilterPasses(graph, cache, context.set, context.opened,
                                                       entry, flat, tiles);
        rejected &= !added && added.Error() == ErrorCode::InvalidArgument;
    }

    // 방향 수와 맞지 않는 타일이다.
    render::MotionBlurTiles other = tiles;
    other.range1 = tiles.range1.IsNull() ? tiles.range0 : render::GraphTexture{};
    auto added = render::AddMotionBlurFilterPasses(graph, cache, context.set, context.opened,
                                                   inputs, flat, other);
    rejected &= !added && added.Error() == ErrorCode::InvalidArgument;
    Check(rejected, "incomplete motion blur filter inputs are rejected with InvalidArgument");
}

bool AddPasses(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
               post_test::Captures& captures) noexcept {
    Context& context = *static_cast<Context*>(user);
    const render::MotionBlurPlan& plan = context.plan;
    Outputs& out = context.out;
    render::MotionBlurInputs inputs;
    inputs.plan = &plan;
    inputs.colorExtent = out.color.Size();
    inputs.colorRectMin = context.entry.rectMin;
    inputs.viewRectMin = context.entry.rectMin;
    inputs.depthTransform = DepthTransform(context.entry);
    inputs.clipToPrevClip = CameraMotion(context.entry);
    inputs.propagateAlpha = context.entry.alpha;
    if (!post_test::Upload(graph, context.allocator, out.color, "MotionBlurTestColor",
                           inputs.sceneColor) ||
        !post_test::Upload(graph, context.allocator, out.depth, "MotionBlurTestDepth",
                           inputs.sceneDepth) ||
        !post_test::Upload(graph, context.allocator, out.velocity, "MotionBlurTestVelocity",
                           inputs.velocity)) {
        return false;
    }

    CheckRejected(context, graph, cache, inputs);
    if (context.entry.lens) {
        render::ViewLensSettings settings;
        settings.paniniDistance = 1.0f;
        constexpr double TanHalfFovX = 1.5;
        const render::LensDistortionPlan lens = render::MakeLensDistortionPlan(
            settings, TanHalfFovX, TanHalfFovX * VelocitySize.y / VelocitySize.x, plan.colorSize);
        auto lut = render::AddLensDistortionLutPass(graph, cache, context.set, context.lens, lens);
        if (!lut || !captures.AddFloat(lut.Value(), out.lut, lens.lutSize)) {
            return false;
        }

        inputs.lensDistortionLut = lut.Value();
        inputs.lensDistortionLutSize = lens.lutSize;
        render::MotionBlurInputs unsized = inputs;
        unsized.lensDistortionLutSize = IntVec2(0, 0);
        auto added =
            render::AddMotionBlurFlattenPass(graph, cache, context.set, context.opened, unsized);
        Check(!added && added.Error() == ErrorCode::InvalidArgument,
              "a distortion LUT without a size is rejected");
    }

    auto flat = render::AddMotionBlurFlattenPass(graph, cache, context.set, context.opened, inputs);
    if (!flat) {
        return false;
    }

    auto tiles = render::AddMotionBlurTileReducePass(graph, cache, context.set, context.opened,
                                                     plan, flat.Value());
    if (!tiles) {
        return false;
    }

    auto spread = render::AddMotionBlurTileSpreadPasses(graph, cache, context.set, context.opened,
                                                        plan, tiles.Value());
    if (!spread) {
        return false;
    }

    CheckRejectedFilter(context, graph, cache, inputs, flat.Value(), spread.Value());
    auto blurred = render::AddMotionBlurFilterPasses(graph, cache, context.set, context.opened,
                                                     inputs, flat.Value(), spread.Value());
    if (!blurred) {
        return false;
    }

    return captures.Add(flat.Value(), out.flat, plan.velocitySize, true) &&
           captures.Add(tiles.Value().range0, out.tiles[0], plan.tileCount, true) &&
           captures.Add(tiles.Value().range1, out.tiles[1], plan.tileCount, true) &&
           captures.Add(spread.Value().range0, out.spread[0], plan.tileCount, true) &&
           captures.Add(spread.Value().range1, out.spread[1], plan.tileCount, true) &&
           captures.Add(blurred.Value(), out.blurred, plan.colorSize, true);
}

bool SameVector(const Vector& left, const Vector& right) noexcept {
    const Vector difference{left.x - right.x, left.y - right.y};
    return difference.Length() <= 0.02f + 0.004f * right.Length();
}

bool SameRange(const TileRange& left, const TileRange& right) noexcept {
    return SameVector(left.smallest, right.smallest) && SameVector(left.largest, right.largest) &&
           SameVector(left.second, right.second);
}

void CompareFlat(const Context& context) noexcept {
    const Outputs& out = context.out;
    FlattenSource source;
    source.depth = &out.depth;
    source.velocity = &out.velocity;
    source.rectMin = context.entry.rectMin;
    source.depthTransform = DepthTransform(context.entry);
    source.clipToPrevClip = CameraMotion(context.entry);
    source.plan = &context.plan;
    source.lut = context.entry.lens ? &out.lut : nullptr;
    uint32 wrong = 0;
    for (int32 y = 0; y < context.plan.velocitySize.y; ++y) {
        for (int32 x = 0; x < context.plan.velocitySize.x; ++x) {
            const FlatPixel expected = motion_blur_test::FlattenReference(source, x, y);
            const FlatPixel actual = motion_blur_test::LoadFlat(out.flat, x, y);
            const Vector expectedVector{expected.reach * math::Cos(expected.angle),
                                        expected.reach * math::Sin(expected.angle)};
            const Vector actualVector{actual.reach * math::Cos(actual.angle),
                                      actual.reach * math::Sin(actual.angle)};
            const bool same = SameVector(actualVector, expectedVector) &&
                              math::Abs(actual.depth - expected.depth) <= 0.002f * expected.depth;
            if (!same && !expected.edge && wrong++ == 0) {
                printf("    first flat mismatch (%d, %d): (%g, %g, %g), expected (%g, %g, %g)\n", x,
                       y, actual.reach, actual.angle, actual.depth, expected.reach, expected.angle,
                       expected.depth);
            }
        }
    }

    Check(wrong == 0, "flattened velocity and depth match the CPU reference");
}

void PrintTile(const char* what, int32 x, int32 y, const TileRange& actual,
               const TileRange& expected) noexcept {
    printf("    %s tile (%d, %d): (%g, %g) (%g, %g) (%g, %g), expected (%g, %g) (%g, %g) "
           "(%g, %g)\n",
           what, x, y, actual.smallest.x, actual.smallest.y, actual.largest.x, actual.largest.y,
           actual.second.x, actual.second.y, expected.smallest.x, expected.smallest.y,
           expected.largest.x, expected.largest.y, expected.second.x, expected.second.y);
}

TileImages MakeTiles(const Image (&images)[2]) noexcept {
    return TileImages{&images[0], images[1].Present() ? &images[1] : nullptr};
}

void CompareTiles(const Context& context) noexcept {
    const Outputs& out = context.out;
    const render::MotionBlurPlan& plan = context.plan;
    const TileImages tiles = MakeTiles(out.tiles);
    const TileImages spread = MakeTiles(out.spread);
    uint32 wrongTiles = 0;
    uint32 wrongSpread = 0;
    uint32 widened = 0;
    for (int32 y = 0; y < plan.tileCount.y; ++y) {
        for (int32 x = 0; x < plan.tileCount.x; ++x) {
            const TileRange reduced = motion_blur_test::ReduceReference(out.flat, plan, x, y);
            const TileRange actual = motion_blur_test::LoadTile(tiles, x, y);
            if (!SameRange(actual, reduced) && wrongTiles++ == 0) {
                PrintTile("reduced", x, y, actual, reduced);
            }

            const SpreadTile expected = motion_blur_test::SpreadReference(tiles, plan, x, y);
            const TileRange wide = motion_blur_test::LoadTile(spread, x, y);
            if (!expected.edge && !SameRange(wide, expected.range) && wrongSpread++ == 0) {
                PrintTile("spread", x, y, wide, expected.range);
            }

            widened += wide.largest.Length() > actual.largest.Length() + 1.0f ? 1 : 0;
        }
    }

    Check(wrongTiles <= TileMismatchLimit, "tile velocity ranges match the CPU reference");
    Check(wrongSpread <= TileMismatchLimit, "spread tile ranges match the CPU reference");
    Check((widened > 0) == (context.entry.scene != Scene::Still),
          "fast motion reaches the neighbor tiles");
}

void CompareFilter(const Context& context, uint32& classes) noexcept {
    const Outputs& out = context.out;
    const render::MotionBlurPlan& plan = context.plan;
    FilterSource source;
    source.color = &out.color;
    source.rectMin = context.entry.rectMin;
    source.flat = &out.flat;
    source.tiles = MakeTiles(out.spread);
    source.propagateAlpha = context.entry.alpha;
    source.plan = &plan;
    for (int32 y = 0; y < plan.colorSize.y; y += render::MotionBlurTileSize) {
        for (int32 x = 0; x < plan.colorSize.x; x += render::MotionBlurTileSize) {
            classes |= 1u << motion_blur_test::TileClassReference(
                           source, x / render::MotionBlurTileSize, y / render::MotionBlurTileSize);
        }
    }

    // 두 번 흐린 결과는 중간 색을 읽지 못해 참조와 대조하지 않는다.
    if (plan.separable) {
        return;
    }

    uint32 wrong = 0;
    uint32 changed = 0;
    FilterGroup group;
    for (int32 index = 0; index < (plan.colorSize.x + 7) / 8 * ((plan.colorSize.y + 7) / 8);
         ++index) {
        const int32 groupX = index % ((plan.colorSize.x + 7) / 8);
        const int32 groupY = index / ((plan.colorSize.x + 7) / 8);
        motion_blur_test::FilterReference(source, groupX, groupY, group);
        for (int32 texel = 0; texel < 64; ++texel) {
            const int32 x = groupX * 8 + texel % 8;
            const int32 y = groupY * 8 + texel / 8;
            if (x >= plan.colorSize.x || y >= plan.colorSize.y) {
                continue;
            }

            bool same = true;
            bool moved = false;
            for (uint32 channel = 0; channel < 4; ++channel) {
                const float expected = group.pixels[texel][channel];
                const float actual = out.blurred.At(x, y, channel);
                // 필터의 소수 자리(8비트)와 half 저장의 오차다.
                same &= math::Abs(actual - expected) <= 0.02f + 0.02f * math::Abs(expected);
                moved |= math::Abs(actual - out.color.At(x + source.rectMin.x, y + source.rectMin.y,
                                                         channel)) > 0.05f;
            }

            changed += moved ? 1 : 0;
            if (!same && wrong++ == 0) {
                printf("    first blurred mismatch (%d, %d): (%g, %g, %g, %g), expected "
                       "(%g, %g, %g, %g)\n",
                       x, y, out.blurred.At(x, y, 0), out.blurred.At(x, y, 1),
                       out.blurred.At(x, y, 2), out.blurred.At(x, y, 3), group.pixels[texel][0],
                       group.pixels[texel][1], group.pixels[texel][2], group.pixels[texel][3]);
            }
        }
    }

    const float pixels = static_cast<float>(plan.colorSize.x * plan.colorSize.y);
    const float share = static_cast<float>(wrong) / pixels;
    if (share > FilterMismatchLimit) {
        printf("    %u of %.0f pixels differ from the reference\n", wrong, pixels);
    }

    Check(share <= FilterMismatchLimit, "blurred color matches the CPU reference");
    Check(context.entry.scene != Scene::Moving || static_cast<float>(changed) > pixels * 0.2f,
          "moving surfaces are blurred");
}

// 색이 하나면 흐려도 그 색이고, 멈춘 장면은 입력 그대로다.
void CheckUnchanged(const Context& context) noexcept {
    if (context.entry.scene == Scene::Moving) {
        return;
    }

    const float tolerance = context.entry.scene == Scene::Still ? 0.0f : 0.004f;
    const IntVec2 size = context.plan.colorSize;
    bool same = true;
    for (int32 index = 0; index < size.x * size.y * 4; ++index) {
        const int32 x = index / 4 % size.x;
        const int32 y = index / 4 / size.x;
        const uint32 channel = static_cast<uint32>(index % 4);
        const float before =
            context.out.color.At(x + context.entry.rectMin.x, y + context.entry.rectMin.y, channel);
        same &= math::Abs(context.out.blurred.At(x, y, channel) - before) <= tolerance;
    }

    Check(same, context.entry.scene == Scene::Still ? "a still scene keeps every pixel"
                                                    : "a constant color stays constant");
}

void RunCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             const render::MotionBlurShaders& opened, const render::LensDistortionShaders& lens,
             const Case& entry, uint32& classes) noexcept {
    caseName = entry.label;
    const IntVec2 colorSize = entry.upsampled ? UpsampledSize : VelocitySize;
    render::RenderView view;
    view.post.motionBlur.amount = 1.0f;
    view.post.motionBlur.max = entry.max;
    view.motionBlurSettings.quality = entry.quality;
    view.motionBlurSettings.directions = entry.directions;
    view.motionBlurSettings.separable = entry.separable;
    view.motionBlurSettings.halfResGather = entry.halfRes;
    view.cameraMotionBlur = entry.cameraMotion;
    const render::MotionBlurPlan plan = render::PlanMotionBlur(view, VelocitySize, colorSize, 1.0f);
    const float blurTiles = entry.max * 0.01f * 0.5f * static_cast<float>(colorSize.x) /
                            static_cast<float>(render::MotionBlurTileSize);
    Check(plan.scatter == (blurTiles > static_cast<float>(render::MotionBlurGatherTiles)),
          "long blur is spread by drawing tiles");
    Outputs out(allocator);
    if (!BuildSurfaces(entry, out) || !BuildColor(entry, colorSize, out)) {
        Check(false, "the motion blur case fits in memory");
        return;
    }

    Context context{allocator, set, opened, lens, plan, entry, out};
    post_test::Captures captures;
    if (!post_test::RunGraph(device, allocator, &AddPasses, &context, captures, &Check)) {
        return;
    }

    const bool complete = out.flat.Present() && out.tiles[0].Present() && out.spread[0].Present() &&
                          out.blurred.Present() &&
                          out.tiles[1].Present() == (plan.directions > 1) &&
                          out.spread[1].Present() == (plan.directions > 1);
    Check(complete, "the passes make the textures of the case");
    if (!complete) {
        return;
    }

    CompareFlat(context);
    CompareTiles(context);
    CompareFilter(context, classes);
    CheckUnchanged(context);
}

} // namespace

uint32 RunMotionBlurChecks(const char* name, graphics::Device& device,
                           Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    caseName = "open";
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    render::MotionBlurShaders opened;
    Check(render::OpenMotionBlur(allocator, *set, opened).IsOk() && opened.IsOpen(),
          "the motion blur shaders open");
    if (!opened.IsOpen()) {
        return failures;
    }

    render::LensDistortionShaders lens;
    Check(render::OpenLensDistortion(allocator, *set, shaders::Host().SharedConstantSlots(), lens)
                  .IsOk() &&
              lens.IsOpen(),
          "the lens distortion shaders open");
    if (!lens.IsOpen()) {
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    uint32 classes = 0;
    for (const Case& entry : Cases) {
        RunCase(device, allocator, *set, opened, lens, entry, classes);
    }

    caseName = "end";
    Check(classes == (1u << ClassCount) - 1, "the cases use every filter tile class");
    Check(device.WaitIdle().IsOk(), "the device idles after the motion blur test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the motion blur test leaves no validation errors");
    printf("  [%s] %s motion blur\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox
