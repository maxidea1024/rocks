#include "SparseVolumeTextureSelfTest.h"

#include "SandboxShaders.h"
#include "SparseVolumeTestVolume.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/MemorySparseVolumeTextureStreamSource.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <Task/WorkerScheduler.h>
#include <stdio.h>
#include <string.h>

namespace sandbox {

namespace {

using namespace rocks;
using render::RenderSparseVolumeTextureResidency;
using shader::ShaderFloat4;

uint32 failures = 0;
const char* backendName = "";
const char* volumeName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s sparse volume texture %s: %s\n", backendName, volumeName, what);
    }
}

constexpr uint32 SampleCount = 6144;
constexpr uint32 ResultsPerSample = graphics::SparseVolumeAttributeCount;
// voxel 중심은 보간 가중이 0·1이다.
constexpr float VoxelTolerance = 1.0e-4f;
// 소수 mip의 위 mip 위치는 가중이 1/4·3/4라서 8 bit 가중으로도 정확하다. 형식 변환 오차만 남는다.
constexpr float MipTolerance = 2.0e-3f;
// root만 상주하면 임의 위치라서 하드웨어의 보간 가중(축마다 8 bit)만큼 어긋난다.
constexpr float FilterTolerance = 1.0f / 64.0f;

const SparseVolumeTestShape Shapes[] = {
    {"R16Float+RGBA8",
     graphics::PixelFormat::R16Float,
     graphics::PixelFormat::RGBA8Unorm,
     Vec4(0.0f, 0.0f, 0.0f, 0.0f),
     Vec4(0.25f, 0.5f, 0.75f, 1.0f),
     IntVec3(64, 64, 32),
     IntVec3(0, 0, 0),
     {0, 1, 2}},
    {"RGB10A2",
     graphics::PixelFormat::RGB10A2Unorm,
     graphics::PixelFormat::Unknown,
     Vec4(0.5f, 0.0f, 0.25f, 1.0f),
     Vec4{},
     IntVec3(128, 64, 32),
     IntVec3(4, 0, 0),
     {1, 2, 0}},
    {"BGRA8+R16Float",
     graphics::PixelFormat::BGRA8Unorm,
     graphics::PixelFormat::R16Float,
     Vec4(0.0f, 0.0f, 0.0f, 0.0f),
     Vec4(0.125f, 0.0f, 0.0f, 0.0f),
     IntVec3(64, 32, 64),
     IntVec3(0, 0, 0),
     {2, 0, 1}},
};
constexpr usize ShapeCount = sizeof(Shapes) / sizeof(Shapes[0]);
constexpr RenderSparseVolumeTextureResidency Residencies[] = {
    RenderSparseVolumeTextureResidency::AllMips, RenderSparseVolumeTextureResidency::RootOnly};
constexpr usize ResidencyCount = sizeof(Residencies) / sizeof(Residencies[0]);
constexpr usize VolumeCount = ShapeCount * ResidencyCount;
// 마지막 하나는 binding이 없는 표본이다.
constexpr usize RunCount = VolumeCount + 1;

// 표본 하나의 자리다. 정수 mip은 그 mip의 voxel 중심, 소수 mip은 아래 mip의 voxel 중심이다.
struct SamplePoint {
    IntVec3 coord;
    int32 mip = 0;
    float mipFraction = 0.0f;
    Vec3d uvw;
};

uint32 NextRandom(uint32& state) noexcept {
    state = state * 1664525u + 1013904223u;
    return state >> 8u;
}

int32 RandomCoord(uint32& state, int32 size) noexcept {
    // 볼륨 양쪽으로 한 볼륨씩 벗어난 자리도 고른다.
    return static_cast<int32>(NextRandom(state) % static_cast<uint32>(3 * size)) - size;
}

bool MakeSamples(const SparseVolumeTestVolume& volume, Array<SamplePoint>& points,
                 Array<ShaderFloat4>& inputs) noexcept {
    if (!points.TryReserve(SampleCount) || !inputs.TryReserve(SampleCount)) {
        return false;
    }

    constexpr float Fractions[4] = {0.0f, 0.0f, 0.25f, 0.5f};
    uint32 state = 20261223u;
    for (uint32 index = 0; index < SampleCount; ++index) {
        SamplePoint point;
        point.mip = static_cast<int32>(index % SparseVolumeTestVolume::MipCount);
        // root mip보다 위는 없으므로 root는 정수 mip만 읽는다.
        point.mipFraction = point.mip == SparseVolumeTestVolume::RootMip
                                ? 0.0f
                                : Fractions[index / SparseVolumeTestVolume::MipCount % 4u];
        const IntVec3 size = volume.MipResolution(point.mip);
        point.coord = IntVec3(RandomCoord(state, size.x), RandomCoord(state, size.y),
                              RandomCoord(state, size.z));
        point.uvw = Vec3d((point.coord.x + 0.5) / size.x, (point.coord.y + 0.5) / size.y,
                          (point.coord.z + 0.5) / size.z);
        const ShaderFloat4 input{static_cast<float>(point.uvw.x), static_cast<float>(point.uvw.y),
                                 static_cast<float>(point.uvw.z),
                                 static_cast<float>(point.mip) + point.mipFraction};
        if (!points.TryPushBack(point) || !inputs.TryPushBack(input)) {
            return false;
        }
    }

    return true;
}

// 형식에 있는 성분 수다. 없는 성분의 표본 값(0 또는 1)은 backend가 정한다.
uint32 ChannelCount(graphics::PixelFormat format) noexcept {
    return format == graphics::PixelFormat::R16Float ? 1u : 4u;
}

float Difference(const Vec4& expected, const ShaderFloat4& actual, uint32 channels) noexcept {
    float values[4];
    memcpy(values, &actual, sizeof(values));
    const float wanted[4] = {expected.x, expected.y, expected.z, expected.w};
    float difference = 0.0f;
    for (uint32 channel = 0; channel < channels; ++channel) {
        const float delta = math::Abs(wanted[channel] - values[channel]);
        // NaN도 틀린 값이다.
        difference = math::IsFinite(delta) ? math::Max(difference, delta) : 1.0e9f;
    }

    return difference;
}

void CompareSamples(const SparseVolumeTestVolume& volume,
                    RenderSparseVolumeTextureResidency residency, Span<const SamplePoint> points,
                    Span<const ShaderFloat4> results) noexcept {
    const bool rootOnly = residency == RenderSparseVolumeTextureResidency::RootOnly;
    uint32 wrong[3] = {};
    float worst[3] = {};
    for (usize index = 0; index < points.Size(); ++index) {
        const SamplePoint& point = points[index];
        for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
            const auto resident = [&](int32 mip) noexcept {
                return rootOnly ? SparseVolumeTestVolume::RootMip : mip;
            };
            uint32 kind = 0;
            float tolerance = VoxelTolerance;
            Vec4 expected{};
            if (rootOnly && point.mip != SparseVolumeTestVolume::RootMip) {
                kind = 2;
                tolerance = FilterTolerance;
                expected = volume.Sample(point.uvw, point.mip, resident(point.mip), attribute);
            } else {
                expected = volume.Load(point.coord, point.mip, attribute);
            }

            if (point.mipFraction > 0.0f) {
                kind = rootOnly ? 2u : 1u;
                tolerance = rootOnly ? FilterTolerance : MipTolerance;
                const Vec4 upper =
                    volume.Sample(point.uvw, point.mip + 1, resident(point.mip + 1), attribute);
                expected = expected + (upper - expected) * point.mipFraction;
            }

            const graphics::PixelFormat format =
                attribute == 0 ? volume.Shape().formatA : volume.Shape().formatB;
            const float difference = Difference(
                expected, results[index * ResultsPerSample + static_cast<usize>(attribute)],
                ChannelCount(format));
            worst[kind] = math::Max(worst[kind], difference);
            wrong[kind] += difference > tolerance ? 1u : 0u;
        }
    }

    if (wrong[0] + wrong[1] + wrong[2] != 0) {
        printf("    wrong samples: voxel %u (%.5f), between mips %u (%.5f), root tile %u (%.5f)\n",
               wrong[0], worst[0], wrong[1], worst[1], wrong[2], worst[2]);
    }

    Check(wrong[0] == 0, "samples at voxel centers equal the CPU voxels");
    Check(wrong[1] == 0, "samples between two mips blend both CPU mips");
    Check(wrong[2] == 0, "samples of missing tiles read the resident root tile");
}

