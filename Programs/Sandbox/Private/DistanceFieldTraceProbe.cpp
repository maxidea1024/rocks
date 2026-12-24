#include "DistanceFieldTraceProbe.h"

#include <Core/Math/MathUtility.h>
#include <Mesh/StaticMesh/MeshDistanceFieldLayout.h>
#include <Renderer/GlobalDistanceFieldTrace.h>
#include <Renderer/RenderView.h>
#include <Shared/DistanceFieldSceneLayout.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using shader::ShaderFloat4;

constexpr uint32 TraceRayCount = 2048;
constexpr usize TraceResultFloats = 2;
constexpr usize ObjectRayFloats = 3;
constexpr usize GlobalRayFloats = 4;
constexpr double ObjectRayRange = 5000.0;

double TraceRandomSigned(uint32& state) noexcept {
    state = state * 1664525u + 1013904223u;
    return static_cast<double>((state >> 8u) & 0xFFFFu) / 32767.5 - 1.0;
}

Vec3d TraceRandomVector(uint32& state) noexcept {
    const double x = TraceRandomSigned(state);
    const double y = TraceRandomSigned(state);
    const double z = TraceRandomSigned(state);
    return Vec3d(x, y, z);
}

// 0에 가까운 벡터는 +X로 본다.
Vec3d TraceDirection(const Vec3d& vector) noexcept {
    const double length = vector.Length();
    return length > 1.0e-3 ? vector * (1.0 / length) : Vec3d(1.0, 0.0, 0.0);
}

ShaderFloat4 TraceRow(const Vec3d& vector, double w) noexcept {
    return ShaderFloat4{static_cast<float>(vector.x), static_cast<float>(vector.y),
                        static_cast<float>(vector.z), static_cast<float>(w)};
}

// GPU가 받는 float 그대로의 값이다.
Vec3d TraceVector(const ShaderFloat4& row) noexcept {
    return Vec3d(row.x, row.y, row.z);
}

uint32 CountTraceFailure(bool condition, const char* label, const char* what) noexcept {
    if (condition) {
        return 0;
    }

    printf("  [FAIL] %s: %s\n", label, what);
    return 1;
}

} // namespace

DistanceFieldTraceProbe::DistanceFieldTraceProbe(Allocator& allocator) noexcept
    : inputs_(allocator), results_(allocator), expected_(allocator) {
}

template <typename Record>
bool DistanceFieldTraceProbe::AddPass(render::RenderGraph& graph, const Record& record) noexcept {
    graphics::BufferDesc inputDesc;
    inputDesc.size = inputs_.Size() * sizeof(ShaderFloat4);
    inputDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
    graphics::BufferDesc outputDesc;
    outputDesc.size = usize{TraceRayCount} * TraceResultFloats * sizeof(ShaderFloat4);
    outputDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                       graphics::BufferUsage::Raw;
    auto input = graph.CreateBuffer(inputDesc, "DistanceFieldTestRays");
    auto results = graph.CreateBuffer(outputDesc, "DistanceFieldTestHits");
    if (!input || !results ||
        !graph.UploadBuffer(input.Value(),
                            Span<const uint8>(reinterpret_cast<const uint8*>(inputs_.Data()),
                                              inputs_.Size() * sizeof(ShaderFloat4)))) {
        return false;
    }

    auto read = CreateRawView(graph, input.Value(), graphics::ViewAccess::Read);
    auto write = CreateRawView(graph, results.Value(), graphics::ViewAccess::ReadWrite);
    if (!read || !write || !record(read.Value(), write.Value())) {
        return false;
    }

    auto exported = graph.ExportBuffer(results.Value(), graphics::ResourceAccess::SrvCompute);
    output_ = exported ? exported.Value() : render::RenderHandle{};
    return exported.IsOk();
}

