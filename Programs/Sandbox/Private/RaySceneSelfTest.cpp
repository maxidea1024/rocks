#include "RaySceneSelfTest.h"

#include "CookedBenchShaders.h"
#include "DistanceFieldTestMesh.h"
#include "RaySceneReference.h"
#include "SandboxShaders.h"
#include "SelfTestMaterial.h"
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderBufferUpload.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RayGeometryCache.h>
#include <Renderer/RaySceneGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererRayScenes.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/SceneGpuFrame.h>
#include <Shared/RaySceneLayout.h>
#include <Task/WorkerScheduler.h>
#include <stdio.h>
#include <string.h>

namespace sandbox {

namespace {

using namespace rocks;

constexpr uint32 RayTestRays = 8192;
constexpr uint32 RayTestInputWords = 12;
constexpr uint32 RayTestResultWords = 12;
// HLSL RAY_FLAG_CULL_BACK_FACING_TRIANGLES다.
constexpr uint32 RayFlagCullBackFaces = 0x10;

enum : uint32 {
    RayBoxMesh = 0,
    RaySphereMesh = 1,
    RayPlaneMesh = 2,
    RayTestMeshCount = 3
};

// 머티리얼 번호다.
enum : uint32 {
    RayOpaque = 0,
    RayMasked = 1,
    RayTwoSided = 2,
    RayTranslucent = 3,
    RayTestMaterialCount = 4
};

constexpr uint32 RayTestMaxInstances = 12;

// 장면은 world 원점에서 먼 곳에 놓는다. 광선이 카메라에 상대적이 아니면 float로는 틀린다.
constexpr Vec3d RayTestCenter(812345.0, -654321.0, 4321.0);

uint32 RayMaterialFlags(uint32 material) noexcept {
    switch (material) {
    case RayMasked:
        return render::RayGeometryMasked | render::RayGeometryCastShadow;
    case RayTwoSided:
        return render::RayGeometryTwoSided | render::RayGeometryCastShadow;
    case RayTranslucent:
        return render::RayGeometryTranslucent | render::RayGeometryCastShadow;
    default:
        return render::RayGeometryCastShadow;
    }
}

render::RenderMaterialId RayMaterialId(uint32 material) noexcept {
    return render::RenderMaterialId{SlotHandle{material, 1}};
}

double NextRayRandom(uint32& state) noexcept {
    state = state * 1664525u + 1013904223u;
    return static_cast<double>(state >> 8u) / 16777216.0;
}

Vec3d RandomRayOffset(uint32& state, double extent) noexcept {
    const double x = NextRayRandom(state) * 2.0 - 1.0;
    const double y = NextRayRandom(state) * 2.0 - 1.0;
    const double z = NextRayRandom(state) * 2.0 - 1.0;
    return Vec3d(x, y, z) * extent;
}

// 메시의 GPU 버퍼다. 위치 앞의 빈 byte와 넓은 간격으로 offset과 stride를 함께 본다.
struct RayTestMeshBuffers {
    static constexpr uint32 VertexOffset = 32;
    static constexpr uint32 VertexStride = 20;
    static constexpr uint32 IndexOffset = 16;

    render::RenderHandle vertices;
    render::RenderHandle indices;
    render::RenderVertexStreamDesc stream;
    render::RenderMeshDesc desc;
};

Result<render::RenderHandle> MakeRayTestBuffer(graphics::Device& device,
                                               render::RenderHandleTable& handles,
                                               graphics::BufferUsage usage,
                                               Span<const uint8> bytes) noexcept {
    graphics::BufferDesc desc;
    desc.size = bytes.Size();
    desc.usage = usage | render::MeshBufferReadUsage;
    auto handle = handles.Reserve(render::RenderResourceKind::Buffer);
    auto buffer = device.CreateBuffer(desc, bytes);
    if (!handle || !buffer || !handles.BindBuffer(handle.Value(), buffer.Value())) {
        return Result<render::RenderHandle>::Failure(ErrorCode::DependencyFailed);
    }

    return handle;
}

// 장면 하나와 view 하나를 프레임마다 이어 그리고 광선을 쏜다.
//
// 사용 예:
//   RaySceneBench bench(device, allocator, set, "D3D12 WARP");
//   if (bench.Open(shaders::Host())) {
//       bench.Add(0, RayBoxMesh, transform, {RayOpaque});
//       bench.Step("adds");              // 한 프레임을 그리고 CPU 추적과 견준다
//   }
//   failures += bench.Close();
class RaySceneBench {
public:
    RaySceneBench(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
                  const char* backend) noexcept
        : device_(device), set_(set), backend_(backend), handles_(allocator),
          pool_(allocator, device), arena_(allocator), cache_(allocator, device),
          scheduler_(allocator), renderer_(allocator, Desc(scheduler_)), gpu_(allocator, renderer_),
          materials_{{allocator, RayMaterialId(RayOpaque), BlendMode::Opaque, false},
                     {allocator, RayMaterialId(RayMasked), BlendMode::Masked, false},
                     {allocator, RayMaterialId(RayTwoSided), BlendMode::Opaque, true},
                     {allocator, RayMaterialId(RayTranslucent), BlendMode::Translucent, false}},
          meshes_{RayTestMesh(allocator), RayTestMesh(allocator), RayTestMesh(allocator)},
          retired_(allocator), rays_(allocator), words_(allocator), results_(allocator),
          allocator_(allocator) {
        view.id = render::ViewId{SlotHandle{0, 1}};
        SetViewSize(64);
        view.post.antiAliasing = render::AntiAliasingMethod::None;
        view.cameraLocation = RayTestCenter;
        view.raySceneVisualization = render::RaySceneVisualization::Normals;
    }