// 저장 바이트가 tile 텍스처의 바이트와 같은가다. BGRA8 속성은 RGBA8 텍스처에 있다.
bool SameVoxel(const uint8* source, const uint8* texel, usize bytes, bool swapped) noexcept {
    if (!swapped) {
        return memcmp(source, texel, bytes) == 0;
    }

    return source[0] == texel[2] && source[1] == texel[1] && source[2] == texel[0] &&
           source[3] == texel[3];
}

struct TileTexture {
    explicit TileTexture(Allocator& allocator) noexcept : bytes(allocator) {
    }

    Array<uint8> bytes;
    usize voxelBytes = 0;
    bool swapped = false;
};

// 물리 slot의 덧댄 18³ voxel이 원본 tile과 같은가다.
bool SameTile(const SparseVolumeTestVolume& volume, int32 tile, int32 attribute,
              const TileTexture& texture, const IntVec3& textureSize,
              const IntVec3& slot) noexcept {
    constexpr int32 Side = graphics::SparseVolumeTilePaddedSize;
    if ((slot.x + 1) * Side > textureSize.x || (slot.y + 1) * Side > textureSize.y ||
        (slot.z + 1) * Side > textureSize.z) {
        return false;
    }

    const Span<const uint8> source = volume.TileBytes(tile, attribute);
    for (int32 index = 0; index < graphics::SparseVolumeVoxelsPerPaddedTile; ++index) {
        const int64 x = slot.x * Side + index % Side;
        const int64 y = slot.y * Side + index / Side % Side;
        const int64 z = slot.z * Side + index / (Side * Side);
        const int64 texel = x + textureSize.x * (y + textureSize.y * z);
        if (!SameVoxel(source.Data() + static_cast<usize>(index) * texture.voxelBytes,
                       texture.bytes.Data() + static_cast<usize>(texel) * texture.voxelBytes,
                       texture.voxelBytes, texture.swapped)) {
            return false;
        }
    }

    return true;
}

