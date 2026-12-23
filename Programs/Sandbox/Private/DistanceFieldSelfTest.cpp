#include "DistanceFieldSelfTest.h"

#include "SandboxShaders.h"
#include "SelfTestMaterial.h"
#include <Base/Endian.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/MeshDistanceFieldLayout.h>
#include <Mesh/StaticMesh/StaticMeshDistanceField.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DistanceFieldGpu.h>
#include <Renderer/MemoryRenderStreamSource.h>
#include <Renderer/MeshDistanceFieldSampling.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererSystemSettings.h>
#include <Shared/DistanceFieldSceneLayout.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <Task/WorkerScheduler.h>
#include <WorldIntegration/Meshes/MeshDistanceFieldRenderDesc.h>
#include <stdio.h>
#include <string.h>

namespace sandbox {

namespace {

using namespace rocks;
using shader::ShaderFloat4;

uint32 failures = 0;
const char* backendName = "";
uint32 frameNumber = 0;

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s distance fields, frame %u: %s\n", backendName, frameNumber, what);
    }
}

constexpr uint32 SamplesPerScene = 4096;
constexpr uint32 InputsPerSample = 2;
constexpr uint32 ResultsPerSample = 2;
constexpr uint32 FrameCount = 4;
constexpr uint32 SceneCount = 2;
constexpr float SampleMaxDistance = 1.0e6f;

// 메시마다의 도형이다. 큰 메시는 atlas 한 층(16384 brick)을 넘긴다.
enum class FieldShape : uint8 {
    Sphere,
    Box,
    Large
};
constexpr uint32 MeshCount = 3;
constexpr uint32 LargeMesh = 2;

double ShapeDistance(FieldShape shape, const Vec3d& position) noexcept {
    if (shape != FieldShape::Box) {
        return position.Length() - 40.0;
    }

    const Vec3d outside(math::Abs(position.x) - 50.0, math::Abs(position.y) - 30.0,
                        math::Abs(position.z) - 10.0);
    const Vec3d positive(math::Max(outside.x, 0.0), math::Max(outside.y, 0.0),
                         math::Max(outside.z, 0.0));
    return positive.Length() +
           math::Min(math::Max(outside.x, math::Max(outside.y, outside.z)), 0.0);
}

// 거리장을 가진 메시 하나다.
struct FieldMesh {
    explicit FieldMesh(Allocator& allocator) noexcept
        : field(allocator),
          bytes{Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator)},
          storage(allocator), parts(allocator), source(allocator) {
    }

    bool Build(FieldShape shape) noexcept;
    bool BuildMip(FieldShape shape, uint32 mip, const uint32 (&cells)[3]) noexcept;

    // CPU 표본에 넘길 mip들이다.
    Span<const render::MeshDistanceFieldMipBytes> Views() noexcept {
        for (usize mip = 0; mip < storage.mips.Size(); ++mip) {
            views[mip] = render::MeshDistanceFieldMipBytes{storage.mips[mip], bytes[mip].View()};
        }

        return Span<const render::MeshDistanceFieldMipBytes>(views, storage.mips.Size());
    }

    StaticMeshDistanceField field;
    Array<uint8> bytes[render::RenderMeshDistanceFieldMips];
    MeshDistanceFieldRenderStorage storage;
    Array<StreamedBulkRenderStreamSource::Part> parts;
    render::MemoryRenderStreamSource source;
    render::MeshDistanceFieldMipBytes views[render::RenderMeshDistanceFieldMips];
    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection section;
    render::RenderMeshDesc desc;
};

bool FieldMesh::BuildMip(FieldShape shape, uint32 mip, const uint32 (&cells)[3]) noexcept {
    const MeshDistanceFieldMipLayout layout =
        MeshDistanceFieldMipLayoutOf(field.bounds, cells[0], cells[1], cells[2]);
    StaticMeshDistanceFieldMip out;
    out.brickCountX = cells[0];
    out.brickCountY = cells[1];
    out.brickCountZ = cells[2];
    Array<uint8>& data = bytes[mip];
    const usize cellCount = static_cast<usize>(out.CellCount());
    if (!data.TryResize(cellCount * sizeof(uint32))) {
        return false;
    }

    constexpr uint32 Size = MeshDistanceFieldBrickSize;
    constexpr uint32 Unique = MeshDistanceFieldUniqueBrickSize;
    for (usize cell = 0; cell < cellCount; ++cell) {
        const uint32 cellX = static_cast<uint32>(cell % cells[0]);
        const uint32 cellY = static_cast<uint32>(cell / cells[0] % cells[1]);
        const uint32 cellZ = static_cast<uint32>(cell / cells[0] / cells[1]);
        uint8 brick[MeshDistanceFieldBrickBytes];
        bool used = false;
        for (uint32 index = 0; index < MeshDistanceFieldBrickBytes; ++index) {
            const Vec3d voxel(static_cast<double>(cellX * Unique + index % Size),
                              static_cast<double>(cellY * Unique + index / Size % Size),
                              static_cast<double>(cellZ * Unique + index / Size / Size));
            const Vec3d position = layout.volume.min + voxel * layout.voxelSize;
            const double distance = ShapeDistance(shape, position) * layout.meshToVolumeScale;
            const double encoded = math::Clamp(distance / layout.maxDistance * 0.5 + 0.5, 0.0, 1.0);
            brick[index] = static_cast<uint8>(encoded * 255.0 + 0.5);
            used = used || brick[index] != 255;
        }

        // 큰 메시는 자리를 채우려고 모든 칸을 쓴다.
        uint32 number = MeshDistanceFieldEmptyBrick;
        if (used || shape == FieldShape::Large) {
            number = out.brickCount++;
            if (!data.TryAppend(Span<const uint8>(brick, sizeof(brick)))) {
                return false;
            }
        }

        StoreLittleEndian<uint32>(data.Data() + cell * sizeof(uint32), number);
    }

    out.data.rawBytes = data.Size();
    return field.mips.TryPushBack(out).IsOk();
}

bool FieldMesh::Build(FieldShape shape) noexcept {
    // 큰 메시는 26³ = 17576칸이고 mip이 하나다.
    constexpr uint32 LargeCells = 26;
    const Vec3d half = shape == FieldShape::Box ? Vec3d(50.0, 30.0, 10.0) : Vec3d(40.0, 40.0, 40.0);
    field.bounds.min = -half;
    field.bounds.max = half;
    if (shape == FieldShape::Large) {
        if (!BuildMip(shape, 0, {LargeCells, LargeCells, LargeCells})) {
            return false;
        }
    } else {
        const bool box = shape == FieldShape::Box;
        const uint32 finest[3] = {box ? 7u : 5u, 5u, box ? 2u : 5u};
        for (uint32 mip = 0; mip < render::RenderMeshDistanceFieldMips; ++mip) {
            const auto halved = [mip](uint32 count) noexcept {
                return math::Max((count + (1u << mip) - 1) >> mip, 1u);
            };
            if (!BuildMip(shape, mip, {halved(finest[0]), halved(finest[1]), halved(finest[2])})) {
                return false;
            }
        }
    }

    if (!MakeMeshDistanceFieldRenderDesc(field, bytes[field.mips.Size() - 1].View(), storage,
                                         parts)) {
        return false;
    }

    Span<const uint8> streamed[render::RenderMeshDistanceFieldMips];
    for (usize mip = 0; mip < field.mips.Size(); ++mip) {
        streamed[mip] = bytes[mip].View();
    }

    if (!source.SetParts(Span<const Span<const uint8>>(streamed, field.mips.Size() - 1))) {
        return false;
    }

    storage.desc.source = &source;
    // 그리지 않는 메시다(정점 버퍼는 없는 handle이고 view에 들어오지 않는다).
    stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
    stream.stride = 12;
    section = render::RenderMeshSection{0, 36};
    desc.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
    desc.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
    desc.sections = Span<const render::RenderMeshSection>(&section, 1);
    desc.bounds.extent = half;
    desc.bounds.sphereRadius = half.Length();
    desc.distanceField = &storage.desc;
    return true;
}

uint32 NextRandom(uint32& state) noexcept {
    state = state * 1664525u + 1013904223u;
    return state >> 8u;
}

double RandomSigned(uint32& state) noexcept {
    return static_cast<double>(NextRandom(state) & 0xFFFFu) / 32767.5 - 1.0;
}

// 표본 하나의 기대값과 허용 오차다.
struct ExpectedSample {
    double object = 0.0;
    double mesh = 0.0;
    double coarsest = 0.0;
    Vec3d gradient;
    double objectTolerance = 0.0;
    double meshTolerance = 0.0;
    double coarseTolerance = 0.0;
    uint32 resident = 0;
    // mip을 고르는 경계에 가까워 GPU가 다른 mip을 읽을 수 있다.
    bool ambiguous = false;
};

// 보간 가중이 8 bit인 하드웨어의 오차다: 축마다 1/256 voxel만큼 다른 자리를 읽는다. 이웃 voxel의
// 값 차는 voxel 대각선을 넘지 않는다.
double FilterTolerance(const render::RenderMeshDistanceFieldMip& mip) noexcept {
    return static_cast<double>(mip.maxDistance) / static_cast<double>(MeshDistanceFieldBandVoxels) *
               (3.0 / 256.0) +
           1.0e-5;
}

struct SceneRun {
    explicit SceneRun(Allocator& allocator) noexcept : inputs(allocator), expected(allocator) {
    }

    render::RenderSceneId id;
    Array<ShaderFloat4> inputs;
    Array<ExpectedSample> expected;
    render::RenderHandle output;
};

// 장면의 CPU 표로 표본 자리와 기대값을 만든다.
bool MakeSamples(const render::RendererDistanceFields& fields,
                 Span<const UniquePtr<FieldMesh>> meshes, SceneRun& run) noexcept {
    const render::DistanceFieldScene* objects = fields.FindScene(run.id);
    run.inputs.Clear();
    run.expected.Clear();
    if (objects == nullptr || objects->ObjectCount() == 0 ||
        !run.inputs.TryReserve(usize{SamplesPerScene} * InputsPerSample) ||
        !run.expected.TryReserve(SamplesPerScene)) {
        return false;
    }

    uint32 state = 20261224u + frameNumber;
    for (uint32 index = 0; index < SamplesPerScene; ++index) {
        const uint32 object = index % objects->ObjectCount();
        const uint32 asset = objects->AssetOf(object);
        uint32 meshIndex = 0;
        while (meshIndex < MeshCount && fields.Streaming().AssetOf(meshIndex) != asset) {
            ++meshIndex;
        }

        if (meshIndex == MeshCount) {
            return false;
        }

        const Span<const ShaderFloat4> row =
            objects->Rows().Slice(usize{object} * render::DistanceFieldObjectFloat4Count,
                                  render::DistanceFieldObjectFloat4Count);
        const ShaderFloat4& extent = row[render::DistanceFieldObjectVolumeExtent];
        // 상자의 1.5배 안이다.
        const Vec3d volume(1.5 * RandomSigned(state) * extent.x,
                           1.5 * RandomSigned(state) * extent.y,
                           1.5 * RandomSigned(state) * extent.z);
        const ShaderFloat4& high = row[render::DistanceFieldObjectCenterHigh];
        double relative[3];
        for (uint32 axis = 0; axis < 3; ++axis) {
            const ShaderFloat4& column = row[render::DistanceFieldObjectVolumeToWorld + axis];
            relative[axis] =
                volume.x * column.x + volume.y * column.y + volume.z * column.z + column.w;
        }

        // GPU가 받는 float 그대로의 자리에서 견준다.
        const Vec3d center(high.x, high.y, high.z);
        const Vec3d position = center + Vec3d(relative[0], relative[1], relative[2]);
        shader::ShaderFloat3 worldHigh;
        shader::ShaderFloat3 worldLow;
        render::SplitDoubleFloat(position, worldHigh, worldLow);
        const Vec3d exact = Vec3d(worldHigh.x, worldHigh.y, worldHigh.z) +
                            Vec3d(worldLow.x, worldLow.y, worldLow.z);

        const Span<const render::MeshDistanceFieldMipBytes> mips = meshes[meshIndex]->Views();
        ExpectedSample sample;
        sample.resident = fields.Streaming().ResidentMips(asset);
        const Vec3d inBox = render::DistanceFieldVolumePosition(row, exact);
        const Vec3d clamped(math::Clamp(inBox.x, -double{extent.x}, double{extent.x}),
                            math::Clamp(inBox.y, -double{extent.y}, double{extent.y}),
                            math::Clamp(inBox.z, -double{extent.z}, double{extent.z}));
        const usize last = mips.Size() - 1;
        sample.object =
            render::DistanceToObjectSurface(row, mips, sample.resident, exact, SampleMaxDistance);
        if (sample.resident != 0) {
            sample.mesh = render::DistanceToMeshSurface(mips, sample.resident, clamped);
            sample.coarsest = render::SampleMeshDistanceField(mips[last], clamped);
            sample.gradient = render::MeshDistanceFieldGradient(mips[last], clamped);
            // 상자 공간으로 옮긴 자리의 float 오차를 더한다.
            constexpr double PositionTolerance = 2.0e-4;
            sample.coarseTolerance = FilterTolerance(mips[last].mip) + PositionTolerance;
            sample.meshTolerance = sample.coarseTolerance;
            sample.objectTolerance =
                sample.meshTolerance *
                (static_cast<double>(row[render::DistanceFieldObjectVolumeScale].x) +
                 row[render::DistanceFieldObjectVolumeScale].y +
                 row[render::DistanceFieldObjectVolumeScale].z);
            for (uint32 mip = 0; mip + 1 < sample.resident; ++mip) {
                const render::MeshDistanceFieldMipBytes& read = mips[last - mip];
                const double value = render::SampleMeshDistanceField(read, clamped);
                sample.ambiguous =
                    sample.ambiguous || math::Abs(math::Abs(value) - 0.25 * read.mip.maxDistance) <
                                            sample.coarseTolerance;
            }
        }

        (void)run.inputs.TryPushBack(
            ShaderFloat4{worldHigh.x, worldHigh.y, worldHigh.z, SampleMaxDistance});
        (void)run.inputs.TryPushBack(
            ShaderFloat4{worldLow.x, worldLow.y, worldLow.z, static_cast<float>(object)});
        (void)run.expected.TryPushBack(sample);
    }

    return true;
}

bool IsWithin(double expected, float actual, double tolerance) noexcept {
    // NaN도 틀린 값이다.
    return math::IsFinite(actual) && math::Abs(expected - static_cast<double>(actual)) <= tolerance;
}

void CompareSamples(const SceneRun& run, Span<const ShaderFloat4> results) noexcept {
    uint32 wrongMips = 0;
    uint32 wrongObjects = 0;
    uint32 wrongMeshes = 0;
    uint32 wrongCoarsest = 0;
    uint32 wrongGradients = 0;
    uint32 skipped = 0;
    double worstObject = 0.0;
    double worstMesh = 0.0;
    for (usize index = 0; index < run.expected.Size(); ++index) {
        const ExpectedSample& sample = run.expected[index];
        const ShaderFloat4& distances = results[index * ResultsPerSample];
        const ShaderFloat4& gradient = results[index * ResultsPerSample + 1];
        wrongMips += distances.w == static_cast<float>(sample.resident) ? 0u : 1u;
        wrongCoarsest += IsWithin(sample.coarsest, distances.z, sample.coarseTolerance) ? 0u : 1u;
        const double gradientTolerance = 2.0 * sample.coarseTolerance;
        const bool gradientSame = IsWithin(sample.gradient.x, gradient.x, gradientTolerance) &&
                                  IsWithin(sample.gradient.y, gradient.y, gradientTolerance) &&
                                  IsWithin(sample.gradient.z, gradient.z, gradientTolerance);
        wrongGradients += gradientSame ? 0u : 1u;
        if (sample.ambiguous) {
            ++skipped;
            continue;
        }

        worstObject =
            math::Max(worstObject, math::Abs(sample.object - static_cast<double>(distances.x)));
        worstMesh = math::Max(worstMesh, math::Abs(sample.mesh - static_cast<double>(distances.y)));
        wrongObjects += IsWithin(sample.object, distances.x, sample.objectTolerance) ? 0u : 1u;
        wrongMeshes += IsWithin(sample.mesh, distances.y, sample.meshTolerance) ? 0u : 1u;
    }

    if (wrongMips + wrongObjects + wrongMeshes + wrongCoarsest + wrongGradients != 0) {
        printf(
            "    wrong of %u samples: resident mips %u, object %u (worst %.5f cm), mesh %u (worst "
            "%.6f), coarsest %u, gradient %u, skipped %u\n",
            static_cast<uint32>(run.expected.Size()), wrongMips, wrongObjects, worstObject,
            wrongMeshes, worstMesh, wrongCoarsest, wrongGradients, skipped);
    }

    Check(wrongMips == 0, "the asset table holds the resident mip count");
    Check(wrongCoarsest == 0, "the coarsest mip equals the CPU samples");
    Check(wrongGradients == 0, "the gradient equals the CPU gradient");
    Check(wrongMeshes == 0, "the chosen mip equals the CPU samples");
    Check(wrongObjects == 0, "the object distance equals the CPU distance");
    Check(skipped * 4 < run.expected.Size(), "most samples are far from the mip thresholds");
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
bool AddSamplePass(render::RendererGpu& gpu, const render::DistanceFieldGpuFrame& frame,
                   SceneRun& run) noexcept {
    render::RenderGraph& graph = frame.graph;
    graphics::BufferDesc inputDesc;
    inputDesc.size = run.inputs.Size() * sizeof(ShaderFloat4);
    inputDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
    graphics::BufferDesc outputDesc;
    outputDesc.size = usize{SamplesPerScene} * ResultsPerSample * sizeof(ShaderFloat4);
    outputDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                       graphics::BufferUsage::Raw;
    auto input = graph.CreateBuffer(inputDesc, "DistanceFieldTestInputs");
    auto results = graph.CreateBuffer(outputDesc, "DistanceFieldTestResults");
    if (!input || !results ||
        !graph.UploadBuffer(input.Value(),
                            Span<const uint8>(reinterpret_cast<const uint8*>(run.inputs.Data()),
                                              run.inputs.Size() * sizeof(ShaderFloat4)))) {
        return false;
    }

    auto read = CreateRawView(graph, input.Value(), graphics::ViewAccess::Read);
    auto write = CreateRawView(graph, results.Value(), graphics::ViewAccess::ReadWrite);
    if (!read || !write ||
        !gpu.DistanceFields().RecordSample(frame, run.id, read.Value(), SamplesPerScene,
                                           write.Value())) {
        return false;
    }

    auto exported = graph.ExportBuffer(results.Value(), graphics::ResourceAccess::SrvCompute);
    run.output = exported ? exported.Value() : render::RenderHandle{};
    return exported.IsOk();
}

render::RenderInstanceAdd InstanceOf(uint32 index, uint32 mesh,
                                     const Mat4d& localToWorld) noexcept {
    render::RenderInstanceAdd add;
    add.id = render::RenderInstanceId{SlotHandle{index, 1}};
    add.desc.mesh = render::RenderMeshId{SlotHandle{mesh, 1}};
    add.desc.localToWorld = localToWorld;
    add.desc.actorWorldPosition = localToWorld.GetTranslation();
    // 거리장 장면에는 불투명 section이 있어야 들어간다(37.5b절 1).
    add.desc.sectionMaterials = SelfTestSectionMaterials;
    add.desc.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
    return add;
}

void RunFrames(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
               Span<const UniquePtr<FieldMesh>> meshes) noexcept {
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
    SelfTestMaterial material(allocator);
    Check(material.ready, "the self-test material is built");
    renderer.SetMaterialContext(&material.context);
    const render::RenderMaterialAdd materialAdd = material.Add();
    Check(gpu.Open(set, nullptr, shaders::Host().SharedConstantSlots()).IsOk(),
          "the renderer opens with the engine shader set");
    renderer.SetDistanceFieldCaps(gpu.DistanceFieldCapsFor(device));

    render::RendererSystemSettings settings;
    settings.distanceFields.keepScene = true;
    renderer.SetSystemSettings(settings);
    gpu.SetSystemSettings(settings);

    // 카메라는 물체를 등진다(원하는 mip은 거리만 본다).
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = Vec3d(3000.0, 0.0, 0.0);
    view.renderSize = IntVec2(64, 64);
    view.bufferSize = IntVec2(64, 64);
    view.outputSize = IntVec2(64, 64);
    view.post.antiAliasing = render::AntiAliasingMethod::None;

    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7);
    const Quatd other = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.8, -0.6), 2.1);
    const render::RenderInstanceAdd firstAdds[] = {
        InstanceOf(0, 0, Mat4d::Translation(Vec3d(0.0, 0.0, 0.0))),
        InstanceOf(1, 1, MakeRotation(turn) * Mat4d::Translation(Vec3d(200.0, 100.0, 0.0))),
        InstanceOf(2, 1,
                   Mat4d::Scale(Vec3d(2.0, 0.5, 3.0)) * MakeRotation(other) *
                       Mat4d::Translation(Vec3d(-500.0, 300.0, 50.0))),
        InstanceOf(3, 0,
                   Mat4d::Scale(Vec3d(-1.5, 1.5, 1.5)) * MakeRotation(turn) *
                       Mat4d::Translation(Vec3d(-1200000.0, 800000.0, 4000.0)))};
    const render::RenderInstanceAdd secondAdds[] = {
        InstanceOf(0, 1, MakeRotation(other) * Mat4d::Translation(Vec3d(0.0, -400.0, 0.0)))};
    const render::RenderInstanceAdd largeAdds[] = {
        InstanceOf(4, LargeMesh, MakeRotation(other) * Mat4d::Translation(Vec3d(0.0, 0.0, 600.0)))};
    render::RenderMeshAdd meshAdds[MeshCount];
    for (uint32 index = 0; index < MeshCount; ++index) {
        meshAdds[index].id = render::RenderMeshId{SlotHandle{index, 1}};
        meshAdds[index].desc = meshes[index]->desc;
    }

    SceneRun runs[SceneCount] = {SceneRun(allocator), SceneRun(allocator)};
    runs[0].id = render::RenderSceneId{2, 1, 0};
    runs[1].id = render::RenderSceneId{2, 2, 0};
    Array<render::RenderHandle> retired(allocator);
    Array<ShaderFloat4> results(allocator);
    bool ok = results.TryResize(usize{SamplesPerScene} * ResultsPerSample).IsOk();
    for (frameNumber = 1; ok && frameNumber <= FrameCount; ++frameNumber) {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frameNumber;
        render::RenderGraph graph(graphDesc);
        const render::DistanceFieldGpuFrame frame{device, handles, graph,      cache,
                                                  set,    retired, frameNumber};
        for (uint32 scene = 0; ok && scene < SceneCount; ++scene) {
            render::RendererFramePacket packet;
            packet.scene = runs[scene].id;
            packet.views = Span<const render::ViewDesc>(&view, 1);
            if (frameNumber == 1 && scene == 0) {
                packet.changes.materialAdds =
                    Span<const render::RenderMaterialAdd>(&materialAdd, 1);
                packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, LargeMesh);
                packet.changes.adds = firstAdds;
            } else if (frameNumber == 1) {
                packet.changes.adds = secondAdds;
            } else if (frameNumber == 2 && scene == 0) {
                packet.changes.meshAdds =
                    Span<const render::RenderMeshAdd>(meshAdds + LargeMesh, 1);
                packet.changes.adds = largeAdds;
            }

            Array<render::RendererSceneOutput> sceneOutputs(allocator);
            ok = renderer.ApplyFrame(packet, frameNumber).IsOk() &&
                 gpu.UploadScene(device, handles, packet.scene).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, packet.scene, sceneOutputs,
                                    retired)
                     .IsOk();
            Check(ok, "the scene is applied and its passes are recorded");
            ok = ok && MakeSamples(renderer.DistanceFields(), meshes, runs[scene]) &&
                 AddSamplePass(gpu, frame, runs[scene]);
            Check(ok, "the sample pass is recorded");
        }

        const auto executed =
            ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk() && device.WaitIdle().IsOk();
        for (SceneRun& run : runs) {
            auto buffer = handles.Buffer(run.output);
            const bool read = ok && buffer &&
                              device
                                  .ReadBuffer(buffer.Value(), 0,
                                              Span<uint8>(reinterpret_cast<uint8*>(results.Data()),
                                                          results.Size() * sizeof(ShaderFloat4)))
                                  .IsOk();
            Check(read, "the samples read back");
            if (read) {
                CompareSamples(run, results.View());
            }

            if (!run.output.IsNull()) {
                (void)retired.TryPushBack(run.output);
                run.output = render::RenderHandle{};
            }
        }

        // 프레임마다 mip 하나씩 올라온다.
        const render::MeshDistanceFieldStreaming& streaming = renderer.DistanceFields().Streaming();
        const uint32 expectedMips = math::Min(frameNumber, render::RenderMeshDistanceFieldMips);
        Check(streaming.ResidentMips(streaming.AssetOf(0)) == expectedMips &&
                  streaming.ResidentMips(streaming.AssetOf(1)) == expectedMips,
              "one more mip is resident every frame");
        Check(gpu.DistanceFields().AtlasDepth() == (frameNumber == 1 ? 1u : 2u),
              "the atlas grows for the large mesh");
    }

    // 끄면 다음 프레임에 자원을 놓는다.
    settings.distanceFields.enabled = false;
    renderer.SetSystemSettings(settings);
    gpu.SetSystemSettings(settings);
    if (ok) {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frameNumber;
        render::RenderGraph graph(graphDesc);
        render::RendererFramePacket packet;
        packet.scene = runs[0].id;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        Array<render::RendererSceneOutput> sceneOutputs(allocator);
        ok = renderer.ApplyFrame(packet, frameNumber).IsOk() &&
             gpu.UploadScene(device, handles, packet.scene).IsOk() &&
             gpu.AddScenePasses(device, handles, graph, cache, packet.scene, sceneOutputs, retired)
                 .IsOk() &&
             graph.Execute().IsOk();
        Check(ok, "a frame without distance fields renders");
        render::DistanceFieldBinding binding;
        Check(gpu.DistanceFields().Atlas().IsNull() &&
                  !gpu.DistanceFields().FindBinding(runs[0].id, binding),
              "disabled distance fields keep no GPU resources");
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the frames");
    Array<render::RenderHandle> removals(allocator);
    const auto retire = [&](render::RenderHandle handle) noexcept {
        auto begun = handles.BeginRetire(handle);
        if (begun) {
            render::ReleaseRetiredResource(device, handle, begun.Value());
            (void)removals.TryPushBack(handle);
        }
    };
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

uint32 RunDistanceFieldChecks(const char* name, graphics::Device& device,
                              Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    frameNumber = 0;
    if (!render::DistanceFieldCapsOf(device).supported) {
        printf(
            "  [NOT RUN] %s distance fields: the device cannot write and filter R8 3D textures\n",
            name);
        Check(device.Info().backend == graphics::Backend::OpenGL,
              "every backend but OpenGL supports distance fields");
        return failures;
    }

    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    UniquePtr<FieldMesh> meshes[MeshCount];
    constexpr FieldShape Shapes[MeshCount] = {FieldShape::Sphere, FieldShape::Box,
                                              FieldShape::Large};
    bool built = true;
    for (uint32 index = 0; built && index < MeshCount; ++index) {
        auto made = UniquePtr<FieldMesh>::TryMake(allocator, allocator);
        built = made.IsOk() && made.Value()->Build(Shapes[index]);
        if (built) {
            meshes[index] = Move(made.Value());
        }
    }

    Check(built, "the test distance fields are built");
    if (built) {
        RunFrames(device, allocator, *set, Span<const UniquePtr<FieldMesh>>(meshes, MeshCount));
        for (const UniquePtr<FieldMesh>& mesh : meshes) {
            Check(mesh->source.IsReleased(), "the renderer released every source");
        }
    }

    Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return failures;
}

} // namespace sandbox
