#include "DepthOfFieldSelfTest.h"

#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderGraph/GraphResourcePool.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/PostDepthOfFieldGpu.h>
#include <Renderer/RenderView.h>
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
        printf("  [FAIL] %s depth of field (%s): %s\n", backendName, caseName, what);
    }
}

// 장면 텍스처와 그 안의 view 사각형(홀수 크기 — 마지막 half 열·행은 전체 픽셀이 하나다)이다.
constexpr IntVec2 SceneExtent(164, 99);
constexpr IntVec2 ViewMin(3, 2);
constexpr IntVec2 ViewSize(159, 95);
// 합성 preprocess(TAA upsampling 뒤) 크기를 정하는 출력 크기다: gather 80 × 48, 입력 120 × 72.
constexpr IntVec2 UpsampledOutput(239, 143);
constexpr float NearPlane = 10.0f;
constexpr float FocusDistance = 200.0f;
// half float 저장(상대 2⁻¹¹, 장치마다 다른 반올림)이 몇 번 겹치는 값의 허용이다.
constexpr double RelativeTolerance = 4.0e-3;
constexpr double AbsoluteTolerance = 4.0e-3;
constexpr double Unreachable = render::DepthOfFieldUnreachableRadius;
constexpr int32 TileSide = render::DepthOfFieldTileSize;
constexpr uint32 MaxMips = static_cast<uint32>(render::MaxDepthOfFieldMipCount);

bool Near(double value, double expected) noexcept {
    return math::Abs(value - expected) <=
           AbsoluteTolerance + RelativeTolerance * math::Abs(expected);
}

// readback한 텍스처 밉 하나다(RGBA16Float 또는 R32Float).
struct Image {
    explicit Image(Allocator& allocator) noexcept : bytes(allocator) {
    }

    IntVec2 size;
    bool color = true;
    Array<uint8> bytes;

    bool Present() const noexcept {
        return bytes.Size() != 0;
    }

    bool Resize(IntVec2 extent, bool isColor) noexcept {
        size = extent;
        color = isColor;
        const usize texel = isColor ? 4 * sizeof(uint16) : sizeof(float);
        return bytes.TryResize(static_cast<usize>(extent.x) * static_cast<usize>(extent.y) * texel)
            .IsOk();
    }

    usize Offset(int32 x, int32 y) const noexcept {
        const usize texel = color ? 4 * sizeof(uint16) : sizeof(float);
        return (static_cast<usize>(y) * static_cast<usize>(size.x) + static_cast<usize>(x)) * texel;
    }

    double At(int32 x, int32 y, uint32 channel) const noexcept {
        if (!color) {
            float value = 0.0f;
            memcpy(&value, bytes.Data() + Offset(x, y), sizeof(value));
            return value;
        }

        uint16 value = 0;
        memcpy(&value, bytes.Data() + Offset(x, y) + channel * sizeof(uint16), sizeof(value));
        return platform::PlatformMath::HalfToFloat(value);
    }

    void Set(int32 x, int32 y, uint32 channel, float value) noexcept {
        if (!color) {
            memcpy(bytes.Data() + Offset(x, y), &value, sizeof(value));
            return;
        }

        const uint16 half = platform::PlatformMath::FloatToHalf(value);
        memcpy(bytes.Data() + Offset(x, y) + channel * sizeof(uint16), &half, sizeof(half));
    }
};

// 색과 CoC가 든 입력이다. 알파 view면 coc가 있고, 아니면 색의 알파가 CoC다.
struct Layer {
    explicit Layer(Allocator& allocator) noexcept : color(allocator), coc(allocator) {
    }

    Image color;
    Image coc;

    double Coc(int32 x, int32 y) const noexcept {
        return coc.Present() ? coc.At(x, y, 0) : color.At(x, y, 3);
    }
};

struct Outputs {
    explicit Outputs(Allocator& allocator) noexcept
        : full(allocator), half(allocator), preprocess(allocator), flattenedForeground(allocator),
          flattenedBackground(allocator), dilatedForeground(allocator),
          dilatedBackground(allocator), neighbor(allocator),
          reduced{Layer(allocator), Layer(allocator), Layer(allocator), Layer(allocator)} {
    }

    Layer full;
    Layer half;
    Layer preprocess;
    Image flattenedForeground;
    Image flattenedBackground;
    Image dilatedForeground;
    Image dilatedBackground;
    Layer neighbor;
    Layer reduced[MaxMips];
};

// 판 하나다. mutate가 view를 고치고, synthetic이면 setup 출력 대신 합성 preprocess를 넣는다.
struct Case {
    const char* label;
    void (*mutate)(render::RenderView& view) noexcept;
    bool synthetic;
    render::DepthOfFieldSetupOutput setup;
    int32 dilatePasses;
    int32 mips;
};

void MutateTwoPass(render::RenderView& view) noexcept {
    view.depthOfFieldSettings.maxForegroundRadius = 0.9f;
    view.depthOfFieldSettings.maxBackgroundRadius = 0.9f;
    view.post.cameraFstop = 0.025f;
}