    void SetViewSize(int32 side) noexcept {
        view.renderSize = IntVec2(side, side);
        view.bufferSize = view.renderSize;
        view.outputSize = view.renderSize;
    }

    // project가 없으면 base pass가 돌지 않아 장면 색이 없다.
    bool Open(const render::EngineShaderHost& host, render::ShaderSet* project = nullptr) noexcept {
        for (uint32 index = 0; index < RayTestMaterialCount; ++index) {
            Check(materials_[index].ready, "the test materials are built");
            materialAdds_[index] = materials_[index].Add();
        }

        renderer_.SetMaterialContext(&materials_[0].context);
        Check(gpu_.Open(set_, project, host.SharedConstantSlots()).IsOk(),
              "the renderer opens with its shader sets");
        renderer_.SetRaySceneCaps(gpu_.RaySceneCapsFor(device_));
        Check(meshes_[RayBoxMesh].BuildBox(Vec3d(50.0, 30.0, 20.0)) &&
                  meshes_[RaySphereMesh].BuildSphere(40.0, 12) &&
                  meshes_[RayPlaneMesh].BuildPlane(60.0),
              "the test meshes are built");
        for (uint32 mesh = 0; ok_ && mesh < RayTestMeshCount; ++mesh) {
            // 구만 32 bit index다.
            Check(Upload(mesh, mesh == RaySphereMesh), "the mesh buffers are created");
        }

        materialsPending_ = ok_;
        return ok_;
    }

    void Check(bool condition, const char* what) noexcept {
        if (!condition) {
            ++failures_;
            ok_ = false;
            printf("  [FAIL] %s ray scene, %s, frame %u: %s\n", backend_, step_, frame_, what);
        }
    }

    // 실패를 세지만 뒤의 단계를 이어 간다.
    void Expect(bool condition, const char* what) noexcept {
        const bool ok = ok_;
        Check(condition, what);
        ok_ = ok;
    }

    void SetStep(const char* step) noexcept {
        step_ = step;
    }

    // 다음 프레임에 메시들을 넣는다. 한 프레임에 한 번 부른다.
    void AddMeshes(uint32 first, uint32 count) noexcept {
        changes_.meshAdds = Span<const render::RenderMeshAdd>(meshAdds_ + first, count);
    }

    // 다음 프레임에 인스턴스를 넣는다. 구획의 머티리얼은 materials를 되풀이한다. 화면에는 그리지
    // 않고 광선에만 보인다.
    template <usize Count>
    void Add(uint32 index, uint32 mesh, const Mat4d& localToWorld, const uint32 (&materials)[Count],
             bool castsShadow = true) noexcept {
        RayTestInstance& expected = instances_[index];
        expected = RayTestInstance{};
        expected.mesh = &meshes_[mesh];
        expected.localToWorld = localToWorld;
        expected.castsShadow = castsShadow;
        for (uint32 section = 0; section < RayTestMaxSections; ++section) {
            const uint32 material = materials[section % Count];
            expected.sectionFlags[section] = RayMaterialFlags(material);
            sectionMaterials_[index][section] = RayMaterialId(material);
        }

        meshOf_[index] = mesh;
        render::RenderInstanceAdd& add = adds_[addCount_++];
        add = render::RenderInstanceAdd{};
        add.id = render::RenderInstanceId{SlotHandle{index, 1}};
        add.desc.mesh = MeshId(mesh);
        add.desc.localToWorld = localToWorld;
        add.desc.actorWorldPosition = localToWorld.GetTranslation();
        add.desc.sectionMaterials = Span<const render::RenderMaterialId>(
            sectionMaterials_[index], meshes_[mesh].sections.Size());
        add.desc.flags = render::RenderInstanceIndirectWhileHidden |
                         (castsShadow ? render::RenderInstanceCastShadow : 0u);
        changes_.adds = Span<const render::RenderInstanceAdd>(adds_, addCount_);
    }

    void Move(uint32 index, const Mat4d& localToWorld) noexcept {
        instances_[index].localToWorld = localToWorld;
        transform_ = render::RenderInstanceTransform{};
        transform_.id = render::RenderInstanceId{SlotHandle{index, 1}};
        transform_.localToWorld = localToWorld;
        transform_.actorWorldPosition = localToWorld.GetTranslation();
        changes_.transforms = Span<const render::RenderInstanceTransform>(&transform_, 1);
    }

    void Remove(uint32 index) noexcept {
        instances_[index] = RayTestInstance{};
        removed_ = render::RenderInstanceId{SlotHandle{index, 1}};
        changes_.removes = Span<const render::RenderInstanceId>(&removed_, 1);
    }

    void Assign(uint32 index, uint32 section, uint32 material) noexcept {
        instances_[index].sectionFlags[section] = RayMaterialFlags(material);
        assignment_ = render::RenderMaterialAssignment{};
        assignment_.instance = render::RenderInstanceId{SlotHandle{index, 1}};
        assignment_.section = section;
        assignment_.material = RayMaterialId(material);
        changes_.materialAssignments =
            Span<const render::RenderMaterialAssignment>(&assignment_, 1);
    }

    void MarkUntraced(uint32 index) noexcept {
        instances_[index].traced = false;
    }

    // 프레임을 그리기만 한다.
    bool Render() noexcept {
        if (ok_) {
            RenderFrame();
        }

        changes_ = render::SceneChangeList{};
        addCount_ = 0;
        return ok_;
    }

