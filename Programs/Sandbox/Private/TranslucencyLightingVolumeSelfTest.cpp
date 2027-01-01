#include "TranslucencyLightingVolumeSelfTest.h"

#include "AmbientCubemapSelfTest.h"
#include "SandboxShaders.h"
#include "../../../Engine/Shaders/Shared/GpuSceneLayout.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/GpuScene.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/HeterogeneousVolumeAvsm.h>
#include <Renderer/HeterogeneousVolumeShadow.h>
#include <Renderer/HeterogeneousVolumeShadowGpu.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/LightFunctionAtlas.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RenderView.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/TranslucencyLightingVolume.h>
#include <Renderer/TranslucencyLightingVolumeGpu.h>
#include <Renderer/VirtualShadowReads.h>
#include <Renderer/VolumetricCloudShadow.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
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
constexpr uint32 ResultFloats = TranslucencyVolumeProbeResultFloats;
constexpr uint32 InputFloats = render::TranslucencyVolumeProbeInputBytes / sizeof(float);

// inner 중심·안쪽·전이 띠·inner 밖·두 cascade 밖(clamp)·offset이다.
constexpr TranslucencyVolumeProbePoint Probes[] = {
    {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 1.0f},
    {{150.0f, -120.0f, 60.0f}, {0.0f, 0.0f, 0.0f}, {0.6f, 0.0f, 0.8f}, 0.75f},
    {{-190.0f, 30.0f, 170.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 1.0f},
    {{300.0f, 10.0f, -40.0f}, {0.0f, 0.0f, 0.0f}, {-0.48f, 0.6f, 0.64f}, 0.5f},
    {{-1000.0f, 50.0f, 900.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, 1.0f},
    {{20.0f, 40.0f, -60.0f}, {0.5f, -0.25f, 1.0f}, {0.0f, 0.8f, -0.6f}, 2.0f}};
constexpr uint32 ProbeCount = sizeof(Probes) / sizeof(Probes[0]);
// ambient cubemap 주입 항목 둘의 시험 cube 배율과 색 배율(52.9절 TLV4b)이다.
constexpr double AmbientCubeScales[2] = {1.0, 2.0};
constexpr float AmbientCubeTints[2][3] = {{1.0f, 0.5f, 0.25f}, {0.5f, 0.75f, 1.5f}};

// 항목 둘이 모든 voxel ambient rgb에 더하는 값(평균 색 × 색 배율의 합)이다.
Vec3d AmbientCubemapInjectAdd() noexcept {
    Vec3d sum;
    for (uint32 entry = 0; entry < 2; ++entry) {
        const Vec3d average = AmbientTestCubeAverage(MakeAmbientTestCube(AmbientCubeScales[entry]));
        sum = sum + Vec3d(average.x * AmbientCubeTints[entry][0],
                          average.y * AmbientCubeTints[entry][1],
                          average.z * AmbientCubeTints[entry][2]);
    }

    return sum;
}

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

// blur 볼륨의 texel이다: 선형 값은 커널이 안쪽을 바꾸지 않으므로 x 채널에 비선형 항을 더한다(커널
// 모양이 안쪽 voxel에서도 드러나게).
Vec4d BlurSourceTexel(uint32 volume, int32 x, int32 y, int32 z) noexcept {
    Vec4d texel = KnownTexel(volume, x, y, z);
    texel.x += 0.25 * static_cast<double>((x * 7 + y * 3 + z * 5) % 4);
    return texel;
}

// 공간 blur(52.9절 TLV4a) 뒤 texel이다: half로 올린 blur 원본 값에 CPU 필터 참조를 걸고 다시 half로
// 올린다(필터 CS가 RGBA16Float로 쓴다).
Vec4d FilteredKnownTexel(uint32 volume, int32 x, int32 y, int32 z) noexcept {
    Vec4d values[KnownDim * KnownDim * KnownDim];
    for (int32 vz = 0; vz < KnownDim; ++vz) {
        for (int32 vy = 0; vy < KnownDim; ++vy) {
            for (int32 vx = 0; vx < KnownDim; ++vx) {
                const Vec4d texel = BlurSourceTexel(volume, vx, vy, vz);
                values[vx + KnownDim * (vy + KnownDim * vz)] = Vec4d(
                    Quantized(texel.x), Quantized(texel.y), Quantized(texel.z), Quantized(texel.w));
            }
        }
    }

    const Vec4d filtered = render::TranslucencyVolumeSpatialFilterVoxel(
        Span<const Vec4d>(values, KnownDim * KnownDim * KnownDim), KnownDim, IntVec3(x, y, z));
    return Vec4d(Quantized(filtered.x), Quantized(filtered.y), Quantized(filtered.z),
                 Quantized(filtered.w));
}

// temporal 시험(52.10절 TLV5a)의 history 볼륨 texel이다(넷 — 이번 값과 다른 축 선형).
Vec4d HistoryTexel(uint32 volume, int32 x, int32 y, int32 z) noexcept {
    const double offset = static_cast<double>(volume);
    return Vec4d(1.5 - 0.125 * x + 0.25 * offset, 0.5 * y - 0.1 * offset, 0.25 + 0.1 * z,
                 0.3 + 0.05 * offset);
}

// temporal 공간이다: 이번은 KnownSpace(카메라 원점 — translated = world)다. inner 직전 min은 (−300,
// −100, −200)(voxel 100 — x는 c + 1.5라 끝 줄 범위 밖, y는 c − 0.5라 첫 줄 −0.5가 0 쪽 자르기로 0),
// outer 직전 min은 (−900, −500, −900)·voxel 200(크기 나눔 — x·z는 2c + 1.5, y는 2c − 0.5)이다. 모든
// 좌표가 정수 사이 가운데라 float 자르기가 CPU와 같다. 가중 0.9다.
constexpr double TemporalHistoryWeight = 0.9;

render::TranslucencyLightingVolumeTemporalSpace TemporalSpace() noexcept {
    render::TranslucencyLightingVolumeTemporalSpace space;
    space.currentMin[0] = Vec3d(-200.0, -200.0, -200.0);
    space.currentMin[1] = Vec3d(-800.0, -800.0, -800.0);
    space.currentVoxelSize[0] = 100.0;
    space.currentVoxelSize[1] = 400.0;
    space.previousMin[0] = Vec3d(-300.0, -100.0, -200.0);
    space.previousMin[1] = Vec3d(-900.0, -500.0, -900.0);
    space.previousVoxelSize[0] = 100.0;
    space.previousVoxelSize[1] = 200.0;
    space.historyWeight = TemporalHistoryWeight;
    return space;
}

// temporal 표지 갈래(52.11절 TLV5b3) 시험의 표지다(KnownDim³, cascade 0·1): 이번 표지는 (x + y + z
// + cascade) mod 4 ≠ 0, 직전 표지는 (x + 2y + z + cascade) mod 3 ≠ 0인 voxel이 255다(둘 다 0과
// 255가 섞인다).
constexpr usize KnownMarkVoxels = static_cast<usize>(KnownDim) * KnownDim * KnownDim;

bool KnownTemporalMarked(bool history, uint32 cascade, const IntVec3& coord) noexcept {
    const int32 offset = static_cast<int32>(cascade);
    return history ? (coord.x + 2 * coord.y + coord.z + offset) % 3 != 0
                   : (coord.x + coord.y + coord.z + offset) % 4 != 0;
}

// 표지(cascade 순서로 KnownDim³ — UploadKnownMarks 배치)를 채운다.
void FillKnownTemporalMarks(
    bool history,
    uint32 (&marks)[KnownMarkVoxels * render::TranslucencyLightingVolumeCascadeCount]) noexcept {
    for (uint32 cascade = 0; cascade < render::TranslucencyLightingVolumeCascadeCount; ++cascade) {
        for (int32 z = 0; z < KnownDim; ++z) {
            for (int32 y = 0; y < KnownDim; ++y) {
                for (int32 x = 0; x < KnownDim; ++x) {
                    marks[cascade * KnownMarkVoxels +
                          static_cast<usize>(x + KnownDim * (y + KnownDim * z))] =
                        KnownTemporalMarked(history, cascade, IntVec3(x, y, z))
                            ? render::TranslucencyVolumeMarkValue
                            : 0u;
                }
            }
        }
    }
}

// temporal 표지 갈래 종류다: 표지 없음(52.10절 TLV5a), 이번 표지만(직전 표지 없음 — UE
// HasMarkHistory 0이라 history는 그대로 쓴다), 이번·직전 표지.
enum class TemporalMarks : uint8 {
    None,
    Current,
    CurrentAndHistory
};

// temporal 뒤 texel이다: half로 올린 이번·history 값을 CPU 재투영 탭으로 섞고 다시 half로 올린다
// (cascade = 볼륨 번호 % 2). 표지가 있으면 이번 표지 0 voxel은 0이고, 직전 표지가 있으면 자른
// history 좌표의 직전 표지가 0일 때 history를 쓰지 않는다(alpha 0 — 52.11절 TLV5b3).
Vec4d TemporalKnownTexel(uint32 volume, int32 x, int32 y, int32 z,
                         TemporalMarks marks = TemporalMarks::None) noexcept {
    const uint32 cascade = volume % render::TranslucencyLightingVolumeCascadeCount;
    if (marks != TemporalMarks::None && !KnownTemporalMarked(false, cascade, IntVec3(x, y, z))) {
        return Vec4d(0.0, 0.0, 0.0, 0.0);
    }

    const render::TranslucencyVolumeTemporalTap tap = render::TranslucencyVolumeTemporalReproject(
        TemporalSpace(), cascade, IntVec3(x, y, z), KnownDim);
    const double blend = marks == TemporalMarks::CurrentAndHistory &&
                                 !KnownTemporalMarked(true, cascade, tap.historyCoord)
                             ? 0.0
                             : tap.blend;
    const Vec4d current = KnownTexel(volume, x, y, z);
    const Vec4d history =
        HistoryTexel(volume, tap.historyCoord.x, tap.historyCoord.y, tap.historyCoord.z);
    double blended[4];
    for (uint32 channel = 0; channel < 4; ++channel) {
        const double a = Quantized(Component(current, channel));
        const double b = Quantized(Component(history, channel));
        blended[channel] = Quantized(a + (b - a) * blend);
    }

    return Vec4d(blended[0], blended[1], blended[2], blended[3]);
}

// 표본 대조가 읽는 볼륨 texel 종류다(알려진 값·blur 뒤·temporal 뒤·표지 갈래 temporal 뒤 — 이번
// 표지만, 이번·직전 표지).
enum class KnownTexels : uint8 {
    Plain,
    Filtered,
    Temporal,
    TemporalMarked,
    TemporalMarkedHistory
};

// CPU trilinear(clamp — texel 중심 (i + 0.5) ÷ Dim)다. kind가 texel 종류를 고른다.
Vec4d SampleKnown(uint32 volume, const Vec3d& uv, KnownTexels kind) noexcept {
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
        const int32 x = hx ? high[0] : low[0];
        const int32 y = hy ? high[1] : low[1];
        const int32 z = hz ? high[2] : low[2];
        const TemporalMarks marks = kind == KnownTexels::TemporalMarked ? TemporalMarks::Current
                                    : kind == KnownTexels::TemporalMarkedHistory
                                        ? TemporalMarks::CurrentAndHistory
                                        : TemporalMarks::None;
        const Vec4d texel = kind == KnownTexels::Filtered ? FilteredKnownTexel(volume, x, y, z)
                            : kind == KnownTexels::Plain
                                ? KnownTexel(volume, x, y, z)
                                : TemporalKnownTexel(volume, x, y, z, marks);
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
    // 알려진 값 볼륨에 공간 blur(52.9절 TLV4a)를 건 볼륨이다.
    KnownFiltered,
    // 알려진 값 볼륨에 ambient cubemap 항목 둘(52.9절 TLV4b)을 주입한 볼륨이다.
    KnownAmbientCubemap,
    // 알려진 값 볼륨과 알려진 history를 temporal CS(52.10절 TLV5a)로 섞은 볼륨이다.
    KnownTemporal,
    // KnownTemporal의 표지 갈래(52.11절 TLV5b3)다: 이번 표지만(직전 표지 없음), 이번·직전 표지.
    KnownTemporalMarked,
    KnownTemporalMarkedHistory,
    Cleared,
    Black
};

struct ProbeRun {
    bool ok = false;
    float results[ProbeCount * ResultFloats] = {};
};

} // namespace

bool ReadTranslucencyVolumeProbeResults(graphics::Device& device,
                                        render::RenderHandleTable& handles,
                                        render::RenderHandle exported,
                                        Span<float> results) noexcept {
    auto buffer = handles.Buffer(exported);
    return buffer && device
                         .ReadBuffer(buffer.Value(), 0,
                                     Span<uint8>(reinterpret_cast<uint8*>(results.Data()),
                                                 results.Size() * sizeof(float)))
                         .IsOk();
}

Result<render::RenderHandle>
AddTranslucencyVolumeProbeExport(render::RenderGraph& graph, render::PipelineCache& cache,
                                 render::ShaderSet& set,
                                 const render::TranslucencyLightingVolumeShaders& opened,
                                 const render::TranslucencyLightingVolumeTextures& textures,
                                 const render::TranslucencyLightingVolumeConstants& space,
                                 Span<const TranslucencyVolumeProbePoint> probes) noexcept {
    using ResultType = Result<render::RenderHandle>;
    if (probes.IsEmpty()) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 count = static_cast<uint32>(probes.Size());
    auto allocated = graph.Arena().TryNewArray<float>(usize{count} * InputFloats);
    if (!allocated) {
        return ResultType::Failure(allocated.Error());
    }

    const Span<float> inputs = allocated.Value();
    for (uint32 index = 0; index < count; ++index) {
        float* input = inputs.Data() + usize{index} * InputFloats;
        for (uint32 axis = 0; axis < 3; ++axis) {
            input[axis] = probes[index].position[axis];
            input[4 + axis] = probes[index].offset[axis];
            input[8 + axis] = probes[index].normal[axis];
        }

        input[3] = 0.0f;
        input[7] = 0.0f;
        input[11] = probes[index].intensity;
    }

    graphics::BufferDesc inputDesc;
    inputDesc.size = inputs.Size() * sizeof(float);
    inputDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
    graphics::BufferDesc resultDesc;
    resultDesc.size = usize{count} * render::TranslucencyVolumeProbeResultBytes;
    resultDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                       graphics::BufferUsage::Raw;
    auto inputBuffer = graph.CreateBuffer(inputDesc, "TranslucencyVolumeProbeInputs");
    auto resultBuffer = graph.CreateBuffer(resultDesc, "TranslucencyVolumeProbeResults");
    if (!inputBuffer || !resultBuffer) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    if (auto uploaded = graph.UploadBuffer(
            inputBuffer.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(inputs.Data()), inputDesc.size));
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
            graph, cache, set, opened, textures, space, inputView.Value(), count,
            resultView.Value());
        !added) {
        return ResultType::Failure(added.Error());
    }

    return graph.ExportBuffer(resultBuffer.Value(), graphics::ResourceAccess::SrvCompute);
}

