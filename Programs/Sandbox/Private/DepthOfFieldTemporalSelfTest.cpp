#include "DepthOfFieldTemporalSelfTest.h"

#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/PostDepthOfFieldGpu.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>
#include <string.h>

namespace sandbox {

namespace {

using namespace rocks;

uint32 failures = 0;
const char* backendName = "";
const char* caseName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s depth of field temporal (%s): %s\n", backendName, caseName, what);
    }
}

// 장면 텍스처와 그 안의 view 사각형(홀수 크기)이다.
constexpr IntVec2 SceneExtent(134, 83);
constexpr IntVec2 ViewMin(3, 2);
constexpr IntVec2 ViewSize(127, 77);
// upsampling 출력, 더 작은 출력, 크기가 바뀐 이력의 view 크기다.
constexpr IntVec2 LargerOutput(191, 115);
constexpr IntVec2 SmallerOutput(101, 61);
constexpr IntVec2 ResizedHistory(111, 69);
constexpr Vec2 Jitter(0.31f, -0.23f);
constexpr float Exposure = 0.5f;
constexpr float PreExposure = 1.5f;
constexpr float HistoryPreExposure = 1.2f;
constexpr uint32 FrameIndex = 13;
// 셰이더 상수(TemporalAACommon.rsh·DepthOfFieldTemporal.rsf)다 — 식을 바꾸면 둘 다 바꾼다.
constexpr float CurrentFrameWeight = 0.04f;
constexpr float VelocityBlend = 0.2f;
constexpr float VelocityBlendRange = 40.0f;
constexpr float MinContribution = 0.01f;
constexpr float VelocityFilterScale = 0.1f;
constexpr float GaussianScale = 2.29f;
constexpr float HdrWeightBias = 4.0f;
constexpr float SharpenContrast = 32.0f;
constexpr float AlphaSnap = 0.995f;
constexpr int32 CrossDistance = 4;
constexpr int32 PlusOffsets[5][2] = {{0, -1}, {-1, 0}, {0, 0}, {1, 0}, {0, 1}};
// 화면 밖 판정의 동점 폭이다. 이 안이면 장치마다 갈릴 수 있어 그 픽셀은 대조하지 않는다.
constexpr float OffScreenTieWidth = 1.0e-5f;
// half 저장(상대 2⁻¹¹)과 확률 양자화(상대 2⁻¹⁰)가 겹친 값의 허용이다.
constexpr float RelativeTolerance = 4.0e-3f;
constexpr float AbsoluteTolerance = 2.0e-3f;

float RoundHalf(float value) noexcept {
    return platform::PlatformMath::HalfToFloat(platform::PlatformMath::FloatToHalf(value));
}

float Saturate(float value) noexcept {
    return value > 0.0f ? math::Min(value, 1.0f) : 0.0f;
}

float Lerp(float a, float b, float t) noexcept {
    return a + t * (b - a);
}

float Floor(float value) noexcept {
    return platform::PlatformMath::Floor(value);
}

struct Color {
    float v[4] = {};

    float Luma(bool ycocg) const noexcept {
        return ycocg ? v[0] : v[0] + 2.0f * v[1] + v[2];
    }
};

// 텍스처 하나의 값이다(color면 RGBA16Float, 아니면 R32Float). 저장 형식으로 반올림한 값을 둔다.
struct Image {
    explicit Image(Allocator& allocator) noexcept : values(allocator), bytes(allocator) {
    }

    IntVec2 size;
    bool color = true;
    Array<Color> values;
    Array<uint8> bytes;

    bool Resize(IntVec2 extent, bool isColor) noexcept {
        size = extent;
        color = isColor;
        const usize count = static_cast<usize>(extent.x) * static_cast<usize>(extent.y);
        return values.TryResize(count).IsOk() &&
               bytes.TryResize(count * (isColor ? 4 * sizeof(uint16) : sizeof(float))).IsOk();
    }

    usize Index(int32 x, int32 y) const noexcept {
        return static_cast<usize>(y) * static_cast<usize>(size.x) + static_cast<usize>(x);
    }

    const Color& At(int32 x, int32 y) const noexcept {
        return values[Index(math::Clamp(x, 0, size.x - 1), math::Clamp(y, 0, size.y - 1))];
    }

    void Set(int32 x, int32 y, Color value) noexcept {
        const usize index = Index(x, y);
        if (color) {
            uint16 halves[4];
            for (uint32 channel = 0; channel < 4; ++channel) {
                halves[channel] = platform::PlatformMath::FloatToHalf(value.v[channel]);
                value.v[channel] = RoundHalf(value.v[channel]);
            }

            memcpy(bytes.Data() + index * sizeof(halves), halves, sizeof(halves));
        } else {
            memcpy(bytes.Data() + index * sizeof(float), &value.v[0], sizeof(float));
        }

        values[index] = value;
    }