    // 한 프레임을 그리고 광선의 결과를 CPU 추적과 견준다.
    void Step(const char* step) noexcept {
        step_ = step;
        traces_ = true;
        if (Render()) {
            Compare();
        }

        traces_ = false;
    }

    // 한 프레임을 그리고 후처리 앞의 장면 색(RGBA16Float)을 읽는다.
    bool DrawImage(const char* step, Array<uint8>& out) noexcept {
        step_ = step;
        image_ = true;
        const bool drawn = Render();
        image_ = false;
        const usize bytes = static_cast<usize>(view.renderSize.x) * view.renderSize.y * 8;
        auto texture = handles_.Texture(sceneColor_);
        const bool read =
            drawn && texture && out.TryResize(bytes) &&
            device_.ReadTexture(texture.Value(), 0, 0, Span<uint8>(out.Data(), bytes)).IsOk();
        Check(read, "the scene color reads back");
        if (!sceneColor_.IsNull()) {
            (void)retired_.TryPushBack(sceneColor_);
            sceneColor_ = render::RenderHandle{};
        }

        return read;
    }

    // CPU 추적의 답이다. GPU Scene 행과 삼각형 자리는 채우지 않는다.
    RayTestHit Trace(const RayTestRay& ray) const noexcept {
        return TraceRayTestScene(Span<const RayTestInstance>(instances_, UsedInstances()), ray);
    }

    const render::RaySceneStats& Stats() noexcept {
        return gpu_.RayScenes().Stats();
    }

    bool HasBinding() noexcept {
        return gpu_.RayScenes().FindBinding(scene_, view.id) != nullptr;
    }

    // 자원을 모두 놓고 실패 수를 돌려준다.
    uint32 Close() noexcept {
        step_ = "close";
        Check(device_.WaitIdle().IsOk(), "the device finishes the frames");
        Array<render::RenderHandle> removals(allocator_);
        const auto retire = [&](render::RenderHandle handle) noexcept {
            auto begun = handles_.BeginRetire(handle);
            if (begun) {
                render::ReleaseRetiredResource(device_, handle, begun.Value());
                (void)removals.TryPushBack(handle);
            }
        };
        for (const render::RenderHandle handle : retired_) {
            retire(handle);
        }

        Array<render::RenderHandle> closed(allocator_);
        gpu_.Close(device_, closed);
        for (const render::RenderHandle handle : closed) {
            retire(handle);
        }

        for (const RayTestMeshBuffers& mesh : buffers_) {
            for (const render::RenderHandle handle : {mesh.vertices, mesh.indices}) {
                if (!handle.IsNull()) {
                    retire(handle);
                }
            }
        }

        Check(device_.WaitIdle().IsOk(), "the device finishes the cleanup");
        for (const render::RenderHandle handle : removals) {
            Check(handles_.Remove(handle).IsOk(),
                  "retired handles are removed after GPU completion");
        }

        Check(handles_.Count() == 0, "the handle table is empty at the end");
        return failures_;
    }

    render::ViewDesc view;
    render::RendererSystemSettings settings;

private:
    static render::RendererDesc Desc(WorkerScheduler& scheduler) noexcept {
        render::RendererDesc desc;
        desc.scheduler = &scheduler;
        desc.frameSlots = render::DefaultFrameSlots;
        desc.gpuSceneCapacity = 16;
        return desc;
    }

    static render::RenderMeshId MeshId(uint32 mesh) noexcept {
        return render::RenderMeshId{SlotHandle{mesh, 1}};
    }

    // 쓰지 않는 자리에는 메시가 없으므로 끝까지 채운 곳까지만 본다.
    uint32 UsedInstances() const noexcept {
        uint32 count = RayTestMaxInstances;
        while (count != 0 && instances_[count - 1].mesh == nullptr) {
            --count;
        }

        return count;
    }

    bool Upload(uint32 mesh, bool wideIndices) noexcept {
        const RayTestMesh& source = meshes_[mesh];
        RayTestMeshBuffers& out = buffers_[mesh];
        const uint32 indexBytes = wideIndices ? sizeof(uint32) : sizeof(uint16);
        Array<uint8> vertices(allocator_);
        Array<uint8> indices(allocator_);
        const usize vertexBytes = RayTestMeshBuffers::VertexOffset +
                                  source.positions.Size() * RayTestMeshBuffers::VertexStride;
        const usize indexTotal = static_cast<usize>(render::MeshBufferSize(
            RayTestMeshBuffers::IndexOffset + source.indices.Size() * indexBytes));
        if (!vertices.TryResize(vertexBytes) || !indices.TryResize(indexTotal)) {
            return false;
        }

        // 쓰지 않는 byte를 읽으면 큰 수가 나온다.
        platform::MemorySet(vertices.Data(), 0x5A, vertices.Size());
        platform::MemorySet(indices.Data(), 0x5A, indices.Size());
        for (usize index = 0; index < source.positions.Size(); ++index) {
            platform::MemoryCopy(vertices.Data() + RayTestMeshBuffers::VertexOffset +
                                     index * RayTestMeshBuffers::VertexStride,
                                 &source.positions[index], sizeof(Vec3));
        }

        for (usize index = 0; index < source.indices.Size(); ++index) {
            uint8* const target =
                indices.Data() + RayTestMeshBuffers::IndexOffset + index * indexBytes;
            const uint16 narrow = static_cast<uint16>(source.indices[index]);
            if (wideIndices) {
                platform::MemoryCopy(target, &source.indices[index], sizeof(uint32));
            } else {
                platform::MemoryCopy(target, &narrow, sizeof(narrow));
            }
        }

        auto vertexHandle =
            MakeRayTestBuffer(device_, handles_, graphics::BufferUsage::Vertex, vertices.View());
        auto indexHandle =
            MakeRayTestBuffer(device_, handles_, graphics::BufferUsage::Index, indices.View());
        if (!vertexHandle || !indexHandle) {
            return false;
        }

        out.vertices = vertexHandle.Value();
        out.indices = indexHandle.Value();
        out.stream.buffer = render::RenderBufferRef{out.vertices.slot};
        out.stream.offset = RayTestMeshBuffers::VertexOffset;
        out.stream.stride = RayTestMeshBuffers::VertexStride;
        out.desc.streams = Span<const render::RenderVertexStreamDesc>(&out.stream, 1);
        out.desc.indices.buffer = render::RenderBufferRef{out.indices.slot};
        out.desc.indices.offset = RayTestMeshBuffers::IndexOffset;
        out.desc.indices.format =
            wideIndices ? graphics::IndexFormat::UInt32 : graphics::IndexFormat::UInt16;
        out.desc.sections = source.sections.View();
        out.desc.bounds.extent = source.half;
        out.desc.bounds.sphereRadius = source.half.Length();
        out.desc.vertexCount = static_cast<uint32>(source.positions.Size());
        meshAdds_[mesh].id = MeshId(mesh);
        meshAdds_[mesh].desc = out.desc;
        return true;
    }