bool DistanceFieldTraceProbe::RecordObjects(render::DistanceFieldGpu& gpu,
                                            const render::SceneGpuFrame& frame,
                                            const render::RendererDistanceFields& fields,
                                            render::RenderSceneId scene,
                                            Span<const UniquePtr<FieldMesh>> meshes) noexcept {
    const render::DistanceFieldScene* objects = fields.FindScene(scene);
    inputs_.Clear();
    expected_.Clear();
    if (objects == nullptr || objects->ObjectCount() == 0 ||
        !inputs_.TryReserve(TraceRayCount * ObjectRayFloats) ||
        !expected_.TryReserve(TraceRayCount)) {
        return false;
    }

    for (uint32 index = 0; index < TraceRayCount; ++index) {
        const uint32 object = index % objects->ObjectCount();
        const uint32 asset = objects->AssetOf(object);
        usize meshIndex = 0;
        while (meshIndex < meshes.Size() &&
               fields.Streaming().AssetOf(static_cast<uint32>(meshIndex)) != asset) {
            ++meshIndex;
        }

        if (meshIndex == meshes.Size()) {
            return false;
        }

        const Span<const ShaderFloat4> row =
            objects->Rows().Slice(usize{object} * render::DistanceFieldObjectFloat4Count,
                                  render::DistanceFieldObjectFloat4Count);
        const auto toWorld = [&row](const Vec3d& unit) noexcept {
            const Vec3d volume = unit * TraceVector(row[render::DistanceFieldObjectVolumeExtent]);
            double relative[3];
            for (uint32 axis = 0; axis < 3; ++axis) {
                const ShaderFloat4& column = row[render::DistanceFieldObjectVolumeToWorld + axis];
                relative[axis] = Dot(volume, TraceVector(column)) + column.w;
            }

            return TraceVector(row[render::DistanceFieldObjectCenterHigh]) +
                   Vec3d(relative[0], relative[1], relative[2]);
        };
        // 상자 밖에서 상자 안의 한 점을 겨눈다. 여덟에 하나는 상자 안에서 시작한다.
        const Vec3d outside = TraceDirection(TraceRandomVector(random_)) * 2.5;
        const Vec3d start = toWorld(index % 8 == 7 ? TraceRandomVector(random_) * 0.9 : outside);
        const Vec3d target = toWorld(TraceRandomVector(random_) * 0.8);
        shader::ShaderFloat3 high;
        shader::ShaderFloat3 low;
        render::SplitDoubleFloat(start, high, low);
        const Vec3d exact = Vec3d(high.x, high.y, high.z) + Vec3d(low.x, low.y, low.z);
        const ShaderFloat4 direction = TraceRow(TraceDirection(target - exact), 0.0);
        (void)inputs_.TryPushBack(
            ShaderFloat4{high.x, high.y, high.z, static_cast<float>(ObjectRayRange)});
        (void)inputs_.TryPushBack(ShaderFloat4{low.x, low.y, low.z, static_cast<float>(object)});
        (void)inputs_.TryPushBack(direction);

        const Span<const render::MeshDistanceFieldMipBytes> mips = meshes[meshIndex]->Views();
        const uint32 resident = fields.Streaming().ResidentMips(asset);
        ExpectedHit expected;
        expected.hit = render::TraceDistanceFieldObject(row, mips, resident, exact,
                                                        TraceVector(direction), ObjectRayRange);
        expected.visibility = render::TraceDistanceFieldObjectShadow(
            row, mips, resident, exact, TraceVector(direction), ObjectRayRange);
        if (expected.hit.found) {
            expected.normal = render::DistanceFieldObjectHitNormal(
                row, mips, resident, exact + TraceVector(direction) * expected.hit.distance);
            // 읽은 mip의 voxel 반 개다. 멈추는 걸음이 하나 달라도 표면으로 되돌린 자리는 가깝다.
            const ShaderFloat4& scale = row[render::DistanceFieldObjectVolumeScale];
            const double widest = math::Max(static_cast<double>(scale.x),
                                            math::Max(double{scale.y}, double{scale.z}));
            expected.tolerance = 0.5 * mips[mips.Size() - resident].mip.maxDistance /
                                 static_cast<double>(MeshDistanceFieldBandVoxels) * widest;
        }

        (void)expected_.TryPushBack(expected);
    }

    return AddPass(frame.graph,
                   [&](render::GraphBufferView read, render::GraphBufferView write) noexcept {
                       return gpu.RecordTrace(frame, scene, read, TraceRayCount, write).IsOk();
                   });
}