    // readback한 bytes를 값으로 바꾼다.
    void Decode() noexcept {
        for (usize index = 0; index < values.Size(); ++index) {
            Color value;
            if (color) {
                uint16 halves[4];
                memcpy(halves, bytes.Data() + index * sizeof(halves), sizeof(halves));
                for (uint32 channel = 0; channel < 4; ++channel) {
                    value.v[channel] = platform::PlatformMath::HalfToFloat(halves[channel]);
                }
            } else {
                memcpy(&value.v[0], bytes.Data() + index * sizeof(float), sizeof(float));
            }

            values[index] = value;
        }
    }
};

// 색과 CoC다. 알파 view면 coc 텍스처가 있고, 아니면 색의 알파가 CoC다.
struct Layer {
    explicit Layer(Allocator& allocator) noexcept : color(allocator), coc(allocator) {
    }

    Image color;
    Image coc;
    bool alpha = false;

    float Coc(int32 x, int32 y) const noexcept {
        return alpha ? coc.At(x, y).v[0] : color.At(x, y).v[3];
    }
};

// 이력 자리의 상태다.
enum class HistoryKind : uint8 {
    // 이번 출력과 크기가 같다.
    Same,
    // view 크기가 다르다(이어 쓴다).
    Resized,
    // 있지만 cut이다(쓰지 않는다).
    Reset,
    // divisor가 다르다(쓰지 않는다).
    OtherDivisor,
};

struct Case {
    const char* label;
    IntVec2 output;
    bool upsampling;
    int32 quality;
    bool alpha;
    int32 divisor;
    HistoryKind history;
    float strength;
    // velocity와 노출 텍스처가 있는가다.
    bool sceneInputs;
};

constexpr Case Cases[] = {
    {"high", ViewSize, false, 1, false, 2, HistoryKind::Same, 0.0f, true},
    {"medium", ViewSize, false, 0, false, 2, HistoryKind::Same, 0.0f, true},
    {"high upsampling", LargerOutput, true, 1, false, 2, HistoryKind::Same, 0.0f, true},
    {"medium upsampling", LargerOutput, true, 0, false, 2, HistoryKind::Same, 0.0f, true},
    {"alpha high", ViewSize, false, 1, true, 2, HistoryKind::Same, 0.0f, true},
    {"alpha medium", ViewSize, false, 0, true, 2, HistoryKind::Same, 0.0f, true},
    {"alpha high upsampling", LargerOutput, true, 1, true, 2, HistoryKind::Same, 0.5f, true},
    {"alpha medium upsampling", LargerOutput, true, 0, true, 2, HistoryKind::Same, 0.0f, true},
    {"full resolution bilateral", ViewSize, false, 1, false, 1, HistoryKind::Same, 1.0f, true},
    {"full resolution upsampling", LargerOutput, true, 1, false, 1, HistoryKind::Same, 0.0f, true},
    {"resized history", ViewSize, false, 1, false, 2, HistoryKind::Resized, 0.5f, true},
    {"smaller output", SmallerOutput, true, 1, false, 2, HistoryKind::Same, 0.0f, true},
    {"camera cut", ViewSize, false, 1, false, 2, HistoryKind::Reset, 0.0f, true},
    {"other divisor", LargerOutput, true, 1, true, 2, HistoryKind::OtherDivisor, 0.0f, true},
    {"no velocity and exposure", ViewSize, false, 0, false, 2, HistoryKind::Same, 0.0f, false}};

struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : depth(allocator), velocity(allocator), exposure(allocator) {
    }

    Image depth;
    Image velocity;
    Image exposure;
};

// 이번 → 이전 clip 행렬이다: 화면 이동에 깊이(device Z)마다 다른 시차를 더한다.
Mat4d ClipToPrevClip() noexcept {
    Mat4d matrix = Mat4d::Identity();
    matrix.At(3, 0) = 0.021;
    matrix.At(3, 1) = -0.034;
    matrix.At(2, 0) = 0.13;
    matrix.At(2, 1) = 0.047;
    matrix.At(2, 3) = 0.03;
    return matrix;
}

// 움직이는 덩어리(view 픽셀)인가다.
bool InsideMover(int32 x, int32 y) noexcept {
    return x >= 44 && x < 71 && y >= 25 && y < 52;
}