void MutateFullResolution(render::RenderView& view) noexcept {
    view.depthOfFieldSettings.gatherResolutionDivisor = 1;
    view.depthOfFieldSettings.gatherAccumulatorQuality = 0;
    view.depthOfFieldSettings.maxForegroundRadius = 0.1f;
    view.depthOfFieldSettings.maxBackgroundRadius = 0.1f;
    view.post.cameraFstop = 0.2f;
}

void MutateAlphaThreePass(render::RenderView& view) noexcept {
    MutateTwoPass(view);
    view.depthOfFieldSettings.gatherResolutionDivisor = 1;
    view.depthOfFieldSettings.gatherRingCount = 3;
    view.post.propagateAlpha = true;
}

void MutateDepthBlur(render::RenderView& view) noexcept {
    MutateTwoPass(view);
    view.depthOfFieldSettings.recombineQuality = 0;
    view.post.depthOfField.depthBlurRadius = 60.0f;
    view.post.depthOfField.depthBlurAmount = 0.005f;
    view.post.cameraFstop = 1.0f;
}

void MutateAlphaUpsampled(render::RenderView& view) noexcept {
    MutateTwoPass(view);
    view.post.propagateAlpha = true;
    view.outputSize = UpsampledOutput;
    view.temporalAA = true;
    view.temporalUpsampling = true;
}

// 초점(2 m)부터 5.5 m까지의 배경을 초점이 맞은 것으로 본다. 장면의 먼 경사면(5–11 m)이 흐림 0에서
// 원래 흐림으로 돌아가는 구간을 지난다.
void MutateInFocusWall(render::RenderView& view) noexcept {
    MutateTwoPass(view);
    view.depthOfFieldInFocusDistance = 550.0f;
}

constexpr Case Cases[] = {
    {"half", &MutateTwoPass, false, render::DepthOfFieldSetupOutput::FullAndHalf, 2, 3},
    {"full resolution", &MutateFullResolution, false, render::DepthOfFieldSetupOutput::Full, 1, 2},
    {"alpha full resolution", &MutateAlphaThreePass, false, render::DepthOfFieldSetupOutput::Full,
     3, 4},
    {"depth blur", &MutateDepthBlur, false, render::DepthOfFieldSetupOutput::Half, 2, 2},
    {"in focus wall", &MutateInFocusWall, false, render::DepthOfFieldSetupOutput::FullAndHalf, 2,
     3},
    {"alpha upsampled input", &MutateAlphaUpsampled, true, render::DepthOfFieldSetupOutput::Half, 2,
     3}};

// view 픽셀의 깊이(cm)다. 0이면 하늘이다. 가까운 덩어리, 초점 근처 띠, 먼 경사면, 한 픽셀짜리 얇은
// 물체가 섞인다.
double SceneDepth(int32 x, int32 y) noexcept {
    if (y < 18) {
        return 0.0;
    }

    if (x >= 48 && x < 70 && y >= 30 && y < 60) {
        return 60.0 + 0.5 * (y - 30);
    }

    if (x % 23 == 7) {
        return 120.0;
    }

    if (y >= 70) {
        return 190.5 + 3.0 * (x % 9);
    }

    return 500.0 + 4.0 * x;
}

float SceneDeviceZ(int32 x, int32 y) noexcept {
    const double depth = SceneDepth(x, y);
    return depth > 0.0 ? static_cast<float>(NearPlane / depth) : 0.0f;
}

// view 픽셀의 색(rgb)과 투과(a)다. 넷의 평균까지 half로 정확하다.
double SceneColor(int32 x, int32 y, uint32 channel) noexcept {
    switch (channel) {
    case 0:
        return 0.25 * ((x * 3 + y) % 8);
    case 1:
        return 1.0 + 0.125 * (y % 8);
    case 2:
        return 0.0625 * ((x + y * 5) % 16);
    default:
        return 0.125 * ((x + y) % 9);
    }
}

bool BuildScene(Image& color, Image& depth) noexcept {
    if (!color.Resize(SceneExtent, true) || !depth.Resize(SceneExtent, false)) {
        return false;
    }

    for (int32 y = 0; y < SceneExtent.y; ++y) {
        for (int32 x = 0; x < SceneExtent.x; ++x) {
            const IntVec2 pixel(x - ViewMin.x, y - ViewMin.y);
            const bool inside =
                pixel.x >= 0 && pixel.y >= 0 && pixel.x < ViewSize.x && pixel.y < ViewSize.y;
            // view 사각형 밖은 크게 다른 값이라 잘못 읽으면 드러난다.
            depth.Set(x, y, 0, inside ? SceneDeviceZ(pixel.x, pixel.y) : 1.0f);
            for (uint32 channel = 0; channel < 4; ++channel) {
                const double value = inside ? SceneColor(pixel.x, pixel.y, channel) : 1024.0;
                color.Set(x, y, channel, static_cast<float>(value));
            }
        }
    }

    return true;
}