bool DistanceFieldTraceProbe::RecordGlobal(
    render::GlobalDistanceFieldGpu& gpu, const render::SceneGpuFrame& frame,
    render::RenderSceneId scene, const render::ViewDesc& view,
    const render::GlobalDistanceFieldLayout& layout) noexcept {
    inputs_.Clear();
    camera_ = view.cameraLocation;
    if (layout.clipmapCount == 0 || !inputs_.TryReserve(TraceRayCount * GlobalRayFloats)) {
        return false;
    }

    for (uint32 index = 0; index < TraceRayCount; ++index) {
        // 마지막 clipmap의 밖에서도 시작한다. 대부분은 카메라 둘레를 겨눈다.
        const double extent = layout.Extent(index % layout.clipmapCount);
        const Vec3d start = TraceRandomVector(random_) * (extent * 1.2);
        const Vec3d target = TraceRandomVector(random_) * layout.Extent(0);
        const Vec3d direction = TraceDirection(target - start);
        // 시작 치우침, 두 넓힘, 걸음 배율, 흐린 투명을 돌아가며 켠다.
        const uint32 variant = index / layout.clipmapCount % 8;
        const double startBias = (variant & 1u) != 0 ? 2.0 : 0.0;
        const double endBias = (variant & 1u) != 0 ? 1.0 : 0.0;
        const bool byDistance = (variant & 2u) != 0;
        const bool dithered = variant == 7;
        const double stepScale = variant == 4 ? 0.7 : 1.0;
        const uint32 flags = (byDistance ? 1u : 0u) | (dithered ? 2u : 0u) | ((index % 8u) << 2u);
        (void)inputs_.TryPushBack(TraceRow(start, variant == 5 ? 25.0 : 0.0));
        (void)inputs_.TryPushBack(TraceRow(direction, extent * 3.0));
        (void)inputs_.TryPushBack(ShaderFloat4{static_cast<float>(stepScale), 1.0f,
                                               static_cast<float>(startBias),
                                               static_cast<float>(endBias)});
        (void)inputs_.TryPushBack(ShaderFloat4{static_cast<float>(index % 64) + 0.5f,
                                               static_cast<float>(index / 64) + 0.5f, 5.0f,
                                               static_cast<float>(flags)});
    }

    return AddPass(
        frame.graph, [&](render::GraphBufferView read, render::GraphBufferView write) noexcept {
            return gpu.RecordTrace(frame, scene, view.id, read, TraceRayCount, write).IsOk();
        });
}

bool DistanceFieldTraceProbe::Read(graphics::Device& device,
                                   const render::RenderHandleTable& handles,
                                   Array<render::RenderHandle>& retired) noexcept {
    auto buffer = handles.Buffer(output_);
    const usize count = usize{TraceRayCount} * TraceResultFloats;
    const bool read = buffer && results_.TryResize(count) &&
                      device
                          .ReadBuffer(buffer.Value(), 0,
                                      Span<uint8>(reinterpret_cast<uint8*>(results_.Data()),
                                                  count * sizeof(ShaderFloat4)))
                          .IsOk();
    if (!output_.IsNull()) {
        (void)retired.TryPushBack(output_);
        output_ = render::RenderHandle{};
    }

    return read;
}

uint32 DistanceFieldTraceProbe::CompareObjects(const char* label) const noexcept {
    uint32 hits = 0;
    uint32 wrongFound = 0;
    uint32 wrongDistances = 0;
    uint32 wrongNormals = 0;
    uint32 wrongShadows = 0;
    uint32 shadowed = 0;
    double worst = 0.0;
    for (usize index = 0; index < expected_.Size(); ++index) {
        const ExpectedHit& expected = expected_[index];
        const ShaderFloat4& hit = results_[index * TraceResultFloats];
        // 걸음 하나가 1/64이고, 자기 그림자 거리 안에서는 자리의 작은 차이가 크게 보인다.
        shadowed += expected.visibility < render::DistanceFieldShadowMinimum ? 1u : 0u;
        wrongShadows += math::Abs(expected.visibility - hit.w) <= 0.1 ? 0u : 1u;
        if ((hit.x != 0.0f) != expected.hit.found) {
            ++wrongFound;
            continue;
        }

        if (!expected.hit.found) {
            wrongDistances += hit.y == static_cast<float>(ObjectRayRange) ? 0u : 1u;
            continue;
        }

        ++hits;
        const double error = math::Abs(expected.hit.distance - static_cast<double>(hit.y));
        worst = math::Max(worst, error);
        // NaN도 틀린 값이다.
        wrongDistances += error <= expected.tolerance ? 0u : 1u;
        const Vec3d normal = TraceVector(results_[index * TraceResultFloats + 1]);
        wrongNormals += Dot(normal, expected.normal) >= 0.95 ? 0u : 1u;
    }

    // 스치는 광선과 모서리의 법선은 필터의 작은 차이로도 갈린다.
    const uint32 limit = TraceRayCount / 50;
    if (wrongFound + wrongDistances + wrongNormals + wrongShadows != 0) {
        printf("    %s: of %u object rays (%u hits, %u shadowed) found %u, distance %u (worst "
               "%.4f cm), normal %u, shadow %u differ\n",
               label, TraceRayCount, hits, shadowed, wrongFound, wrongDistances, worst,
               wrongNormals, wrongShadows);
    }

    return CountTraceFailure(hits * 4 > TraceRayCount, label, "many object rays hit") +
           CountTraceFailure(wrongFound <= limit, label, "object rays hit like the CPU trace") +
           CountTraceFailure(wrongDistances <= limit, label,
                             "object rays stop where the CPU trace stops") +
           CountTraceFailure(wrongNormals <= limit, label,
                             "the hit normals equal the CPU normals") +
           CountTraceFailure(shadowed * 4 > TraceRayCount, label, "many object rays are shadowed") +
           CountTraceFailure(wrongShadows <= limit, label, "the shadows equal the CPU shadows");
}