bool BuildScene(Scene& scene) noexcept {
    if (!scene.depth.Resize(SceneExtent, false) || !scene.velocity.Resize(SceneExtent, true) ||
        !scene.exposure.Resize(IntVec2(1, 1), true)) {
        return false;
    }

    for (int32 y = 0; y < SceneExtent.y; ++y) {
        for (int32 x = 0; x < SceneExtent.x; ++x) {
            const IntVec2 pixel(x - ViewMin.x, y - ViewMin.y);
            const bool inside =
                pixel.x >= 0 && pixel.y >= 0 && pixel.x < ViewSize.x && pixel.y < ViewSize.y;
            const bool mover = InsideMover(pixel.x, pixel.y);
            // view 사각형 밖은 가장 가까운 깊이와 큰 이동이라 잘못 읽으면 드러난다.
            Color depth;
            depth.v[0] = !inside ? 1.0f
                         : mover
                             ? 0.2f
                             : 0.01f + 0.0005f * static_cast<float>((pixel.x * 7 + pixel.y) % 29);
            scene.depth.Set(x, y, depth);
            Color velocity;
            velocity.v[0] = render::RendererVelocityNotWrittenMarker;
            if (!inside) {
                velocity.v[0] = 0.4f;
                velocity.v[1] = -0.4f;
            } else if (mover) {
                velocity.v[0] = -0.057f;
                velocity.v[1] = 0.036f;
            }

            scene.velocity.Set(x, y, velocity);
        }
    }

    Color exposure;
    exposure.v[0] = Exposure;
    scene.exposure.Set(0, 0, exposure);
    return true;
}

// 합성 색·CoC다. phase가 이번 입력(0)과 이력(1)을 가른다. 큰 물체 경계, 밝은 점, 얇은 줄이 있다.
bool BuildLayer(IntVec2 size, bool alpha, int32 phase, Layer& out) noexcept {
    out.alpha = alpha;
    if (!out.color.Resize(size, true) || (alpha && !out.coc.Resize(size, false))) {
        return false;
    }

    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size.x);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size.y);
            const bool nearObject = u > 0.35f && u < 0.55f && v > 0.3f && v < 0.7f;
            const float grain = 0.05f * static_cast<float>((x * 5 + y * 3 + phase * 4) % 11);
            Color color;
            color.v[0] = (nearObject ? 1.4f : 0.3f) + grain + 0.4f * u;
            color.v[1] = (nearObject ? 0.5f : 0.6f) + 0.7f * grain + 0.3f * v;
            color.v[2] = (nearObject ? 0.2f : 0.9f) + 0.5f * grain;
            if ((x * 13 + y * 7 + phase * 3) % 97 == 0) {
                color.v[0] += 40.0f;
                color.v[1] += 30.0f;
                color.v[2] += 9.0f;
            }

            float coc = nearObject ? -11.0f - 4.0f * v : 19.0f * u - 3.0f + 2.0f * v;
            coc += 0.3f * static_cast<float>((x + y * 2 + phase) % 5);
            color.v[3] = alpha ? 0.11f * static_cast<float>((x + y + phase) % 10) : coc;
            out.color.Set(x, y, color);
            if (alpha) {
                Color stored;
                stored.v[0] = coc;
                out.coc.Set(x, y, stored);
            }
        }
    }

    return true;
}

IntVec2 DivideUp(IntVec2 size, int32 divisor) noexcept {
    return IntVec2((size.x + divisor - 1) / divisor, (size.y + divisor - 1) / divisor);
}

// pass가 읽는 계획 값만 채운다(크기 규칙은 단위 시험이 본다).
render::DepthOfFieldPlan MakePlan(const Case& entry) noexcept {
    render::DepthOfFieldPlan plan;
    plan.enabled = true;
    plan.alpha = entry.alpha;
    plan.divisor = entry.divisor;
    plan.fullSize = ViewSize;
    plan.gatherSize = DivideUp(ViewSize, entry.divisor);
    plan.preprocessViewSize = entry.output;
    plan.preprocessSize = DivideUp(entry.output, entry.divisor);
    plan.temporal = true;
    plan.temporalUpsampling = entry.upsampling;
    plan.encodedBasis = static_cast<float>(plan.preprocessSize.x);
    plan.gatherBasis = static_cast<float>(plan.gatherSize.x);
    return plan;
}

// --- DepthOfFieldTemporal.rsf의 CPU float 이식 ---

Color ToWorking(const Color& color, bool ycocg) noexcept {
    if (!ycocg) {
        return color;
    }

    Color out;
    out.v[0] = color.v[0] + 2.0f * color.v[1] + color.v[2];
    out.v[1] = 2.0f * color.v[0] - 2.0f * color.v[2];
    out.v[2] = -color.v[0] + 2.0f * color.v[1] - color.v[2];
    out.v[3] = color.v[3];
    return out;
}

Color FromWorking(const Color& color, bool ycocg) noexcept {
    if (!ycocg) {
        return color;
    }

    const float y = color.v[0] * 0.25f;
    const float co = color.v[1] * 0.25f;
    const float cg = color.v[2] * 0.25f;
    Color out;
    out.v[0] = y + co - cg;
    out.v[1] = y + cg;
    out.v[2] = y - co - cg;
    out.v[3] = color.v[3];
    return out;
}

float Kernel(float u2, float dx, float dy) noexcept {
    const float x2 = Saturate(u2 * (dx * dx + dy * dy));
    return (0.905f * x2 - 1.9f) * x2 + 1.0f;
}