// page table 항목과 그 항목이 가리키는 tile을 원본과 대조한다.
void CompareResources(graphics::Device& device, const render::RenderHandleTable& handles,
                      const render::SparseVolumeTextureGpuEntry& entry,
                      const SparseVolumeTestVolume& volume,
                      RenderSparseVolumeTextureResidency residency, Allocator& allocator) noexcept {
    const IntVec3 textureSize = entry.tileTextureVoxels;
    const usize texels = static_cast<usize>(textureSize.x) * static_cast<usize>(textureSize.y) *
                         static_cast<usize>(textureSize.z);
    TileTexture textures[graphics::SparseVolumeAttributeCount] = {TileTexture(allocator),
                                                                  TileTexture(allocator)};
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        const graphics::PixelFormat format =
            attribute == 0 ? volume.Shape().formatA : volume.Shape().formatB;
        TileTexture& texture = textures[attribute];
        texture.voxelBytes = graphics::SparseVolumeVoxelBytes(format);
        texture.swapped = format == graphics::PixelFormat::BGRA8Unorm;
        if (texture.voxelBytes == 0) {
            continue;
        }

        auto native = handles.Texture(entry.tiles[attribute]);
        const bool read = native && texture.bytes.TryResize(texels * texture.voxelBytes) &&
                          device
                              .ReadTexture(native.Value(), 0, 0,
                                           Span<uint8>(texture.bytes.Data(), texture.bytes.Size()))
                              .IsOk();
        Check(read, "the tile texture reads back");
        if (!read) {
            return;
        }
    }

    const bool rootOnly = residency == RenderSparseVolumeTextureResidency::RootOnly;
    uint32 wrongEntries = 0;
    uint32 wrongTiles = 0;
    auto pageTable = handles.Texture(entry.pageTables[0]);
    for (int32 mip = 0; mip < SparseVolumeTestVolume::MipCount; ++mip) {
        constexpr int32 Side = SparseVolumeTestVolume::PageSide;
        const int32 side = Side >> mip;
        uint32 entries[Side * Side * Side] = {};
        const usize count = static_cast<usize>(side * side * side);
        const bool read =
            pageTable &&
            device
                .ReadTexture(pageTable.Value(), static_cast<uint32>(mip), 0,
                             Span<uint8>(reinterpret_cast<uint8*>(entries), count * sizeof(uint32)))
                .IsOk();
        Check(read, "the page table reads back");
        if (!read) {
            return;
        }

        for (int32 index = 0; index < static_cast<int32>(count); ++index) {
            const IntVec3 page(index % side, index / side % side, index / (side * side));
            const int32 tile = volume.TileAt(mip, page);
            const uint32 value = entries[index];
            if (tile < 0) {
                wrongEntries += value == 0 ? 0u : 1u;
                continue;
            }

            const int32 residentMip = rootOnly ? SparseVolumeTestVolume::RootMip : mip;
            // root tile은 0번이고, slot (0, 0, 0)은 null tile이다.
            const int32 residentTile = rootOnly ? 0 : tile;
            const uint32 packedSlot = value & 0xFFFFFFu;
            if (value >> 24u != static_cast<uint32>(residentMip) || packedSlot == 0) {
                ++wrongEntries;
                continue;
            }

            const IntVec3 slot = graphics::UnpackSparseVolumeTileCoord(packedSlot);
            for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount;
                 ++attribute) {
                if (textures[attribute].voxelBytes != 0 &&
                    !SameTile(volume, residentTile, attribute, textures[attribute], textureSize,
                              slot)) {
                    ++wrongTiles;
                }
            }
        }
    }

    if (wrongEntries + wrongTiles != 0) {
        printf("    wrong page table entries %u, wrong tiles %u\n", wrongEntries, wrongTiles);
    }

    Check(wrongEntries == 0, "page table entries point to the resident tiles");
    Check(wrongTiles == 0, "resident tiles hold the source voxels");
}

Result<render::GraphBufferView> CreateRawView(render::RenderGraph& graph,
                                              render::GraphBuffer buffer,
                                              graphics::ViewAccess access) noexcept {
    graphics::BufferViewDesc desc;
    desc.kind = graphics::BufferViewKind::Raw;
    desc.access = access;
    return graph.CreateBufferView(buffer, desc);
}

// 표본 pass 하나를 넣고 결과 버퍼를 내보낸다.
bool AddSamplePass(render::RendererGpu& gpu, render::RenderGraph& graph,
                   render::PipelineCache& cache, const render::SparseVolumeTextureBinding& binding,
                   const uint32 (&addressModes)[3], Span<const ShaderFloat4> inputs,
                   render::RenderHandle& output) noexcept {
    graphics::BufferDesc inputDesc;
    inputDesc.size = inputs.Size() * sizeof(ShaderFloat4);
    inputDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
    graphics::BufferDesc outputDesc;
    outputDesc.size = inputs.Size() * ResultsPerSample * sizeof(ShaderFloat4);
    outputDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                       graphics::BufferUsage::Raw;
    auto input = graph.CreateBuffer(inputDesc, "SparseVolumeTestInputs");
    auto results = graph.CreateBuffer(outputDesc, "SparseVolumeTestResults");
    if (!input || !results ||
        !graph.UploadBuffer(input.Value(),
                            Span<const uint8>(reinterpret_cast<const uint8*>(inputs.Data()),
                                              inputs.Size() * sizeof(ShaderFloat4)))) {
        return false;
    }

    auto read = CreateRawView(graph, input.Value(), graphics::ViewAccess::Read);
    auto write = CreateRawView(graph, results.Value(), graphics::ViewAccess::ReadWrite);
    if (!read || !write ||
        !gpu.RecordSparseVolumeTextureSample(graph, cache, binding, addressModes, read.Value(),
                                             static_cast<uint32>(inputs.Size()), write.Value())) {
        return false;
    }

    auto exported = graph.ExportBuffer(results.Value(), graphics::ResourceAccess::SrvCompute);
    output = exported ? exported.Value() : render::RenderHandle{};
    return exported.IsOk();
}

struct VolumeRun {
    explicit VolumeRun(Allocator& allocator) noexcept
        : volume(allocator), source(allocator), points(allocator), inputs(allocator) {
    }

    SparseVolumeTestVolume volume;
    render::MemorySparseVolumeTextureStreamSource source;
    Array<SamplePoint> points;
    Array<ShaderFloat4> inputs;
    RenderSparseVolumeTextureResidency residency = RenderSparseVolumeTextureResidency::AllMips;
    // 이 장치가 tile 형식을 쓰지 못한다.
    bool skipped = false;
};

void RunVolumes(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
                Span<const UniquePtr<VolumeRun>> runs) noexcept {
    render::RenderHandleTable handles(allocator);
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 16;
    render::Renderer renderer(allocator, desc);
    render::RendererGpu gpu(allocator, renderer);
    Check(gpu.Open(set, nullptr, shaders::Host().SharedConstantSlots()).IsOk(),
          "the renderer opens with the engine shader set");

    render::RenderSparseVolumeTextureAdd adds[VolumeCount];
    for (usize index = 0; index < VolumeCount; ++index) {
        VolumeRun& run = *runs[index];
        adds[index].id =
            render::RenderSparseVolumeTextureId{SlotHandle{static_cast<uint32>(index), 1}};
        adds[index].desc = run.volume.Desc(run.residency);
        if (run.residency == RenderSparseVolumeTextureResidency::RootOnly) {
            const Span<const uint8> streamable = run.volume.Streamable();
            Check(run.source.SetFrames(Span<const Span<const uint8>>(&streamable, 1)).IsOk(),
                  "the stream source holds the frame");
            adds[index].desc.streamSource = &run.source;
        }
    }

    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = IntVec2(64, 64);
    view.bufferSize = IntVec2(64, 64);
    view.outputSize = IntVec2(64, 64);
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    const render::RenderSceneId scene{2, 1, 0};
    render::RendererFramePacket packet;
    packet.scene = scene;
    packet.views = Span<const render::ViewDesc>(&view, 1);
    packet.changes.sparseVolumeTextureAdds = adds;
    render::RenderHandle outputs[RunCount] = {};
    Array<render::RenderHandle> retired(allocator);
    bool ok = false;
    {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = 1;
        render::RenderGraph graph(graphDesc);
        Array<render::RendererSceneOutput> sceneOutputs(allocator);
        ok = renderer.ApplyFrame(packet, 1).IsOk() &&
             gpu.UploadScene(device, handles, scene).IsOk() &&
             gpu.AddScenePasses(device, handles, graph, cache, scene, sceneOutputs, retired).IsOk();
        Check(ok, "the volumes are added and the scene passes are recorded");
        for (usize index = 0; ok && index < VolumeCount; ++index) {
            VolumeRun& run = *runs[index];
            volumeName = run.volume.Shape().label;
            const auto* entry = gpu.SparseVolumeTextureGpuAt(static_cast<uint32>(index));
            render::SparseVolumeTextureBinding binding;
            const bool found =
                entry != nullptr && gpu.FindSparseVolumeTextureBinding(adds[index].id, 0, binding);
            // GLES 3.1이 보장하는 image 형식에 없는 tile 형식은 만들지 않는다(48.8절).
            run.skipped = !found && entry != nullptr && entry->unavailable &&
                          device.Info().backend == graphics::Backend::OpenGL;
            if (run.skipped) {
                printf("  [NOT RUN] %s sparse volume texture %s: the device cannot write its tile "
                       "format\n",
                       backendName, volumeName);
                continue;
            }

            Check(found, "the added volume has a binding");
            ok = found && AddSamplePass(gpu, graph, cache, binding, run.volume.Shape().addressModes,
                                        run.inputs.View(), outputs[index]);
            Check(ok, "the sample pass is recorded");
        }

        volumeName = "without a binding";
        if (ok) {
            render::SparseVolumeTextureBinding binding;
            render::GraphConstantBuffer uniforms;
            constexpr uint32 Modes[3] = {0, 1, 2};
            Check(!gpu.FindSparseVolumeTextureBinding(
                      render::RenderSparseVolumeTextureId{SlotHandle{VolumeCount, 1}}, 0, binding),
                  "an unknown id has no binding");
            Check(!gpu.FindSparseVolumeTextureBinding(adds[0].id, 1, binding),
                  "a frame past the end has no binding");
            ok = gpu.SparseVolumeTextureFallback(graph, binding, uniforms).IsOk() &&
                 AddSamplePass(gpu, graph, cache, binding, Modes, runs[0]->inputs.View(),
                               outputs[VolumeCount]);
            Check(ok, "the fallback binding is sampled");
        }

        volumeName = "graph";
        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the frame");
    Array<ShaderFloat4> results(allocator);
    ok = ok && results.TryResize(SampleCount * ResultsPerSample).IsOk();
    for (usize index = 0; ok && index < RunCount; ++index) {
        const bool fallback = index == VolumeCount;
        volumeName = fallback ? "without a binding" : runs[index]->volume.Shape().label;
        if (!fallback && runs[index]->skipped) {
            continue;
        }

        auto buffer = handles.Buffer(outputs[index]);
        const bool read =
            buffer && device
                          .ReadBuffer(buffer.Value(), 0,
                                      Span<uint8>(reinterpret_cast<uint8*>(results.Data()),
                                                  results.Size() * sizeof(ShaderFloat4)))
                          .IsOk();
        Check(read, "the samples read back");
        if (!read) {
            continue;
        }

        if (fallback) {
            uint32 nonZero = 0;
            for (const ShaderFloat4& value : results) {
                nonZero += Difference(Vec4{}, value, 4) > 0.0f ? 1u : 0u;
            }

            Check(nonZero == 0, "samples without a binding are zero");
            continue;
        }

        const VolumeRun& run = *runs[index];
        CompareSamples(run.volume, run.residency, run.points.View(), results.View());
        const auto* entry = gpu.SparseVolumeTextureGpuAt(static_cast<uint32>(index));
        if (entry != nullptr) {
            CompareResources(device, handles, *entry, run.volume, run.residency, allocator);
        }
    }

    volumeName = "cleanup";
    Array<render::RenderHandle> removals(allocator);
    const auto retire = [&](render::RenderHandle handle) noexcept {
        if (handle.IsNull()) {
            return;
        }

        auto begun = handles.BeginRetire(handle);
        if (begun) {
            render::ReleaseRetiredResource(device, handle, begun.Value());
            (void)removals.TryPushBack(handle);
        }
    };
    for (const render::RenderHandle handle : outputs) {
        retire(handle);
    }

    for (const render::RenderHandle handle : retired) {
        retire(handle);
    }

    Array<render::RenderHandle> closed(allocator);
    gpu.Close(device, closed);
    for (const render::RenderHandle handle : closed) {
        retire(handle);
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the cleanup");
    for (const render::RenderHandle handle : removals) {
        Check(handles.Remove(handle).IsOk(), "retired handles are removed after GPU completion");
    }

    Check(handles.Count() == 0, "the handle table is empty at the end");
}

} // namespace

uint32 RunSparseVolumeTextureChecks(const char* name, graphics::Device& device,
                                    Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    volumeName = "setup";
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    UniquePtr<VolumeRun> runs[VolumeCount];
    bool built = true;
    for (usize index = 0; built && index < VolumeCount; ++index) {
        auto made = UniquePtr<VolumeRun>::TryMake(allocator, allocator);
        if (!made) {
            built = false;
            break;
        }

        runs[index] = Move(made.Value());
        VolumeRun& run = *runs[index];
        run.residency = Residencies[index % ResidencyCount];
        built = run.volume.Build(Shapes[index / ResidencyCount]) &&
                MakeSamples(run.volume, run.points, run.inputs);
    }

    Check(built, "the test volumes fit in memory");
    if (built) {
        RunVolumes(device, allocator, *set, Span<const UniquePtr<VolumeRun>>(runs, VolumeCount));
    }

    volumeName = "validation";
    Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return failures;
}

} // namespace sandbox