Result<void>
MakeTranslucencyVolumeVoxelProbes(const render::TranslucencyLightingVolumeConstants& space,
                                  int32 dim, int32 stride,
                                  Array<TranslucencyVolumeProbePoint>& probes,
                                  Array<TranslucencyVolumeVoxelProbe>& voxels) noexcept {
    probes.Clear();
    voxels.Clear();
    const shader::ShaderFloat4* mins[render::TranslucencyLightingVolumeCascadeCount] = {
        &space.translucencyLightingVolumeMinInner, &space.translucencyLightingVolumeMinOuter};
    const float voxelSizes[render::TranslucencyLightingVolumeCascadeCount] = {
        space.translucencyLightingVolumeInvSizeInner.w,
        space.translucencyLightingVolumeInvSizeOuter.w};
    for (uint32 cascade = 0; cascade < render::TranslucencyLightingVolumeCascadeCount; ++cascade) {
        // 표본은 그 cascade만 읽어야 한다(inner lerp 1·outer lerp 0).
        const double wantedLerp = cascade == 0 ? 1.0 : 0.0;
        for (int32 z = 0; z < dim; z += stride) {
            for (int32 y = 0; y < dim; y += stride) {
                for (int32 x = 0; x < dim; x += stride) {
                    const float voxel = voxelSizes[cascade];
                    TranslucencyVolumeProbePoint probe{};
                    probe.position[0] = mins[cascade]->x + (static_cast<float>(x) + 0.5f) * voxel;
                    probe.position[1] = mins[cascade]->y + (static_cast<float>(y) + 0.5f) * voxel;
                    probe.position[2] = mins[cascade]->z + (static_cast<float>(z) + 0.5f) * voxel;
                    probe.normal[2] = 1.0f;
                    probe.intensity = 1.0f;
                    const render::TranslucencyVolumeUvs uvs = render::ComputeTranslucencyVolumeUvs(
                        space, Vec3d(probe.position[0], probe.position[1], probe.position[2]),
                        Vec3d(0.0, 0.0, 0.0));
                    if (uvs.lerpFactor != wantedLerp) {
                        continue;
                    }

                    if (auto pushed = probes.TryPushBack(probe); !pushed) {
                        return pushed;
                    }

                    if (auto pushed = voxels.TryPushBack(
                            TranslucencyVolumeVoxelProbe{cascade, IntVec3(x, y, z)});
                        !pushed) {
                        return pushed;
                    }
                }
            }
        }
    }

    return Result<void>::Success();
}

uint32 CountTranslucencyVolumeInjectMismatches(
    Span<const float> results, Span<const TranslucencyVolumeVoxelProbe> voxels,
    Span<const shader::ShaderFloat4> lightData,
    const render::TranslucencyLightingVolumeInjection& injection,
    const render::TranslucencyLightingVolumeConstants& space,
    const render::TranslucencyVolumeInjectOptions& options, bool upperBound, const char* label,
    const TranslucencyVolumeInjectPost& post) noexcept {
    // half 저장(dispatch마다 반올림 — 2⁻¹¹)·float 식 여유다(52.6절 시험 상대 4e-3). 절대 여유는
    // dispatch마다 half 최소 정규값(2⁻¹⁴ — 비정규 값을 0으로 버리는 backend)이다.
    constexpr double InjectRelativeTolerance = 4.0e-3;
    constexpr double InjectHalfMinNormal = 6.103515625e-5;
    constexpr uint32 PrintedMismatches = 4;
    uint32 mismatches = 0;
    const usize markVolume = static_cast<usize>(post.markDim) * static_cast<usize>(post.markDim) *
                             static_cast<usize>(post.markDim);
    const bool marked =
        post.markDim > 0 &&
        post.marks.Size() == markVolume * render::TranslucencyLightingVolumeCascadeCount;
    const auto markedAt = [&](uint32 cascade, const IntVec3& coord) noexcept {
        return !marked ||
               post.marks[cascade * markVolume +
                          static_cast<usize>(
                              coord.x + post.markDim * (coord.y + post.markDim * coord.z))] != 0;
    };
    for (usize index = 0; index < voxels.Size(); ++index) {
        const TranslucencyVolumeVoxelProbe& voxel = voxels[index];
        double expected[8] = {};
        double magnitude[8] = {};
        // 표지 갈래의 blur는 표지 0 voxel에 0을 쓴다.
        const bool zeroed = marked && post.filterDim > 0 && !markedAt(voxel.cascade, voxel.coord);
        double absoluteTolerance = InjectHalfMinNormal;
        for (const render::TranslucencyLightingVolumeInjectDispatch& dispatch :
             injection.dispatches) {
            if (dispatch.cascade == voxel.cascade) {
                absoluteTolerance += InjectHalfMinNormal;
            }
        }

        // 공간 blur는 이웃 3³(clamp)의 [¼, ½, ¼]³ 가중 합이다(꺼지면 가운데 하나 — 가중 1).
        const int32 reach = zeroed ? -1 : (post.filterDim > 0 ? 1 : 0);
        for (int32 dz = -reach; dz <= reach; ++dz) {
            for (int32 dy = -reach; dy <= reach; ++dy) {
                for (int32 dx = -reach; dx <= reach; ++dx) {
                    const auto clampAxis = [&post](int32 value) noexcept {
                        return post.filterDim <= 0
                                   ? value
                                   : (value < 0
                                          ? 0
                                          : (value >= post.filterDim ? post.filterDim - 1 : value));
                    };
                    const auto axisWeight = [reach](int32 d) noexcept {
                        return reach == 0 ? 1.0 : (d == 0 ? 0.5 : 0.25);
                    };
                    const IntVec3 coord(clampAxis(voxel.coord.x + dx),
                                        clampAxis(voxel.coord.y + dy),
                                        clampAxis(voxel.coord.z + dz));
                    const double weight = axisWeight(dx) * axisWeight(dy) * axisWeight(dz);
                    for (const render::TranslucencyLightingVolumeInjectDispatch& dispatch :
                         injection.dispatches) {
                        if (dispatch.cascade != voxel.cascade ||
                            (dispatch.batched && !markedAt(voxel.cascade, coord))) {
                            continue;
                        }

                        const render::TranslucencyVolumeInjectSample sample =
                            render::TranslucencyLightingVolumeInjectVoxel(
                                lightData, injection.entries.View(), dispatch, space, coord,
                                options);
                        for (uint32 channel = 0; channel < 4; ++channel) {
                            expected[channel] += weight * Component(sample.ambient, channel);
                            expected[4 + channel] +=
                                weight * Component(sample.directional, channel);
                            magnitude[channel] +=
                                weight * math::Abs(Component(sample.ambient, channel));
                            magnitude[4 + channel] +=
                                weight * math::Abs(Component(sample.directional, channel));
                        }
                    }
                }
            }
        }

        // ambient cubemap 평균 색은 모든 voxel에 같아 blur 뒤에도 그대로다(표지 갈래 blur가 비운
        // voxel 밖).
        for (uint32 channel = 0; !zeroed && channel < 3; ++channel) {
            const double add = channel == 0
                                   ? post.ambientAdd.x
                                   : (channel == 1 ? post.ambientAdd.y : post.ambientAdd.z);
            expected[channel] += add;
            magnitude[channel] += math::Abs(add);
        }

        const float* result = results.Data() + index * ResultFloats;
        bool ok = true;
        for (uint32 channel = 0; channel < 8; ++channel) {
            // ambient는 칸 2, directional은 칸 3이다(float4 단위).
            const double value = result[(channel < 4 ? 2 * 4 : 3 * 4) + channel % 4];
            const double tolerance =
                absoluteTolerance + InjectRelativeTolerance * magnitude[channel];
            if (upperBound) {
                ok = ok && (channel >= 4 || value <= expected[channel] + tolerance);
            } else {
                ok = ok && math::Abs(value - expected[channel]) <= tolerance;
            }
        }

        if (!ok) {
            if (mismatches < PrintedMismatches) {
                const float* ambient = result + 2 * 4;
                const float* directional = result + 3 * 4;
                printf("    %s cascade %u voxel (%d, %d, %d): ambient (%.6g, %.6g, %.6g, %.6g) CPU "
                       "(%.6g, %.6g, %.6g, %.6g), directional (%.6g, %.6g, %.6g) CPU (%.6g, %.6g, "
                       "%.6g)\n",
                       label, voxel.cascade, voxel.coord.x, voxel.coord.y, voxel.coord.z,
                       ambient[0], ambient[1], ambient[2], ambient[3], expected[0], expected[1],
                       expected[2], expected[3], directional[0], directional[1], directional[2],
                       expected[4], expected[5], expected[6]);
            }

            ++mismatches;
        }
    }

    return mismatches;
}