float HdrWeight(float luma, float exposure) noexcept {
    return 1.0f / (luma * exposure + HdrWeightBias);
}

float Similarity(float reference, float difference) noexcept {
    const float magnitude = math::Abs(reference);
    return Saturate(1.0f - difference * (magnitude > 1.0f ? 1.0f / magnitude : 1.0f));
}

Color SampleBilinear(const Image& image, float u, float v) noexcept {
    const float px = u * static_cast<float>(image.size.x) - 0.5f;
    const float py = v * static_cast<float>(image.size.y) - 0.5f;
    const float bx = Floor(px);
    const float by = Floor(py);
    const int32 x = static_cast<int32>(bx);
    const int32 y = static_cast<int32>(by);
    Color out;
    for (uint32 channel = 0; channel < 4; ++channel) {
        const float top = Lerp(image.At(x, y).v[channel], image.At(x + 1, y).v[channel], px - bx);
        const float bottom =
            Lerp(image.At(x, y + 1).v[channel], image.At(x + 1, y + 1).v[channel], px - bx);
        out.v[channel] = Lerp(top, bottom, py - by);
    }

    return out;
}

// Catmull-Rom 다섯 표본이다. uv는 안쪽 texel 중심으로 잘려 있다.
Color SampleCatmullRom(const Image& image, const float (&uv)[2], const float (&uvMin)[2],
                       const float (&uvMax)[2]) noexcept {
    const float size[2] = {static_cast<float>(image.size.x), static_cast<float>(image.size.y)};
    float f[2];
    float f2[2];
    float shift[2];
    float center[2];
    for (uint32 axis = 0; axis < 2; ++axis) {
        const float pixel = uv[axis] * size[axis];
        const float base = Floor(pixel - 0.5f) + 1.0f;
        f[axis] = pixel - base;
        f2[axis] = f[axis] * f[axis];
        shift[axis] = ((1.25f - f2[axis]) * f[axis] + 0.5f) / size[axis];
        center[axis] = (base - 0.5f) / size[axis];
    }

    float w0[2];
    float w3[2];
    for (uint32 axis = 0; axis < 2; ++axis) {
        const float t0 = (0.25f * f2[axis] - 0.0625f) * (1.125f - 0.5f * f2[1 - axis]);
        w0[axis] = t0 - 2.0f * f[axis] * t0;
        w3[axis] = t0 + 2.0f * f[axis] * t0;
    }

    const float positions[5][2] = {
        {math::Max(center[0] - 1.0f / size[0], uvMin[0]), center[1] + shift[1]},
        {math::Min(center[0] + 2.0f / size[0], uvMax[0]), center[1] + shift[1]},
        {center[0] + shift[0], center[1] + shift[1]},
        {center[0] + shift[0], math::Max(center[1] - 1.0f / size[1], uvMin[1])},
        {center[0] + shift[0], math::Min(center[1] + 2.0f / size[1], uvMax[1])}};
    const float weights[5] = {w0[0], w3[0], 1.0f - w0[0] - w3[0] - w0[1] - w3[1], w0[1], w3[1]};
    Color out;
    for (uint32 index = 0; index < 5; ++index) {
        const Color sample = SampleBilinear(image, positions[index][0], positions[index][1]);
        for (uint32 channel = 0; channel < 4; ++channel) {
            out.v[channel] += sample.v[channel] * weights[index];
        }
    }

    return out;
}

// 한 번의 실행을 정하는 입력이다. history가 null이면 이력이 없다(cut).
struct Reference {
    const Case* entry = nullptr;
    const Scene* scene = nullptr;
    const Layer* setup = nullptr;
    const Layer* history = nullptr;
    IntVec2 historyView;
    Mat4d clipToPrevClip;
};

struct Pixel {
    Color color;
    float coc = 0.0f;
    // 화면 밖 판정이 동점 폭 안이라 대조하지 않는다.
    bool tie = false;
    bool offScreen = false;
    bool moving = false;
};

const Color& SceneAt(const Image& image, int32 x, int32 y) noexcept {
    return image.At(math::Clamp(x, ViewMin.x, ViewMin.x + ViewSize.x - 1),
                    math::Clamp(y, ViewMin.y, ViewMin.y + ViewSize.y - 1));
}

Pixel ReferencePixel(const Reference& in, int32 x, int32 y) noexcept {
    const Case& entry = *in.entry;
    const bool ycocg = entry.quality > 0;
    const bool bicubic = ycocg || entry.upsampling;
    const float divisor = static_cast<float>(entry.divisor);
    const float viewSize[2] = {static_cast<float>(ViewSize.x), static_cast<float>(ViewSize.y)};
    const float outputView[2] = {static_cast<float>(entry.output.x),
                                 static_cast<float>(entry.output.y)};
    const IntVec2 outputSize = DivideUp(entry.output, entry.divisor);
    const float jitter[2] = {Jitter.x / divisor, Jitter.y / divisor};
    const float exposure = (entry.sceneInputs ? Exposure : 1.0f) / PreExposure;
    const int32 at[2] = {x, y};
    float viewportUv[2];
    float dko[2] = {};
    int32 nearest[2] = {x, y};
    for (uint32 axis = 0; axis < 2; ++axis) {
        viewportUv[axis] =
            math::Min((static_cast<float>(at[axis]) + 0.5f) / (outputView[axis] / divisor),
                      (outputView[axis] - 0.5f) / outputView[axis]);
        if (entry.upsampling) {
            const float position = viewportUv[axis] * (viewSize[axis] / divisor) + jitter[axis];
            nearest[axis] = static_cast<int32>(Floor(position));
            dko[axis] = position - (Floor(position) + 0.5f);
        }
    }

    const float screen[2] = {viewportUv[0] * 2.0f - 1.0f, 1.0f - viewportUv[1] * 2.0f};
    const int32 texelX = ViewMin.x + nearest[0] * entry.divisor + entry.divisor - 1;
    const int32 texelY = ViewMin.y + nearest[1] * entry.divisor + entry.divisor - 1;
    float closest = SceneAt(in.scene->depth, texelX, texelY).v[0];
    int32 offsetX = 0;
    int32 offsetY = 0;
    for (int32 corner = 0; corner < 4; ++corner) {
        const int32 dx = ((corner & 1) * 2 - 1) * CrossDistance;
        const int32 dy = ((corner >> 1) * 2 - 1) * CrossDistance;
        const float depth = SceneAt(in.scene->depth, texelX + dx, texelY + dy).v[0];
        if (depth > closest) {
            closest = depth;
            offsetX = dx;
            offsetY = dy;
        }
    }

    float prevClip[4];
    for (int32 column = 0; column < 4; ++column) {
        prevClip[column] = screen[0] * static_cast<float>(in.clipToPrevClip.At(0, column)) +
                           screen[1] * static_cast<float>(in.clipToPrevClip.At(1, column)) +
                           closest * static_cast<float>(in.clipToPrevClip.At(2, column)) +
                           static_cast<float>(in.clipToPrevClip.At(3, column));
    }

    Pixel out;
    float backN[2] = {screen[0] - prevClip[0] / prevClip[3], screen[1] - prevClip[1] / prevClip[3]};
    const Color& encoded = SceneAt(in.scene->velocity, texelX + offsetX, texelY + offsetY);
    if (entry.sceneInputs && encoded.v[0] < render::RendererVelocityNotWrittenMarker) {
        backN[0] = -2.0f * encoded.v[0];
        backN[1] = 2.0f * encoded.v[1];
        out.moving = true;
    }

    const float motion[2] = {backN[0] * static_cast<float>(outputSize.x),
                             backN[1] * static_cast<float>(outputSize.y)};
    const float velocity = math::Sqrt(motion[0] * motion[0] + motion[1] * motion[1]);
    const float historyScreen[2] = {screen[0] - backN[0], screen[1] - backN[1]};
    const float extent = math::Max(math::Abs(historyScreen[0]), math::Abs(historyScreen[1]));
    const bool cut = in.history == nullptr;
    out.offScreen = extent >= 1.0f;
    out.tie = !cut && math::Abs(extent - 1.0f) < OffScreenTieWidth;
    const bool ignoreHistory = cut || out.offScreen;

    Color colors[5];
    float coc[5];
    Color colorMin;
    Color colorMax;
    float cocMin = 0.0f;
    float cocMax = 0.0f;
    for (uint32 tap = 0; tap < 5; ++tap) {
        const int32 tapX = nearest[0] + PlusOffsets[tap][0];
        const int32 tapY = nearest[1] + PlusOffsets[tap][1];
        colors[tap] = ToWorking(in.setup->color.At(tapX, tapY), ycocg);
        coc[tap] = in.setup->Coc(tapX, tapY);
        for (uint32 channel = 0; channel < 4; ++channel) {
            const float value = colors[tap].v[channel];
            colorMin.v[channel] = tap == 0 ? value : math::Min(colorMin.v[channel], value);
            colorMax.v[channel] = tap == 0 ? value : math::Max(colorMax.v[channel], value);
        }

        cocMin = tap == 0 ? coc[tap] : math::Min(cocMin, coc[tap]);
        cocMax = tap == 0 ? coc[tap] : math::Max(cocMax, coc[tap]);
    }

    Color history;
    float historyCoc = 0.0f;
    float lumaHistory = 0.0f;
    if (!cut) {
        const Image& image = in.history->color;
        const float historyView[2] = {static_cast<float>(in.historyView.x),
                                      static_cast<float>(in.historyView.y)};
        const float size[2] = {static_cast<float>(image.size.x), static_cast<float>(image.size.y)};
        const float viewUv[2] = {historyScreen[0] * 0.5f + 0.5f, historyScreen[1] * -0.5f + 0.5f};
        float uv[2];
        float uvMin[2];
        float uvMax[2];
        for (uint32 axis = 0; axis < 2; ++axis) {
            uvMin[axis] = 0.5f / size[axis];
            uvMax[axis] = (size[axis] - 0.5f) / size[axis];
            uv[axis] = math::Clamp(viewUv[axis] * (historyView[axis] / divisor) / size[axis],
                                   uvMin[axis], uvMax[axis]);
        }

        Color raw = bicubic ? SampleCatmullRom(image, uv, uvMin, uvMax)
                            : SampleBilinear(image, uv[0], uv[1]);
        const float rawCoc =
            entry.alpha ? SampleBilinear(in.history->coc, uv[0], uv[1]).v[0] : raw.v[3];
        for (uint32 channel = 0; channel < 3; ++channel) {
            raw.v[channel] *= PreExposure / HistoryPreExposure;
        }

        history = ToWorking(raw, ycocg);
        lumaHistory = history.Luma(ycocg);
        for (uint32 channel = 0; channel < 4; ++channel) {
            history.v[channel] =
                math::Clamp(history.v[channel], colorMin.v[channel], colorMax.v[channel]);
        }

        historyCoc =
            math::Clamp(rawCoc * static_cast<float>(outputSize.x) / size[0], cocMin, cocMax);
    }

    float temporalWeight = 1.0f;
    float u2 = 1.0f;
    if (entry.upsampling) {
        const float upscale = outputView[0] / viewSize[0];
        const bool downsample = ViewSize.x > entry.output.x || ViewSize.y > entry.output.y;
        const float filterScale =
            math::Max((ignoreHistory ? 0.0f : 1.0f) - velocity * upscale * VelocityFilterScale,
                      1.0f / upscale);
        u2 = upscale * upscale * (downsample ? 1.0f : filterScale * filterScale);
        temporalWeight = Kernel(u2, dko[0], dko[1]) * (downsample ? 1.0f : u2);
    }

    Color filtered;
    float weightSum = 0.0f;
    for (uint32 tap = 0; tap < 5; ++tap) {
        const float offset[2] = {static_cast<float>(PlusOffsets[tap][0]),
                                 static_cast<float>(PlusOffsets[tap][1])};
        const float dx = offset[0] - jitter[0];
        const float dy = offset[1] - jitter[1];
        float weight = entry.upsampling
                           ? Kernel(u2, offset[0] - dko[0], offset[1] - dko[1])
                           : platform::PlatformMath::Exp(-GaussianScale * (dx * dx + dy * dy));
        weight *= entry.alpha ? 1.0f : Similarity(coc[2], coc[2] - coc[tap]);
        for (uint32 channel = 0; channel < 4; ++channel) {
            filtered.v[channel] += weight * colors[tap].v[channel];
        }

        weightSum += weight;
    }

    float sharpen = 0.0f;
    if (!bicubic) {
        const float historyBlur =
            Saturate(2.0f * math::Abs(motion[0]) + 2.0f * math::Abs(motion[1]));
        const float contrast = colorMax.Luma(ycocg) - colorMin.Luma(ycocg);
        sharpen = Saturate(historyBlur * 0.5f + 1.0f / (1.0f + contrast * SharpenContrast));
    }

    for (uint32 channel = 0; channel < 4; ++channel) {
        filtered.v[channel] = Lerp(filtered.v[channel] / weightSum, colors[2].v[channel], sharpen);
    }

    float ratio = 1.0f;
    if (ignoreHistory) {
        history = filtered;
        historyCoc = coc[2];
    } else {
        const float lumaFiltered = filtered.Luma(ycocg);
        float blend = Lerp(temporalWeight * CurrentFrameWeight, VelocityBlend,
                           Saturate(velocity / VelocityBlendRange));
        blend = math::Max(
            blend, Saturate(MinContribution * lumaHistory / math::Abs(lumaFiltered - lumaHistory)));
        const float similarity = Similarity(coc[2], math::Abs(coc[2] - historyCoc));
        blend = Lerp(blend, 1.0f, (1.0f - similarity) * entry.strength);
        const float historyWeight = (1.0f - blend) * HdrWeight(history.Luma(ycocg), exposure);
        const float filteredWeight = blend * HdrWeight(lumaFiltered, exposure);
        ratio = filteredWeight / (historyWeight + filteredWeight);
    }

    Color blended;
    for (uint32 channel = 0; channel < 4; ++channel) {
        blended.v[channel] = Lerp(history.v[channel], filtered.v[channel], ratio);
    }

    out.color = FromWorking(blended, ycocg);
    for (float& channel : out.color.v) {
        channel = math::Max(channel, 0.0f);
    }

    if (out.color.v[3] > AlphaSnap) {
        out.color.v[3] = 1.0f;
    }

    // 확률 양자화는 rgb를 상대 2⁻¹⁰ 아래로만 키우므로 허용 폭에 넣는다.
    out.coc = Lerp(historyCoc, coc[2], ratio);
    return out;
}

