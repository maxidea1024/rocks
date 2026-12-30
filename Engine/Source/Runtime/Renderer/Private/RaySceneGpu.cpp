#include <Renderer/RaySceneGpu.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/AccelerationStructure.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RayGeometryCache.h>
#include <Renderer/RayOpacityEvaluator.h>
#include <Renderer/RaySceneInstances.h>
#include <Renderer/RayVertexDeformer.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RendererRayScenes.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RaySceneShaderParameters.h>
#include <RendererShaders/RaySceneShaderParameters.shaderparams.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <Shared/RaySceneLayout.h>

#include "EngineComputeDispatch.h"
#include "OwnedBuffer.h"
#include "PostPassHelpers.h"
#include "RendererMaterialDraw.h"

namespace rocks::render {

static_assert(RayInstanceBytes == sizeof(graphics::RayInstance));

namespace {

TraceScopeName RayTriangleBuildPassName("Renderer.RayTriangleBuild");
TraceScopeName RayTriangleGrowPassName("Renderer.RayTriangleGrow");
TraceScopeName RayGeometryBuildPassName("Renderer.RayGeometryBuild");
TraceScopeName RayInstanceFillPassName("Renderer.RayInstanceFill");
TraceScopeName RaySceneBuildPassName("Renderer.RaySceneBuild");
TraceScopeName RaySceneTraceSamplePassName("Renderer.RaySceneTraceSample");

constexpr char RayTrianglesLabel[] = "RayTriangles";
constexpr char RayGeometriesLabel[] = "RayGeometries";
constexpr char RayMeshVerticesLabel[] = "RayMeshVertices";
constexpr char RayMeshIndicesLabel[] = "RayMeshIndices";

// 처음 만드는 삼각형 테이블의 크기다(256 KB).
constexpr uint32 MinimumRayTriangles = 65536;
// scratch 버퍼의 크기를 이 배수로 올려 프레임 사이에 다시 쓴다.
constexpr uint64 RayScratchStep = 4ull * 1024 * 1024;

using TriangleBuildRecord =
    engine_compute::DispatchRecord<RayTriangleBuildParameters, RayTriangleBuildConstants>;

graphics::PipelineBindingNames TriangleBuildNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RayMeshVerticesName;
    names.bufferViews[1] = RayMeshIndicesName;
    names.writableBuffers[0] = RayTrianglesOutputName;
    return names;
}

graphics::PipelineBindingNames InstanceFillNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RayInstanceInputsName;
    names.bufferViews[1] = RayGpuSceneInstancesName;
    names.writableBuffers[0] = RayInstancesOutputName;
    return names;
}

graphics::PipelineBindingNames TraceSampleNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RaySceneName;
    names.bufferViews[1] = RayGeometriesName;
    names.bufferViews[2] = RayTrianglesName;
    names.bufferViews[3] = RaySceneTraceInputsName;
    names.writableBuffers[0] = RaySceneTraceResultsName;
    return names;
}

Result<GraphBufferView> CreateRawView(RenderGraph& graph, GraphBuffer buffer,
                                      graphics::ViewAccess access) noexcept {
    graphics::BufferViewDesc view;
    view.kind = graphics::BufferViewKind::Raw;
    view.access = access;
    return graph.CreateBufferView(buffer, view);
}

// 로그에 쓰는 표면의 종류와 번호다.
const char* SurfaceKindOf(const RayGeometry& geometry) noexcept {
    return geometry.terrain.IsTerrain() ? "terrain row" : "mesh";
}

uint32 SurfaceNumberOf(const RayGeometry& geometry) noexcept {
    return geometry.terrain.IsTerrain() ? geometry.row : geometry.mesh.slot.index;
}

constexpr uint64 RoundUp(uint64 value, uint64 step) noexcept {
    return (value + step - 1) / step * step;
}

// 이 장치의 삼각형 테이블이 담을 수 있는 삼각형 수다.
uint32 TriangleLimitOf(const graphics::Device& device) noexcept {
    const uint64 bytes = device.Caps().limits.storageBufferBytes;
    return static_cast<uint32>(math::Min(uint64{MaxRayTriangles}, bytes / RayTriangleBytes));
}

const RenderVertexStreamDesc* PositionStreamOf(const RenderMesh& mesh) noexcept {
    for (const RenderVertexStreamDesc& stream : mesh.streams) {
        if (stream.location == RenderMeshPositionLocation) {
            return &stream;
        }
    }

    return nullptr;
}

// index와 정점 자리가 이어지는 구획들을 하나로 묶은 구간이다. output은 앞 구획들의 삼각형 수다.
struct TriangleRun {
    uint32 firstIndex = 0;
    uint32 triangleCount = 0;
    uint32 output = 0;
    uint32 vertexOffset = 0;
    uint32 vertexStride = 0;
};

// visit(TriangleRun)를 구간마다 부른다. sections는 삼각형이 있는 구획마다의 BLAS 기술이다.
template <typename Visit>
void ForEachTriangleRun(const RenderMesh& mesh, Span<const graphics::RayTriangleGeometry> sections,
                        Visit&& visit) noexcept {
    TriangleRun run;
    uint32 output = 0;
    usize number = 0;
    for (const RenderMeshSection& section : mesh.sections) {
        if (section.indexCount == 0) {
            continue;
        }

        const uint32 triangles = section.indexCount / 3;
        const graphics::RayTriangleGeometry& geometry = sections[number++];
        const uint32 vertexOffset = static_cast<uint32>(geometry.vertexOffset);
        if (run.triangleCount != 0 &&
            run.firstIndex + run.triangleCount * 3 == section.firstIndex &&
            run.vertexOffset == vertexOffset) {
            run.triangleCount += triangles;
        } else {
            if (run.triangleCount != 0) {
                visit(run);
            }

            run = TriangleRun{section.firstIndex, triangles, output, vertexOffset,
                              geometry.vertexStride};
        }

        output += triangles;
    }

    if (run.triangleCount != 0) {
        visit(run);
    }
}

// 빌드한 칸과 그때의 serial이다. 움직이는 표면이면 그래프의 정점 버퍼도 있다.
struct BuiltSlot {
    uint32 slot = 0;
    uint64 serial = 0;
    GraphBuffer deformed;
    Span<graphics::RayTriangleGeometry> sections;
};

constexpr graphics::AccelerationStructureBuildFlags SharedBuildFlags =
    graphics::AccelerationStructureBuildFlags::PreferFastTrace;
// 프레임마다 고치므로 빌드 속도를 앞세운다(RYD26).
constexpr graphics::AccelerationStructureBuildFlags DeformedBuildFlags =
    graphics::AccelerationStructureBuildFlags::PreferFastBuild |
    graphics::AccelerationStructureBuildFlags::AllowUpdate;

} // namespace

// 메시 하나를 이번 프레임에 빌드할 수 있는가다.
enum class RaySceneGpu::BuildReadiness : uint8 {
    Ready,
    // 버퍼가 아직 올라오지 않았다.
    Waiting,
    Unusable
};