uint32 DistanceFieldTraceProbe::CompareGlobal(
    const char* label, const render::GlobalDistanceFieldData& data,
    const render::GlobalDistanceFieldSettings& settings) const noexcept {
    uint32 hits = 0;
    uint32 wrongFound = 0;
    uint32 wrongDistances = 0;
    uint32 wrongClipmaps = 0;
    uint32 wrongExpanded = 0;
    double worst = 0.0;
    for (uint32 index = 0; index < TraceRayCount; ++index) {
        const ShaderFloat4* input = inputs_.Data() + usize{index} * GlobalRayFloats;
        const uint32 flags = static_cast<uint32>(input[3].w);
        render::GlobalDistanceFieldRay ray;
        ray.start = camera_ + TraceVector(input[0]);
        ray.minDistance = input[0].w;
        ray.direction = TraceVector(input[1]);
        ray.maxDistance = input[1].w;
        ray.stepScale = input[2].x;
        ray.minStepScale = input[2].y;
        ray.startBias = input[2].z;
        ray.endBias = input[2].w;
        ray.noiseX = input[3].x;
        ray.noiseY = input[3].y;
        ray.initialSurfaceDistance = input[3].z;
        ray.expandsByRayDistance = (flags & 1u) == 0;
        ray.ditheredTransparency = (flags & 2u) != 0;
        ray.noiseFrame = flags >> 2u;
        const render::GlobalDistanceFieldHit expected =
            render::TraceGlobalDistanceField(data, settings, ray);
        const ShaderFloat4& hit = results_[usize{index} * TraceResultFloats];
        if ((hit.x != 0.0f) != expected.found) {
            ++wrongFound;
            continue;
        }

        if (!expected.found) {
            wrongDistances += hit.y == input[1].w ? 0u : 1u;
            continue;
        }

        ++hits;
        if (hit.z != static_cast<float>(expected.clipmap)) {
            ++wrongClipmaps;
            continue;
        }

        const double tolerance = 0.5 * data.layout.VoxelSize(expected.clipmap);
        const double error = math::Abs(expected.distance - static_cast<double>(hit.y));
        worst = math::Max(worst, error);
        wrongDistances += error <= tolerance ? 0u : 1u;
        const double expanded = results_[usize{index} * TraceResultFloats + 1].x;
        wrongExpanded += math::Abs(expected.expanded - expanded) <= 0.25 * tolerance ? 0u : 1u;
    }

    // 스치는 광선과 흐린 투명은 필터의 작은 차이로도 갈린다.
    const uint32 limit = TraceRayCount / 33;
    if (wrongFound + wrongDistances + wrongClipmaps + wrongExpanded != 0) {
        printf("    %s: of %u global rays (%u hits) found %u, distance %u (worst %.4f cm), clipmap "
               "%u, expansion %u differ\n",
               label, TraceRayCount, hits, wrongFound, wrongDistances, worst, wrongClipmaps,
               wrongExpanded);
    }

    return CountTraceFailure(wrongFound <= limit, label, "global rays hit like the CPU trace") +
           CountTraceFailure(wrongClipmaps <= limit, label,
                             "global rays stop in the clipmap of the CPU trace") +
           CountTraceFailure(wrongDistances <= limit, label,
                             "global rays stop where the CPU trace stops") +
           CountTraceFailure(wrongExpanded <= limit, label,
                             "the surface expansion equals the CPU trace");
}

} // namespace sandbox