// --- GPU 실행 ---

bool Upload(render::RenderGraph& graph, const Image& image, const char* name,
            render::GraphTexture& out) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(image.size.x);
    desc.height = static_cast<uint32>(image.size.y);
    desc.format =
        image.color ? graphics::PixelFormat::RGBA16Float : graphics::PixelFormat::R32Float;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, name);
    if (!texture || !graph
                         .UploadTexture(texture.Value(), 0,
                                        Span<const uint8>(image.bytes.Data(), image.bytes.Size()))
                         .IsOk()) {
        return false;
    }

    out = texture.Value();
    return true;
}

bool Upload(render::RenderGraph& graph, const Layer& layer, const char* colorName,
            const char* cocName, render::DepthOfFieldTexture& out) noexcept {
    return Upload(graph, layer.color, colorName, out.color) &&
           (!layer.alpha || Upload(graph, layer.coc, cocName, out.coc));
}

bool AddPass(render::RenderGraph& graph, render::PipelineCache& cache, render::ShaderSet& set,
             const render::DepthOfFieldShaders& opened, const Reference& in,
             const render::DepthOfFieldPlan& plan, const Layer& previous,
             render::DepthOfFieldTexture& out) noexcept {
    const Case& entry = *in.entry;
    render::DepthOfFieldTemporalInputs inputs;
    inputs.plan = &plan;
    inputs.viewRectMin = ViewMin;
    inputs.jitter = Jitter;
    inputs.clipToPrevClip = in.clipToPrevClip;
    inputs.preExposure = PreExposure;
    inputs.frameIndex = FrameIndex;
    inputs.quality = entry.quality;
    inputs.cocBilateralStrength = entry.strength;
    inputs.reset = entry.history == HistoryKind::Reset;
    inputs.history.viewSize = in.historyView;
    inputs.history.divisor =
        entry.history == HistoryKind::OtherDivisor ? 3 - entry.divisor : entry.divisor;
    inputs.history.preExposure = HistoryPreExposure;
    if (!Upload(graph, *in.setup, "DepthOfFieldTestSetupColor", "DepthOfFieldTestSetupCoc",
                inputs.setup) ||
        !Upload(graph, previous, "DepthOfFieldTestHistoryColor", "DepthOfFieldTestHistoryCoc",
                inputs.history.texture) ||
        !Upload(graph, in.scene->depth, "DepthOfFieldTestDepth", inputs.sceneDepth) ||
        (entry.sceneInputs &&
         (!Upload(graph, in.scene->velocity, "DepthOfFieldTestVelocity", inputs.velocity) ||
          !Upload(graph, in.scene->exposure, "DepthOfFieldTestExposure", inputs.exposure)))) {
        return false;
    }

    // temporal view가 아닌 계획과 빈 입력은 InvalidArgument다(pass를 넣지 않는다).
    render::DepthOfFieldPlan still = plan;
    still.temporal = false;
    render::DepthOfFieldTemporalInputs invalid = inputs;
    invalid.plan = &still;
    auto rejectedPlan = render::AddDepthOfFieldTemporalPass(graph, cache, set, opened, invalid);
    invalid = inputs;
    invalid.setup = render::DepthOfFieldTexture{};
    auto rejectedSetup = render::AddDepthOfFieldTemporalPass(graph, cache, set, opened, invalid);
    Check(!rejectedPlan && rejectedPlan.Error() == ErrorCode::InvalidArgument && !rejectedSetup &&
              rejectedSetup.Error() == ErrorCode::InvalidArgument,
          "incomplete inputs are rejected with InvalidArgument");

    auto pass = render::AddDepthOfFieldTemporalPass(graph, cache, set, opened, inputs);
    if (!pass) {
        return false;
    }

    out = pass.Value();
    return true;
}