namespace {

Result<render::TranslucencyVolumeMarkTextures>
UploadKnownMarks(render::RenderGraph& graph, Span<const uint32> marks, int32 dim) noexcept;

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
        const bool temporal = source == VolumeSource::KnownTemporal ||
                              source == VolumeSource::KnownTemporalMarked ||
                              source == VolumeSource::KnownTemporalMarkedHistory;
        if (source == VolumeSource::Known || source == VolumeSource::KnownFiltered ||
            source == VolumeSource::KnownAmbientCubemap || temporal) {
            graphics::TextureDesc desc;
            desc.dimension = graphics::TextureDimension::Texture3D;
            desc.width = KnownDim;
            desc.height = KnownDim;
            desc.depth = KnownDim;
            desc.format = render::TranslucencyLightingVolumeFormat;
            desc.usage = graphics::TextureUsage::Sampled;
            // temporal은 history 볼륨 넷(made 4–7)을 더 올린다.
            render::GraphTexture made[8];
            const uint32 uploads = temporal ? 8u : 4u;
            for (uint32 volume = 0; ok && volume < uploads; ++volume) {
                uint16 texels[KnownDim * KnownDim * KnownDim * 4];
                for (int32 z = 0; z < KnownDim; ++z) {
                    for (int32 y = 0; y < KnownDim; ++y) {
                        for (int32 x = 0; x < KnownDim; ++x) {
                            const Vec4d value = volume >= 4 ? HistoryTexel(volume - 4, x, y, z)
                                                : source == VolumeSource::KnownFiltered
                                                    ? BlurSourceTexel(volume, x, y, z)
                                                    : KnownTexel(volume, x, y, z);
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
            if (ok && source == VolumeSource::KnownFiltered) {
                auto filtered = render::AddTranslucencyLightingVolumeFilterPasses(
                    graph, cache, set, opened, textures, KnownDim);
                ok = filtered.IsOk();
                textures =
                    filtered ? filtered.Value() : render::TranslucencyLightingVolumeTextures{};
            }

            if (ok && temporal) {
                render::TranslucencyLightingVolumeTextures history;
                history.ambient[0] = made[4];
                history.ambient[1] = made[5];
                history.directional[0] = made[6];
                history.directional[1] = made[7];
                // 표지 갈래(52.11절 TLV5b3)는 이번 표지와(직전 표지 변형이면) 직전 표지를 올린다.
                const bool marked = source != VolumeSource::KnownTemporal;
                render::TranslucencyLightingVolumeMarkInputs markInputs;
                for (uint32 previous = 0; ok && marked && previous < 2; ++previous) {
                    if (previous == 1 && source != VolumeSource::KnownTemporalMarkedHistory) {
                        break;
                    }

                    uint32 marks[KnownMarkVoxels * render::TranslucencyLightingVolumeCascadeCount];
                    FillKnownTemporalMarks(previous == 1, marks);
                    auto uploaded = UploadKnownMarks(
                        graph,
                        Span<const uint32>(marks,
                                           KnownMarkVoxels *
                                               render::TranslucencyLightingVolumeCascadeCount),
                        KnownDim);
                    ok = uploaded.IsOk();
                    for (uint32 cascade = 0;
                         ok && cascade < render::TranslucencyLightingVolumeCascadeCount;
                         ++cascade) {
                        (previous == 1 ? markInputs.historyMarks : markInputs.marks)[cascade] =
                            uploaded.Value().marks[cascade];
                    }
                }

                auto blended = ok ? render::AddTranslucencyLightingVolumeTemporalPasses(
                                        graph, cache, set, opened, textures, history,
                                        TemporalSpace(), KnownDim, marked ? &markInputs : nullptr)
                                  : Result<render::TranslucencyLightingVolumeTextures>::Failure(
                                        ErrorCode::InvalidArgument);
                ok = blended.IsOk();
                textures = blended ? blended.Value() : render::TranslucencyLightingVolumeTextures{};
            }

            if (ok && source == VolumeSource::KnownAmbientCubemap) {
                render::AmbientCubemapDraw draws[2];
                for (uint32 entry = 0; ok && entry < 2; ++entry) {
                    auto cube = UploadAmbientTestCube(
                        graph, allocator, MakeAmbientTestCube(AmbientCubeScales[entry]));
                    ok = cube.IsOk();
                    draws[entry].cubemap = cube ? cube.Value() : render::GraphTexture{};
                    for (uint32 channel = 0; channel < 3; ++channel) {
                        draws[entry].tintMulScale[channel] = AmbientCubeTints[entry][channel];
                    }
                }

                auto injected = ok ? render::AddTranslucencyLightingVolumeAmbientCubemapPasses(
                                         graph, cache, set, opened, textures, KnownDim,
                                         Span<const render::AmbientCubemapDraw>(draws, 2))
                                   : Result<render::TranslucencyLightingVolumeTextures>::Failure(
                                         ErrorCode::InvalidArgument);
                ok = injected.IsOk();
                textures =
                    injected ? injected.Value() : render::TranslucencyLightingVolumeTextures{};
            }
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
        auto handle = ok ? AddTranslucencyVolumeProbeExport(
                               graph, cache, set, opened, textures, KnownSpace(),
                               Span<const TranslucencyVolumeProbePoint>(Probes, ProbeCount))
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
        out.ok = ReadTranslucencyVolumeProbeResults(
            device, handles, exported, Span<float>(out.results, ProbeCount * ResultFloats));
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

// ambientAdd는 ambient 두 cascade rgb에 더한 값(ambient cubemap 주입 — 52.9절 TLV4b)이다.
void CheckKnown(const ProbeRun& run, KnownTexels kind, const Vec3d& ambientAdd = Vec3d()) noexcept {
    const render::TranslucencyLightingVolumeConstants space = KnownSpace();
    uint32 badUv = 0;
    uint32 badSample = 0;
    uint32 badLighting = 0;
    for (uint32 index = 0; index < ProbeCount; ++index) {
        const TranslucencyVolumeProbePoint& probe = Probes[index];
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
        const Vec4d innerAmbient = SampleKnown(0, gpuInner, kind);
        const Vec4d outerAmbient = SampleKnown(1, gpuOuter, kind);
        const Vec4d innerDirectional = SampleKnown(2, gpuInner, kind);
        const Vec4d outerDirectional = SampleKnown(3, gpuOuter, kind);
        const Vec4d expectedAmbient = outerAmbient + (innerAmbient - outerAmbient) * lerpFactor +
                                      Vec4d(ambientAdd.x, ambientAdd.y, ambientAdd.z, 0.0);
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
            printf(
                "    %sprobe %u: inner uv (%.6g, %.6g, %.6g, %.6g) CPU (%.6g, %.6g, %.6g, %.6g), "
                "ambient (%.6g, %.6g, %.6g, %.6g) CPU (%.6g, %.6g, %.6g, %.6g)\n",
                kind == KnownTexels::Filtered   ? "blurred "
                : kind == KnownTexels::Temporal ? "temporal "
                : kind == KnownTexels::Plain    ? ""
                                                : "marked temporal ",
                index, innerUv.x, innerUv.y, innerUv.z, innerUv.w, uvs.inner.x, uvs.inner.y,
                uvs.inner.z, uvs.lerpFactor, ambient.x, ambient.y, ambient.z, ambient.w,
                expectedAmbient.x, expectedAmbient.y, expectedAmbient.z, expectedAmbient.w);
        }
    }

    Check(badUv == 0, "the volume UVs and cascade lerp equal the CPU reference");
    Check(badSample == 0,
          kind == KnownTexels::Filtered
              ? "the blurred ambient and directional values equal the CPU spatial filter"
          : kind == KnownTexels::Temporal
              ? "the temporal ambient and directional values equal the CPU reprojected blend"
          : kind == KnownTexels::TemporalMarked
              ? "the marked temporal values are zero outside the marks and blend the history "
                "elsewhere"
          : kind == KnownTexels::TemporalMarkedHistory
              ? "the marked temporal values ignore the history of voxels unmarked last frame"
              : "the sampled ambient and directional values equal CPU trilinear");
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

// --- 광원 주입(52.6절 TLV2) ---

// 주입 시험 볼륨: Dim 8, inner (−200)³–(200)³(voxel 50), outer (−800)³–(800)³(voxel 200)이다.
// 카메라는 원점이라 world = translated다.
constexpr int32 InjectDim = 8;
constexpr double InjectInnerHalf = 200.0;
constexpr double InjectOuterHalf = 800.0;
// 광원 수(directional·역제곱 point·지수 point·spot·barn door rect·볼륨 밖 point)다.
constexpr uint32 InjectLightCount = 6;
constexpr uint32 InjectFarLight = 5;

render::TranslucencyLightingVolumeConstants InjectSpace() noexcept {
    render::TranslucencyLightingVolumeConstants space{};
    const float invDim = 1.0f / static_cast<float>(InjectDim);
    const float inner = static_cast<float>(InjectInnerHalf);
    const float outer = static_cast<float>(InjectOuterHalf);
    space.translucencyLightingVolumeMinInner = shader::ShaderFloat4{-inner, -inner, -inner, invDim};
    space.translucencyLightingVolumeMinOuter = shader::ShaderFloat4{-outer, -outer, -outer, invDim};
    space.translucencyLightingVolumeInvSizeInner =
        shader::ShaderFloat4{0.5f / inner, 0.5f / inner, 0.5f / inner, 2.0f * inner * invDim};
    space.translucencyLightingVolumeInvSizeOuter =
        shader::ShaderFloat4{0.5f / outer, 0.5f / outer, 0.5f / outer, 2.0f * outer * invDim};
    return space;
}

render::TranslucencyLightingVolumeBounds InjectBounds() noexcept {
    render::TranslucencyLightingVolumeBounds bounds;
    bounds.cascades[0].min = Vec3d(-InjectInnerHalf, -InjectInnerHalf, -InjectInnerHalf);
    bounds.cascades[0].size =
        Vec3d(2.0 * InjectInnerHalf, 2.0 * InjectInnerHalf, 2.0 * InjectInnerHalf);
    bounds.cascades[1].min = Vec3d(-InjectOuterHalf, -InjectOuterHalf, -InjectOuterHalf);
    bounds.cascades[1].size =
        Vec3d(2.0 * InjectOuterHalf, 2.0 * InjectOuterHalf, 2.0 * InjectOuterHalf);
    return bounds;
}

Vec3d Unit(const Vec3d& value) noexcept {
    return value / value.Length();
}

void MakeInjectLights(render::RenderLightDesc (&lights)[InjectLightCount]) noexcept {
    lights[0].kind = render::RenderLightKind::Directional;
    lights[0].direction = Unit(Vec3d(0.3, -0.5, 0.81));
    lights[0].color = Vec3d(2.0, 1.5, 1.0);

    lights[1].kind = render::RenderLightKind::Point;
    lights[1].position = Vec3d(50.0, -30.0, 20.0);
    lights[1].attenuationRadius = 300.0;
    lights[1].color = Vec3d(8000.0, 6000.0, 4000.0);

    // 지수 point 위치는 voxel 중심과의 차 |d| 성분이 축마다 다른 나머지(inner ±8·±5·±14 mod 50,
    // outer ±17·±20·±39 mod 200)라 HV AVSM 면 고르기(최대 축)가 float 반올림으로 갈리지 않는다.
    lights[2].kind = render::RenderLightKind::Point;
    lights[2].position = Vec3d(-117.0, 80.0, -61.0);
    lights[2].attenuationRadius = 250.0;
    lights[2].falloffExponent = 4.0f;
    lights[2].color = Vec3d(3.0, 2.0, 1.0);

    // spot은 −y로 비춘다(저장 방향은 그 반대 — 광원 쪽).
    const double cosOuter = math::Cos(math::DegreesToRadians(40.0));
    const double cosInner = math::Cos(math::DegreesToRadians(25.0));
    lights[3].kind = render::RenderLightKind::Spot;
    lights[3].position = Vec3d(0.0, 150.0, 0.0);
    lights[3].direction = Vec3d(0.0, 1.0, 0.0);
    lights[3].attenuationRadius = 400.0;
    lights[3].cosOuterCone = static_cast<float>(cosOuter);
    lights[3].invCosConeDifference = static_cast<float>(1.0 / (cosInner - cosOuter));
    lights[3].color = Vec3d(6000.0, 6000.0, 3000.0);

    // rect는 (−1, −1, 1) 쪽으로 비추고 barn door 70°·10 cm다. 위치는 voxel 중심을 비킨다(광원이
    // voxel 중심에 있으면 방향이 0 ÷ 0 — UE 식 그대로라 NaN).
    lights[4].kind = render::RenderLightKind::Rect;
    lights[4].position = Vec3d(103.0, 97.0, -104.0);
    lights[4].direction = Unit(Vec3d(1.0, 1.0, -1.0));
    lights[4].tangent = Unit(Vec3d(1.0, -1.0, 0.0));
    lights[4].attenuationRadius = 500.0;
    lights[4].sourceRadius = 30.0f;
    lights[4].sourceLength = 15.0f;
    lights[4].rectBarnCosAngle = static_cast<float>(math::Cos(math::DegreesToRadians(70.0)));
    lights[4].rectBarnLength = 10.0f;
    lights[4].color = Vec3d(50.0, 40.0, 30.0);

    lights[InjectFarLight].kind = render::RenderLightKind::Point;
    lights[InjectFarLight].position = Vec3d(5000.0, 0.0, 0.0);
    lights[InjectFarLight].attenuationRadius = 100.0;
    lights[InjectFarLight].color = Vec3d(1.0, 1.0, 1.0);
}

struct InjectVariant {
    bool batch = true;
    bool accurateRect = true;
    const char* label = "";
    // 광원 함수·구름·HV 그림자를 켠다(52.8절 TLV3b — InjectFactors).
    bool factors = false;
    // 알려진 표지로 표지 소비 갈래를 탄다(52.11절 TLV5b3 — FillInjectMarks), blur는 주입 뒤 공간
    // 필터(표지면 표지 필터 갈래)다.
    bool marks = false;
    bool blur = false;
};

// 그림자 map 밖 그림자 항 변형(52.8절 TLV3b)의 광원과 자원 크기다: directional(광원 0)은 대기 광원
// 1 구름과 광원 함수(평면 UV — 조명 위치 P′과 voxel 중심 P를 가른다), 역제곱 point(광원 1)는 광원
// 함수(batch면 원점 카메라 거리 fade — 광원 중심 UV라 P·P′이 같다), 지수 point(광원 2)는 HV AVSM
// 기록(면 여섯 — 면마다 다른 list라 면 고르기를 본다), spot(광원 3)은 HV Beer 기록(면 하나)이다. HV
// 광원 둘은 batch 밖이다.
constexpr uint32 InjectCloudLight = 0;
constexpr uint32 InjectDirectionalLightFunctionLight = 0;
constexpr uint32 InjectPointLightFunctionLight = 1;
constexpr uint32 InjectAvsmLight = 2;
constexpr uint32 InjectBeerLight = 3;
constexpr uint32 InjectHeterogeneousLights = 2;
// 광원 함수 atlas는 가로 ramp 한 줄이다(texel이 많아 bilinear 가중 양자화(1/256)의 값 오차가 작다).
constexpr uint32 InjectLightFunctionTexels = 64;
constexpr int32 InjectBeerResolution = 4;
constexpr usize InjectBeerTexels = static_cast<usize>(InjectBeerResolution) * InjectBeerResolution;
constexpr uint32 InjectAvsmResolution = 2;
constexpr uint32 InjectAvsmFaces = 6;
constexpr uint32 InjectAvsmMaxSamples = 4;
// AVSM 픽셀 하나의 표본 자리 수(Align4(⌈4 ÷ 4⌉) + Align4(4) —
// HeterogeneousVolumeAvsmSampleStride)다.
constexpr uint32 InjectAvsmStride = 8;
constexpr uint32 InjectAvsmPixels = InjectAvsmResolution * InjectAvsmResolution;
constexpr uint32 InjectAvsmIndirectionUints = 4 * InjectAvsmPixels * InjectAvsmFaces;
constexpr uint32 InjectAvsmBufferUints =
    InjectAvsmIndirectionUints + InjectAvsmPixels * InjectAvsmFaces * InjectAvsmStride;
constexpr uint32 InjectBeerRecordFloat4s = render::HeterogeneousVolumeShadowHeaderFloat4Count +
                                           render::HeterogeneousVolumeShadowFaceFloat4Count;
constexpr uint32 InjectAvsmRecordFloat4s =
    render::HeterogeneousVolumeShadowHeaderFloat4Count +
    InjectAvsmFaces * render::HeterogeneousVolumeShadowFaceFloat4Count;
constexpr uint32 InjectFactorFloat4s =
    2 * render::LightFunctionInfoFloat4Count + InjectBeerRecordFloat4s + InjectAvsmRecordFloat4s;
// 올리는 텍스처의 최대 texel 수(광원 함수 ramp)다.
constexpr usize InjectMaxUploadTexels = InjectLightFunctionTexels;

// 그림자 map 밖 그림자 항의 자원이다(52.8절 TLV3b). 꺼져 있으면 영향 없음(profile atlas 1×1 값 1,
// 구름 맵 없음 — 검정 1×1·있음 0, HV 빈 맵·빈 AVSM)이다. 구름·Beer 맵은 고른 값(투과율은 깊이로
// 바뀐다)이고 광원 함수는 ramp, AVSM은 면마다 고른 list다.
struct InjectFactors {
    bool enabled = false;
    // 광원 함수 ramp(half로 올린 값 그대로)와 CPU UV 계산이 읽는 광원 데이터·광원 종류다.
    float lightFunctionTexels[InjectLightFunctionTexels] = {};
    const shader::ShaderFloat4* lightData = nullptr;
    render::RenderLightKind kinds[InjectLightCount] = {};
    // 대기 광원 1의 구름 맵(대기 광원 0은 없음): texel, translated → clip, far km, 표면 강도다.
    render::VolumetricCloudShadowTexel cloudTexel;
    Mat4d cloudToClip = Mat4d::Identity();
    double cloudFarKm = 1.0;
    double cloudStrength = 0.0;
    // HV Beer 기록(층 0)과 AVSM 기록(면 칸 0 — 버퍼는 indirection 다음 표본)이다.
    uint32 beerRecord = 0;
    render::HeterogeneousVolumeShadowMapSetup beerSetup;
    render::HeterogeneousVolumeBeerTexel beerTexel;
    uint32 avsmRecord = 0;
    render::HeterogeneousVolumeShadowMapSetup avsmSetup;
    uint32 avsmBuffer[InjectAvsmBufferUints] = {};
};

render::CloudShadowSamplingConstants InjectCloudSampling(const InjectFactors& factors) noexcept {
    render::CloudShadowSamplingConstants constants{};
    constants.cloudShadowTranslatedToClip0 = render::ToShaderMatrix(Mat4d::Identity());
    constants.cloudShadowTranslatedToClip1 = render::ToShaderMatrix(factors.cloudToClip);
    constants.cloudShadowSampling0 = shader::ShaderFloat4{1.0f, 0.0f, 0.0f, 0.0f};
    constants.cloudShadowSampling1 =
        factors.enabled
            ? shader::ShaderFloat4{static_cast<float>(factors.cloudFarKm),
                                   static_cast<float>(factors.cloudStrength), 0.0f, 1.0f}
            : shader::ShaderFloat4{1.0f, 0.0f, 0.0f, 0.0f};
    constants.cloudShadowLights = shader::ShaderFloat4{
        -1.0f, factors.enabled ? static_cast<float>(InjectCloudLight) : -1.0f, -1.0f, 0.0f};
    return constants;
}

// CPU 대조의 표본 콜백이다(context = InjectFactors). 광원 함수는 셰이더 LightFunctionAtlasSample
// 식(정보 칸의 축 → UV — point는 구면, 그 밖 xy → frac → slot (0, 0, 0, 1)의 ramp 한 줄 bilinear
// clamp)의 제곱이다.
double InjectLightFunctionSample(const void* context, uint32 lightIndex,
                                 const Vec3d& position) noexcept {
    const InjectFactors& factors = *static_cast<const InjectFactors*>(context);
    if (!factors.enabled || lightIndex >= InjectLightCount) {
        return 1.0;
    }

    const shader::ShaderFloat4* light =
        factors.lightData + usize{lightIndex} * render::ForwardLightFloat4Count;
    const shader::ShaderFloat4* info = factors.lightData + static_cast<usize>(light[7].w);
    const auto axis = [&position](const shader::ShaderFloat4& row) noexcept {
        return position.x * row.x + position.y * row.y + position.z * row.z + row.w;
    };
    const Vec3d v(axis(info[3]), axis(info[2]), axis(info[1]));
    double u = v.x;
    if (factors.kinds[lightIndex] == render::RenderLightKind::Point) {
        const Vec3d unit = v / v.Length();
        u = (platform::PlatformMath::Atan2(unit.y, unit.x) + math::Pi<double>) /
            (2.0 * math::Pi<double>);
    }

    u = math::Clamp(u - platform::PlatformMath::Floor(u), 0.0, 1.0);
    const double x = u * static_cast<double>(InjectLightFunctionTexels) - 0.5;
    const double base = platform::PlatformMath::Floor(x);
    const auto texel = [&factors](double index) noexcept {
        const double clamped =
            math::Clamp(index, 0.0, static_cast<double>(InjectLightFunctionTexels - 1));
        return static_cast<double>(factors.lightFunctionTexels[static_cast<usize>(clamped)]);
    };
    const double value = texel(base) + (texel(base + 1.0) - texel(base)) * (x - base);
    return value * value;
}

double InjectCloudSample(const void* context, uint32 atmosphere, const Vec3d& position) noexcept {
    const InjectFactors& factors = *static_cast<const InjectFactors*>(context);
    if (!factors.enabled || atmosphere != 1) {
        return 1.0;
    }

    return render::SampleVolumetricCloudShadow(
        Span<const render::VolumetricCloudShadowTexel>(&factors.cloudTexel, 1), IntVec2(1, 1),
        factors.cloudToClip, factors.cloudFarKm, position, nullptr);
}

// HV는 기록 위치로 Beer(SampleHeterogeneousVolumeShadowReference)와 AVSM(면 고르기 → 면의 고른 list
// 이진 탐색, 깊이 = 원점 거리)을 가른다.
double InjectHeterogeneousSample(const void* context, uint32 record,
                                 const Vec3d& position) noexcept {
    const InjectFactors& factors = *static_cast<const InjectFactors*>(context);
    if (!factors.enabled) {
        return 1.0;
    }

    if (record == factors.beerRecord) {
        render::HeterogeneousVolumeBeerTexel texels[InjectBeerTexels];
        for (render::HeterogeneousVolumeBeerTexel& texel : texels) {
            texel = factors.beerTexel;
        }

        return render::SampleHeterogeneousVolumeShadowReference(
            factors.beerSetup,
            Span<const render::HeterogeneousVolumeBeerTexel>(texels, InjectBeerTexels),
            InjectBeerResolution, position);
    }

    if (record != factors.avsmRecord) {
        return 1.0;
    }

    const render::HeterogeneousVolumeShadowFaceChoice choice =
        render::ChooseHeterogeneousVolumeShadowFaces(factors.avsmSetup, position);
    const float shadowZ =
        static_cast<float>((position - factors.avsmSetup.faces[0].translatedOrigin).Length());
    const Span<const uint32> samples(factors.avsmBuffer + InjectAvsmIndirectionUints,
                                     InjectAvsmBufferUints - InjectAvsmIndirectionUints);
    double values[2] = {};
    for (uint32 k = 0; k < 2; ++k) {
        uint32 indirection[4];
        const uint32* at = factors.avsmBuffer + choice.faces[k] * InjectAvsmPixels * 4;
        for (uint32 word = 0; word < 4; ++word) {
            indirection[word] = at[word];
        }

        values[k] = render::HeterogeneousVolumeAvsmSampleBinary(indirection, samples, shadowZ);
    }

    return (1.0 - choice.alpha) * values[0] + choice.alpha * values[1];
}

// CPU 대조 선택에 표본 콜백과 구름 상수를 싣는다(카메라는 원점 — View 상수 0).
void ApplyInjectFactors(const InjectFactors& factors,
                        render::TranslucencyVolumeInjectOptions& options) noexcept {
    options.samplers.context = &factors;
    options.samplers.lightFunction = InjectLightFunctionSample;
    options.samplers.cloudTransmittance = InjectCloudSample;
    options.samplers.heterogeneousVolume = InjectHeterogeneousSample;
    options.cloudShadowLights[1] = factors.enabled ? static_cast<int32>(InjectCloudLight) : -1;
    options.cloudShadowStrength[1] = factors.cloudStrength;
    options.cameraPosition = Vec3d(0.0, 0.0, 0.0);
}

// RGBA16Float 텍스처(2D 또는 2D 배열 한 층 — texel마다 float 넷, 행 우선)를 올린다.
Result<render::GraphTexture> UploadInjectTexels(render::RenderGraph& graph,
                                                graphics::TextureDimension dimension, uint32 width,
                                                uint32 height, Span<const float> rgba,
                                                const char* name) noexcept {
    const usize count = static_cast<usize>(width) * height;
    if (count > InjectMaxUploadTexels || rgba.Size() != count * 4) {
        return Result<render::GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    graphics::TextureDesc desc;
    desc.dimension = dimension;
    desc.width = width;
    desc.height = height;
    desc.arraySize = 1;
    desc.format = graphics::PixelFormat::RGBA16Float;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return texture;
    }

    uint16 texels[InjectMaxUploadTexels * 4];
    for (usize index = 0; index < count * 4; ++index) {
        texels[index] = platform::PlatformMath::FloatToHalf(rgba[index]);
    }

    if (auto uploaded = graph.UploadTexture(
            texture.Value(), 0,
            Span<const uint8>(reinterpret_cast<const uint8*>(texels), count * 4 * sizeof(uint16)));
        !uploaded) {
        return Result<render::GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

// 모든 texel이 value인 텍스처다.
Result<render::GraphTexture> UploadInjectUniform(render::RenderGraph& graph,
                                                 graphics::TextureDimension dimension, uint32 width,
                                                 uint32 height, const float (&value)[4],
                                                 const char* name) noexcept {
    const usize count = static_cast<usize>(width) * height;
    if (count > InjectMaxUploadTexels) {
        return Result<render::GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    float rgba[InjectMaxUploadTexels * 4];
    for (usize texel = 0; texel < count; ++texel) {
        for (uint32 channel = 0; channel < 4; ++channel) {
            rgba[texel * 4 + channel] = value[channel];
        }
    }

    return UploadInjectTexels(graph, dimension, width, height, Span<const float>(rgba, count * 4),
                              name);
}

// AVSM 버퍼(R32Uint 읽기 view)를 올린다.
Result<render::GraphBufferView> UploadInjectAvsm(render::RenderGraph& graph,
                                                 Span<const uint32> values) noexcept {
    graphics::BufferDesc desc;
    desc.size = values.Size() * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = graph.CreateBuffer(desc, "TranslucencyVolumeInjectAvsm");
    if (!buffer) {
        return Result<render::GraphBufferView>::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(), Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()),
                                              values.Size() * sizeof(uint32)));
        !uploaded) {
        return Result<render::GraphBufferView>::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc view;
    view.format = graphics::PixelFormat::R32Uint;
    view.access = graphics::ViewAccess::Read;
    return graph.CreateBufferView(buffer.Value(), view);
}

// 주입 입력의 광원 함수·구름·HV 자원을 만든다.
bool MakeInjectFactorInputs(render::RenderGraph& graph, const InjectFactors& factors,
                            render::TranslucencyLightingVolumeInjectInputs& inputs) noexcept {
    const float one[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    const float black[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    const float cloud[4] = {static_cast<float>(factors.cloudTexel.frontDepthKm),
                            static_cast<float>(factors.cloudTexel.meanExtinction),
                            static_cast<float>(factors.cloudTexel.maxOpticalDepth), 0.0f};
    const float beer[4] = {factors.beerTexel.t0, factors.beerTexel.t1, factors.beerTexel.tau0,
                           factors.beerTexel.tau1};
    float ramp[InjectLightFunctionTexels * 4];
    for (uint32 texel = 0; texel < InjectLightFunctionTexels; ++texel) {
        for (uint32 channel = 0; channel < 4; ++channel) {
            ramp[texel * 4 + channel] = factors.lightFunctionTexels[texel];
        }
    }

    auto atlas = factors.enabled
                     ? UploadInjectTexels(graph, graphics::TextureDimension::Texture2DArray,
                                          InjectLightFunctionTexels, 1,
                                          Span<const float>(ramp, InjectLightFunctionTexels * 4),
                                          "TranslucencyVolumeInjectProfileAtlas")
                     : UploadInjectUniform(graph, graphics::TextureDimension::Texture2DArray, 1, 1,
                                           one, "TranslucencyVolumeInjectProfileAtlas");
    auto cloud0 = UploadInjectUniform(graph, graphics::TextureDimension::Texture2D, 1, 1, black,
                                      "TranslucencyVolumeInjectCloud0");
    auto cloud1 =
        UploadInjectUniform(graph, graphics::TextureDimension::Texture2D, 1, 1,
                            factors.enabled ? cloud : black, "TranslucencyVolumeInjectCloud1");
    auto heterogeneous =
        factors.enabled ? UploadInjectUniform(graph, graphics::TextureDimension::Texture2DArray,
                                              static_cast<uint32>(InjectBeerResolution),
                                              static_cast<uint32>(InjectBeerResolution), beer,
                                              "TranslucencyVolumeInjectHeterogeneous")
                        : render::CreateHeterogeneousVolumeShadowMapEmpty(graph);
    auto avsm =
        factors.enabled
            ? UploadInjectAvsm(graph, Span<const uint32>(factors.avsmBuffer, InjectAvsmBufferUints))
            : render::CreateHeterogeneousVolumeShadowAvsmEmpty(graph);
    // 볼륨 라이트맵은 없다(구운 가림은 장면 BT가 본다).
    const shader::ShaderFloat4 noVolumeRow[render::GpuSceneInstanceFloat4Count] = {};
    auto volumeRow =
        render::UploadFloat4Buffer(graph, noVolumeRow, "TranslucencyVolumeInjectNoLightmap");
    auto emptyVolume = UploadInjectUniform(graph, graphics::TextureDimension::Texture3D, 1, 1,
                                           black, "TranslucencyVolumeInjectEmptyLightmap");
    const auto virtualShadows = render::CreateEmptyVirtualShadowReads(graph);
    if (!atlas || !cloud0 || !cloud1 || !heterogeneous || !avsm || !volumeRow || !emptyVolume ||
        !virtualShadows) {
        return false;
    }

    inputs.volumeLightmapConstants = volumeRow.Value();
    inputs.volumeLightmapStack = emptyVolume.Value();
    inputs.virtualShadows = virtualShadows.Value();

    inputs.lightProfileAtlas = atlas.Value();
    inputs.cloudShadowMaps[0] = cloud0.Value();
    inputs.cloudShadowMaps[1] = cloud1.Value();
    inputs.heterogeneousVolumeShadowMaps = heterogeneous.Value();
    inputs.heterogeneousVolumeShadowAvsm = avsm.Value();
    return true;
}

// 빈 그림자 atlas(1×1 — 그림자 광원이 없는 주입)다.
constexpr float InjectEmptyAtlas[1] = {1.0f};

// 그림자 atlas(R32Float Sampled — 행 우선, 첫 행이 위)를 올린다.
Result<render::GraphTexture>
UploadInjectAtlas(render::RenderGraph& graph,
                  const render::TranslucencyVolumeInjectOptions& options) noexcept {
    graphics::TextureDesc desc;
    desc.width = options.atlasSize;
    desc.height = options.atlasSize;
    desc.format = graphics::PixelFormat::R32Float;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "TranslucencyVolumeInjectAtlas");
    if (!texture) {
        return texture;
    }

    if (auto uploaded = graph.UploadTexture(
            texture.Value(), 0,
            Span<const uint8>(reinterpret_cast<const uint8*>(options.atlasDepths.Data()),
                              options.atlasDepths.Size() * sizeof(float)));
        !uploaded) {
        return Result<render::GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

// 표지 소비(52.11절 TLV5b3)의 주입 변형 표지다: cascade마다 (x + 2y + 3z + cascade) mod 3 = 0인
// voxel이 255다(셋 중 하나 — batch 항목 범위 안팎에 고루 있다).
constexpr usize InjectMarkVoxels = static_cast<usize>(InjectDim) * InjectDim * InjectDim;

void FillInjectMarks(
    uint32 (&marks)[InjectMarkVoxels * render::TranslucencyLightingVolumeCascadeCount]) noexcept {
    for (uint32 cascade = 0; cascade < render::TranslucencyLightingVolumeCascadeCount; ++cascade) {
        for (int32 z = 0; z < InjectDim; ++z) {
            for (int32 y = 0; y < InjectDim; ++y) {
                for (int32 x = 0; x < InjectDim; ++x) {
                    marks[cascade * InjectMarkVoxels +
                          static_cast<usize>(x + InjectDim * (y + InjectDim * z))] =
                        (x + 2 * y + 3 * z + static_cast<int32>(cascade)) % 3 == 0
                            ? render::TranslucencyVolumeMarkValue
                            : 0u;
                }
            }
        }
    }
}

// 표지(cascade 순서로 Dim³ — Sampled R32Uint 3D 둘)를 올린다. 소비 pass는 표지를 읽기만 한다.
Result<render::TranslucencyVolumeMarkTextures>
UploadKnownMarks(render::RenderGraph& graph, Span<const uint32> marks, int32 dim) noexcept {
    using ResultType = Result<render::TranslucencyVolumeMarkTextures>;
    const usize voxels = static_cast<usize>(dim) * dim * dim;
    if (marks.Size() != voxels * render::TranslucencyLightingVolumeCascadeCount) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = static_cast<uint32>(dim);
    desc.height = static_cast<uint32>(dim);
    desc.depth = static_cast<uint32>(dim);
    desc.format = render::TranslucencyVolumeMarkFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    render::TranslucencyVolumeMarkTextures textures;
    for (uint32 cascade = 0; cascade < render::TranslucencyLightingVolumeCascadeCount; ++cascade) {
        auto texture = graph.CreateTexture(desc, "TranslucencyVolumeKnownMarks");
        if (!texture) {
            return ResultType::Failure(texture.Error());
        }

        if (auto uploaded = graph.UploadTexture(
                texture.Value(), 0,
                Span<const uint8>(reinterpret_cast<const uint8*>(marks.Data() + cascade * voxels),
                                  voxels * sizeof(uint32)));
            !uploaded) {
            return ResultType::Failure(uploaded.Error());
        }

        textures.marks[cascade] = texture.Value();
    }

    return ResultType::Success(textures);
}

// 그래프 한 번: clear(Dim 8) → 주입 → voxel 중심 표본 → readback → CPU 대조다. marks가 있으면
// 표지 소비 갈래다(52.11절 TLV5b3 — dilate 없이 그 표지로 목록을 모아 batch 묶음은 표지 voxel만,
// blur면 표지 필터 갈래까지).
void ExecuteInject(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
                   const render::TranslucencyLightingVolumeShaders& opened,
                   Span<const shader::ShaderFloat4> lightData,
                   const render::TranslucencyLightingVolumeInjection& injection,
                   const render::TranslucencyVolumeInjectOptions& options,
                   const InjectFactors& factors, const char* label, Span<const uint32> marks = {},
                   bool blur = false) noexcept {
    const render::TranslucencyLightingVolumeConstants space = InjectSpace();
    Array<TranslucencyVolumeProbePoint> probes(allocator);
    Array<TranslucencyVolumeVoxelProbe> voxels(allocator);
    Check(MakeTranslucencyVolumeVoxelProbes(space, InjectDim, 1, probes, voxels).IsOk() &&
              !probes.IsEmpty(),
          "the voxel center probes are made");
    Array<float> results(allocator);
    Check(results.TryResize(probes.Size() * ResultFloats).IsOk(), "the probe results fit");

    render::ConstantBlock volumeBlock(
        allocator, shader::ShaderParameterLayoutOf<render::TranslucencyLightingVolumeConstants>(),
        render::ConstantBlockLifetime::PerFrame);
    render::ConstantBlock viewBlock(allocator,
                                    shader::ShaderParameterLayoutOf<render::ViewConstants>(),
                                    render::ConstantBlockLifetime::PerFrame);
    render::ConstantBlock cloudBlock(
        allocator, shader::ShaderParameterLayoutOf<render::CloudShadowSamplingConstants>(),
        render::ConstantBlockLifetime::PerFrame);
    render::SharedConstantBindings bindings(shaders::Host().SharedConstantSlots());
    // 앞 방향은 translatedWorldToView의 셋째 열이다(셰이더 translatedWorldToView[i].z).
    render::ViewConstants viewConstants{};
    viewConstants.translatedWorldToView.m[0][2] = static_cast<float>(options.viewForward.x);
    viewConstants.translatedWorldToView.m[1][2] = static_cast<float>(options.viewForward.y);
    viewConstants.translatedWorldToView.m[2][2] = static_cast<float>(options.viewForward.z);
    bool ok = volumeBlock.Initialize().IsOk() && viewBlock.Initialize().IsOk() &&
              cloudBlock.Initialize().IsOk() && volumeBlock.SetStruct(space).IsOk() &&
              viewBlock.SetStruct(viewConstants).IsOk() &&
              cloudBlock.SetStruct(InjectCloudSampling(factors)).IsOk() &&
              volumeBlock.Commit(device).IsOk() && viewBlock.Commit(device).IsOk() &&
              cloudBlock.Commit(device).IsOk() && bindings.Bind("View", &viewBlock).IsOk() &&
              bindings.Bind("TranslucencyLightingVolume", &volumeBlock).IsOk() &&
              bindings.Bind("CloudShadowSampling", &cloudBlock).IsOk() && !probes.IsEmpty() &&
              results.Size() == probes.Size() * ResultFloats;
    Check(ok, "the injection constants are bound");
    if (!ok) {
        return;
    }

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
        auto cleared =
            render::AddTranslucencyLightingVolumeClearPass(graph, cache, set, opened, InjectDim);
        auto data = render::UploadFloat4Buffer(graph, lightData, "TranslucencyVolumeInjectLights");
        auto atlas = UploadInjectAtlas(graph, options);
        render::TranslucencyLightingVolumeInjectInputs inputs;
        const bool factorInputs = MakeInjectFactorInputs(graph, factors, inputs);
        Check(cleared.IsOk() && data.IsOk() && atlas.IsOk() && factorInputs,
              "the cleared volume, light data, shadow atlas and light function, cloud and "
              "heterogeneous volume shadow maps are made");
        Result<render::TranslucencyLightingVolumeTextures> injected =
            Result<render::TranslucencyLightingVolumeTextures>::Failure(ErrorCode::InvalidArgument);
        render::TranslucencyVolumeMarkVoxelLists lists;
        bool listed = marks.IsEmpty();
        if (!marks.IsEmpty()) {
            auto known = UploadKnownMarks(graph, marks, InjectDim);
            auto gathered =
                known ? render::AddTranslucencyVolumeMarkGatherPasses(
                            graph, cache, set, set, opened, known.Value(), InjectDim, false)
                      : Result<render::TranslucencyVolumeMarkVoxelLists>::Failure(known.Error());
            listed = gathered.IsOk();
            if (listed) {
                lists = gathered.Value();
                inputs.markedVoxels = &lists;
            }

            Check(listed, "the known marks are uploaded and gathered into voxel lists");
        }

        if (cleared && data && atlas && factorInputs && listed) {
            inputs.lightData = data.Value();
            inputs.shadowAtlas = atlas.Value();
            inputs.bindings = &bindings;
            inputs.injection = &injection;
            inputs.accurateRectLights = options.accurateRect;
            inputs.injectDirectionalLightCsm = options.directionalCsm;
            injected = render::AddTranslucencyLightingVolumeInjectPasses(
                graph, cache, set, opened, cleared.Value(), InjectDim, inputs);
        }

        Check(injected.IsOk(), "the injection passes are added");
        if (injected && blur) {
            render::TranslucencyLightingVolumeMarkInputs markInputs;
            for (uint32 cascade = 0; cascade < render::TranslucencyLightingVolumeCascadeCount;
                 ++cascade) {
                markInputs.marks[cascade] = lists.marks[cascade];
            }

            injected = render::AddTranslucencyLightingVolumeFilterPasses(
                graph, cache, set, opened, injected.Value(), InjectDim,
                marks.IsEmpty() ? nullptr : &markInputs);
            Check(injected.IsOk(), "the injected volume blur passes are added");
        }

        auto handle = injected
                          ? AddTranslucencyVolumeProbeExport(graph, cache, set, opened,
                                                             injected.Value(), space, probes.View())
                          : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
        Check(handle.IsOk(), "the injected volume probe pass is added");
        exported = handle ? handle.Value() : render::RenderHandle{};
        auto executed =
            handle ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the injection graph executes");
        if (!executed && handle) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the injection graph");
    if (ok) {
        ok = ReadTranslucencyVolumeProbeResults(device, handles, exported, results.View());
        Check(ok, "the injected probe results read back");
    }

    if (ok) {
        TranslucencyVolumeInjectPost post;
        post.filterDim = blur ? InjectDim : 0;
        post.marks = marks;
        post.markDim = marks.IsEmpty() ? 0 : InjectDim;
        const uint32 mismatches =
            CountTranslucencyVolumeInjectMismatches(results.View(), voxels.View(), lightData,
                                                    injection, space, options, false, label, post);
        if (mismatches != 0) {
            printf("    %s: %u of %zu voxels differ from the CPU injection\n", label, mismatches,
                   voxels.Size());
        }

        Check(mismatches == 0, "the injected voxels equal the CPU injection reference");
        // 지역 광원이 실제로 voxel을 바꿨는가(directional만이면 ambient 칸이 모두 같다)다.
        bool varied = false;
        for (usize index = 1; index < voxels.Size(); ++index) {
            varied = varied || results[index * ResultFloats + 2 * 4] != results[2 * 4];
        }

        Check(varied, "the local lights vary the injected volume");
    }

    if (!exported.IsNull()) {
        auto begun = handles.BeginRetire(exported);
        if (begun) {
            render::ReleaseRetiredResource(device, exported, begun.Value());
            Check(device.WaitIdle().IsOk(), "the device finishes the injection cleanup");
            Check(handles.Remove(exported).IsOk(), "the exported injection results are removed");
        }
    }

    Check(handles.Count() == 0, "the handle table is empty after the injection graph");
}

// 표지 목록 시험(52.11절 TLV5b3)의 알려진 표지다(InjectDim³): cascade마다 구석 셋((0, 0, 0)·
// (Dim − 1, Dim − 1, Dim − 1)·(Dim − 1, 0, 0))과 (3x + 5y + 7z + cascade) mod 11 = 0인 흩어진
// voxel이 255다.
void FillGatherMarks(
    uint32 (&marks)[InjectMarkVoxels * render::TranslucencyLightingVolumeCascadeCount]) noexcept {
    constexpr int32 Last = InjectDim - 1;
    for (uint32 cascade = 0; cascade < render::TranslucencyLightingVolumeCascadeCount; ++cascade) {
        for (int32 z = 0; z < InjectDim; ++z) {
            for (int32 y = 0; y < InjectDim; ++y) {
                for (int32 x = 0; x < InjectDim; ++x) {
                    const bool corner = (x == 0 && y == 0 && z == 0) ||
                                        (x == Last && y == Last && z == Last) ||
                                        (x == Last && y == 0 && z == 0);
                    const bool scattered =
                        (3 * x + 5 * y + 7 * z + static_cast<int32>(cascade)) % 11 == 0;
                    marks[cascade * InjectMarkVoxels +
                          static_cast<usize>(x + InjectDim * (y + InjectDim * z))] =
                        corner || scattered ? render::TranslucencyVolumeMarkValue : 0u;
                }
            }
        }
    }
}

// 간접 dispatch 인자 uint 수다(그룹 수 x·y·z).
constexpr uint32 MarkArgumentWords = 3;

// export한 handle을 회수한다(없으면 아무것도 하지 않는다).
void RetireExported(graphics::Device& device, render::RenderHandleTable& handles,
                    render::RenderHandle handle) noexcept {
    if (handle.IsNull()) {
        return;
    }

    auto begun = handles.BeginRetire(handle);
    if (begun) {
        render::ReleaseRetiredResource(device, handle, begun.Value());
        Check(device.WaitIdle().IsOk(), "the device finishes the readback cleanup");
        Check(handles.Remove(handle).IsOk(), "the exported readback resource is removed");
    }
}

// 그래프 한 번(52.11절 TLV5b3 남은 시험 (a)): 알려진 표지 → AddTranslucencyVolumeMarkGatherPasses
// (dilate) → cascade마다 voxel 목록·간접 인자(dilate면 소비 표지까지)를 readback해 CPU와 대조한다:
// 목록 개수 = 표지 수, 목록 집합 = 표지 집합(원자 순서라 집합으로 본다 — 항목마다 범위 안·표지됨·
// 한 번), 간접 인자 = TranslucencyVolumeMarkDispatchGroups, dilate 표지 =
// TranslucencyVolumeMarkDilate.
void RunMarkGather(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
                   const render::TranslucencyLightingVolumeShaders& opened, bool dilate) noexcept {
    constexpr uint32 Cascades = render::TranslucencyLightingVolumeCascadeCount;
    const char* label = dilate ? "mark gather with dilate" : "mark gather";
    uint32 marks[InjectMarkVoxels * Cascades];
    FillGatherMarks(marks);
    uint32 expected[InjectMarkVoxels * Cascades];
    for (uint32 cascade = 0; cascade < Cascades; ++cascade) {
        const Span<const uint32> source(marks + cascade * InjectMarkVoxels, InjectMarkVoxels);
        Span<uint32> target(expected + cascade * InjectMarkVoxels, InjectMarkVoxels);
        if (dilate) {
            Check(render::TranslucencyVolumeMarkDilate(source, InjectDim, target),
                  "the CPU mark dilate runs");
        } else {
            for (usize index = 0; index < InjectMarkVoxels; ++index) {
                target[index] = source[index];
            }
        }
    }

    render::RenderHandleTable handles(allocator);
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    render::RenderHandle lists[Cascades];
    render::RenderHandle arguments[Cascades];
    render::RenderHandle dilated[Cascades];
    bool ok = false;
    {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = 1;
        render::RenderGraph graph(graphDesc);
        auto known = UploadKnownMarks(graph, Span<const uint32>(marks, InjectMarkVoxels * Cascades),
                                      InjectDim);
        auto gathered =
            known ? render::AddTranslucencyVolumeMarkGatherPasses(graph, cache, set, set, opened,
                                                                  known.Value(), InjectDim, dilate)
                  : Result<render::TranslucencyVolumeMarkVoxelLists>::Failure(known.Error());
        ok = gathered.IsOk();
        Check(ok, "the known marks are uploaded and gathered for readback");
        for (uint32 cascade = 0; ok && cascade < Cascades; ++cascade) {
            auto list = graph.ExportBuffer(gathered.Value().voxelBuffers[cascade],
                                           graphics::ResourceAccess::SrvCompute);
            auto argument = graph.ExportBuffer(gathered.Value().arguments[cascade],
                                               graphics::ResourceAccess::SrvCompute);
            ok = list.IsOk() && argument.IsOk();
            lists[cascade] = list ? list.Value() : render::RenderHandle{};
            arguments[cascade] = argument ? argument.Value() : render::RenderHandle{};
            if (ok && dilate) {
                auto mark = graph.ExportTexture(gathered.Value().marks[cascade],
                                                graphics::ResourceAccess::SrvCompute);
                ok = mark.IsOk();
                dilated[cascade] = mark ? mark.Value() : render::RenderHandle{};
            }
        }

        Check(!gathered || ok, "the voxel lists, indirect arguments and dilated marks export");
        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the mark gather graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the mark gather graph");
    uint32 listWords[1 + InjectMarkVoxels];
    uint32 argumentWords[MarkArgumentWords];
    uint32 readMarks[InjectMarkVoxels];
    uint32 badLists = 0;
    uint32 badArguments = 0;
    uint32 badMarks = 0;
    for (uint32 cascade = 0; ok && cascade < Cascades; ++cascade) {
        auto list = handles.Buffer(lists[cascade]);
        auto argument = handles.Buffer(arguments[cascade]);
        ok = list && argument &&
             device
                 .ReadBuffer(list.Value(), 0,
                             Span<uint8>(reinterpret_cast<uint8*>(listWords), sizeof(listWords)))
                 .IsOk() &&
             device
                 .ReadBuffer(
                     argument.Value(), 0,
                     Span<uint8>(reinterpret_cast<uint8*>(argumentWords), sizeof(argumentWords)))
                 .IsOk();
        if (ok && dilate) {
            auto texture = handles.Texture(dilated[cascade]);
            ok = texture && device
                                .ReadTexture(texture.Value(), 0, 0,
                                             Span<uint8>(reinterpret_cast<uint8*>(readMarks),
                                                         sizeof(readMarks)))
                                .IsOk();
        }

        Check(ok, "the voxel lists, indirect arguments and dilated marks read back");
        if (!ok) {
            break;
        }

        const uint32* cascadeMarks = expected + cascade * InjectMarkVoxels;
        uint32 marked = 0;
        for (usize index = 0; index < InjectMarkVoxels; ++index) {
            marked += cascadeMarks[index] != 0 ? 1u : 0u;
            badMarks += dilate && readMarks[index] != cascadeMarks[index] ? 1u : 0u;
        }

        bool seen[InjectMarkVoxels] = {};
        uint32 listBad = listWords[0] == marked ? 0u : 1u;
        const uint32 entries = listWords[0] < static_cast<uint32>(InjectMarkVoxels)
                                   ? listWords[0]
                                   : static_cast<uint32>(InjectMarkVoxels);
        for (uint32 entry = 0; entry < entries; ++entry) {
            const IntVec3 coord = render::TranslucencyVolumeMarkUnpackVoxel(listWords[1 + entry]);
            const bool inside = coord.x >= 0 && coord.x < InjectDim && coord.y >= 0 &&
                                coord.y < InjectDim && coord.z >= 0 && coord.z < InjectDim;
            const usize index =
                inside ? static_cast<usize>(coord.x + InjectDim * (coord.y + InjectDim * coord.z))
                       : 0;
            if (!inside || cascadeMarks[index] == 0 || seen[index]) {
                ++listBad;
                continue;
            }

            seen[index] = true;
        }

        const render::ComputeGroupCount groups =
            render::TranslucencyVolumeMarkDispatchGroups(marked);
        const bool argumentsOk = argumentWords[0] == groups.x && argumentWords[1] == groups.y &&
                                 argumentWords[2] == groups.z;
        badLists += listBad;
        badArguments += argumentsOk ? 0u : 1u;
        if (listBad != 0 || !argumentsOk) {
            printf("    %s cascade %u: %u listed (%u bad) of %u marked voxels, arguments (%u, %u, "
                   "%u) CPU (%u, %u, %u)\n",
                   label, cascade, listWords[0], listBad, marked, argumentWords[0],
                   argumentWords[1], argumentWords[2], groups.x, groups.y, groups.z);
        }
    }

    if (ok) {
        if (badMarks != 0) {
            printf("    %s: %u dilated mark voxels differ from the CPU dilate\n", label, badMarks);
        }

        Check(badLists == 0, "the gathered voxel list count and set equal the marked voxels");
        Check(badArguments == 0, "the indirect arguments equal the CPU wrapped group count");
        Check(badMarks == 0, "the GPU dilated marks equal the CPU dilate");
    }

    for (uint32 cascade = 0; cascade < Cascades; ++cascade) {
        RetireExported(device, handles, lists[cascade]);
        RetireExported(device, handles, arguments[cascade]);
        RetireExported(device, handles, dilated[cascade]);
    }

    Check(handles.Count() == 0, "the handle table is empty after the mark gather graph");
}

// 광원 함수 정보 칸 다섯이다: (fade 300, 끈 밝기 0.3, 0, tan 없음), 축 행 z·y·x(float4(P, 1)과
// 내적), slot (slice 0, U 0, V 0, 크기 1).
void WriteInjectLightFunctionInfo(shader::ShaderFloat4* info, const shader::ShaderFloat4& axisZ,
                                  const shader::ShaderFloat4& axisY,
                                  const shader::ShaderFloat4& axisX) noexcept {
    info[0] = shader::ShaderFloat4{300.0f, 0.3f, 0.0f, render::LightFunctionNoConeTan};
    info[1] = axisZ;
    info[2] = axisY;
    info[3] = axisX;
    info[4] = shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 1.0f};
}

// 그림자 map 밖 그림자 항 변형의 값을 만들고 광원 데이터 뒤(at부터)에 광원 함수 정보 둘·Beer
// 기록·AVSM 기록을 붙여 광원 칸 7.w·10.y를 잇는다. 값: 광원 함수 ramp 0.3 → 0.9(texel 중심),
// directional UV u = dot(P, 방향) ÷ 4000 + 0.5(볼륨 안 0.15–0.85 — frac 경계 없음), point UV는 광원
// 중심 구면, 구름(앞 0.25 km, 소멸 2⁻⁹/m, 최대 광학 깊이 1, clip z = 0.5 − z ÷ 2000, far 1 km, 표면
// 강도 0.7), Beer(면 하나, 원점 = 광원, s = (0.5 + x ÷ 2000, 0.5 + z ÷ 2000), (50, 450, 0.875,
// 0.25)), AVSM(면 여섯이 같은 행렬, 해상도 2, 면 f의 list (40, 1) → (120 + 20f, 0.9 − 0.1f) → (600,
// 0.5 − 0.05f))이다.
bool MakeInjectFactors(const render::RenderLightDesc (&lights)[InjectLightCount],
                       shader::ShaderFloat4* lightData, uint32 at,
                       InjectFactors& factors) noexcept {
    factors.enabled = true;
    factors.lightData = lightData;
    for (uint32 index = 0; index < InjectLightCount; ++index) {
        factors.kinds[index] = lights[index].kind;
    }

    for (uint32 texel = 0; texel < InjectLightFunctionTexels; ++texel) {
        const float value = 0.3f + 0.6f * (static_cast<float>(texel) + 0.5f) /
                                       static_cast<float>(InjectLightFunctionTexels);
        factors.lightFunctionTexels[texel] =
            platform::PlatformMath::HalfToFloat(platform::PlatformMath::FloatToHalf(value));
    }

    factors.cloudTexel.frontDepthKm = 0.25;
    factors.cloudTexel.meanExtinction = 0.001953125;
    factors.cloudTexel.maxOpticalDepth = 1.0;
    factors.cloudToClip =
        Mat4d::FromRows(Vec4d(1.0 / 1000.0, 0.0, 0.0, 0.0), Vec4d(0.0, 1.0 / 1000.0, 0.0, 0.0),
                        Vec4d(0.0, 0.0, -1.0 / 2000.0, 0.0), Vec4d(0.0, 0.0, 0.5, 1.0));
    factors.cloudFarKm = 1.0;
    factors.cloudStrength = 0.7;

    // 광원 함수: directional은 평면, point는 광원 기준 위치 차(voxel 중심에서 0이 아니다)다.
    const Vec3d& sun = lights[InjectDirectionalLightFunctionLight].direction;
    const Vec3d& point = lights[InjectPointLightFunctionLight].position;
    const uint32 directionalInfo = at;
    const uint32 pointInfo = at + render::LightFunctionInfoFloat4Count;
    const shader::ShaderFloat4 zero{0.0f, 0.0f, 0.0f, 0.0f};
    WriteInjectLightFunctionInfo(lightData + directionalInfo, zero, zero,
                                 shader::ShaderFloat4{static_cast<float>(sun.x / 4000.0),
                                                      static_cast<float>(sun.y / 4000.0),
                                                      static_cast<float>(sun.z / 4000.0), 0.5f});
    WriteInjectLightFunctionInfo(
        lightData + pointInfo, shader::ShaderFloat4{0.0f, 0.0f, 1.0f, static_cast<float>(-point.z)},
        shader::ShaderFloat4{0.0f, 1.0f, 0.0f, static_cast<float>(-point.y)},
        shader::ShaderFloat4{1.0f, 0.0f, 0.0f, static_cast<float>(-point.x)});
    lightData[InjectDirectionalLightFunctionLight * render::ForwardLightFloat4Count + 7].w =
        static_cast<float>(directionalInfo);
    lightData[InjectPointLightFunctionLight * render::ForwardLightFloat4Count + 7].w =
        static_cast<float>(pointInfo);

    // 면 행렬: s = (0.5 + x ÷ 2000, 0.5 + z ÷ 2000, 0) — 두 cascade 전체가 면 안이다.
    const Mat4d faceMatrix =
        Mat4d::FromRows(Vec4d(1.0 / 2000.0, 0.0, 0.0, 0.0), Vec4d(0.0, 0.0, 0.0, 0.0),
                        Vec4d(0.0, 1.0 / 2000.0, 0.0, 0.0), Vec4d(0.5, 0.5, 0.0, 1.0));
    factors.beerSetup.faceCount = 1;
    factors.beerSetup.resolution = InjectBeerResolution;
    factors.beerSetup.faces[0].translatedWorldToShadow = faceMatrix;
    factors.beerSetup.faces[0].shadowToTranslatedWorld = Mat4d::Identity();
    factors.beerSetup.faces[0].translatedOrigin = lights[InjectBeerLight].position;
    factors.beerTexel = render::HeterogeneousVolumeBeerTexel{50.0f, 450.0f, 0.875f, 0.25f};
    factors.avsmSetup.faceCount = InjectAvsmFaces;
    factors.avsmSetup.resolution = static_cast<int32>(InjectAvsmResolution);
    for (uint32 face = 0; face < InjectAvsmFaces; ++face) {
        factors.avsmSetup.faces[face].translatedWorldToShadow = faceMatrix;
        factors.avsmSetup.faces[face].shadowToTranslatedWorld = Mat4d::Identity();
        factors.avsmSetup.faces[face].translatedOrigin = lights[InjectAvsmLight].position;
    }

    if (render::HeterogeneousVolumeShadowRecordFloat4Count(factors.beerSetup) !=
            InjectBeerRecordFloat4s ||
        render::HeterogeneousVolumeShadowRecordFloat4Count(factors.avsmSetup) !=
            InjectAvsmRecordFloat4s ||
        render::HeterogeneousVolumeAvsmSampleStride(InjectAvsmMaxSamples) != InjectAvsmStride) {
        return false;
    }

    const Span<uint32> avsmSamples(factors.avsmBuffer + InjectAvsmIndirectionUints,
                                   InjectAvsmBufferUints - InjectAvsmIndirectionUints);
    for (uint32 face = 0; face < InjectAvsmFaces; ++face) {
        const float f = static_cast<float>(face);
        render::HeterogeneousVolumeAvsmList list;
        list.maxSampleCount = InjectAvsmMaxSamples;
        uint32 prev = render::HeterogeneousVolumeAvsmNull;
        uint32 index = 0;
        render::HeterogeneousVolumeAvsmAddSample(list, {40.0f, 1.0f}, prev, index);
        render::HeterogeneousVolumeAvsmAddSample(list, {120.0f + 20.0f * f, 0.9f - 0.1f * f}, prev,
                                                 index);
        render::HeterogeneousVolumeAvsmFinish(list, {600.0f, 0.5f - 0.05f * f}, prev, index);
        for (uint32 pixel = 0; pixel < InjectAvsmPixels; ++pixel) {
            const uint32 slot = face * InjectAvsmPixels + pixel;
            uint32 indirection[4];
            render::HeterogeneousVolumeAvsmCompress(list, slot * InjectAvsmStride, indirection,
                                                    avsmSamples);
            for (uint32 word = 0; word < 4; ++word) {
                factors.avsmBuffer[slot * 4 + word] = indirection[word];
            }
        }
    }

    factors.beerRecord = at + 2 * render::LightFunctionInfoFloat4Count;
    factors.avsmRecord = factors.beerRecord + InjectBeerRecordFloat4s;
    render::PackHeterogeneousVolumeShadowRecord(factors.beerSetup,
                                                render::HeterogeneousVolumeShadowRecordPlace{},
                                                lightData + factors.beerRecord);
    render::HeterogeneousVolumeShadowRecordPlace avsmPlace;
    avsmPlace.avsm = true;
    avsmPlace.maxSampleCount = InjectAvsmMaxSamples;
    avsmPlace.faceSlot = 0;
    render::PackHeterogeneousVolumeShadowRecord(factors.avsmSetup, avsmPlace,
                                                lightData + factors.avsmRecord);
    // 둘째 머리 z는 view의 AVSM 면 칸 합이다(AppendHeterogeneousVolumeShadowRecords와 같다).
    lightData[factors.avsmRecord + 1].z = static_cast<float>(InjectAvsmFaces);
    lightData[InjectBeerLight * render::ForwardLightFloat4Count + 10].y =
        static_cast<float>(factors.beerRecord);
    lightData[InjectAvsmLight * render::ForwardLightFloat4Count + 10].y =
        static_cast<float>(factors.avsmRecord);
    return true;
}

// 주입 변형 하나다(광원 여섯 — 그림자 없음).
void RunInject(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
               const render::TranslucencyLightingVolumeShaders& opened,
               const InjectVariant& variant) noexcept {
    render::RenderLightDesc lights[InjectLightCount];
    MakeInjectLights(lights);
    constexpr uint32 lightFloat4s = InjectLightCount * render::ForwardLightFloat4Count;
    shader::ShaderFloat4 lightData[lightFloat4s + InjectFactorFloat4s] = {};
    render::TranslucencyLightingVolumeLight candidates[InjectLightCount];
    for (uint32 index = 0; index < InjectLightCount; ++index) {
        render::PackForwardLightData(lights[index], Vec3d(0.0, 0.0, 0.0),
                                     lightData + index * render::ForwardLightFloat4Count, false);
        const render::HeterogeneousVolumeLightSphere sphere =
            render::HeterogeneousVolumeLightBoundingSphere(lights[index]);
        candidates[index].lightIndex = index;
        candidates[index].directional = lights[index].kind == render::RenderLightKind::Directional;
        candidates[index].rect = lights[index].kind == render::RenderLightKind::Rect;
        candidates[index].center = sphere.center;
        candidates[index].radius = sphere.radius;
    }

    InjectFactors factors;
    if (variant.factors) {
        Check(MakeInjectFactors(lights, lightData, lightFloat4s, factors),
              "the light function info and heterogeneous volume records are packed");
    }

    const Span<const shader::ShaderFloat4> data(
        lightData, variant.factors ? lightFloat4s + InjectFactorFloat4s : lightFloat4s);
    render::TranslucencyLightingVolumeSettings settings;
    settings.dim = InjectDim;
    settings.batch = variant.batch;
    settings.accurateRectLights = variant.accurateRect;
    render::TranslucencyLightingVolumeInjection injection(allocator);
    Check(render::BuildTranslucencyLightingVolumeInjection(
              InjectBounds(), settings,
              Span<const render::TranslucencyLightingVolumeLight>(candidates, InjectLightCount),
              data, injection)
              .IsOk(),
          "the injection entries are built");
    // 볼륨 밖 광원은 항목이 없다. batch 켬(정확한 rect)은 cascade마다 묶음 하나 + directional(+ HV
    // 광원 둘), 끔은 광원마다 dispatch다.
    bool farSkipped = true;
    for (usize entry = 0; entry < injection.entries.Size();
         entry += render::TranslucencyLightingVolumeInjectEntryUints) {
        farSkipped = farSkipped && injection.entries[entry] != InjectFarLight;
    }

    Check(farSkipped, "the light outside both cascades gets no injection entry");
    const usize heterogeneousSeparate =
        variant.batch && variant.factors ? usize{InjectHeterogeneousLights} : 0u;
    const usize expectedDispatches =
        (variant.batch && variant.accurateRect ? 2u
         : variant.batch                       ? 3u
                                               : 5u) *
            render::TranslucencyLightingVolumeCascadeCount +
        heterogeneousSeparate * render::TranslucencyLightingVolumeCascadeCount;
    Check(injection.dispatches.Size() == expectedDispatches,
          "the injection groups the batched lights into one dispatch per cascade");

    render::TranslucencyVolumeInjectOptions options;
    options.accurateRect = variant.accurateRect;
    options.atlasDepths = Span<const float>(InjectEmptyAtlas, 1);
    options.atlasSize = 1;
    ApplyInjectFactors(factors, options);
    uint32 marks[InjectMarkVoxels * render::TranslucencyLightingVolumeCascadeCount] = {};
    if (variant.marks) {
        FillInjectMarks(marks);
    }

    ExecuteInject(device, allocator, set, opened, data, injection, options, factors, variant.label,
                  variant.marks ? Span<const uint32>(
                                      marks, InjectMarkVoxels *
                                                 render::TranslucencyLightingVolumeCascadeCount)
                                : Span<const uint32>(),
                  variant.blur);
}

// 그림자 주입(52.7절 TLV3a): directional 두 단(직교), spot(원근 2D), point(cube — +Y 면은 배치 안
// 됨) 그림자 view를 손으로 만들고 4×4 atlas(왼쪽 두 열 0.6, 오른쪽 위 두 행 1.0, 오른쪽 아래 0.2)로
// 주입한다. 경계(u·v 0.5, 단 평면)는 voxel 중심에 걸리지 않게 골랐다. point 위치 (−20, −37, 40)는
// voxel 중심과의 차 |d| 성분이 축마다 다른 나머지(inner x 5·45, y 12·38, z 15·35, outer도 서로
// 다름)라 cube 면 대각선(두 성분 같음 — float 반올림이 면 선택을 가른다)에 걸리지 않는다.
constexpr uint32 InjectShadowLightCount = 3;
constexpr uint32 InjectShadowViewCount = 2 + 1 + 6;
constexpr uint32 InjectShadowAtlasSize = 4;
constexpr uint32 InjectShadowUnplacedFace = 3;

void SetInjectShadowView(shader::ShaderFloat4* view, const shader::ShaderFloat4 (&matrix)[4],
                         const shader::ShaderFloat4& mapping, const shader::ShaderFloat4& bounds,
                         const shader::ShaderFloat4& parameters,
                         const shader::ShaderFloat4& seventh, float depthBias) noexcept {
    for (uint32 row = 0; row < 4; ++row) {
        view[row] = matrix[row];
    }

    view[4] = mapping;
    view[5] = bounds;
    view[6] = parameters;
    view[7] = seventh;
    view[8] =
        shader::ShaderFloat4{static_cast<float>(InjectShadowAtlasSize),
                             1.0f / static_cast<float>(InjectShadowAtlasSize), 0.0f, depthBias};
}

void RunInjectShadow(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
                     const render::TranslucencyLightingVolumeShaders& opened, bool csm,
                     const char* label) noexcept {
    render::RenderLightDesc lights[InjectShadowLightCount];
    lights[0].kind = render::RenderLightKind::Directional;
    lights[0].direction = Vec3d(0.0, 0.0, 1.0);
    lights[0].color = Vec3d(2.0, 1.5, 1.0);
    const double cosOuter = math::Cos(math::DegreesToRadians(40.0));
    const double cosInner = math::Cos(math::DegreesToRadians(25.0));
    lights[1].kind = render::RenderLightKind::Spot;
    lights[1].position = Vec3d(0.0, 150.0, 0.0);
    lights[1].direction = Vec3d(0.0, 1.0, 0.0);
    lights[1].attenuationRadius = 400.0;
    lights[1].cosOuterCone = static_cast<float>(cosOuter);
    lights[1].invCosConeDifference = static_cast<float>(1.0 / (cosInner - cosOuter));
    lights[1].color = Vec3d(6000.0, 6000.0, 3000.0);
    lights[2].kind = render::RenderLightKind::Point;
    lights[2].position = Vec3d(-20.0, -37.0, 40.0);
    lights[2].attenuationRadius = 300.0;
    lights[2].color = Vec3d(8000.0, 6000.0, 4000.0);

    constexpr uint32 lightFloat4s = InjectShadowLightCount * render::ForwardLightFloat4Count;
    shader::ShaderFloat4
        lightData[lightFloat4s + InjectShadowViewCount * render::ShadowViewFloat4Count] = {};
    render::TranslucencyLightingVolumeLight candidates[InjectShadowLightCount];
    const uint32 firstView[InjectShadowLightCount] = {
        lightFloat4s, lightFloat4s + 2 * render::ShadowViewFloat4Count,
        lightFloat4s + 3 * render::ShadowViewFloat4Count};
    const uint32 viewCount[InjectShadowLightCount] = {2, 1, 6};
    for (uint32 index = 0; index < InjectShadowLightCount; ++index) {
        shader::ShaderFloat4* row = lightData + index * render::ForwardLightFloat4Count;
        render::PackForwardLightData(lights[index], Vec3d(0.0, 0.0, 0.0), row, false);
        row[6].x = static_cast<float>(firstView[index]);
        row[6].y = static_cast<float>(viewCount[index]);
        const render::HeterogeneousVolumeLightSphere sphere =
            render::HeterogeneousVolumeLightBoundingSphere(lights[index]);
        candidates[index].lightIndex = index;
        candidates[index].directional = lights[index].kind == render::RenderLightKind::Directional;
        candidates[index].center = sphere.center;
        candidates[index].radius = sphere.radius;
    }

    // directional: clip = (x ÷ 400, y ÷ 400, 0.5 − z ÷ 1000, 1), 단 0 (−110, 40(연장), fade 40), 단
    // 1 (0, 600, fade 60 — 마지막), depth bias 0.01.
    const shader::ShaderFloat4 ortho[4] = {{1.0f / 400.0f, 0.0f, 0.0f, 0.0f},
                                           {0.0f, 1.0f / 400.0f, 0.0f, 0.0f},
                                           {0.0f, 0.0f, -1.0f / 1000.0f, 0.0f},
                                           {0.0f, 0.0f, 0.5f, 1.0f}};
    const shader::ShaderFloat4 fullMapping{0.5f, 0.5f, -0.5f, 0.5f};
    const shader::ShaderFloat4 fullBounds{0.0f, 0.0f, 1.0f, 1.0f};
    SetInjectShadowView(lightData + firstView[0], ortho, fullMapping, fullBounds,
                        shader::ShaderFloat4{1.0f, 0.0f, 1.0f, 1.0f},
                        shader::ShaderFloat4{-110.0f, 40.0f, 0.0f, 40.0f}, 0.01f);
    SetInjectShadowView(lightData + firstView[0] + render::ShadowViewFloat4Count, ortho,
                        fullMapping, fullBounds, shader::ShaderFloat4{1.0f, 0.0f, 1.0f, 1.0f},
                        shader::ShaderFloat4{0.0f, 600.0f, 540.0f, 60.0f}, 0.01f);
    // spot: clip = (x, z, 0, 150 − y), 깊이 (w + 2000) ÷ 10000(0.2 위 — 0.2 칸은 그림자).
    const shader::ShaderFloat4 spot[4] = {{1.0f, 0.0f, 0.0f, 0.0f},
                                          {0.0f, 0.0f, 0.0f, -1.0f},
                                          {0.0f, 1.0f, 0.0f, 0.0f},
                                          {0.0f, 0.0f, 0.0f, 150.0f}};
    const shader::ShaderFloat4 narrowMapping{0.37f, 0.5f, -0.37f, 0.5f};
    SetInjectShadowView(lightData + firstView[1], spot, narrowMapping, fullBounds,
                        shader::ShaderFloat4{0.0f, -2000.0f, 1.0f / 10000.0f, 1.0f},
                        shader::ShaderFloat4{1.0f / 256.0f, 0.0f, 0.0f, 0.0f}, 0.0f);
    // point: 면 여섯이 같은 행렬 clip = (x − lx, z − lz, 0, 3000 + y − ly)(수신 깊이 ≈ 0.25–0.33,
    // u·v가 0.5 둘레라 2×2 가중이 두 열·두 행에 걸친다), +Y 면은 배치되지 않았다.
    const shader::ShaderFloat4 cube[4] = {{1.0f, 0.0f, 0.0f, 0.0f},
                                          {0.0f, 0.0f, 0.0f, 1.0f},
                                          {0.0f, 1.0f, 0.0f, 0.0f},
                                          {20.0f, -40.0f, 0.0f, 3037.0f}};
    for (uint32 face = 0; face < 6; ++face) {
        SetInjectShadowView(lightData + firstView[2] + face * render::ShadowViewFloat4Count, cube,
                            narrowMapping, shader::ShaderFloat4{0.05f, 0.05f, 0.95f, 0.95f},
                            shader::ShaderFloat4{0.0f, 1.0f, 1.0f / 10000.0f,
                                                 face == InjectShadowUnplacedFace ? 0.0f : 1.0f},
                            shader::ShaderFloat4{1.0f / 256.0f, 0.0f, 0.0f, 1.0f}, 0.0f);
    }

    float atlas[InjectShadowAtlasSize * InjectShadowAtlasSize];
    for (uint32 y = 0; y < InjectShadowAtlasSize; ++y) {
        for (uint32 x = 0; x < InjectShadowAtlasSize; ++x) {
            atlas[y * InjectShadowAtlasSize + x] = x < 2 ? 0.6f : (y < 2 ? 1.0f : 0.2f);
        }
    }

    render::TranslucencyLightingVolumeSettings settings;
    settings.dim = InjectDim;
    settings.injectDirectionalLightCsm = csm;
    render::TranslucencyLightingVolumeInjection injection(allocator);
    const Span<const shader::ShaderFloat4> data(lightData,
                                                sizeof(lightData) / sizeof(lightData[0]));
    Check(
        render::BuildTranslucencyLightingVolumeInjection(
            InjectBounds(), settings,
            Span<const render::TranslucencyLightingVolumeLight>(candidates, InjectShadowLightCount),
            data, injection)
            .IsOk(),
        "the shadowed injection entries are built");
    // 그림자 광원은 모두 따로다: cascade마다 directional 단 둘 + spot + point.
    Check(injection.dispatches.Size() == 4u * render::TranslucencyLightingVolumeCascadeCount,
          "every shadowed light is injected unbatched, the directional light once per cascade");
    render::TranslucencyVolumeInjectOptions options;
    options.directionalCsm = csm;
    options.viewForward = Vec3d(1.0, 0.0, 0.0);
    options.atlasDepths = Span<const float>(atlas, InjectShadowAtlasSize * InjectShadowAtlasSize);
    options.atlasSize = InjectShadowAtlasSize;
    InjectFactors factors;
    ApplyInjectFactors(factors, options);
    ExecuteInject(device, allocator, set, opened, data, injection, options, factors, label);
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
    Check(render::OpenTranslucencyLightingVolume(allocator, *set,
                                                 shaders::Host().SharedConstantSlots(), opened)
              .IsOk(),
          "the clear, probe and inject compute shaders open from the engine shader set");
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
        CheckKnown(known, KnownTexels::Plain);
    }

    if (render::TranslucencyLightingVolumeSupported(device)) {
        // 공간 blur(52.9절 TLV4a): 알려진 값 볼륨에 필터 CS를 건 값이 CPU 필터 참조와 같다.
        ProbeRun blurred;
        RunProbe(device, allocator, *set, opened, VolumeSource::KnownFiltered, KnownDim, blurred);
        if (blurred.ok) {
            CheckKnown(blurred, KnownTexels::Filtered);
        }

        // ambient cubemap 주입(52.9절 TLV4b): 앞 볼륨 + 항목마다 cube 평균 색 × 색 배율이고
        // directional은 그대로다.
        ProbeRun ambientCubemap;
        RunProbe(device, allocator, *set, opened, VolumeSource::KnownAmbientCubemap, KnownDim,
                 ambientCubemap);
        if (ambientCubemap.ok) {
            CheckKnown(ambientCubemap, KnownTexels::Plain, AmbientCubemapInjectAdd());
        }

        // temporal 누적(52.10절 TLV5a): 이번 볼륨과 한 voxel 옮긴 history를 CPU 재투영 탭(끝 줄
        // alpha 0, outer 경계 fade)으로 섞은 값이다.
        ProbeRun temporal;
        RunProbe(device, allocator, *set, opened, VolumeSource::KnownTemporal, KnownDim, temporal);
        if (temporal.ok) {
            CheckKnown(temporal, KnownTexels::Temporal);
        }

        // temporal 표지 갈래(52.11절 TLV5b3): 이번 표지 0 voxel은 0이고, 직전 표지가 있으면 자른
        // history 좌표의 직전 표지가 0인 voxel은 history를 쓰지 않는다(alpha 0). 직전 표지가 실제로
        // history를 버리는 표지 voxel이 있는가도 본다(시나리오 보장).
        uint32 droppedHistories = 0;
        for (uint32 volume = 0; volume < 4; ++volume) {
            for (int32 z = 0; z < KnownDim; ++z) {
                for (int32 y = 0; y < KnownDim; ++y) {
                    for (int32 x = 0; x < KnownDim; ++x) {
                        const Vec4d current =
                            TemporalKnownTexel(volume, x, y, z, TemporalMarks::Current);
                        const Vec4d previous =
                            TemporalKnownTexel(volume, x, y, z, TemporalMarks::CurrentAndHistory);
                        droppedHistories += current.x != previous.x ? 1u : 0u;
                    }
                }
            }
        }

        Check(droppedHistories != 0,
              "the marked temporal scenario drops the history of some marked voxels");
        const VolumeSource markedSources[] = {VolumeSource::KnownTemporalMarked,
                                              VolumeSource::KnownTemporalMarkedHistory};
        const KnownTexels markedKinds[] = {KnownTexels::TemporalMarked,
                                           KnownTexels::TemporalMarkedHistory};
        for (uint32 variant = 0; variant < 2; ++variant) {
            ProbeRun marked;
            RunProbe(device, allocator, *set, opened, markedSources[variant], KnownDim, marked);
            if (marked.ok) {
                CheckKnown(marked, markedKinds[variant]);
            }
        }

        for (const int32 dim : ClearDims) {
            ProbeRun cleared;
            RunProbe(device, allocator, *set, opened, VolumeSource::Cleared, dim, cleared);
            if (cleared.ok) {
                CheckZero(cleared, "the cleared volume samples and lights to zero");
            }
        }

        // 광원 주입(52.6절 TLV2): batch 켬·끔은 같은 CPU 참조와 같고(그래서 서로 같다), rect를
        // spot으로 읽는 갈래도 본다. 광원 함수·구름·HV(52.8절 TLV3b)는 batch 켬(광원 함수 fade)·끔
        // (fade 없음)을 본다.
        const InjectVariant variants[] = {
            {true, true, "inject batched"},
            {false, true, "inject unbatched"},
            {true, false, "inject rect as spot"},
            {true, true, "inject batched with light function, cloud and HV shadows", true},
            {false, true, "inject unbatched with light function, cloud and HV shadows", true},
            // 표지 소비(52.11절 TLV5b3): batch 묶음은 표지 voxel만 더하고(간접 dispatch + 표지 밖
            // 복사), blur면 표지 0 voxel은 0이다.
            {true, true, "inject marked", false, true, false},
            {true, true, "inject marked and blurred", true, true, true}};
        for (const InjectVariant& variant : variants) {
            RunInject(device, allocator, *set, opened, variant);
        }

        // 표지 목록(52.11절 TLV5b3): 알려진 표지를 그대로·dilate해 모은 voxel 목록·간접 인자와
        // dilate 표지가 CPU와 같다. dilate는 표지 형식 storage 쓰기가 필요하다(렌더러도 표지가 있을
        // 때만 한다).
        RunMarkGather(device, allocator, *set, opened, false);
        if (render::TranslucencyVolumeMarkSupported(device)) {
            RunMarkGather(device, allocator, *set, opened, true);
        }

        // 그림자 주입(52.7절 TLV3a): CSM 켬·끔.
        RunInjectShadow(device, allocator, *set, opened, true, "inject shadowed");
        RunInjectShadow(device, allocator, *set, opened, false, "inject shadowed without CSM");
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