// 이번 그래프에 넣을 BLAS 빌드 하나다.
struct RaySceneGpu::Build {
    // RayGeometryCache의 칸이다.
    uint32 slot = 0;
    const RenderMesh* mesh = nullptr;
    // 그래프 arena의 것이다.
    Span<graphics::RayTriangleGeometry> sections;
    graphics::AccelerationStructureBuildFlags flags = SharedBuildFlags;
    // 이미 있는 BLAS를 고친다.
    bool update = false;
    // vertices가 이번 그래프가 쓰는 움직이는 정점이다.
    bool deformed = false;
    // 앞면이 시계 방향이라 면 법선을 뒤집는다(RayGeometry::mirrored).
    bool mirrored = false;
    graphics::BufferViewHandle destination;
    uint64 scratchBytes = 0;
    uint32 block = 0;
    GraphBuffer vertices;
    GraphBuffer indices;
};

// 이번 프레임에 정점을 쓰는 움직이는 표면들이다. 앞의 updateCount개는 갱신, 나머지는 처음 빌드다.
struct RaySceneGpu::DeformPlan {
    explicit DeformPlan(Allocator& allocator) noexcept : jobs(allocator), slots(allocator) {
    }

    const RayVertexDeformJob* Find(uint32 slot) const noexcept {
        for (usize index = updateCount; index < slots.Size(); ++index) {
            if (slots[index] == slot) {
                return &jobs[index];
            }
        }

        return nullptr;
    }

    Array<RayVertexDeformJob> jobs;
    Array<uint32> slots;
    usize updateCount = 0;
};

Result<void> OpenRaySceneShaders(Allocator& allocator, ShaderSet& shaders,
                                 RaySceneShaders& out) noexcept {
    auto triangleBuild = post_pass::OpenPass(
        allocator, shaders, RayTriangleBuildComputeType, 0,
        shader::ShaderParameterLayoutOf<RayTriangleBuildParameters>(), TriangleBuildNames());
    if (!triangleBuild) {
        return Result<void>::Failure(triangleBuild.Error());
    }

    if (!shaders.EntryFeaturesSupported(triangleBuild.Value().entry)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto instanceFill = post_pass::OpenPass(
        allocator, shaders, RayInstanceFillComputeType, 0,
        shader::ShaderParameterLayoutOf<RayInstanceFillParameters>(), InstanceFillNames());
    if (!instanceFill) {
        return Result<void>::Failure(instanceFill.Error());
    }

    auto traceSample = post_pass::OpenPass(
        allocator, shaders, RaySceneTraceSampleComputeType, 0,
        shader::ShaderParameterLayoutOf<RaySceneTraceSampleParameters>(), TraceSampleNames());
    if (!traceSample) {
        return Result<void>::Failure(traceSample.Error());
    }

    out.triangleBuild = Move(triangleBuild.Value());
    out.instanceFill = Move(instanceFill.Value());
    out.traceSample = Move(traceSample.Value());
    return Result<void>::Success();
}

RaySceneGpu::RaySceneGpu(Allocator& allocator) noexcept
    : allocator_(&allocator), storage_(allocator), geometries_(allocator), tables_(allocator),
      bindings_(allocator) {
}

void RaySceneGpu::SetShaders(RaySceneShaders&& shaders) noexcept {
    shaders_ = Move(shaders);
}

Result<void> RaySceneGpu::Prepare(const SceneGpuFrame& frame, RendererRayScenes& rayScenes,
                                  RenderSceneId scene, const RenderMeshTable& meshes,
                                  GraphBufferView gpuSceneInstances, RayVertexDeformer* deformer,
                                  RayOpacityEvaluator* evaluator,
                                  Array<ImportedBuffer>& imported) noexcept {
    if (!rayScenes.IsActive() || !IsOpen()) {
        if (preparedFrame_ != NumericLimits<uint64>::Max()) {
            Release(frame.device, frame.retired);
        }

        return Result<void>::Success();
    }

    RayGeometryCache& cache = rayScenes.Geometries();
    RayOpacityCache& opacity = rayScenes.Opacity();
    if (frame.number != preparedFrame_) {
        BeginFrame(frame, cache, opacity);
    }

    if (auto synced = SyncGeometries(frame, cache); !synced) {
        return synced;
    }

    RaySceneInstances* instances = rayScenes.FindScene(scene);
    if (instances == nullptr) {
        return Result<void>::Success();
    }

    // 실패로 끝난 프레임은 이어서 그리게 하지 않는다. 풀리지 않는 실패면 끝없이 그린다.
    hasGeometriesLeft_ = false;
    instances->SetUnfinished(false);
    if (instances->Views().IsEmpty()) {
        return Result<void>::Success();
    }

    fastBuild_ = rayScenes.Settings().fastBuild;
    if (auto grown = GrowTriangles(frame, cache.TriangleCapacity(), opacity); !grown) {
        return grown;
    }

    if (auto built = BuildGeometries(frame, cache, meshes, deformer, imported); !built) {
        // 빌드했다고 적은 메시 가운데 pass를 넣지 못한 것이 있을 수 있다.
        incomplete_ = true;
        return built;
    }

    // 이번 그래프가 다 구한 테이블은 이번 프레임의 광선부터 본다.
    if (auto evaluated = EvaluateOpacity(frame, opacity, meshes, evaluator, imported); !evaluated) {
        return evaluated;
    }

    instances->SetUnfinished(
        hasGeometriesLeft_ ||
        (evaluator != nullptr && opacity.HasUnfinishedTables(TriangleLimitOf(frame.device))));
    if (auto applied = instances->ApplyOpacity(opacity); !applied) {
        return applied;
    }

    SceneTable* table = FindTable(scene);
    if (table == nullptr) {
        if (auto pushed = tables_.TryPushBack(SceneTable{scene, SceneTableBuffer{}}); !pushed) {
            return pushed;
        }

        table = &tables_.Last();
    }

    SceneTableContents contents;
    contents.bytes = engine_compute::BytesOf(instances->Records());
    contents.dirty = instances->DirtyRecords();
    contents.strideBytes = sizeof(shader::ShaderUint4);
    contents.format = graphics::PixelFormat::RGBA32Uint;
    contents.name = RayGeometriesLabel;
    table->serial += contents.dirty.IsEmpty() ? 0u : 1u;
    if (auto updated = table->geometries.Update(frame, *allocator_, contents); !updated) {
        return updated;
    }

    instances->MarkUploaded();
    auto geometries = table->geometries.Import(frame, contents);
    auto triangles = CreateRawView(frame.graph, trianglesInGraph_, graphics::ViewAccess::Read);
    if (!geometries || !triangles) {
        return Result<void>::Failure(!geometries ? geometries.Error() : triangles.Error());
    }

    for (const RaySceneViewInstances& view : instances->Views()) {
        ViewBinding entry{scene, view.view, {}};
        entry.binding.geometries = geometries.Value();
        entry.binding.triangles = triangles.Value();
        entry.binding.origin = view.origin;
        entry.binding.contents = HashCombine(table->serial, view.opacityContents);
        entry.binding.translucents = view.translucents;
        entry.binding.waters = view.waters;
        entry.binding.subsurfaces = view.subsurfaces;
        if (auto added = AddView(frame, cache, *instances, view, gpuSceneInstances, entry.binding);
            !added) {
            return added;
        }

        if (auto pushed = bindings_.TryPushBack(entry); !pushed) {
            return pushed;
        }

        stats_.instances += entry.binding.instanceCount;
        stats_.culledInstances += view.culled;
    }

    stats_.storageBytes = storage_.Bytes();
    stats_.builtGeometries = cache.BuiltCount();
    stats_.builtTriangles = cache.BuiltTriangles();
    stats_.updatedGeometries = cache.UpdatedCount();
    stats_.updatedTriangles = cache.UpdatedTriangles();
    stats_.opacityTables = opacity.TableCount();
    stats_.waitingOpacityTables = opacity.WaitingCount();
    stats_.opacityBytes = opacity.Bytes();
    return Result<void>::Success();
}

void RaySceneGpu::BeginFrame(const SceneGpuFrame& frame, RayGeometryCache& cache,
                             RayOpacityCache& opacity) noexcept {
    preparedFrame_ = frame.number;
    bindings_.Clear();
    stats_ = RaySceneStats{};
    trianglesInGraph_ = GraphBuffer{};
    trianglesGrown_ = false;
    const bool executed = platform::AtomicLoad(&executedBuilds_) == declaredBuilds_;
    if (executed && platform::AtomicLoad(&failedBuilds_) != 0) {
        for (uint32 slot = 0; slot < geometries_.Size(); ++slot) {
            Geometry& geometry = geometries_[slot];
            if (geometry.serial == 0 ||
                platform::AtomicLoad(&geometry.rejectedSerial) != geometry.serial) {
                continue;
            }

            if (slot < cache.SlotCount() && cache.Slot(slot).serial == geometry.serial) {
                Log::Error(LogRenderer,
                           "The device refused to build the ray tracing geometry of {Kind} "
                           "{Index}; rays do not see it",
                           SurfaceKindOf(cache.Slot(slot)), SurfaceNumberOf(cache.Slot(slot)));
                cache.MarkUnusable(slot);
            }

            ReleaseGeometry(frame.device, geometry);
        }
    }

    if (platform::AtomicLoad(&failedDeforms_) != 0) {
        // 쓰지 못한 정점으로 빌드한 BLAS는 고쳐 쓸 수 없다. 움직이는 표면만 다시 빌드한다.
        for (uint32 slot = 0; slot < geometries_.Size() && slot < cache.SlotCount(); ++slot) {
            if (cache.Slot(slot).deformed && geometries_[slot].serial != 0) {
                ReleaseGeometry(frame.device, geometries_[slot]);
                cache.MarkLost(slot);
            }
        }
    }

    if (platform::AtomicLoad(&completedOpacity_) != declaredOpacity_) {
        opacity.ResetBuilds();
    }

    const bool trianglesLost = !triangles_.IsNull() && !frame.handles.Buffer(triangles_);
    if (!executed || incomplete_ || trianglesLost) {
        Log::Warning(LogRenderer,
                     "The last frame did not finish building the ray scene; it is built again");
        Release(frame.device, frame.retired);
        preparedFrame_ = frame.number;
        cache.ResetBuilds();
    }

    declaredBuilds_ = 0;
    declaredOpacity_ = 0;
    incomplete_ = false;
    platform::AtomicStore(&executedBuilds_, 0u);
    platform::AtomicStore(&failedBuilds_, 0u);
    platform::AtomicStore(&failedDeforms_, 0u);
    platform::AtomicStore(&completedOpacity_, 0u);
}

void RaySceneGpu::ReleaseGeometry(graphics::Device& device, Geometry& geometry) noexcept {
    if (!geometry.view.IsNull()) {
        device.Retire(geometry.view);
    }

    storage_.Free(geometry.storage);
    geometry = Geometry{};
}

// 캐시가 놓은 칸의 BLAS를 놓는다. 캐시가 빌드했다고 아는 BLAS가 없으면(셰이더를 갈아 끼우면서
// 놓았다) 모두 다시 빌드한다.
Result<void> RaySceneGpu::SyncGeometries(const SceneGpuFrame& frame,
                                         RayGeometryCache& cache) noexcept {
    if (geometries_.Size() < cache.SlotCount()) {
        if (auto sized = geometries_.TryResize(cache.SlotCount()); !sized) {
            return sized;
        }
    }

    bool lost = false;
    stats_.geometries = 0;
    for (uint32 slot = 0; slot < cache.SlotCount(); ++slot) {
        Geometry& geometry = geometries_[slot];
        const RayGeometry& wanted = cache.Slot(slot);
        if (geometry.serial != 0 && geometry.serial != wanted.serial) {
            ReleaseGeometry(frame.device, geometry);
        }

        lost = lost || (wanted.state == RayGeometryState::Built && geometry.serial == 0);
        stats_.geometries += geometry.serial != 0 ? 1u : 0u;
    }

    if (lost) {
        for (Geometry& geometry : geometries_) {
            ReleaseGeometry(frame.device, geometry);
        }

        stats_.geometries = 0;
        cache.ResetBuilds();
    }

    storage_.ReleaseEmptyBlocks(frame.retired);
    return Result<void>::Success();
}

Result<void> RaySceneGpu::GrowTriangles(const SceneGpuFrame& frame, uint32 count,
                                        RayOpacityCache& opacity) noexcept {
    if (trianglesInGraph_.IsNull() && !triangles_.IsNull()) {
        auto imported = frame.graph.ImportBuffer(triangles_, RayTrianglesLabel);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        trianglesInGraph_ = imported.Value();
    }

    // 한 프레임에 한 번만 늘린다. 모자란 메시는 다음 프레임에 빌드한다.
    if (!trianglesInGraph_.IsNull() && (count <= triangleCapacity_ || trianglesGrown_)) {
        return Result<void>::Success();
    }

    const uint32 limit = TriangleLimitOf(frame.device);
    if (count > limit && !trianglesFullReported_) {
        trianglesFullReported_ = true;
        Log::Error(LogRenderer,
                   "The device holds at most {Limit} ray scene triangles; meshes beyond that are "
                   "not traced (reported once)",
                   limit);
    }

    uint32 capacity = math::Max(triangleCapacity_, MinimumRayTriangles);
    while (capacity < math::Min(count, limit)) {
        capacity *= 2;
    }

    capacity = math::Min(capacity, limit);
    if (!trianglesInGraph_.IsNull() && capacity == triangleCapacity_) {
        return Result<void>::Success();
    }

    graphics::BufferDesc desc;
    desc.size = uint64{capacity} * RayTriangleBytes;
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                 graphics::BufferUsage::Raw;
    auto created = frame.graph.CreateBuffer(desc, RayTrianglesLabel);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    const GraphBuffer target = created.Value();
    const GraphBuffer source = trianglesInGraph_;
    if (source.IsNull()) {
        // 앞서 구한 불투명도는 이 버퍼에 없다.
        opacity.ResetBuilds();
        // 삼각형이 하나도 없어도 읽는 pass가 묶을 수 있게 내용을 준다.
        const uint8 empty[16] = {};
        if (auto uploaded = frame.graph.UploadBuffer(target, empty); !uploaded) {
            return uploaded;
        }
    } else {
        const uint64 bytes = uint64{triangleCapacity_} * RayTriangleBytes;
        GraphPassAccesses accesses(frame.graph);
        accesses.Buffer(source, graphics::ResourceAccess::CopySource)
            .Buffer(target, graphics::ResourceAccess::CopyDestination);
        uint32* const failed = &failedBuilds_;
        auto copied = frame.graph.AddPass(
            RayTriangleGrowPassName, GraphPassKind::Copy, GraphPassFlags::None, accesses,
            [source, target, bytes, failed](GraphPassContext& pass) noexcept {
                auto result = pass.Commands().CopyBuffer(pass.Buffer(target), 0,
                                                         pass.Buffer(source), 0, bytes);
                if (!result) {
                    Log::Error(LogRenderer,
                               "The ray scene triangle table could not grow ({Error}); hit "
                               "normals and the holes of masked surfaces may be wrong",
                               ErrorCodeName(result.Error()));
                    platform::AtomicFetchAdd(failed, 1u);
                }
            });
        if (!copied) {
            return Result<void>::Failure(copied.Error());
        }
    }

    auto exported = frame.graph.ExportBuffer(target, graphics::ResourceAccess::SrvCompute);
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    HandBackResource(triangles_, frame.retired, RayTrianglesLabel);
    triangles_ = exported.Value();
    triangleCapacity_ = capacity;
    trianglesInGraph_ = target;
    trianglesGrown_ = true;
    return Result<void>::Success();
}

// 이번 프레임의 몫만큼 마스크의 불투명도 테이블을 쓴다(8.2.3절).
Result<void> RaySceneGpu::EvaluateOpacity(const SceneGpuFrame& frame, RayOpacityCache& opacity,
                                          const RenderMeshTable& meshes,
                                          RayOpacityEvaluator* evaluator,
                                          Array<ImportedBuffer>& imported) noexcept {
    if (evaluator == nullptr) {
        return Result<void>::Success();
    }

    // pass를 넣지 못하면 받아들인 구간을 구했다고 볼 수 없다.
    const auto fail = [&opacity](ErrorCode error) noexcept {
        opacity.ResetBuilds();
        return Result<void>::Failure(error);
    };
    opacity.RefreshTextures([&](RenderMaterialId material) noexcept {
        return evaluator->OpacityTextures(frame, material);
    });
    bool any = false;
    RayOpacityJob job;
    while (opacity.NextJob(triangleCapacity_, job)) {
        const bool terrain = job.terrain.IsTerrain();
        const RenderMesh* const mesh = terrain ? nullptr : meshes.Find(job.key.mesh);
        if (mesh == nullptr && !terrain) {
            continue;
        }

        auto planned = evaluator->PlanOpacity(frame, job, mesh, imported);
        if (!planned) {
            return fail(planned.Error());
        }

        if (planned.Value() == RayOpacityPlan::Planned) {
            opacity.Accept(job);
            any = true;
        } else {
            opacity.Decline(job, planned.Value() == RayOpacityPlan::Impossible);
        }
    }

    if (!any) {
        return Result<void>::Success();
    }

    auto output = CreateRawView(frame.graph, trianglesInGraph_, graphics::ViewAccess::ReadWrite);
    if (!output) {
        return fail(output.Error());
    }

    if (auto added = evaluator->AddOpacityPass(frame, output.Value(), completedOpacity_); !added) {
        return fail(added.Error());
    }

    ++declaredOpacity_;
    return Result<void>::Success();
}

// 정점을 쓸 움직이는 표면을 고르고 pass를 넣는다. 처음 빌드하는 것은 이번 프레임의 상한 안에서만
// 고른다. 준비되지 않은 것은 세지 않으므로 뒤의 것을 막지 않는다.
Result<void> RaySceneGpu::PlanDeforms(const SceneGpuFrame& frame, const RayGeometryCache& cache,
                                      const RenderMeshTable& meshes, RayVertexDeformer* deformer,
                                      Array<ImportedBuffer>& imported, DeformPlan& plan) noexcept {
    if (deformer == nullptr) {
        return Result<void>::Success();
    }

    const auto add = [&](uint32 slot) noexcept -> Result<bool> {
        const RayGeometry& geometry = cache.Slot(slot);
        RayVertexDeformJob job;
        job.row = geometry.row;
        job.gpuRow = geometry.gpuRow;
        job.meshId = geometry.mesh;
        job.worldOffset = geometry.worldOffset;
        job.terrain = geometry.terrain;
        job.mesh = meshes.Find(geometry.mesh);
        if (job.mesh == nullptr && !job.terrain.IsTerrain()) {
            return Result<bool>::Success(false);
        }

        auto offsets = frame.graph.Arena().TryNewArray<uint32>(geometry.sectionCount);
        if (!offsets) {
            return Result<bool>::Failure(offsets.Error());
        }

        job.sectionOffsets = offsets.Value();
        auto planned = deformer->PlanDeform(frame, job, imported);
        if (!planned || !planned.Value()) {
            return planned;
        }

        if (!plan.slots.TryPushBack(slot) || !plan.jobs.TryPushBack(job)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        return planned;
    };
    for (const uint32 slot : cache.Updates()) {
        auto added = add(slot);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        stats_.waitingGeometries += added.Value() ? 0u : 1u;
    }

    plan.updateCount = plan.jobs.Size();
    uint32 plannedCount = 0;
    uint32 plannedTriangles = 0;
    for (const uint32 slot : cache.Pending()) {
        const RayGeometry& geometry = cache.Slot(slot);
        if (!geometry.deformed) {
            continue;
        }

        if (!cache.CanBuild(slot, plannedCount, plannedTriangles)) {
            hasGeometriesLeft_ = true;
            break;
        }

        auto added = add(slot);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (added.Value()) {
            ++plannedCount;
            plannedTriangles += geometry.triangleCount;
        }
    }

    if (plan.jobs.IsEmpty()) {
        return Result<void>::Success();
    }

    return deformer->AddDeformPass(
        frame, Span<RayVertexDeformJob>(plan.jobs.Data(), plan.jobs.Size()), failedDeforms_);
}

// 이미 있는 움직이는 표면의 갱신을 준비한다. 정점을 쓰지 못한 것은 이번 프레임의 장면에 없다.
Result<void> RaySceneGpu::PrepareUpdates(const SceneGpuFrame& frame, RayGeometryCache& cache,
                                         const DeformPlan& plan, Array<ImportedBuffer>& imported,
                                         Array<Build>& builds) noexcept {
    for (usize index = 0; index < plan.updateCount; ++index) {
        const RayVertexDeformJob& job = plan.jobs[index];
        const uint32 slot = plan.slots[index];
        const Geometry& geometry = geometries_[slot];
        Build build;
        build.slot = slot;
        auto readiness = FillSections(frame, cache.Slot(slot), *job.mesh, &job, imported, build);
        if (!readiness) {
            return Result<void>::Failure(readiness.Error());
        }

        if (readiness.Value() != BuildReadiness::Ready) {
            ++stats_.waitingGeometries;
            hasGeometriesLeft_ = hasGeometriesLeft_ || readiness.Value() == BuildReadiness::Waiting;
            continue;
        }

        build.update = true;
        build.destination = geometry.view;
        build.scratchBytes = geometry.updateScratchBytes;
        build.block = geometry.storage.block;
        (void)builds.TryPushBack(build);
        cache.MarkUpdated(slot);
    }

    return Result<void>::Success();
}

Result<void> RaySceneGpu::BuildGeometries(const SceneGpuFrame& frame, RayGeometryCache& cache,
                                          const RenderMeshTable& meshes,
                                          RayVertexDeformer* deformer,
                                          Array<ImportedBuffer>& imported) noexcept {
    const Span<const uint32> pending = cache.Pending();
    Array<Build> builds(*allocator_);
    if (auto reserved = builds.TryEnsureCapacity(pending.Size() + cache.Updates().Size());
        !reserved) {
        return reserved;
    }

    DeformPlan plan(*allocator_);
    if (auto planned = PlanDeforms(frame, cache, meshes, deformer, imported, plan); !planned) {
        return planned;
    }

    if (auto prepared = PrepareUpdates(frame, cache, plan, imported, builds); !prepared) {
        return prepared;
    }

    for (usize index = 0; index < pending.Size(); ++index) {
        const uint32 slot = pending[index];
        const RayGeometry& geometry = cache.Slot(slot);
        const RenderMesh* mesh = meshes.Find(geometry.mesh);
        if (geometry.state != RayGeometryState::Pending ||
            (mesh == nullptr && !geometry.terrain.IsTerrain())) {
            continue;
        }

        if (!cache.CanBuild(slot)) {
            hasGeometriesLeft_ = true;
            stats_.waitingGeometries += static_cast<uint32>(pending.Size() - index);
            break;
        }

        const uint32 end = geometry.firstTriangle + geometry.triangleCount;
        if (end > TriangleLimitOf(frame.device)) {
            cache.MarkUnusable(slot);
            continue;
        }

        if (end > triangleCapacity_) {
            // 테이블은 다음 프레임에 늘어난다.
            hasGeometriesLeft_ = true;
            ++stats_.waitingGeometries;
            continue;
        }

        const RayVertexDeformJob* deform = nullptr;
        if (geometry.deformed) {
            deform = plan.Find(slot);
            if (deform == nullptr) {
                ++stats_.waitingGeometries;
                continue;
            }

            mesh = deform->mesh;
        }

        Build build;
        build.slot = slot;
        auto readiness = PrepareBuild(frame, geometry, *mesh, deform, imported, build);
        if (!readiness) {
            // 메모리가 모자란 것이 보통이다. 이미 준비한 것까지만 빌드하고 다음 프레임에 다시 해
            // 본다.
            if (!buildFailureReported_) {
                buildFailureReported_ = true;
                Log::Error(LogRenderer,
                           "Ray tracing geometry could not be created ({Error}); {Count} meshes "
                           "wait",
                           ErrorCodeName(readiness.Error()), pending.Size() - index);
            }

            stats_.waitingGeometries += static_cast<uint32>(pending.Size() - index);
            break;
        }

        if (readiness.Value() == BuildReadiness::Unusable) {
            Log::Warning(LogRenderer,
                         "The {Kind} {Index} has vertex or index data that ray tracing cannot "
                         "read; rays do not see it",
                         SurfaceKindOf(geometry), SurfaceNumberOf(geometry));
            cache.MarkUnusable(slot);
            continue;
        }

        if (readiness.Value() == BuildReadiness::Waiting) {
            hasGeometriesLeft_ = true;
            ++stats_.waitingGeometries;
            continue;
        }

        buildFailureReported_ = false;
        (void)builds.TryPushBack(build);
        cache.MarkBuilt(slot);
        ++stats_.geometries;
    }

    if (builds.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto added = AddTrianglePass(frame, cache, builds.View()); !added) {
        return added;
    }

    usize first = 0;
    uint64 scratchBytes = 0;
    for (usize index = 0; index < builds.Size(); ++index) {
        if (index != first && scratchBytes + builds[index].scratchBytes > RayBuildScratchBytes) {
            if (auto added = AddBuildPass(frame, builds.View().Slice(first, index - first));
                !added) {
                return added;
            }

            first = index;
            scratchBytes = 0;
        }

        scratchBytes += builds[index].scratchBytes;
    }

    return AddBuildPass(frame, builds.View().Slice(first, builds.Size() - first));
}

// 메시의 버퍼를 확인하고 삼각형이 있는 구획마다 BLAS 기술을 채운다. 움직이는 표면의 정점은 이번
// 그래프가 쓰는 것이고, 그 장치 버퍼는 실행할 때 넣는다.
Result<RaySceneGpu::BuildReadiness>
RaySceneGpu::FillSections(const SceneGpuFrame& frame, const RayGeometry& geometry,
                          const RenderMesh& mesh, const RayVertexDeformJob* deform,
                          Array<ImportedBuffer>& imported, Build& out) noexcept {
    using Out = Result<BuildReadiness>;
    const RenderVertexStreamDesc* positions = PositionStreamOf(mesh);
    const uint64 indexBytes = graphics::IndexFormatSize(mesh.indices.format);
    const bool readable = positions != nullptr &&
                          positions->format == graphics::VertexFormat::Float3 &&
                          positions->offset <= NumericLimits<uint32>::Max();
    if ((deform == nullptr && !readable) || mesh.vertexCount == 0 ||
        mesh.indices.offset > NumericLimits<uint32>::Max()) {
        return Out::Success(BuildReadiness::Unusable);
    }

    // 움직이는 표면은 실행할 때까지 index 버퍼로 자리를 채운다(크기를 물을 때 빈 handle은 오류다).
    const RenderHandle indexHandle{mesh.indices.buffer.slot};
    const RenderHandle vertexHandle =
        deform == nullptr ? RenderHandle{positions->buffer.slot} : indexHandle;
    for (const RenderHandle handle : {vertexHandle, indexHandle}) {
        auto state = frame.handles.State(handle);
        if (!state || state.Value() == RenderResourceState::Failed ||
            state.Value() == RenderResourceState::Retired) {
            return Out::Success(BuildReadiness::Unusable);
        }

        if (state.Value() == RenderResourceState::Pending) {
            return Out::Success(BuildReadiness::Waiting);
        }
    }

    auto vertices = frame.handles.Buffer(vertexHandle);
    auto indices = frame.handles.Buffer(indexHandle);
    if (!vertices || !indices) {
        return Out::Failure(!vertices ? vertices.Error() : indices.Error());
    }

    auto sections =
        frame.graph.Arena().TryNewArray<graphics::RayTriangleGeometry>(geometry.sectionCount);
    if (!sections) {
        return Out::Failure(sections.Error());
    }

    uint32 written = 0;
    for (const RenderMeshSection& section : mesh.sections) {
        if (section.indexCount == 0) {
            continue;
        }

        graphics::RayTriangleGeometry& triangles = sections.Value()[written];
        triangles.vertices = vertices.Value();
        triangles.vertexOffset =
            deform == nullptr ? positions->offset : deform->sectionOffsets[written];
        triangles.vertexStride = deform == nullptr ? positions->stride : RayDeformPositionBytes;
        triangles.vertexCount = mesh.vertexCount;
        triangles.indices = indices.Value();
        triangles.indexOffset = mesh.indices.offset + section.firstIndex * indexBytes;
        triangles.indexFormat = mesh.indices.format;
        triangles.triangleCount = section.indexCount / 3;
        ++written;
    }

    auto vertexBuffer = deform == nullptr ? ImportBufferOnce(frame.graph, imported, vertexHandle,
                                                             RayMeshVerticesLabel)
                                          : Result<GraphBuffer>::Success(deform->vertices);
    auto indexBuffer = ImportBufferOnce(frame.graph, imported, indexHandle, RayMeshIndicesLabel);
    if (!vertexBuffer || !indexBuffer) {
        return Out::Failure(!vertexBuffer ? vertexBuffer.Error() : indexBuffer.Error());
    }

    out.mesh = &mesh;
    out.sections = Span<graphics::RayTriangleGeometry>(sections.Value().Data(), written);
    out.vertices = vertexBuffer.Value();
    out.indices = indexBuffer.Value();
    out.deformed = deform != nullptr;
    out.mirrored = geometry.mirrored;
    out.flags = deform != nullptr ? DeformedBuildFlags : SharedBuildFlags;
    return Out::Success(BuildReadiness::Ready);
}

// 저장소와 view를 준비한다. Ready면 geometries_의 칸도 채웠다.
Result<RaySceneGpu::BuildReadiness>
RaySceneGpu::PrepareBuild(const SceneGpuFrame& frame, const RayGeometry& geometry,
                          const RenderMesh& mesh, const RayVertexDeformJob* deform,
                          Array<ImportedBuffer>& imported, Build& out) noexcept {
    using Out = Result<BuildReadiness>;
    auto filled = FillSections(frame, geometry, mesh, deform, imported, out);
    if (!filled || filled.Value() != BuildReadiness::Ready) {
        return filled;
    }

    // 크기는 정점 수와 형식만 본다.
    const Span<const graphics::RayTriangleGeometry> sections(out.sections.Data(),
                                                             out.sections.Size());
    auto sizes = frame.device.QueryBottomLevelSizes(sections, out.flags);
    if (!sizes) {
        return Out::Success(BuildReadiness::Unusable);
    }

    auto range = storage_.Allocate(frame, sizes.Value().storageBytes);
    if (!range) {
        return Out::Failure(range.Error());
    }

    auto storage = frame.handles.Buffer(storage_.BlockHandle(range.Value().block));
    graphics::BufferViewDesc viewDesc;
    viewDesc.kind = graphics::BufferViewKind::AccelerationStructure;
    viewDesc.offset = RayGeometryStorage::OffsetOf(range.Value());
    viewDesc.elementCount = sizes.Value().storageBytes;
    viewDesc.level = graphics::AccelerationStructureLevel::Bottom;
    auto view = storage ? frame.device.CreateBufferView(storage.Value(), viewDesc)
                        : Result<graphics::BufferViewHandle>::Failure(storage.Error());
    if (!view) {
        storage_.Free(range.Value());
        return Out::Failure(view.Error());
    }

    auto address = frame.device.GetAccelerationStructureAddress(view.Value());
    if (!address) {
        frame.device.Retire(view.Value());
        storage_.Free(range.Value());
        return Out::Failure(address.Error());
    }

    Geometry& slot = geometries_[out.slot];
    slot.serial = geometry.serial;
    slot.storage = range.Value();
    slot.view = view.Value();
    slot.address = address.Value();
    slot.updateScratchBytes = sizes.Value().updateScratchBytes;
    out.destination = view.Value();
    out.scratchBytes = sizes.Value().buildScratchBytes;
    out.block = range.Value().block;

    return Out::Success(BuildReadiness::Ready);
}

// 빌드하는 메시들의 면 법선을 삼각형 테이블에 쓴다. pass 하나에서 구간마다 dispatch한다.
Result<void> RaySceneGpu::AddTrianglePass(const SceneGpuFrame& frame, const RayGeometryCache& cache,
                                          Span<const Build> builds) noexcept {
    usize runCount = 0;
    for (const Build& build : builds) {
        ForEachTriangleRun(*build.mesh, build.sections,
                           [&runCount](const TriangleRun&) noexcept { ++runCount; });
    }

    RenderGraph& graph = frame.graph;
    auto records = graph.Arena().TryNewArray<TriangleBuildRecord>(runCount);
    auto output = CreateRawView(graph, trianglesInGraph_, graphics::ViewAccess::ReadWrite);
    if (!records || !output) {
        return Result<void>::Failure(!records ? records.Error() : output.Error());
    }

    GraphPassAccesses accesses(graph);
    usize written = 0;
    for (const Build& build : builds) {
        auto vertices = CreateRawView(graph, build.vertices, graphics::ViewAccess::Read);
        auto indices = CreateRawView(graph, build.indices, graphics::ViewAccess::Read);
        auto* parameters = graph.AllocateParameters<RayTriangleBuildParameters>();
        if (!vertices || !indices || parameters == nullptr) {
            return Result<void>::Failure(!vertices  ? vertices.Error()
                                         : !indices ? indices.Error()
                                                    : ErrorCode::OutOfMemory);
        }

        parameters->rayMeshVertices.view = vertices.Value();
        parameters->rayMeshIndices.view = indices.Value();
        parameters->rayTrianglesOutput.view = output.Value();
        const uint32 firstTriangle = cache.Slot(build.slot).firstTriangle;
        const uint32 indexBytes =
            static_cast<uint32>(graphics::IndexFormatSize(build.mesh->indices.format));
        Result<void> prepared = Result<void>::Success();
        ForEachTriangleRun(*build.mesh, build.sections, [&](const TriangleRun& run) noexcept {
            if (!prepared) {
                return;
            }

            RayTriangleBuildConstants constants{};
            constants.triangleRange = shader::ShaderUint4{
                firstTriangle + run.output, run.triangleCount,
                static_cast<uint32>(build.mesh->indices.offset) + run.firstIndex * indexBytes,
                indexBytes};
            constants.vertexRange = shader::ShaderUint4{run.vertexOffset, run.vertexStride,
                                                        build.mirrored ? 1u : 0u, 0u};
            auto record = engine_compute::PrepareDispatch(
                graph, frame.cache, frame.shaders, shaders_.triangleBuild.entry,
                *shaders_.triangleBuild.map, TriangleBuildNames(), parameters, constants,
                WrapGroupCount(GroupsFor(run.triangleCount, RayTriangleGroupSize)),
                engine_compute::IndirectGroups{}, accesses);
            if (!record) {
                prepared = Result<void>::Failure(record.Error());
                return;
            }

            records.Value()[written++] = record.Value();
        });
        if (!prepared) {
            return prepared;
        }
    }

    const Span<const TriangleBuildRecord> dispatches(records.Value().Data(), written);
    auto added =
        graph.AddPass(RayTriangleBuildPassName, GraphPassKind::Compute, GraphPassFlags::None,
                      accesses, [dispatches](GraphPassContext& pass) noexcept {
                          pass.Commands().SetPipeline(dispatches[0].pipeline);
                          for (const TriangleBuildRecord& record : dispatches) {
                              engine_compute::ExecuteDispatch(pass, record, true);
                          }
                      });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

// BLAS 여럿을 명령 하나로 빌드한다. 장치가 거절하면 하나씩 빌드해 거절당한 메시를 가려낸다.
Result<void> RaySceneGpu::AddBuildPass(const SceneGpuFrame& frame,
                                       Span<const Build> builds) noexcept {
    RenderGraph& graph = frame.graph;
    auto commands = graph.Arena().TryNewArray<graphics::BottomLevelBuild>(builds.Size());
    auto slots = graph.Arena().TryNewArray<BuiltSlot>(builds.Size());
    if (!commands || !slots) {
        return Result<void>::Failure(!commands ? commands.Error() : slots.Error());
    }

    GraphPassAccesses accesses(graph);
    uint64 scratchBytes = 0;
    for (usize index = 0; index < builds.Size(); ++index) {
        const Build& build = builds[index];
        auto storage = storage_.Import(frame, build.block);
        if (!storage) {
            return Result<void>::Failure(storage.Error());
        }

        graphics::BottomLevelBuild& command = commands.Value()[index];
        command.destination = build.destination;
        command.geometry =
            Span<const graphics::RayTriangleGeometry>(build.sections.Data(), build.sections.Size());
        command.flags = build.flags;
        command.update = build.update;
        command.scratchOffset = scratchBytes;
        slots.Value()[index] =
            BuiltSlot{build.slot, geometries_[build.slot].serial,
                      build.deformed ? build.vertices : GraphBuffer{}, build.sections};
        scratchBytes += build.scratchBytes;
        accesses.Buffer(build.vertices, graphics::ResourceAccess::SrvCompute)
            .Buffer(build.indices, graphics::ResourceAccess::SrvCompute)
            .Buffer(storage.Value(), graphics::ResourceAccess::AccelerationStructureWrite);
    }

    // 갱신에 scratch가 필요 없다고 답하는 장치가 있다(D3D12 WARP는 0). 갱신만 있는 묶음도 장치에
    // 빈 버퍼를 넘기지 않는다.
    graphics::BufferDesc desc;
    desc.size = RoundUp(scratchBytes == 0 ? 1 : scratchBytes, RayScratchStep);
    desc.usage = graphics::BufferUsage::ShaderWrite | graphics::BufferUsage::Raw;
    auto scratch = graph.CreateBuffer(desc, "RayBuildScratch");
    if (!scratch) {
        return Result<void>::Failure(scratch.Error());
    }

    accesses.Buffer(scratch.Value(), graphics::ResourceAccess::UavCompute);
    // TLAS pass가 결과를 보므로 기록 순서를 지킨다.
    auto added = graph.AddPass(
        RayGeometryBuildPassName, GraphPassKind::Compute, GraphPassFlags::NeverParallel, accesses,
        [this, list = commands.Value(), slotList = slots.Value(),
         buffer = scratch.Value()](GraphPassContext& pass) noexcept {
            for (graphics::BottomLevelBuild& command : list) {
                command.scratch = pass.Buffer(buffer);
            }

            for (const BuiltSlot& built : slotList) {
                if (built.deformed.IsNull()) {
                    continue;
                }

                const graphics::BufferHandle vertices = pass.Buffer(built.deformed);
                for (graphics::RayTriangleGeometry& section : built.sections) {
                    section.vertices = vertices;
                }
            }

            const Span<const graphics::BottomLevelBuild> all(list.Data(), list.Size());
            if (!pass.Commands().BuildBottomLevels(all)) {
                for (usize index = 0; index < all.Size(); ++index) {
                    if (!pass.Commands().BuildBottomLevels(all.Slice(index, 1))) {
                        platform::AtomicStore(&geometries_[slotList[index].slot].rejectedSerial,
                                              slotList[index].serial);
                        platform::AtomicFetchAdd(&failedBuilds_, 1u);
                    }
                }
            }

            platform::AtomicFetchAdd(&executedBuilds_, 1u);
        });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    ++declaredBuilds_;
    return Result<void>::Success();
}

// view의 RayInstance를 채우고 TLAS를 빌드한다.
Result<void> RaySceneGpu::AddView(const SceneGpuFrame& frame, const RayGeometryCache& cache,
                                  const RaySceneInstances& instances,
                                  const RaySceneViewInstances& view,
                                  GraphBufferView gpuSceneInstances,
                                  RaySceneBinding& out) noexcept {
    RenderGraph& graph = frame.graph;
    const Span<const RayInstanceCandidate> candidates =
        instances.Candidates().Slice(view.candidates.first, view.candidates.count);
    Array<shader::ShaderUint4> inputs(*allocator_);
    if (auto reserved = inputs.TryEnsureCapacity(math::Max(candidates.Size(), usize{4}));
        !reserved) {
        return reserved;
    }

    GraphPassAccesses buildAccesses(graph);
    for (const RayInstanceCandidate& candidate : candidates) {
        const Geometry& geometry = geometries_[candidate.geometry];
        if (!cache.IsCurrent(candidate.geometry) ||
            geometry.serial != cache.Slot(candidate.geometry).serial) {
            continue;
        }

        (void)inputs.TryPushBack(shader::ShaderUint4{
            candidate.idAndMask, candidate.hitGroupOffsetAndFlags,
            static_cast<uint32>(geometry.address), static_cast<uint32>(geometry.address >> 32)});
        const uint64 identity =
            uint64{candidate.idAndMask} << 32 | candidate.hitGroupOffsetAndFlags;
        out.contents = HashCombine(HashCombine(out.contents, identity), geometry.address);
    }

    const uint32 count = static_cast<uint32>(inputs.Size());
    // 수가 조금 바뀌어도 풀의 같은 버퍼를 다시 쓴다.
    const uint32 capacity =
        static_cast<uint32>(RoundUp(math::Max(count, 1u), RaySceneInstanceStep));
    graphics::BufferDesc instanceDesc;
    instanceDesc.size = uint64{capacity} * RayInstanceBytes;
    instanceDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                         graphics::BufferUsage::Raw;
    auto filled = graph.CreateBuffer(instanceDesc, "RayInstances");
    if (!filled) {
        return Result<void>::Failure(filled.Error());
    }

    if (count == 0) {
        // 빈 TLAS도 버퍼를 받는다.
        const uint8 empty[RayInstanceBytes] = {};
        if (auto uploaded = graph.UploadBuffer(filled.Value(), empty); !uploaded) {
            return uploaded;
        }
    } else {
        graphics::BufferDesc inputDesc;
        inputDesc.size = uint64{capacity} * sizeof(shader::ShaderUint4);
        inputDesc.usage = graphics::BufferUsage::ShaderRead;
        auto input = graph.CreateBuffer(inputDesc, "RayInstanceInputs");
        auto* parameters = graph.AllocateParameters<RayInstanceFillParameters>();
        if (!input || parameters == nullptr) {
            return Result<void>::Failure(!input ? input.Error() : ErrorCode::OutOfMemory);
        }

        const Span<const shader::ShaderUint4> values = inputs.View();
        if (auto uploaded = graph.UploadBuffer(input.Value(), engine_compute::BytesOf(values));
            !uploaded) {
            return uploaded;
        }

        graphics::BufferViewDesc typed;
        typed.format = graphics::PixelFormat::RGBA32Uint;
        auto inputView = graph.CreateBufferView(input.Value(), typed);
        auto outputView = CreateRawView(graph, filled.Value(), graphics::ViewAccess::ReadWrite);
        if (!inputView || !outputView) {
            return Result<void>::Failure(!inputView ? inputView.Error() : outputView.Error());
        }

        parameters->rayInstanceInputs.view = inputView.Value();
        parameters->gpuSceneInstances.view = gpuSceneInstances;
        parameters->rayInstancesOutput.view = outputView.Value();
        shader::ShaderFloat3 high{};
        shader::ShaderFloat3 low{};
        SplitDoubleFloat(view.origin, high, low);
        RayInstanceFillConstants constants{};
        constants.instanceControl = shader::ShaderUint4{count, 0u, 0u, 0u};
        constants.originHigh = shader::ShaderFloat4{high.x, high.y, high.z, 0.0f};
        constants.originLow = shader::ShaderFloat4{low.x, low.y, low.z, 0.0f};
        if (auto added = engine_compute::AddDispatch(
                graph, frame.cache, frame.shaders, shaders_.instanceFill.entry,
                *shaders_.instanceFill.map, InstanceFillNames(), parameters, constants,
                GraphTextureView{}, WrapGroupCount(GroupsFor(count, RayInstanceGroupSize)),
                RayInstanceFillPassName);
            !added) {
            return added;
        }

        // 추적하는 pass는 TLAS만 선언하므로 BLAS의 빌드는 여기서 기다린다.
        for (uint32 block = 0; block < storage_.BlockCount(); ++block) {
            if (!storage_.IsLive(block)) {
                continue;
            }

            auto storage = storage_.Import(frame, block);
            if (!storage) {
                return Result<void>::Failure(storage.Error());
            }

            buildAccesses.Buffer(storage.Value(),
                                 graphics::ResourceAccess::AccelerationStructureRead);
        }
    }

    graphics::TopLevelBuild build;
    build.instanceCount = count;
    build.flags = fastBuild_ ? graphics::AccelerationStructureBuildFlags::PreferFastBuild
                             : graphics::AccelerationStructureBuildFlags::PreferFastTrace;
    auto sizes = frame.device.QueryTopLevelSizes(capacity, build.flags);
    if (!sizes) {
        return Result<void>::Failure(sizes.Error());
    }

    graphics::BufferDesc storageDesc;
    storageDesc.size = sizes.Value().storageBytes;
    storageDesc.usage = graphics::BufferUsage::AccelerationStructure;
    graphics::BufferDesc scratchDesc;
    scratchDesc.size = sizes.Value().buildScratchBytes;
    scratchDesc.usage = graphics::BufferUsage::ShaderWrite | graphics::BufferUsage::Raw;
    auto topLevel = graph.CreateBuffer(storageDesc, "RayScene");
    auto scratch = graph.CreateBuffer(scratchDesc, "RaySceneScratch");
    if (!topLevel || !scratch) {
        return Result<void>::Failure(!topLevel ? topLevel.Error() : scratch.Error());
    }

    graphics::BufferViewDesc sceneView;
    sceneView.kind = graphics::BufferViewKind::AccelerationStructure;
    sceneView.elementCount = storageDesc.size;
    sceneView.level = graphics::AccelerationStructureLevel::Top;
    auto created = graph.CreateBufferView(topLevel.Value(), sceneView);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    buildAccesses.Buffer(filled.Value(), graphics::ResourceAccess::SrvCompute)
        .Buffer(scratch.Value(), graphics::ResourceAccess::UavCompute)
        .BufferView(created.Value(), graphics::ResourceAccess::AccelerationStructureWrite);
    // 이번 그래프의 BLAS 빌드가 거절당했거나 정점을 쓰지 못했으면 그 BLAS를 쓰지 않도록 빈 장면을
    // 만든다.
    const GraphPassFlags flags =
        declaredBuilds_ != 0 ? GraphPassFlags::NeverParallel : GraphPassFlags::None;
    auto added = graph.AddPass(
        RaySceneBuildPassName, GraphPassKind::Compute, flags, buildAccesses,
        [build, destination = created.Value(), source = filled.Value(), workspace = scratch.Value(),
         failed = &failedBuilds_, undeformed = &failedDeforms_](GraphPassContext& pass) noexcept {
            graphics::TopLevelBuild command = build;
            command.destination = pass.View(destination);
            command.instances = pass.Buffer(source);
            command.scratch = pass.Buffer(workspace);
            if (platform::AtomicLoad(failed) != 0 || platform::AtomicLoad(undeformed) != 0) {
                command.instanceCount = 0;
            }

            if (auto built = pass.Commands().BuildTopLevel(command); !built) {
                Log::Error(LogRenderer, "The ray scene could not be built: {Error}",
                           ErrorCodeName(built.Error()));
            }
        });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    out.scene = created.Value();
    out.instanceCount = count;
    return Result<void>::Success();
}

const RaySceneBinding* RaySceneGpu::FindBinding(RenderSceneId scene, ViewId view) const noexcept {
    for (const ViewBinding& entry : bindings_) {
        if (entry.scene == scene && entry.view == view) {
            return &entry.binding;
        }
    }

    return nullptr;
}

Result<GraphBuffer> RaySceneGpu::AddTraceSamplePass(const SceneGpuFrame& frame,
                                                    const RaySceneBinding& binding,
                                                    Span<const uint8> inputs,
                                                    uint32 rayCount) noexcept {
    using Out = Result<GraphBuffer>;
    constexpr uint64 RayBytes = 48;
    if (!IsOpen() || rayCount == 0 || inputs.Size() != rayCount * RayBytes) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto uploaded = engine_compute::UploadRawBuffer(frame.graph, inputs, "RaySceneTraceInputs");
    graphics::BufferDesc desc;
    desc.size = rayCount * RayBytes;
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                 graphics::BufferUsage::Raw;
    auto results = frame.graph.CreateBuffer(desc, "RaySceneTraceResults");
    if (!uploaded || !results) {
        return Out::Failure(!uploaded ? uploaded.Error() : results.Error());
    }

    auto output = CreateRawView(frame.graph, results.Value(), graphics::ViewAccess::ReadWrite);
    auto* parameters = frame.graph.AllocateParameters<RaySceneTraceSampleParameters>();
    if (!output || parameters == nullptr) {
        return Out::Failure(!output ? output.Error() : ErrorCode::OutOfMemory);
    }

    parameters->rayScene.view = binding.scene;
    parameters->rayGeometries.view = binding.geometries;
    parameters->rayTriangles.view = binding.triangles;
    parameters->raySceneTraceInputs.view = uploaded.Value();
    parameters->raySceneTraceResults.view = output.Value();
    RaySceneTraceSampleConstants constants{};
    constants.sampleControl = shader::ShaderUint4{rayCount, 0u, 0u, 0u};
    if (auto added = engine_compute::AddDispatch(
            frame.graph, frame.cache, frame.shaders, shaders_.traceSample.entry,
            *shaders_.traceSample.map, TraceSampleNames(), parameters, constants,
            GraphTextureView{}, WrapGroupCount(GroupsFor(rayCount, 64)),
            RaySceneTraceSamplePassName);
        !added) {
        return Out::Failure(added.Error());
    }

    return results;
}

RaySceneGpu::SceneTable* RaySceneGpu::FindTable(RenderSceneId scene) noexcept {
    for (SceneTable& table : tables_) {
        if (table.scene == scene) {
            return &table;
        }
    }

    return nullptr;
}

void RaySceneGpu::RemoveScene(RenderSceneId scene, Array<RenderHandle>& retired) noexcept {
    for (usize index = 0; index < tables_.Size(); ++index) {
        if (tables_[index].scene == scene) {
            tables_[index].geometries.Release(retired, RayGeometriesLabel);
            (void)tables_.TryRemoveAt(index);
            return;
        }
    }
}

void RaySceneGpu::Release(graphics::Device& device, Array<RenderHandle>& retired) noexcept {
    for (Geometry& geometry : geometries_) {
        ReleaseGeometry(device, geometry);
    }

    storage_.Release(retired);
    for (SceneTable& table : tables_) {
        table.geometries.Release(retired, RayGeometriesLabel);
    }

    tables_.Clear();
    bindings_.Clear();
    HandBackResource(triangles_, retired, RayTrianglesLabel);
    triangleCapacity_ = 0;
    trianglesInGraph_ = GraphBuffer{};
    trianglesGrown_ = false;
    preparedFrame_ = NumericLimits<uint64>::Max();
    declaredBuilds_ = 0;
    declaredOpacity_ = 0;
    incomplete_ = false;
    platform::AtomicStore(&executedBuilds_, 0u);
    platform::AtomicStore(&failedBuilds_, 0u);
    platform::AtomicStore(&failedDeforms_, 0u);
    platform::AtomicStore(&completedOpacity_, 0u);
    stats_ = RaySceneStats{};
}

} // namespace rocks::render