    void RenderFrame() noexcept {
        ++frame_;
        renderer_.SetSystemSettings(settings);
        gpu_.SetSystemSettings(settings);
        if (materialsPending_) {
            changes_.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds_, RayTestMaterialCount);
            materialsPending_ = false;
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device_;
        graphDesc.handles = &handles_;
        graphDesc.pool = &pool_;
        graphDesc.arena = &arena_;
        graphDesc.frame = frame_;
        render::RenderGraph graph(graphDesc);
        render::RendererFramePacket packet;
        packet.scene = scene_;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        packet.changes = changes_;
        Array<render::RendererSceneOutput> outputs(allocator_);
        Check(renderer_.ApplyFrame(packet, frame_).IsOk() &&
                  gpu_.UploadScene(device_, handles_, packet.scene).IsOk() &&
                  gpu_.AddScenePasses(device_, handles_, graph, cache_, packet.scene, outputs,
                                      retired_)
                      .IsOk(),
              "the scene is applied and its passes are recorded");
        if (ok_ && traces_) {
            const render::SceneGpuFrame frame{device_, handles_, graph, cache_,
                                              set_,    retired_, frame_};
            Check(AddTracePass(frame), "the trace pass is recorded");
        }

        if (ok_ && image_) {
            auto exported = outputs.IsEmpty() || outputs[0].sceneColor.IsNull()
                                ? Result<render::RenderHandle>::Failure(ErrorCode::NotFound)
                                : graph.ExportTexture(outputs[0].sceneColor);
            sceneColor_ = exported ? exported.Value() : render::RenderHandle{};
            Check(exported.IsOk(), "the scene color is exported");
        }

        if (!ok_) {
            return;
        }

        const auto executed = graph.Execute();
        Check(executed.IsOk() && device_.WaitIdle().IsOk(), "the graph executes");
        if (!executed) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        if (ok_ && traces_) {
            ReadResults();
        }
    }

    // 인스턴스의 둘레를 겨눈 광선을 만든다. 마스크와 뒷면 버리기는 번호가 정한다.
    void MakeRay(uint32 index, uint32 used, RayTestRay& out) noexcept {
        constexpr struct {
            uint32 mask;
            bool cullsBackFaces;
        } Kinds[] = {
            {render::RayMaskOpaque, false},
            {render::RayMaskOpaque, true},
            {render::RayMaskTranslucent, false},
            {render::RayMaskOpaque | render::RayMaskTranslucent, false},
            {render::RayMaskOpaqueShadow, false},
            {render::RayMaskOpaqueShadow | render::RayMaskTranslucentShadow, true},
            {render::RayMaskOpaqueReflection, false},
        };
        constexpr uint32 KindCount = sizeof(Kinds) / sizeof(Kinds[0]);
        const RayTestInstance* target = nullptr;
        for (uint32 offset = 0; target == nullptr && offset < used; ++offset) {
            const RayTestInstance& at = instances_[(index + offset) % used];
            target = at.mesh != nullptr ? &at : nullptr;
        }

        // 셋 가운데 하나는 카메라에서 시작하지 않는다. 메시 안에서 시작하기도 한다.
        out.start = view.cameraLocation;
        if (index % 3 != 0) {
            out.start = out.start + RandomRayOffset(random_, 400.0);
        }

        const Vec3d aim = target->localToWorld.GetTranslation() + RandomRayOffset(random_, 60.0);
        out.direction = (aim - out.start).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
        out.minimum = NextRayRandom(random_) * 20.0;
        out.maximum = index % 5 == 0 ? 150.0 + NextRayRandom(random_) * 400.0 : 200000.0;
        out.mask = Kinds[index / 3 % KindCount].mask;
        out.cullsBackFaces = Kinds[index / 3 % KindCount].cullsBackFaces;
    }