bool RunPass(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             const render::DepthOfFieldShaders& opened, const Reference& in,
             const render::DepthOfFieldPlan& plan, const Layer& previous, Layer& out) noexcept {
    render::RenderHandleTable handles(allocator);
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    render::RenderHandle exported[2];
    bool ok = false;
    {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = 1;
        render::RenderGraph graph(graphDesc);
        render::DepthOfFieldTexture result;
        ok = AddPass(graph, cache, set, opened, in, plan, previous, result);
        Check(ok && result.coc.IsNull() != plan.alpha,
              "the temporal pass is added with the outputs of the view");
        const render::GraphTexture textures[2] = {result.color, result.coc};
        for (uint32 index = 0; ok && index < 2; ++index) {
            if (textures[index].IsNull()) {
                continue;
            }

            auto handle = graph.ExportTexture(textures[index]);
            ok = handle.IsOk();
            exported[index] = handle ? handle.Value() : render::RenderHandle{};
        }

        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the temporal graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the temporal graph");
    out.alpha = plan.alpha;
    Image* images[2] = {&out.color, &out.coc};
    for (uint32 index = 0; index < 2; ++index) {
        if (exported[index].IsNull()) {
            continue;
        }

        Image& image = *images[index];
        auto texture = handles.Texture(exported[index]);
        ok = ok && texture && image.Resize(plan.preprocessSize, index == 0) &&
             device
                 .ReadTexture(texture.Value(), 0, 0,
                              Span<uint8>(image.bytes.Data(), image.bytes.Size()))
                 .IsOk();
        if (ok) {
            image.Decode();
        }

        if (auto begun = handles.BeginRetire(exported[index])) {
            render::ReleaseRetiredResource(device, exported[index], begun.Value());
            Check(device.WaitIdle().IsOk(), "the device finishes the temporal cleanup");
            Check(handles.Remove(exported[index]).IsOk(), "the exported texture is removed");
        }
    }

    Check(ok, "the temporal textures read back");
    Check(handles.Count() == 0, "the handle table is empty after the temporal graph");
    return ok;
}

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <=
           AbsoluteTolerance + RelativeTolerance * math::Abs(expected);
}

void RunCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             const render::DepthOfFieldShaders& opened, const Scene& scene,
             const Case& entry) noexcept {
    caseName = entry.label;
    const render::DepthOfFieldPlan plan = MakePlan(entry);
    const IntVec2 historyView =
        entry.history == HistoryKind::Resized ? ResizedHistory : entry.output;
    Layer setup(allocator);
    Layer previous(allocator);
    Layer out(allocator);
    if (!BuildLayer(plan.gatherSize, entry.alpha, 0, setup) ||
        !BuildLayer(DivideUp(historyView, entry.divisor), entry.alpha, 1, previous)) {
        Check(false, "the synthetic inputs are built");
        return;
    }

    const bool usesHistory =
        entry.history == HistoryKind::Same || entry.history == HistoryKind::Resized;
    Reference in;
    in.entry = &entry;
    in.scene = &scene;
    in.setup = &setup;
    in.history = usesHistory ? &previous : nullptr;
    in.historyView = historyView;
    // 이력이 없으면 pass가 항등 행렬을 쓴다(적응 필터의 속도에만 들어간다).
    in.clipToPrevClip = usesHistory ? ClipToPrevClip() : Mat4d::Identity();
    if (!RunPass(device, allocator, set, opened, in, plan, previous, out)) {
        return;
    }

    uint32 mismatches = 0;
    uint32 ties = 0;
    uint32 offScreen = 0;
    uint32 moving = 0;
    for (int32 y = 0; y < plan.preprocessSize.y; ++y) {
        for (int32 x = 0; x < plan.preprocessSize.x; ++x) {
            const Pixel expected = ReferencePixel(in, x, y);
            offScreen += expected.offScreen ? 1u : 0u;
            moving += expected.moving ? 1u : 0u;
            if (expected.tie) {
                ++ties;
                continue;
            }

            const Color& actual = out.color.At(x, y);
            const uint32 channels = entry.alpha ? 4 : 3;
            for (uint32 channel = 0; channel <= channels; ++channel) {
                const bool isCoc = channel == channels;
                const float gpu = isCoc ? out.Coc(x, y) : actual.v[channel];
                const float cpu = isCoc ? expected.coc : expected.color.v[channel];
                if (!Near(gpu, cpu) && ++mismatches <= 4) {
                    printf("    %s (%d, %d) %s %u: GPU %.6g CPU %.6g\n", caseName, x, y,
                           isCoc ? "CoC" : "channel", channel, static_cast<double>(gpu),
                           static_cast<double>(cpu));
                }
            }
        }
    }

    Check(mismatches == 0, "the temporal output equals the CPU reference");
    Check(ties <= 8, "almost every pixel is compared");
    Check(!usesHistory || offScreen > 0, "some history positions leave the view");
    Check(!entry.sceneInputs || moving > 0, "some pixels follow the written velocity");
}

} // namespace

uint32 RunDepthOfFieldTemporalChecks(const char* name, graphics::Device& device,
                                     Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    caseName = "open";
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    render::DepthOfFieldShaders opened;
    Check(render::OpenDepthOfField(allocator, *set, opened).IsOk() && opened.IsOpen(),
          "the depth of field shaders open");
    Scene scene(allocator);
    const bool built = BuildScene(scene);
    Check(built, "the temporal test scene is built");
    if (!opened.IsOpen() || !built) {
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    for (const Case& entry : Cases) {
        RunCase(device, allocator, *set, opened, scene, entry);
    }

    caseName = "end";
    Check(device.WaitIdle().IsOk(), "the device idles after the temporal test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the temporal test leaves no validation errors");
    printf("  [%s] %s depth of field temporal\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox
