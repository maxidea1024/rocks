#include "TranslucencyLightingVolumeSelfTest.h"

#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/TranslucencyLightingVolume.h>
#include <Renderer/TranslucencyLightingVolumeGpu.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s translucency lighting volume: %s\n", backendName, what);
    }
}

// 알려진 값 볼륨의 한 변(Sampled 4³)과 clear 시험 Dim 둘(group 4의 배수·아님)이다.
constexpr int32 KnownDim = 4;
constexpr int32 ClearDims[] = {8, 5};
// UV·lerp(float 상수·float 연산), GPU 표본(bilinear 가중 정밀도 — D3D 8 bit 분수), SH(같은 표본
// 값의 float 식) 여유다.
constexpr double UvTolerance = 1.0e-4;
constexpr double SampleTolerance = 1.0e-2;
constexpr double LightingRelativeTolerance = 1.0e-4;
constexpr double LightingAbsoluteTolerance = 1.0e-5;
// 결과 float4 여섯 칸(TranslucencyLightingVolumeProbe.rsf)이다.
constexpr uint32 ResultFloats = render::TranslucencyVolumeProbeResultBytes / sizeof(float);
constexpr uint32 InputFloats = render::TranslucencyVolumeProbeInputBytes / sizeof(float);

// 표본 하나: translated 위치, voxel offset, 법선과 방향 세기다.
struct Probe {
    float position[3];
    float offset[3];
    float normal[3];
    float intensity;
};

// inner 중심·안쪽·전이 띠·inner 밖·두 cascade 밖(clamp)·offset이다.
constexpr Probe Probes[] = {
    {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 1.0f},
    {{150.0f, -120.0f, 60.0f}, {0.0f, 0.0f, 0.0f}, {0.6f, 0.0f, 0.8f}, 0.75f},
    {{-190.0f, 30.0f, 170.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 1.0f},
    {{300.0f, 10.0f, -40.0f}, {0.0f, 0.0f, 0.0f}, {-0.48f, 0.6f, 0.64f}, 0.5f},
    {{-1000.0f, 50.0f, 900.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, 1.0f},
    {{20.0f, 40.0f, -60.0f}, {0.5f, -0.25f, 1.0f}, {0.0f, 0.8f, -0.6f}, 2.0f}};
constexpr uint32 ProbeCount = sizeof(Probes) / sizeof(Probes[0]);

// 볼륨 공간: inner (−200)³–(200)³(voxel 100), outer (−800)³–(800)³(voxel 400)이다.
render::TranslucencyLightingVolumeConstants KnownSpace() noexcept {
    render::TranslucencyLightingVolumeConstants space{};
    const float invDim = 1.0f / static_cast<float>(KnownDim);
    space.translucencyLightingVolumeMinInner =
        shader::ShaderFloat4{-200.0f, -200.0f, -200.0f, invDim};
    space.translucencyLightingVolumeMinOuter =
        shader::ShaderFloat4{-800.0f, -800.0f, -800.0f, invDim};
    space.translucencyLightingVolumeInvSizeInner =
        shader::ShaderFloat4{1.0f / 400.0f, 1.0f / 400.0f, 1.0f / 400.0f, 100.0f};
    space.translucencyLightingVolumeInvSizeOuter =
        shader::ShaderFloat4{1.0f / 1600.0f, 1.0f / 1600.0f, 1.0f / 1600.0f, 400.0f};
    return space;
}

// 알려진 값 texel(넷 — ambient inner·outer, directional inner·outer)이다. 칸마다 축 선형이다.
Vec4d KnownTexel(uint32 volume, int32 x, int32 y, int32 z) noexcept {
    switch (volume) {
    case 0:
        return Vec4d(0.5 + 0.25 * x, 1.0 + 0.125 * y, 2.0 + 0.0625 * z, 0.1 * (x + y + z));
    case 1:
        return Vec4d(3.0 - 0.5 * x, 0.25 + 0.5 * z, 1.0 + 0.25 * y, 0.5);
    case 2:
        return Vec4d(0.1 * x - 0.2, 0.05 * y, -0.1 * z, 0.0);
    default:
        return Vec4d(0.3, -0.1 * x, 0.2 * y, 0.0);
    }
}

// half로 올린 값(GPU가 읽는 값)이다.
double Quantized(double value) noexcept {
    return static_cast<double>(platform::PlatformMath::HalfToFloat(
        platform::PlatformMath::FloatToHalf(static_cast<float>(value))));
}

double Component(const Vec4d& value, uint32 channel) noexcept {
    return channel == 0 ? value.x : channel == 1 ? value.y : channel == 2 ? value.z : value.w;
}

// CPU trilinear(clamp — texel 중심 (i + 0.5) ÷ Dim)다.
Vec4d SampleKnown(uint32 volume, const Vec3d& uv) noexcept {
    const double coords[3] = {uv.x * KnownDim - 0.5, uv.y * KnownDim - 0.5, uv.z * KnownDim - 0.5};
    int32 low[3];
    int32 high[3];
    double frac[3];
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double floor = math::Floor(coords[axis]);
        frac[axis] = coords[axis] - floor;
        low[axis] = math::Clamp(static_cast<int32>(floor), 0, KnownDim - 1);
        high[axis] = math::Clamp(static_cast<int32>(floor) + 1, 0, KnownDim - 1);
    }

    double sum[4] = {};
    for (uint32 corner = 0; corner < 8; ++corner) {
        const bool hx = (corner & 1u) != 0;
        const bool hy = (corner & 2u) != 0;
        const bool hz = (corner & 4u) != 0;
        const double weight = (hx ? frac[0] : 1.0 - frac[0]) * (hy ? frac[1] : 1.0 - frac[1]) *
                              (hz ? frac[2] : 1.0 - frac[2]);
        const Vec4d texel =
            KnownTexel(volume, hx ? high[0] : low[0], hy ? high[1] : low[1], hz ? high[2] : low[2]);
        for (uint32 channel = 0; channel < 4; ++channel) {
            sum[channel] += weight * Quantized(Component(texel, channel));
        }
    }

    return Vec4d(sum[0], sum[1], sum[2], sum[3]);
}

bool Near(double value, double expected, double absolute, double relative) noexcept {
    return math::Abs(value - expected) <= absolute + relative * math::Abs(expected);
}

bool Near4(const Vec4d& value, const Vec4d& expected, double absolute, double relative,
           uint32 channels = 4) noexcept {
    bool ok = true;
    for (uint32 channel = 0; channel < channels; ++channel) {
        ok =
            ok && Near(Component(value, channel), Component(expected, channel), absolute, relative);
    }

    return ok;
}

enum class VolumeSource : uint8 {
    Known,
    Cleared,
    Black
};

struct ProbeRun {
    bool ok = false;
    float results[ProbeCount * ResultFloats] = {};
};

bool ReadProbeResults(graphics::Device& device, render::RenderHandleTable& handles,
                      render::RenderHandle exported,
                      float (&results)[ProbeCount * ResultFloats]) noexcept {
    auto buffer = handles.Buffer(exported);
    return buffer &&
           device
               .ReadBuffer(buffer.Value(), 0,
                           Span<uint8>(reinterpret_cast<uint8*>(results), sizeof(results)))
               .IsOk();
}

} // namespace

Result<render::RenderHandle> AddTranslucencyVolumeProbeExport(
    render::RenderGraph& graph, render::PipelineCache& cache, render::ShaderSet& set,
    const render::TranslucencyLightingVolumeShaders& opened,
    const render::TranslucencyLightingVolumeTextures& textures,
    const render::TranslucencyLightingVolumeConstants& space) noexcept {
    using ResultType = Result<render::RenderHandle>;
    float inputs[ProbeCount * InputFloats] = {};
    for (uint32 index = 0; index < ProbeCount; ++index) {
        float* input = inputs + index * InputFloats;
        for (uint32 axis = 0; axis < 3; ++axis) {
            input[axis] = Probes[index].position[axis];
            input[4 + axis] = Probes[index].offset[axis];
            input[8 + axis] = Probes[index].normal[axis];
        }

        input[11] = Probes[index].intensity;
    }

    graphics::BufferDesc inputDesc;
    inputDesc.size = sizeof(inputs);
    inputDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
    graphics::BufferDesc resultDesc;
    resultDesc.size = ProbeCount * render::TranslucencyVolumeProbeResultBytes;
    resultDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                       graphics::BufferUsage::Raw;
    auto inputBuffer = graph.CreateBuffer(inputDesc, "TranslucencyVolumeProbeInputs");
    auto resultBuffer = graph.CreateBuffer(resultDesc, "TranslucencyVolumeProbeResults");
    if (!inputBuffer || !resultBuffer) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    if (auto uploaded = graph.UploadBuffer(
            inputBuffer.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(inputs), sizeof(inputs)));
        !uploaded) {
        return ResultType::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc readView;
    readView.kind = graphics::BufferViewKind::Raw;
    readView.access = graphics::ViewAccess::Read;
    graphics::BufferViewDesc writeView;
    writeView.kind = graphics::BufferViewKind::Raw;
    writeView.access = graphics::ViewAccess::ReadWrite;
    auto inputView = graph.CreateBufferView(inputBuffer.Value(), readView);
    auto resultView = graph.CreateBufferView(resultBuffer.Value(), writeView);
    if (!inputView || !resultView) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (auto added = render::AddTranslucencyLightingVolumeProbePass(
            graph, cache, set, opened, textures, space, inputView.Value(), ProbeCount,
            resultView.Value());
        !added) {
        return ResultType::Failure(added.Error());
    }

    return graph.ExportBuffer(resultBuffer.Value(), graphics::ResourceAccess::SrvCompute);
}

bool TranslucencyVolumeProbeIsZero(graphics::Device& device, render::RenderHandleTable& handles,
                                   render::RenderHandle exported) noexcept {
    float results[ProbeCount * ResultFloats] = {};
    if (!ReadProbeResults(device, handles, exported, results)) {
        return false;
    }

    for (uint32 index = 0; index < ProbeCount; ++index) {
        for (uint32 slot = 2 * 4; slot < ResultFloats; ++slot) {
            if (results[index * ResultFloats + slot] != 0.0f) {
                return false;
            }
        }
    }

    return true;
}

namespace {

// 그래프 한 번: 볼륨을 만들고(source) 표본 대조 CS 결과를 readback한다.
void RunProbe(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
              const render::TranslucencyLightingVolumeShaders& opened, VolumeSource source,
              int32 dim, ProbeRun& out) noexcept {
    render::RenderHandleTable handles(allocator);
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    render::RenderHandle exported;
    {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = 1;
        render::RenderGraph graph(graphDesc);
        render::TranslucencyLightingVolumeTextures textures;
        bool ok = true;
        if (source == VolumeSource::Known) {
            graphics::TextureDesc desc;
            desc.dimension = graphics::TextureDimension::Texture3D;
            desc.width = KnownDim;
            desc.height = KnownDim;
            desc.depth = KnownDim;
            desc.format = render::TranslucencyLightingVolumeFormat;
            desc.usage = graphics::TextureUsage::Sampled;
            render::GraphTexture made[4];
            for (uint32 volume = 0; ok && volume < 4; ++volume) {
                uint16 texels[KnownDim * KnownDim * KnownDim * 4];
                for (int32 z = 0; z < KnownDim; ++z) {
                    for (int32 y = 0; y < KnownDim; ++y) {
                        for (int32 x = 0; x < KnownDim; ++x) {
                            const Vec4d value = KnownTexel(volume, x, y, z);
                            const usize base =
                                ((static_cast<usize>(z) * KnownDim + y) * KnownDim + x) * 4;
                            for (uint32 channel = 0; channel < 4; ++channel) {
                                texels[base + channel] = platform::PlatformMath::FloatToHalf(
                                    static_cast<float>(Component(value, channel)));
                            }
                        }
                    }
                }

                auto texture = graph.CreateTexture(desc, "TranslucencyVolumeKnown");
                ok = texture &&
                     graph
                         .UploadTexture(texture.Value(), 0,
                                        Span<const uint8>(reinterpret_cast<const uint8*>(texels),
                                                          sizeof(texels)))
                         .IsOk();
                made[volume] = texture ? texture.Value() : render::GraphTexture{};
            }

            textures.ambient[0] = made[0];
            textures.ambient[1] = made[1];
            textures.directional[0] = made[2];
            textures.directional[1] = made[3];
        } else if (source == VolumeSource::Cleared) {
            auto cleared =
                render::AddTranslucencyLightingVolumeClearPass(graph, cache, set, opened, dim);
            ok = cleared.IsOk();
            textures = cleared ? cleared.Value() : render::TranslucencyLightingVolumeTextures{};
        } else {
            auto black = render::CreateTranslucencyLightingVolumeBlack(graph);
            ok = black.IsOk();
            textures = black ? black.Value() : render::TranslucencyLightingVolumeTextures{};
        }

        Check(ok, "the probed volume is made");
        auto handle =
            ok ? AddTranslucencyVolumeProbeExport(graph, cache, set, opened, textures, KnownSpace())
               : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
        Check(handle.IsOk(), "the probe pass is added");
        exported = handle ? handle.Value() : render::RenderHandle{};
        auto executed =
            handle ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the probe graph executes");
        if (!executed && handle) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        out.ok = executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the probe graph");
    if (out.ok) {
        out.ok = ReadProbeResults(device, handles, exported, out.results);
        Check(out.ok, "the probe results read back");
    }

    if (!exported.IsNull()) {
        auto begun = handles.BeginRetire(exported);
        if (begun) {
            render::ReleaseRetiredResource(device, exported, begun.Value());
            Check(device.WaitIdle().IsOk(), "the device finishes the probe cleanup");
            Check(handles.Remove(exported).IsOk(), "the exported results are removed");
        }
    }

    Check(handles.Count() == 0, "the handle table is empty after the probe graph");
}

Vec4d ResultAt(const ProbeRun& run, uint32 probe, uint32 slot) noexcept {
    const float* value = run.results + probe * ResultFloats + slot * 4;
    return Vec4d(value[0], value[1], value[2], value[3]);
}

void CheckKnown(const ProbeRun& run) noexcept {
    const render::TranslucencyLightingVolumeConstants space = KnownSpace();
    uint32 badUv = 0;
    uint32 badSample = 0;
    uint32 badLighting = 0;
    for (uint32 index = 0; index < ProbeCount; ++index) {
        const Probe& probe = Probes[index];
        const Vec3d position(probe.position[0], probe.position[1], probe.position[2]);
        const Vec3d offset(probe.offset[0], probe.offset[1], probe.offset[2]);
        const render::TranslucencyVolumeUvs uvs =
            render::ComputeTranslucencyVolumeUvs(space, position, offset);
        const Vec4d innerUv = ResultAt(run, index, 0);
        const Vec4d outerUv = ResultAt(run, index, 1);
        const bool uvOk =
            Near4(innerUv, Vec4d(uvs.inner.x, uvs.inner.y, uvs.inner.z, uvs.lerpFactor),
                  UvTolerance, 0.0) &&
            Near4(outerUv, Vec4d(uvs.outer.x, uvs.outer.y, uvs.outer.z, 0.0), UvTolerance, 0.0);
        badUv += uvOk ? 0u : 1u;

        // 표본은 GPU UV로 CPU trilinear한 값의 lerp(outer, inner, f)다.
        const double lerpFactor = innerUv.w;
        const Vec3d gpuInner(innerUv.x, innerUv.y, innerUv.z);
        const Vec3d gpuOuter(outerUv.x, outerUv.y, outerUv.z);
        const Vec4d innerAmbient = SampleKnown(0, gpuInner);
        const Vec4d outerAmbient = SampleKnown(1, gpuOuter);
        const Vec4d innerDirectional = SampleKnown(2, gpuInner);
        const Vec4d outerDirectional = SampleKnown(3, gpuOuter);
        const Vec4d expectedAmbient = outerAmbient + (innerAmbient - outerAmbient) * lerpFactor;
        const Vec4d expectedDirectional =
            outerDirectional + (innerDirectional - outerDirectional) * lerpFactor;
        const Vec4d ambient = ResultAt(run, index, 2);
        const Vec4d directional = ResultAt(run, index, 3);
        const bool sampleOk =
            Near4(ambient, expectedAmbient, SampleTolerance, SampleTolerance) &&
            Near4(directional, expectedDirectional, SampleTolerance, SampleTolerance, 3);
        badSample += sampleOk ? 0u : 1u;

        // SH 식은 GPU 표본 값으로 CPU가 다시 계산한다.
        const Vec3d normal(probe.normal[0], probe.normal[1], probe.normal[2]);
        const Vec4d nonDirectional = render::TranslucencyVolumeLightingNonDirectional(ambient);
        const Vec4d directionalLighting = render::TranslucencyVolumeLightingDirectional(
            ambient, Vec3d(directional.x, directional.y, directional.z), normal, probe.intensity);
        const bool lightingOk = Near4(ResultAt(run, index, 4), nonDirectional,
                                      LightingAbsoluteTolerance, LightingRelativeTolerance) &&
                                Near4(ResultAt(run, index, 5), directionalLighting,
                                      LightingAbsoluteTolerance, LightingRelativeTolerance);
        badLighting += lightingOk ? 0u : 1u;
        if (!uvOk || !sampleOk || !lightingOk) {
            printf("    probe %u: inner uv (%.6g, %.6g, %.6g, %.6g) CPU (%.6g, %.6g, %.6g, %.6g), "
                   "ambient (%.6g, %.6g, %.6g, %.6g) CPU (%.6g, %.6g, %.6g, %.6g)\n",
                   index, innerUv.x, innerUv.y, innerUv.z, innerUv.w, uvs.inner.x, uvs.inner.y,
                   uvs.inner.z, uvs.lerpFactor, ambient.x, ambient.y, ambient.z, ambient.w,
                   expectedAmbient.x, expectedAmbient.y, expectedAmbient.z, expectedAmbient.w);
        }
    }

    Check(badUv == 0, "the volume UVs and cascade lerp equal the CPU reference");
    Check(badSample == 0, "the sampled ambient and directional values equal CPU trilinear");
    Check(badLighting == 0, "the SH lighting equals the CPU formula on the sampled values");
    // 표본마다 inner 중심 lerp 1, inner 밖 lerp 0이다(시나리오 보장).
    Check(run.results[3] == 1.0f && run.results[3 * ResultFloats + 3] == 0.0f,
          "the inner center lerps fully inside and the outside probe uses the outer cascade");
}

void CheckZero(const ProbeRun& run, const char* what) noexcept {
    bool zero = true;
    for (uint32 index = 0; index < ProbeCount; ++index) {
        for (uint32 slot = 2; slot < 6; ++slot) {
            const Vec4d value = ResultAt(run, index, slot);
            zero = zero && value.x == 0.0 && value.y == 0.0 && value.z == 0.0 && value.w == 0.0;
        }
    }

    Check(zero, what);
}

} // namespace

uint32 RunTranslucencyLightingVolumeChecks(const char* name, graphics::Device& device,
                                           Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    render::TranslucencyLightingVolumeShaders opened;
    Check(render::OpenTranslucencyLightingVolume(allocator, *set, opened).IsOk(),
          "the clear and probe compute shaders open from the engine shader set");
    if (!opened.IsOpen()) {
        return failures;
    }

    if (!render::TranslucencyLightingVolumeSupported(device)) {
        printf("    %s translucency lighting volume: RGBA16Float storage writes are not supported; "
               "only the black volume is probed\n",
               name);
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    ProbeRun known;
    RunProbe(device, allocator, *set, opened, VolumeSource::Known, KnownDim, known);
    if (known.ok) {
        CheckKnown(known);
    }

    if (render::TranslucencyLightingVolumeSupported(device)) {
        for (const int32 dim : ClearDims) {
            ProbeRun cleared;
            RunProbe(device, allocator, *set, opened, VolumeSource::Cleared, dim, cleared);
            if (cleared.ok) {
                CheckZero(cleared, "the cleared volume samples and lights to zero");
            }
        }
    }

    ProbeRun black;
    RunProbe(device, allocator, *set, opened, VolumeSource::Black, 1, black);
    if (black.ok) {
        CheckZero(black, "the black volume samples and lights to zero");
    }

    Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return failures;
}

} // namespace sandbox