// TAA upsampling을 거친 입력 대신 넣는 합성 입력(알파 view)이다. CoC는 전경 덩어리·초점 0·배경
// 경사가 섞인다.
bool BuildSynthetic(IntVec2 size, Layer& out) noexcept {
    if (!out.color.Resize(size, true) || !out.coc.Resize(size, false)) {
        return false;
    }

    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                out.color.Set(x, y, channel, static_cast<float>(SceneColor(x, y, channel)));
            }

            float coc = 0.5f * static_cast<float>(x) - 8.0f;
            if (x >= 40 && x < 52 && y >= 20 && y < 44) {
                coc = -36.0f - 0.25f * static_cast<float>(y);
            } else if (y >= 60) {
                coc = 0.0f;
            }

            out.coc.Set(x, y, 0, coc);
        }
    }

    return true;
}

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

// readback할 텍스처 밉과 받을 자리다.
struct Capture {
    render::GraphTexture texture;
    Image* image = nullptr;
    IntVec2 size;
    uint32 mip = 0;
    render::RenderHandle handle;
};

struct CaptureList {
    static constexpr uint32 Capacity = 24;
    Capture items[Capacity];
    uint32 count = 0;

    void Add(render::GraphTexture texture, Image& image, IntVec2 size, uint32 mip = 0) noexcept {
        if (texture.IsNull()) {
            return;
        }

        if (count == Capacity) {
            Check(false, "the capture list holds every output");
            return;
        }

        Capture& item = items[count++];
        item.texture = texture;
        item.image = &image;
        item.size = size;
        item.mip = mip;
    }

    void Add(const render::DepthOfFieldTexture& texture, Layer& layer, IntVec2 size,
             uint32 mip = 0) noexcept {
        Add(texture.color, layer.color, size, mip);
        Add(texture.coc, layer.coc, size, mip);
    }
};

// 그래프에 pass를 다 넣고 읽을 텍스처를 모은다.
bool AddPasses(render::RenderGraph& graph, graphics::Device& device, render::PipelineCache& cache,
               render::ShaderSet& set, const render::DepthOfFieldShaders& opened,
               const render::DepthOfFieldPlan& plan, const render::DepthOfFieldCocModel& model,
               const Vec4& depthTransform, const Image& color, const Image& depth, bool synthetic,
               Outputs& out, CaptureList& captures) noexcept {
    render::DepthOfFieldInputs inputs;
    inputs.viewRectMin = ViewMin;
    inputs.depthTransform = depthTransform;
    inputs.plan = &plan;
    inputs.model = &model;
    if (!Upload(graph, color, "DepthOfFieldTestColor", inputs.sceneColor) ||
        !Upload(graph, depth, "DepthOfFieldTestDepth", inputs.sceneDepth)) {
        return false;
    }

    // 빈 입력과 꺼진 계획은 InvalidArgument다(pass를 넣지 않는다).
    render::DepthOfFieldInputs invalid = inputs;
    invalid.sceneDepth = render::GraphTexture{};
    auto rejected = render::AddDepthOfFieldSetupPass(graph, cache, set, opened, invalid);
    render::DepthOfFieldPlan disabled = plan;
    disabled.enabled = false;
    invalid = inputs;
    invalid.plan = &disabled;
    auto rejectedPlan = render::AddDepthOfFieldSetupPass(graph, cache, set, opened, invalid);
    auto rejectedTiles = render::AddDepthOfFieldTilePasses(graph, cache, set, opened, plan, {});
    Check(!rejected && rejected.Error() == ErrorCode::InvalidArgument && !rejectedPlan &&
              rejectedPlan.Error() == ErrorCode::InvalidArgument && !rejectedTiles &&
              rejectedTiles.Error() == ErrorCode::InvalidArgument,
          "incomplete inputs are rejected with InvalidArgument");

    auto setup = render::AddDepthOfFieldSetupPass(graph, cache, set, opened, inputs);
    if (!setup) {
        return false;
    }

    captures.Add(setup.Value().full, out.full, plan.fullSize);
    captures.Add(setup.Value().half, out.half, plan.gatherSize);
    const bool half = plan.setupOutput != render::DepthOfFieldSetupOutput::Full;
    render::DepthOfFieldTexture preprocess = half ? setup.Value().half : setup.Value().full;
    if (synthetic &&
        (!Upload(graph, out.preprocess.color, "DepthOfFieldTestPreprocessColor",
                 preprocess.color) ||
         !Upload(graph, out.preprocess.coc, "DepthOfFieldTestPreprocessCoc", preprocess.coc))) {
        return false;
    }

    auto tiles = render::AddDepthOfFieldTilePasses(graph, cache, set, opened, plan, preprocess);
    auto neighbor =
        render::AddDepthOfFieldDownsamplePass(graph, cache, set, opened, plan, preprocess);
    auto reduced =
        render::AddDepthOfFieldReducePasses(graph, device, cache, set, opened, plan, preprocess);
    if (!tiles || !neighbor || !reduced) {
        return false;
    }

    const IntVec2 tileCount = plan.TileCount();
    captures.Add(tiles.Value().flattened.foreground, out.flattenedForeground, tileCount);
    captures.Add(tiles.Value().flattened.background, out.flattenedBackground, tileCount);
    captures.Add(tiles.Value().dilated.foreground, out.dilatedForeground, tileCount);
    captures.Add(tiles.Value().dilated.background, out.dilatedBackground, tileCount);
    captures.Add(neighbor.Value(), out.neighbor,
                 IntVec2((plan.preprocessSize.x + 1) / 2, (plan.preprocessSize.y + 1) / 2));
    const IntVec2 reducedSize = plan.ReducedSize();
    for (uint32 mip = 0; mip < static_cast<uint32>(plan.mipCount); ++mip) {
        captures.Add(reduced.Value(), out.reduced[mip],
                     IntVec2(reducedSize.x >> mip, reducedSize.y >> mip), mip);
    }

    return true;
}