    bool AddTracePass(const render::SceneGpuFrame& frame) noexcept {
        const render::RaySceneBinding* binding = gpu_.RayScenes().FindBinding(scene_, view.id);
        const uint32 used = UsedInstances();
        rays_.Clear();
        words_.Clear();
        if (binding == nullptr || used == 0 || !rays_.TryResize(RayTestRays) ||
            !words_.TryResize(usize{RayTestRays} * RayTestInputWords)) {
            return false;
        }

        for (uint32 index = 0; index < RayTestRays; ++index) {
            RayTestRay& ray = rays_[index];
            MakeRay(index, used, ray);
            const Vec3d start = ray.start - binding->origin;
            const float floats[8] = {
                static_cast<float>(start.x),         static_cast<float>(start.y),
                static_cast<float>(start.z),         static_cast<float>(ray.minimum),
                static_cast<float>(ray.direction.x), static_cast<float>(ray.direction.y),
                static_cast<float>(ray.direction.z), static_cast<float>(ray.maximum)};
            // CPU도 GPU가 받는 float를 쓴다.
            ray.start = binding->origin + Vec3d(floats[0], floats[1], floats[2]);
            ray.minimum = floats[3];
            ray.direction = Vec3d(floats[4], floats[5], floats[6]);
            ray.maximum = floats[7];
            uint32* const words = words_.Data() + usize{index} * RayTestInputWords;
            platform::MemoryCopy(words, floats, sizeof(floats));
            words[8] = ray.mask;
            words[9] = ray.cullsBackFaces ? RayFlagCullBackFaces : 0u;
            words[10] = 0;
            words[11] = 0;
        }

        auto results = gpu_.RayScenes().AddTraceSamplePass(
            frame, *binding,
            Span<const uint8>(reinterpret_cast<const uint8*>(words_.Data()),
                              words_.Size() * sizeof(uint32)),
            RayTestRays);
        auto exported = results ? frame.graph.ExportBuffer(results.Value(),
                                                           graphics::ResourceAccess::SrvCompute)
                                : Result<render::RenderHandle>::Failure(results.Error());
        output_ = exported ? exported.Value() : render::RenderHandle{};
        return exported.IsOk();
    }

    void ReadResults() noexcept {
        auto buffer = handles_.Buffer(output_);
        const usize count = usize{RayTestRays} * RayTestResultWords;
        Check(buffer && results_.TryResize(count) &&
                  device_
                      .ReadBuffer(buffer.Value(), 0,
                                  Span<uint8>(reinterpret_cast<uint8*>(results_.Data()),
                                              count * sizeof(uint32)))
                      .IsOk(),
              "the traces read back");
        if (!output_.IsNull()) {
            (void)retired_.TryPushBack(output_);
            output_ = render::RenderHandle{};
        }
    }

    // GPU가 정한 자리를 CPU 추적의 인스턴스에 적는다.
    bool ResolveInstances() noexcept {
        const render::GpuScene* const gpuScene = renderer_.FindGpuScene(scene_);
        const render::RayGeometryCache& geometries = renderer_.RayScenes().Geometries();
        if (gpuScene == nullptr) {
            return false;
        }

        for (uint32 index = 0; index < UsedInstances(); ++index) {
            RayTestInstance& instance = instances_[index];
            if (instance.mesh == nullptr || !instance.traced) {
                continue;
            }

            // 장면의 행은 인스턴스 번호다.
            instance.gpuRow = gpuScene->GpuRowOf(index);
            bool built = false;
            for (uint32 slot = 0; slot < geometries.SlotCount(); ++slot) {
                const render::RayGeometry& geometry = geometries.Slot(slot);
                if (geometry.state == render::RayGeometryState::Built &&
                    geometry.mesh == MeshId(meshOf_[index])) {
                    instance.firstTriangle = geometry.firstTriangle;
                    built = true;
                }
            }

            if (!built || instance.gpuRow == render::NoGpuSceneRow) {
                return false;
            }
        }

        return true;
    }

    void Compare() noexcept {
        Check(ResolveInstances(), "every instance has a GPU Scene row and a built mesh");
        if (!ok_) {
            return;
        }

        uint32 hits = 0;
        uint32 doubts = 0;
        uint32 wrongFound = 0;
        uint32 wrongDistances = 0;
        uint32 wrongObjects = 0;
        uint32 wrongSections = 0;
        uint32 wrongSurfaces = 0;
        uint32 early = 0;
        uint32 firstWrong = RayTestRays;
        const Span<const RayTestInstance> instances(instances_, UsedInstances());
        for (uint32 index = 0; index < RayTestRays; ++index) {
            const RayTestHit expected = TraceRayTestScene(instances, rays_[index]);
            if (expected.ambiguous) {
                ++doubts;
                continue;
            }

            const uint32* const words = results_.Data() + usize{index} * RayTestResultWords;
            float distance = 0.0f;
            float normal[3];
            float weights[2];
            platform::MemoryCopy(&distance, words + 1, sizeof(distance));
            platform::MemoryCopy(normal, words + 4, sizeof(normal));
            platform::MemoryCopy(weights, words + 10, sizeof(weights));
            // 광선의 시작 거리보다 가까운 답은 장치가 규격을 어긴 것이라 CPU 추적과 견주지 않고
            // 따로 센다.
            if (words[0] != 0 && static_cast<double>(distance) < rays_[index].minimum - 0.02) {
                if (early++ == 0) {
                    PrintRay(index, expected, words);
                }

                continue;
            }

            const uint32 frontFace = platform::BitCast<float>(words[7]) != 0.0f ? 1u : 0u;
            const uint32 before =
                wrongFound + wrongDistances + wrongObjects + wrongSections + wrongSurfaces;
            if ((words[0] != 0) != expected.found) {
                ++wrongFound;
            } else if (!expected.found) {
                wrongDistances += distance == static_cast<float>(rays_[index].maximum) ? 0u : 1u;
            } else {
                ++hits;
                wrongDistances += IsWithin(expected.distance, distance, 0.01) ? 0u : 1u;
                wrongObjects +=
                    words[2] == expected.gpuRow && words[3] == expected.triangle ? 0u : 1u;
                wrongSections +=
                    words[8] == expected.section && words[9] == expected.flags ? 0u : 1u;
                // 8면체 16 bit 법선의 오차는 0.01도보다 작다.
                const double cosine = expected.normal.x * normal[0] +
                                      expected.normal.y * normal[1] + expected.normal.z * normal[2];
                const bool surface = cosine > 0.99999 &&
                                     frontFace == (expected.frontFace ? 1u : 0u) &&
                                     IsWithin(expected.weight1, weights[0], 2.0e-3) &&
                                     IsWithin(expected.weight2, weights[1], 2.0e-3);
                wrongSurfaces += surface ? 0u : 1u;
            }

            const uint32 after =
                wrongFound + wrongDistances + wrongObjects + wrongSections + wrongSurfaces;
            if (after != before && firstWrong == RayTestRays) {
                firstWrong = index;
                PrintRay(index, expected, words);
            }
        }

        if (firstWrong != RayTestRays) {
            printf("    %s: of %u rays (%u hits, %u skipped) found %u, distance %u, object %u, "
                   "section %u, surface %u differ\n",
                   step_, RayTestRays, hits, doubts, wrongFound, wrongDistances, wrongObjects,
                   wrongSections, wrongSurfaces);
        }

        // WARP는 드물게(8192개에 하나쯤) 시작 거리보다 가까운 삼각형을 답한다.
        const uint32 allowedEarly = strstr(backend_, "WARP") != nullptr ? RayTestRays / 1000 : 0u;
        if (early != 0) {
            printf("    %s: %u of %u rays hit before their start distance\n", step_, early,
                   RayTestRays);
        }

        Expect(early <= allowedEarly, "rays do not hit before their start distance");
        // 값이 달라도 뒤의 단계를 마저 본다.
        const bool usable = hits * 5 > RayTestRays && doubts * 5 < RayTestRays;
        if (!usable) {
            printf("    %s: %u hits and %u skipped rays of %u\n", step_, hits, doubts, RayTestRays);
        }

        Expect(usable, "enough rays hit an object clearly");
        Expect(wrongFound == 0, "rays hit where the CPU trace hits");
        Expect(wrongDistances == 0, "the hit distance equals the CPU trace");
        Expect(wrongObjects == 0, "the GPU Scene row and the triangle equal the CPU trace");
        Expect(wrongSections == 0, "the section and its flags equal the CPU trace");
        Expect(wrongSurfaces == 0, "the normal, facing and weights equal the CPU trace");
    }

    void PrintRay(uint32 index, const RayTestHit& expected, const uint32* words) const noexcept {
        const RayTestRay& ray = rays_[index];
        const Vec3d start = ray.start - RayTestCenter;
        printf("    ray %u from (%.3f, %.3f, %.3f) along (%.5f, %.5f, %.5f), distance %.4f to "
               "%.4f, mask %u, cull %u\n",
               index, start.x, start.y, start.z, ray.direction.x, ray.direction.y, ray.direction.z,
               ray.minimum, ray.maximum, ray.mask, ray.cullsBackFaces ? 1u : 0u);
        printf("      expected found %u at %.4f, row %u, triangle %u, section %u, front %u, normal "
               "(%.4f, %.4f, %.4f)\n",
               expected.found ? 1u : 0u, expected.distance, expected.gpuRow, expected.triangle,
               expected.section, expected.frontFace ? 1u : 0u, expected.normal.x, expected.normal.y,
               expected.normal.z);
        printf(
            "      actual   found %u at %.4f, row %u, triangle %u, section %u, front %.0f, normal "
            "(%.4f, %.4f, %.4f)\n",
            words[0], FloatOf(words[1]), words[2], words[3], words[8], FloatOf(words[7]),
            FloatOf(words[4]), FloatOf(words[5]), FloatOf(words[6]));
    }

    static double FloatOf(uint32 bits) noexcept {
        return static_cast<double>(platform::BitCast<float>(bits));
    }

    static bool IsWithin(double expected, float actual, double tolerance) noexcept {
        // NaN도 틀린 값이다.
        return math::IsFinite(actual) &&
               math::Abs(expected - static_cast<double>(actual)) <= tolerance;
    }

    graphics::Device& device_;
    render::ShaderSet& set_;
    const char* backend_;
    const char* step_ = "open";
    render::RenderHandleTable handles_;
    render::GraphResourcePool pool_;
    FrameArena arena_;
    render::PipelineCache cache_;
    WorkerScheduler scheduler_;
    render::Renderer renderer_;
    render::RendererGpu gpu_;
    SelfTestMaterial materials_[RayTestMaterialCount];
    RayTestMesh meshes_[RayTestMeshCount];
    RayTestMeshBuffers buffers_[RayTestMeshCount];
    render::RenderMeshAdd meshAdds_[RayTestMeshCount];
    render::RenderMaterialAdd materialAdds_[RayTestMaterialCount];
    RayTestInstance instances_[RayTestMaxInstances];
    uint32 meshOf_[RayTestMaxInstances] = {};
    render::RenderMaterialId sectionMaterials_[RayTestMaxInstances][RayTestMaxSections];
    render::RenderInstanceAdd adds_[RayTestMaxInstances];
    uint32 addCount_ = 0;
    render::RenderInstanceTransform transform_;
    render::RenderInstanceId removed_;
    render::RenderMaterialAssignment assignment_;
    render::SceneChangeList changes_;
    Array<render::RenderHandle> retired_;
    Array<RayTestRay> rays_;
    Array<uint32> words_;
    Array<uint32> results_;
    Allocator& allocator_;
    render::RenderSceneId scene_{2, 1, 0};
    render::RenderHandle output_;
    render::RenderHandle sceneColor_;
    uint32 random_ = 20261226u;
    uint32 failures_ = 0;
    uint32 frame_ = 0;
    bool ok_ = true;
    bool traces_ = false;
    bool image_ = false;
    bool materialsPending_ = false;
};

Mat4d PlaceRayObject(const Vec3d& scale, const Rotator<double>& rotation,
                     const Vec3d& offset) noexcept {
    return Mat4d::Scale(scale) * MakeRotation(rotation.ToQuaternion()) *
           Mat4d::Translation(RayTestCenter + offset);
}

const Vec3d UnitScale(1.0, 1.0, 1.0);

void RunRaySteps(RaySceneBench& bench) noexcept {
    // 카메라의 둘레에 놓는다. 셋째는 거울상이고, 넷째는 축마다 크기가 다르다.
    bench.Add(0, RayBoxMesh, PlaceRayObject(UnitScale, Rotator<double>(), Vec3d(250.0, 0.0, 0.0)),
              {RayOpaque});
    bench.Add(
        1, RayBoxMesh,
        PlaceRayObject(UnitScale, Rotator<double>(25.0, 40.0, -15.0), Vec3d(180.0, 210.0, 60.0)),
        {RayOpaque, RayOpaque, RayMasked, RayTranslucent});
    bench.Add(2, RayBoxMesh,
              PlaceRayObject(Vec3d(-1.0, 1.0, 1.0), Rotator<double>(10.0, -70.0, 30.0),
                             Vec3d(-220.0, 90.0, -40.0)),
              {RayOpaque});
    bench.Add(3, RaySphereMesh,
              PlaceRayObject(Vec3d(2.0, 0.6, 1.3), Rotator<double>(-35.0, 15.0, 50.0),
                             Vec3d(-60.0, -260.0, 30.0)),
              {RayOpaque});
    bench.Add(4, RayPlaneMesh,
              PlaceRayObject(UnitScale, Rotator<double>(70.0, 20.0, 0.0), Vec3d(20.0, 40.0, 240.0)),
              {RayTwoSided});
    bench.Add(5, RayPlaneMesh,
              PlaceRayObject(Vec3d(1.5, -1.0, 1.0), Rotator<double>(-20.0, 0.0, 80.0),
                             Vec3d(60.0, -80.0, -230.0)),
              {RayOpaque});
    // 상한보다 멀어 장면에 없다.
    bench.Add(
        6, RayBoxMesh,
        PlaceRayObject(Vec3d(400.0, 400.0, 400.0), Rotator<double>(), Vec3d(90000.0, 0.0, 0.0)),
        {RayOpaque});
    bench.MarkUntraced(6);
    bench.AddMeshes(0, RayTestMeshCount);

    // 상한이 작아도 프레임마다 메시 하나는 빌드한다.
    bench.SetStep("build budget");
    bench.settings.rayScene.buildTrianglesPerFrame = 1;
    for (uint32 frame = 1; frame <= RayTestMeshCount; ++frame) {
        if (!bench.Render()) {
            return;
        }

        const render::RaySceneStats& stats = bench.Stats();
        bench.Expect(stats.builtGeometries == 1 && stats.geometries == frame,
                     "the budget allows one mesh a frame");
        bench.Expect(stats.culledInstances == 1, "the distant instance is culled");
        bench.Expect(bench.HasBinding(), "the view has a scene");
    }

    bench.settings.rayScene.buildTrianglesPerFrame = 2000000;
    bench.Step("all meshes");
    bench.Expect(bench.Stats().builtGeometries == 0 && bench.Stats().instances == 6,
                 "built meshes are not built again");
    bench.Expect(bench.Stats().storageBytes == render::RayStorageBlockBytes,
                 "small meshes share one storage block");

    bench.view.cameraLocation = RayTestCenter + Vec3d(35.0, 20.0, -25.0);
    bench.Move(
        0, PlaceRayObject(UnitScale, Rotator<double>(0.0, 55.0, 20.0), Vec3d(210.0, -120.0, 40.0)));
    bench.Step("moving object and camera");

    // 지운 행의 구획 자리를 다른 메시가 다시 쓴다.
    bench.Remove(1);
    bench.Add(7, RaySphereMesh,
              PlaceRayObject(UnitScale, Rotator<double>(), Vec3d(150.0, 200.0, -30.0)),
              {RayTranslucent});
    bench.Add(8, RayBoxMesh,
              PlaceRayObject(Vec3d(1.0, 1.0, 2.0), Rotator<double>(5.0, 5.0, 5.0),
                             Vec3d(-140.0, 230.0, 120.0)),
              {RayMasked}, false);
    bench.Step("added and removed objects");

    bench.Assign(2, 2, RayTranslucent);
    bench.Step("changed material");
    bench.Assign(4, 0, RayOpaque);
    bench.Step("one-sided plane");

    // 끄면 모두 놓고, 켜면 다시 빌드한다.
    bench.SetStep("disabled");
    bench.settings.rayScene.enabled = false;
    if (!bench.Render()) {
        return;
    }

    bench.Expect(!bench.HasBinding(), "a disabled ray scene has no view");
    bench.Expect(bench.Stats().geometries == 0 && bench.Stats().storageBytes == 0,
                 "a disabled ray scene keeps no storage");
    bench.settings.rayScene.enabled = true;
    bench.Step("enabled again");
    bench.Expect(bench.Stats().builtGeometries == RayTestMeshCount, "every mesh is built again");
}

// 시각화의 법선을 픽셀마다 CPU 추적과 견준다. 화각은 90도이고 카메라는 +X를 본다.
void RunRayImage(RaySceneBench& bench, Allocator& allocator) noexcept {
    constexpr int32 Side = 128;
    bench.SetViewSize(Side);
    bench.Add(
        0, RayBoxMesh,
        PlaceRayObject(UnitScale, Rotator<double>(20.0, 35.0, 10.0), Vec3d(180.0, -70.0, 20.0)),
        {RayOpaque});
    bench.Add(1, RaySphereMesh,
              PlaceRayObject(Vec3d(1.0, 1.5, 0.8), Rotator<double>(0.0, 30.0, 0.0),
                             Vec3d(200.0, 90.0, -30.0)),
              {RayTranslucent});
    bench.AddMeshes(0, RayTestMeshCount);
    Array<uint8> image(allocator);
    if (!bench.DrawImage("normal visualization", image)) {
        return;
    }

    uint32 covered = 0;
    uint32 wrong = 0;
    for (int32 index = 0; index < Side * Side; ++index) {
        const double x = (index % Side + 0.5) / Side * 2.0 - 1.0;
        const double y = (index / Side + 0.5) / Side * 2.0 - 1.0;
        RayTestRay ray;
        ray.start = bench.view.cameraLocation;
        ray.direction = Vec3d(1.0, x, -y).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
        ray.maximum = 1.0e5;
        ray.mask = render::RayMaskOpaque | render::RayMaskTranslucent;
        const RayTestHit hit = bench.Trace(ray);
        if (hit.ambiguous) {
            continue;
        }

        covered += hit.found ? 1u : 0u;
        const Vec3d expected =
            hit.found ? hit.normal * 0.5 + Vec3d::Splat(0.5) : Vec3d(0.0, 0.0, 0.0);
        uint16 texel[4];
        platform::MemoryCopy(texel, image.Data() + static_cast<usize>(index) * sizeof(texel),
                             sizeof(texel));
        const double error = math::Max(
            math::Max(math::Abs(platform::PlatformMath::HalfToFloat(texel[0]) - expected.x),
                      math::Abs(platform::PlatformMath::HalfToFloat(texel[1]) - expected.y)),
            math::Abs(platform::PlatformMath::HalfToFloat(texel[2]) - expected.z));
        // NaN도 틀린 값이다.
        wrong += error < 2.0e-3 ? 0u : 1u;
    }

    if (wrong != 0) {
        printf("    %u of %d pixels differ, %u are covered\n", wrong, Side * Side, covered);
    }

    bench.Expect(covered > 1000 && wrong == 0, "the drawn normals equal the CPU trace");
}

uint32 RunRayImageChecks(const char* name, graphics::Device& device,
                         Allocator& allocator) noexcept {
    CookedBenchShaders cooked(allocator, device);
    char label[64];
    snprintf(label, sizeof(label), "%s ray scene", name);
    const CookedBenchShaders::State state = cooked.Open(label);
    if (state != CookedBenchShaders::State::Ready) {
        return state == CookedBenchShaders::State::Failed ? 1u : 0u;
    }

    auto bench =
        UniquePtr<RaySceneBench>::TryMake(allocator, device, allocator, cooked.Engine(), name);
    if (!bench) {
        printf("  [FAIL] %s: out of memory\n", label);
        return 1;
    }

    if (bench.Value()->Open(cooked.Host(), cooked.Project())) {
        RunRayImage(*bench.Value(), allocator);
    }

    return bench.Value()->Close();
}

// ray query가 없는 장치에서는 시각화를 켜도 장면을 만들지 않는다.
void RunWithoutRayQueries(RaySceneBench& bench) noexcept {
    bench.Add(0, RayBoxMesh, PlaceRayObject(UnitScale, Rotator<double>(), Vec3d(250.0, 0.0, 0.0)),
              {RayOpaque});
    bench.AddMeshes(0, RayTestMeshCount);
    bench.SetStep("no ray queries");
    if (bench.Render()) {
        bench.Expect(!bench.HasBinding() && bench.Stats().geometries == 0,
                     "a device without ray queries has no ray scene");
    }
}

} // namespace

uint32 RunRaySceneChecks(const char* name, graphics::Device& device,
                         Allocator& allocator) noexcept {
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        printf("  [FAIL] %s ray scene: the active engine shader set is ready\n", name);
        return 1;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    auto bench = UniquePtr<RaySceneBench>::TryMake(allocator, device, allocator, *set, name);
    if (!bench) {
        printf("  [FAIL] %s ray scene: out of memory\n", name);
        return 1;
    }

    const bool traces = device.Caps().features.rayQuery;
    if (bench.Value()->Open(shaders::Host())) {
        if (traces) {
            RunRaySteps(*bench.Value());
        } else {
            printf("    %s ray scene: no ray queries on this device, only the fallback was "
                   "checked\n",
                   name);
            RunWithoutRayQueries(*bench.Value());
        }
    }

    uint32 failures = bench.Value()->Close();
    bench.Value().Reset();
    if (traces) {
        failures += RunRayImageChecks(name, device, allocator);
    }

    if (device.ValidationErrorCount() != validationBefore) {
        ++failures;
        printf("  [FAIL] %s ray scene: validation errors were reported\n", name);
    }

    return failures;
}

} // namespace sandbox