bool RunPasses(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
               const render::DepthOfFieldShaders& opened, const render::DepthOfFieldPlan& plan,
               const render::DepthOfFieldCocModel& model, const Vec4& depthTransform,
               const Image& color, const Image& depth, bool synthetic, Outputs& out) noexcept {
    render::RenderHandleTable handles(allocator);
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    CaptureList captures;
    bool ok = false;
    {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = 1;
        render::RenderGraph graph(graphDesc);
        ok = AddPasses(graph, device, cache, set, opened, plan, model, depthTransform, color, depth,
                       synthetic, out, captures);
        Check(ok, "the depth of field passes are added");
        // 밉마다 읽는 텍스처는 한 번만 내보낸다.
        for (uint32 index = 0; ok && index < captures.count; ++index) {
            Capture& item = captures.items[index];
            if (item.mip != 0) {
                continue;
            }

            auto handle = graph.ExportTexture(item.texture);
            ok = handle.IsOk();
            item.handle = handle ? handle.Value() : render::RenderHandle{};
        }

        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the depth of field graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the depth of field graph");
    for (uint32 index = 0; ok && index < captures.count; ++index) {
        const Capture& item = captures.items[index];
        render::RenderHandle handle;
        for (uint32 first = 0; first < captures.count; ++first) {
            const Capture& candidate = captures.items[first];
            if (candidate.mip == 0 && candidate.texture == item.texture) {
                handle = candidate.handle;
                break;
            }
        }

        const bool isColor =
            item.image == &out.full.color || item.image == &out.half.color ||
            item.image == &out.neighbor.color || item.image == &out.flattenedForeground ||
            item.image == &out.flattenedBackground || item.image == &out.dilatedForeground ||
            item.image == &out.dilatedBackground || item.image == &out.reduced[item.mip].color;
        auto texture = handles.Texture(handle);
        ok = texture && item.image->Resize(item.size, isColor) &&
             device
                 .ReadTexture(texture.Value(), item.mip, 0,
                              Span<uint8>(item.image->bytes.Data(), item.image->bytes.Size()))
                 .IsOk();
    }

    Check(ok, "the depth of field textures read back");
    for (uint32 index = 0; index < captures.count; ++index) {
        const render::RenderHandle handle = captures.items[index].handle;
        if (handle.IsNull()) {
            continue;
        }

        if (auto begun = handles.BeginRetire(handle)) {
            render::ReleaseRetiredResource(device, handle, begun.Value());
            Check(device.WaitIdle().IsOk(), "the device finishes the depth of field cleanup");
            Check(handles.Remove(handle).IsOk(), "the exported depth of field texture is removed");
        }
    }

    Check(handles.Count() == 0, "the handle table is empty after the depth of field graph");
    return ok;
}

// 한 출력의 대조 결과를 센다. 처음 몇 개만 값을 적는다.
struct Comparison {
    const char* what;
    uint32 mismatches = 0;

    explicit Comparison(const char* name) noexcept : what(name) {
    }

    void Expect(int32 x, int32 y, uint32 channel, double actual, double expected) noexcept {
        if (Near(actual, expected)) {
            return;
        }

        if (++mismatches <= 4) {
            printf("    %s %s (%d, %d) channel %u: GPU %.6g CPU %.6g\n", caseName, what, x, y,
                   channel, actual, expected);
        }
    }

    ~Comparison() {
        Check(mismatches == 0, what);
    }

    Comparison(const Comparison&) = delete;
    Comparison& operator=(const Comparison&) = delete;
};

IntVec2 SquareAt(IntVec2 origin, uint32 index, IntVec2 size) noexcept {
    return IntVec2(math::Min(origin.x + static_cast<int32>(index & 1u), size.x - 1),
                   math::Min(origin.y + static_cast<int32>(index >> 1), size.y - 1));
}

double ExpectedCoc(const render::DepthOfFieldCocModel& model, const Vec4& transform, float basis,
                   IntVec2 pixel) noexcept {
    const double inverse =
        double{SceneDeviceZ(pixel.x, pixel.y)} * double{transform.z} - double{transform.w};
    return render::DepthOfFieldCocRadius(model, static_cast<float>(1.0 / inverse), basis);
}

void CompareSetup(const Outputs& out, const render::DepthOfFieldPlan& plan,
                  const render::DepthOfFieldCocModel& model, const Vec4& transform) noexcept {
    const float basis = plan.encodedBasis;
    const bool wantsFull = plan.setupOutput != render::DepthOfFieldSetupOutput::Half;
    const bool wantsHalf = plan.setupOutput != render::DepthOfFieldSetupOutput::Full;
    Check(out.full.color.Present() == wantsFull && out.half.color.Present() == wantsHalf,
          "the setup pass writes the planned outputs only");
    Check((out.half.coc.Present() || out.full.coc.Present()) == plan.alpha,
          "a separate CoC texture exists in alpha views only");
    const uint32 colorChannels = plan.alpha ? 4 : 3;
    if (out.full.color.Present()) {
        Comparison color("the full resolution setup color equals the scene color");
        Comparison coc("the full resolution CoC equals the lens model");
        for (int32 y = 0; y < plan.fullSize.y; ++y) {
            for (int32 x = 0; x < plan.fullSize.x; ++x) {
                for (uint32 channel = 0; channel < colorChannels; ++channel) {
                    color.Expect(x, y, channel, out.full.color.At(x, y, channel),
                                 SceneColor(x, y, channel));
                }

                coc.Expect(x, y, 0, out.full.Coc(x, y),
                           ExpectedCoc(model, transform, basis, IntVec2(x, y)));
            }
        }
    }

    if (!out.half.color.Present()) {
        return;
    }

    Comparison color("the half resolution setup color is the average of four pixels");
    Comparison coc("the half resolution CoC is the smallest of four pixels");
    uint32 foreground = 0;
    uint32 background = 0;
    for (int32 y = 0; y < plan.gatherSize.y; ++y) {
        for (int32 x = 0; x < plan.gatherSize.x; ++x) {
            double sum[4] = {};
            double smallest = Unreachable;
            for (uint32 index = 0; index < 4; ++index) {
                const IntVec2 pixel = SquareAt(IntVec2(x * 2, y * 2), index, plan.fullSize);
                smallest = math::Min(smallest, ExpectedCoc(model, transform, basis, pixel));
                for (uint32 channel = 0; channel < 4; ++channel) {
                    sum[channel] += 0.25 * SceneColor(pixel.x, pixel.y, channel);
                }
            }

            for (uint32 channel = 0; channel < colorChannels; ++channel) {
                color.Expect(x, y, channel, out.half.color.At(x, y, channel), sum[channel]);
            }

            coc.Expect(x, y, 0, out.half.Coc(x, y), smallest);
            foreground += smallest < -1.0 ? 1u : 0u;
            background += smallest > 1.0 ? 1u : 0u;
        }
    }

    const bool inFocusWall = model.inFocusRadius >= 0.0f;
    Check((foreground > 0) != inFocusWall && background > 0,
          "the scene covers background blur, and foreground blur without an in focus wall");
}

// 타일 하나의 여섯 값이다(전경 최소·최대, 배경 최대·최소·교차 최소·보수 거리).
struct Tile {
    double foregroundMin = 0.0;
    double foregroundMax = -Unreachable;
    double backgroundMax = 0.0;
    double backgroundMin = Unreachable;
    double backgroundIntersect = Unreachable;
    double backgroundConservative = Unreachable;
};

using TileArray = Array<Tile>;

void CompareTiles(const Image& foreground, const Image& background, const Tile* expected,
                  IntVec2 count, const char* what) noexcept {
    Comparison comparison(what);
    for (int32 y = 0; y < count.y; ++y) {
        for (int32 x = 0; x < count.x; ++x) {
            const Tile& tile = expected[static_cast<usize>(y * count.x + x)];
            comparison.Expect(x, y, 0, foreground.At(x, y, 0), tile.foregroundMin);
            comparison.Expect(x, y, 1, foreground.At(x, y, 1), tile.foregroundMax);
            comparison.Expect(x, y, 4, background.At(x, y, 0), tile.backgroundMax);
            comparison.Expect(x, y, 5, background.At(x, y, 1), tile.backgroundMin);
            comparison.Expect(x, y, 6, background.At(x, y, 2), tile.backgroundIntersect);
            comparison.Expect(x, y, 7, background.At(x, y, 3), tile.backgroundConservative);
        }
    }
}

void CompareFlatten(const Outputs& out, const Layer& input, const render::DepthOfFieldPlan& plan,
                    TileArray& scratch) noexcept {
    const IntVec2 count = plan.TileCount();
    const uint32 samples = plan.preprocessSize == plan.gatherSize ? 1u : 4u;
    for (int32 y = 0; y < count.y; ++y) {
        for (int32 x = 0; x < count.x; ++x) {
            Tile tile;
            for (int32 texel = 0; texel < TileSide * TileSide; ++texel) {
                const IntVec2 at(x * TileSide + texel % TileSide, y * TileSide + texel / TileSide);
                const IntVec2 corner(at.x * plan.preprocessSize.x / plan.gatherSize.x,
                                     at.y * plan.preprocessSize.y / plan.gatherSize.y);
                for (uint32 index = 0; index < samples; ++index) {
                    const IntVec2 pixel = SquareAt(corner, index, plan.preprocessSize);
                    const double coc = input.Coc(pixel.x, pixel.y);
                    const double front = math::Min(coc, 0.0);
                    const double back = math::Max(coc, 0.0);
                    tile.foregroundMin = math::Min(tile.foregroundMin, front);
                    tile.foregroundMax = math::Max(tile.foregroundMax, front);
                    tile.backgroundMax = math::Max(tile.backgroundMax, back);
                    tile.backgroundMin = math::Min(tile.backgroundMin, back);
                    if (coc > 0.0) {
                        tile.backgroundIntersect = math::Min(tile.backgroundIntersect, coc);
                    }
                }
            }

            tile.backgroundConservative = tile.backgroundMin;
            scratch[static_cast<usize>(y * count.x + x)] = tile;
        }
    }

    CompareTiles(out.flattenedForeground, out.flattenedBackground, scratch.Data(), count,
                 "the flattened CoC tiles equal the CPU reference");
}

// dilate pass 하나의 참조다(셰이더 DepthOfFieldCocDilateCompute의 식). 이웃은 고리마다 정사각 둘레
// 타일이고, 닿는 거리는 그 고리에서 가장 가까운 자리다.
void DilateReference(const Tile* source, const Tile* minMax, render::DepthOfFieldDilateMode mode,
                     int32 radius, int32 multiplier, IntVec2 count, double cocToDistance,
                     Tile* target) noexcept {
    using Mode = render::DepthOfFieldDilateMode;
    for (int32 y = 0; y < count.y; ++y) {
        for (int32 x = 0; x < count.x; ++x) {
            const usize index = static_cast<usize>(y * count.x + x);
            Tile rings[render::MaxDepthOfFieldDilateRadius];
            for (int32 dy = -radius; dy <= radius; ++dy) {
                for (int32 dx = -radius; dx <= radius; ++dx) {
                    const IntVec2 at(x + dx * multiplier, y + dy * multiplier);
                    const int32 ring = math::Max(math::Abs(dx), math::Abs(dy));
                    if (ring == 0 || at.x < 0 || at.y < 0 || at.x >= count.x || at.y >= count.y) {
                        continue;
                    }

                    // 간격을 두 번 곱하는 것까지 UE와 같다.
                    const double step = static_cast<double>(multiplier * multiplier * TileSide);
                    const double gapX = math::Max(step * math::Abs(dx) - TileSide, 0.0);
                    const double gapY = math::Max(step * math::Abs(dy) - TileSide, 0.0);
                    const double closest = math::Sqrt(gapX * gapX + gapY * gapY) / cocToDistance;
                    const Tile& other = source[static_cast<usize>(at.y * count.x + at.x)];
                    Tile& bucket = rings[ring - 1];
                    bucket.foregroundMin = math::Min(bucket.foregroundMin, other.foregroundMin);
                    bucket.foregroundMax = math::Max(bucket.foregroundMax, other.foregroundMax);
                    bucket.backgroundMax = math::Max(bucket.backgroundMax, other.backgroundMax);
                    bucket.backgroundMin = math::Min(bucket.backgroundMin, other.backgroundMin);
                    bucket.backgroundIntersect =
                        math::Min(bucket.backgroundIntersect, other.backgroundIntersect + closest);
                    bucket.backgroundConservative = math::Min(
                        bucket.backgroundConservative, other.backgroundConservative + closest);
                }
            }

            Tile tile = source[index];
            if (mode == Mode::MinAbs) {
                tile.foregroundMin = minMax[index].foregroundMin;
                tile.backgroundMax = minMax[index].backgroundMax;
            } else {
                for (int32 ring = 0; ring < radius; ++ring) {
                    const double distance = multiplier * (ring + 1) * TileSide - TileSide;
                    if (-rings[ring].foregroundMin * cocToDistance > distance) {
                        tile.foregroundMin =
                            math::Min(tile.foregroundMin, rings[ring].foregroundMin);
                    }

                    if (rings[ring].backgroundMax * cocToDistance > distance) {
                        tile.backgroundMax =
                            math::Max(tile.backgroundMax, rings[ring].backgroundMax);
                    }
                }
            }

            if (mode != Mode::MinMax) {
                for (int32 ring = 0; ring < radius; ++ring) {
                    const Tile& bucket = rings[ring];
                    const double distance = multiplier * (ring + 1) * TileSide - TileSide;
                    if (-tile.foregroundMin * cocToDistance > distance) {
                        tile.foregroundMax = math::Max(tile.foregroundMax, bucket.foregroundMax);
                    }

                    if (tile.backgroundMax * cocToDistance > distance) {
                        tile.backgroundMin = math::Min(tile.backgroundMin, bucket.backgroundMin);
                        tile.backgroundIntersect =
                            math::Min(tile.backgroundIntersect, bucket.backgroundIntersect);
                    }

                    tile.backgroundConservative =
                        math::Min(tile.backgroundConservative, bucket.backgroundConservative);
                }
            }

            target[index] = tile;
        }
    }
}

void CompareDilate(const Outputs& out, const render::DepthOfFieldPlan& plan,
                   Allocator& allocator) noexcept {
    const IntVec2 count = plan.TileCount();
    const usize tiles = static_cast<usize>(count.x) * static_cast<usize>(count.y);
    TileArray flattened(allocator);
    TileArray minMax(allocator);
    TileArray current(allocator);
    TileArray next(allocator);
    if (!flattened.TryResize(tiles) || !minMax.TryResize(tiles) || !current.TryResize(tiles) ||
        !next.TryResize(tiles)) {
        Check(false, "the tile references are allocated");
        return;
    }

    for (int32 y = 0; y < count.y; ++y) {
        for (int32 x = 0; x < count.x; ++x) {
            Tile& tile = flattened[static_cast<usize>(y * count.x + x)];
            tile.foregroundMin = out.flattenedForeground.At(x, y, 0);
            tile.foregroundMax = out.flattenedForeground.At(x, y, 1);
            tile.backgroundMax = out.flattenedBackground.At(x, y, 0);
            tile.backgroundMin = out.flattenedBackground.At(x, y, 1);
            tile.backgroundIntersect = out.flattenedBackground.At(x, y, 2);
            tile.backgroundConservative = out.flattenedBackground.At(x, y, 3);
        }
    }

    using Mode = render::DepthOfFieldDilateMode;
    const double cocToDistance = plan.EncodedToGather() * (1.0 + 1.0 / (plan.ringCount + 0.5));
    const render::DepthOfFieldDilatePlan& dilate = plan.dilate;
    const auto copy = [tiles](const TileArray& from, TileArray& to) noexcept {
        for (usize index = 0; index < tiles; ++index) {
            to[index] = from[index];
        }
    };
    copy(flattened, current);
    if (dilate.count == 1) {
        DilateReference(flattened.Data(), nullptr, Mode::StandAlone, dilate.radius[0],
                        dilate.multiplier[0], count, cocToDistance, current.Data());
    } else {
        copy(flattened, minMax);
        for (int32 pass = 0; pass < dilate.count; ++pass) {
            DilateReference(minMax.Data(), nullptr, Mode::MinMax, dilate.radius[pass],
                            dilate.multiplier[pass], count, cocToDistance, next.Data());
            copy(next, minMax);
        }

        for (int32 pass = 0; pass < dilate.count; ++pass) {
            DilateReference(current.Data(), minMax.Data(), Mode::MinAbs, dilate.radius[pass],
                            dilate.multiplier[pass], count, cocToDistance, next.Data());
            copy(next, current);
        }
    }

    CompareTiles(out.dilatedForeground, out.dilatedBackground, current.Data(), count,
                 "the dilated CoC tiles equal the CPU reference");
    // 전경 흐림이 없는 경우(초점이 맞은 벽 — CompareSetup이 확인한다)에는 넓어지는 타일도 없다.
    bool foreground = false;
    uint32 widened = 0;
    for (usize index = 0; index < tiles; ++index) {
        foreground = foreground || flattened[index].foregroundMin < -1.0;
        widened += current[index].foregroundMin < flattened[index].foregroundMin ? 1u : 0u;
    }

    Check((widened > 0) == foreground,
          "the dilation carries foreground blur into neighboring tiles only when there is any");
}

// 입력의 픽셀 넷(origin부터, 사각형 안으로 자름)을 CoC에 맞춰 하나로 줄인 참조다.
struct ReducedPixel {
    double color[4] = {};
    double coc = 0.0;
};

ReducedPixel ReduceReference(const Layer& input, IntVec2 origin, double multiplier) noexcept {
    double coc[4];
    IntVec2 at[4];
    ReducedPixel result;
    for (uint32 index = 0; index < 4; ++index) {
        at[index] = SquareAt(origin, index, input.color.size);
        coc[index] = input.Coc(at[index].x, at[index].y);
        // 전경이 남고 배경끼리는 작은 쪽이 남는다(순서에 따라 다르다 — UE operator 2).
        if (index == 0 || math::Abs(result.coc) > coc[index]) {
            result.coc = coc[index];
        }
    }

    double total = 0.0;
    for (uint32 index = 0; index < 4; ++index) {
        const double weight =
            math::Clamp(1.0 - (result.coc - coc[index]) * 64.0 * multiplier, 0.0, 1.0);
        total += weight;
        for (uint32 channel = 0; channel < 4; ++channel) {
            result.color[channel] += input.color.At(at[index].x, at[index].y, channel) * weight;
        }
    }

    for (double& channel : result.color) {
        channel /= total;
    }

    return result;
}

void CompareReduced(const Layer& output, const Layer& input, bool alpha, double multiplier,
                    double cocScale, const char* what) noexcept {
    Comparison comparison(what);
    const uint32 colorChannels = alpha ? 4 : 3;
    for (int32 y = 0; y < output.color.size.y; ++y) {
        for (int32 x = 0; x < output.color.size.x; ++x) {
            const ReducedPixel expected = ReduceReference(input, IntVec2(x * 2, y * 2), multiplier);
            for (uint32 channel = 0; channel < colorChannels; ++channel) {
                comparison.Expect(x, y, channel, output.color.At(x, y, channel),
                                  expected.color[channel]);
            }

            comparison.Expect(x, y, 4, output.Coc(x, y), expected.coc * cocScale);
        }
    }
}

void CompareFirstMip(const Layer& output, const Layer& input, bool alpha) noexcept {
    Comparison comparison("the first gather mip equals the input with clamped edges");
    for (int32 y = 0; y < output.color.size.y; ++y) {
        for (int32 x = 0; x < output.color.size.x; ++x) {
            const IntVec2 at(math::Min(x, input.color.size.x - 1),
                             math::Min(y, input.color.size.y - 1));
            for (uint32 channel = 0; channel < 3; ++channel) {
                comparison.Expect(x, y, channel, output.color.At(x, y, channel),
                                  input.color.At(at.x, at.y, channel));
            }

            // 알파 view의 색 알파는 투과가 불투명도로 바뀐다.
            if (alpha) {
                comparison.Expect(x, y, 3, output.color.At(x, y, 3),
                                  1.0 - input.color.At(at.x, at.y, 3));
            }

            comparison.Expect(x, y, 4, output.Coc(x, y), input.Coc(at.x, at.y));
        }
    }
}

render::RenderView MakeView(const Case& entry) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::Pi<double> / 6.0;
    desc.nearPlane = NearPlane;
    desc.renderSize = ViewSize;
    desc.bufferSize = ViewSize;
    desc.post.depthOfField.focalDistance = FocusDistance;
    render::RenderView view;
    auto made = render::MakeRenderView(desc);
    Check(made.IsOk(), "the depth of field test view is valid");
    if (made) {
        view = made.Value();
    }

    entry.mutate(view);
    return view;
}

void RunCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             const render::DepthOfFieldShaders& opened, const Image& color, const Image& depth,
             const Case& entry) noexcept {
    caseName = entry.label;
    const render::RenderView view = MakeView(entry);
    const render::DepthOfFieldCocModel model = render::MakeDepthOfFieldCocModel(view);
    const render::DepthOfFieldPlan plan = render::PlanDepthOfField(view, model);
    const bool planned = plan.enabled && plan.setupOutput == entry.setup &&
                         plan.dilate.count == entry.dilatePasses && plan.mipCount == entry.mips;
    if (!planned) {
        printf("    %s plan: enabled %d setup %u dilate %d mips %d\n", caseName,
               plan.enabled ? 1 : 0, static_cast<uint32>(plan.setupOutput), plan.dilate.count,
               plan.mipCount);
    }

    Check(planned, "the plan has the outputs, dilate passes and mips of the case");
    Outputs out(allocator);
    if (!plan.enabled ||
        (entry.synthetic && !BuildSynthetic(plan.preprocessSize, out.preprocess))) {
        Check(false, "the depth of field case is ready");
        return;
    }

    const Vec4 transform = render::ComputeInvDeviceZToWorldZTransform(view.viewToClipNoJitter);
    if (!RunPasses(device, allocator, set, opened, plan, model, transform, color, depth,
                   entry.synthetic, out)) {
        return;
    }

    CompareSetup(out, plan, model, transform);
    const bool half = plan.setupOutput != render::DepthOfFieldSetupOutput::Full;
    const Layer& preprocess = entry.synthetic ? out.preprocess : half ? out.half : out.full;
    TileArray scratch(allocator);
    const IntVec2 tiles = plan.TileCount();
    if (!scratch.TryResize(static_cast<usize>(tiles.x) * static_cast<usize>(tiles.y))) {
        Check(false, "the tile reference is allocated");
        return;
    }

    CompareFlatten(out, preprocess, plan, scratch);
    CompareDilate(out, plan, allocator);
    CompareReduced(out.neighbor, preprocess, plan.alpha, 1.0, plan.EncodedToGather(),
                   "the neighbor comparison input equals the CPU reference");
    CompareFirstMip(out.reduced[0], preprocess, plan.alpha);
    for (int32 mip = 1; mip < plan.mipCount; ++mip) {
        CompareReduced(out.reduced[mip], out.reduced[mip - 1], plan.alpha,
                       0.5 / static_cast<double>(1 << (mip - 1)), 1.0,
                       "the gather mips equal the CPU reference");
    }
}

} // namespace

uint32 RunDepthOfFieldChecks(const char* name, graphics::Device& device,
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
    Image color(allocator);
    Image depth(allocator);
    const bool built = BuildScene(color, depth);
    Check(built, "the depth of field scene is built");
    if (!opened.IsOpen() || !built) {
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    for (const Case& entry : Cases) {
        RunCase(device, allocator, *set, opened, color, depth, entry);
    }

    caseName = "end";
    Check(device.WaitIdle().IsOk(), "the device idles after the depth of field test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the depth of field test leaves no validation errors");
    printf("  [%s] %s depth of field\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox
