#include "VirtualShadowMeshSelfTest.h"

#include <stdio.h>

#if SANDBOX_POLYTE_BUILD
#include "PolyteShadowExpectation.h"
#include "PolyteTestRenderer.h"
#include "PolyteTestShape.h"
#include "SandboxShaders.h"
#include "VirtualShadowTestStage.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowMeshDraws.h>
#include <Renderer/VirtualShadowMeshGpu.h>
#include <Renderer/VirtualShadowMeshInputs.h>
#include <Renderer/VirtualShadowMeshReference.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/InstanceGroupLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/VirtualShadowMeshLayout.h>
#include <Shared/VirtualShadowPageLayout.h>
#endif

namespace sandbox {

using namespace rocks;

#if SANDBOX_POLYTE_BUILD
namespace virtual_shadow_mesh_self_test {

using namespace render::virtual_shadow_layout;
using render::VirtualShadowMeshReferenceItem;
using shader::ShaderFloat4;

TraceScopeName DrawPassName("SelfTest.VirtualShadowMeshes");

// 깊이까지 견주는 프레임과, 목록이 넘친 뒤 용량이 느는 것을 기다리는 프레임이다. 센 수는 몇 프레임
// 뒤에 온다.
constexpr uint32 DrawFrames = 4;
constexpr uint32 GrowthFrames = 5;
// 한 프레임에 꼭 나오는 항목보다 작은 용량이다.
constexpr uint32 SmallCapacity = 16;
// 묶음의 그리기 거리(cm)다.
constexpr double GroupDistance = 700.0;

// 그리기의 차례다. 똑바로 선 것과 뒤집힌 것이 섹션마다 하나씩이고, 끝은 메시가 아직 없는
// 그리기다.
constexpr uint32 UprightDraw = 0;
constexpr uint32 MirroredDraw = 2;
constexpr uint32 MissingDraw = 4;
constexpr uint32 DrawCount = 5;
constexpr uint32 SlotCount = DrawCount * VirtualShadowMeshWindowSizes;
constexpr uint32 DrawLists[] = {0, 1, 2, 3, 4};
constexpr uint32 WindowPages[VirtualShadowMeshWindowSizes] = {
    VirtualShadowSmallWindowPages, VirtualShadowMiddleWindowPages, VirtualShadowLargeWindowPages};

// 가운데는 PolytePlace(0, 0)에서 잰 자리(cm)다.
struct MeshInstance {
    Vec3d offset;
    // 반지름 100 cm 구의 배율이다. 음수면 거울로 뒤집는다.
    double scale = 1.0;
    bool still = false;
    // 그리기 거리가 있는 묶음에 든다.
    bool grouped = false;
    // 메시가 아직 없어 그려지지 않는다.
    bool missing = false;
    double slack = 0.0;
};

const MeshInstance MeshInstances[] = {
    {Vec3d(300.0, 100.0, -200.0), 1.0, true},
    // 점광원에서 앞의 구를 조금 가린다.
    {Vec3d(150.0, 40.0, -60.0), 0.5},
    {Vec3d(-350.0, 200.0, 50.0), 0.5},
    {Vec3d(100.0, -450.0, 100.0), -1.0, true},
    {Vec3d(500.0, 400.0, -100.0), -0.8},
    // 묶음의 하나는 그리기 거리의 안, 하나는 밖이다.
    {Vec3d(-200.0, -500.0, -300.0), 1.0, false, true},
    {Vec3d(-700.0, 400.0, 0.0), 1.0, true, true},
    // 거친 mip에서는 texel 몇 개뿐이다.
    {Vec3d(150.0, 250.0, 100.0), 0.15, true},
    {Vec3d(-400.0, 0.0, 0.0) - VirtualShadowTestSunDirection * VirtualShadowTestHighDistance, 2.0,
     true, false, false, 0.2},
    // 그려졌다면 첫 구를 가린다.
    {Vec3d(270.0, 90.0, -170.0), 1.2, false, false, true}};
constexpr uint32 InstanceCount = sizeof(MeshInstances) / sizeof(MeshInstances[0]);
static_assert(InstanceCount <= PolyteShadowExpectation::MaxSpheres);

bool IsPoolResource(const shader::ShaderBindingResource& resource) noexcept {
    return resource.structId ==
           shader::ShaderParameterLayoutOf<render::VirtualShadowDrawParameters>().structId;
}

bool IsMeshResource(const shader::ShaderBindingResource& resource) noexcept {
    return !IsPoolResource(resource);
}

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "sceneResources_instanceData";
    names.bufferViews[1] = "sceneResources_instanceIndices";
    names.bufferViews[2] = render::VirtualShadowMapsName;
    names.bufferViews[3] = render::VirtualShadowTableName;
    names.writableTextures[0] = render::VirtualShadowDepthsName;
    return names;
}

// 그리는 pass 하나의 값이다.
struct DrawRecord {
    graphics::PipelineHandle upright;
    graphics::PipelineHandle mirrored;
    const render::SharedConstantSlotMap* slotMap = nullptr;
    const render::ShaderResourceMap* meshMap = nullptr;
    const render::ShaderResourceMap* poolMap = nullptr;
    const render::SharedConstantBindings* bindings = nullptr;
    const render::MeshPassParameters* mesh = nullptr;
    const render::VirtualShadowDrawParameters* pool = nullptr;
    render::GraphBuffer vertices;
    render::GraphBuffer indices;
    render::GraphBuffer arguments;
    uint32* failures = nullptr;
};

void ExecuteDraws(render::GraphPassContext& pass, const DrawRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    for (uint32 size = 0; size < VirtualShadowMeshWindowSizes; ++size) {
        const uint32 texels = WindowPages[size] * VirtualShadowPageTexels;
        graphics::Viewport viewport;
        viewport.width = static_cast<float>(texels);
        viewport.height = static_cast<float>(texels);
        graphics::ScissorRect scissor;
        scissor.width = texels;
        scissor.height = texels;
        commands.SetViewport(viewport);
        commands.SetScissor(scissor);
        for (uint32 draw = 0; draw < DrawCount; ++draw) {
            const uint32 slot = draw * VirtualShadowMeshWindowSizes + size;
            const bool mirrored = draw >= MirroredDraw && draw < MissingDraw;
            commands.SetPipeline(mirrored ? record.mirrored : record.upright);
            const render::MeshDrawConstants constants{0, 0, slot << VirtualShadowMeshDrawShift, 0};
            if (!record.bindings->Apply(commands, *record.slotMap) ||
                !pass.SetParameters(*record.meshMap, record.mesh) ||
                !pass.SetParameters(*record.poolMap, record.pool) ||
                !commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
                ++*record.failures;
                continue;
            }

            const graphics::VertexBufferBinding stream{pass.Buffer(record.vertices), 0};
            commands.SetVertexBuffers(0, Span<const graphics::VertexBufferBinding>(&stream, 1));
            commands.SetIndexBuffer(pass.Buffer(record.indices), graphics::IndexFormat::UInt32, 0);
            commands.DrawIndexedIndirect(pass.Buffer(record.arguments),
                                         render::VirtualShadowMeshArgumentOffset(slot));
        }
    }
}

class MeshRun {
public:
    MeshRun(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
            render::ShaderSet& shaders) noexcept
        : test_(test), allocator_(allocator), shaders_(shaders),
          renderer_(test, device, allocator, shaders), stage_(test, renderer_, allocator),
          meshes_(allocator), shape_(allocator), scene_(allocator), candidates_(allocator),
          words_(allocator), table_(allocator), flags_(allocator), items_(allocator),
          expected_(allocator) {
    }

    bool Open() noexcept;
    // comparesDepth가 거짓이면 목록만 견준다. capacity가 0이 아니면 목록의 용량을 그만큼으로
    // 줄인다.
    bool RunFrame(bool comparesDepth, uint32 capacity = 0) noexcept;
    void CheckGrowth() noexcept;
    void Close() noexcept;

private:
    bool OpenShaders() noexcept;
    bool AddScene() noexcept;
    bool BuildCandidates() noexcept;
    bool AddPasses(const render::SceneGpuFrame& frame) noexcept;
    bool AddDraws(const render::SceneGpuFrame& frame, const render::VirtualShadowPageBuffers& pages,
                  render::GraphBufferView scene,
                  const render::VirtualShadowMeshList& list) noexcept;
    bool UploadMesh(render::RenderGraph& graph, DrawRecord& record) noexcept;
    bool ReadList() noexcept;
    void CompareList() noexcept;

    PolyteTestLog& test_;
    Allocator& allocator_;
    render::ShaderSet& shaders_;
    PolyteTestRenderer renderer_;
    VirtualShadowTestStage stage_;
    render::VirtualShadowMeshGpu meshes_;
    uint32 vertexEntry_ = 0;
    uint32 pixelEntry_ = 0;
    render::SharedConstantSlotMap slotMap_;
    UniquePtr<render::ShaderResourceMap> meshMap_;
    UniquePtr<render::ShaderResourceMap> poolMap_;
    PolyteTestShape shape_;
    Array<ShaderFloat4> scene_;
    ShaderFloat4 groups_[render::InstanceGroupFloat4Count] = {};
    PolyteShadowSphere spheres_[InstanceCount];
    // 이 프레임의 그리기다.
    Array<render::VirtualShadowMeshCandidate> candidates_;
    render::VirtualShadowMeshLight lights_[VirtualShadowTestLightCount];
    shader::ShaderFloat3 camera_{};
    render::VirtualShadowMeshTemplate templates_[DrawCount];
    render::VirtualShadowMeshDrawView draws_;
    uint32 capacity_ = 0;
    uint32 drawFailures_ = 0;
    // 그래프가 끝난 뒤에 읽는 것이다.
    render::RenderHandle argumentsHandle_;
    render::RenderHandle instancesHandle_;
    render::RenderHandle tableHandle_;
    render::RenderHandle flagsHandle_;
    Array<uint32> words_;
    Array<uint32> table_;
    Array<uint32> flags_;
    Array<VirtualShadowMeshReferenceItem> items_;
    Array<VirtualShadowMeshReferenceItem> expected_;
    // 넘친 프레임에 꼭 있어야 했던 항목의 수다.
    uint32 overflowItems_ = 0;
    PolyteShadowTally total_;
    // 창 크기마다 지금까지 그린 항목의 수다.
    uint32 sizes_[VirtualShadowMeshWindowSizes] = {};
};

bool MeshRun::OpenShaders() noexcept {
    const uint64 vertexInput = render::StaticMeshVertexInputName.hash;
    auto vertex = shaders_.FindEntry(render::VirtualShadowDepthVertexType.hash, vertexInput);
    auto pixel = shaders_.FindEntry(render::VirtualShadowDepthPixelType.hash, vertexInput);
    if (!test_.Check(vertex && pixel, "the mesh depth shaders are in the engine set")) {
        return false;
    }

    vertexEntry_ = vertex.Value();
    pixelEntry_ = pixel.Value();
    const shader::ShaderBindingLayout* const stages[] = {shaders_.BindingLayout(vertexEntry_),
                                                         shaders_.BindingLayout(pixelEntry_)};
    const char* reason = nullptr;
    auto slotMap = render::SharedConstantSlotMap::Build(shaders::Host().SharedConstantSlots(),
                                                        stages, &reason);
    auto mesh = render::ShaderResourceMap::Build(
        allocator_, shader::ShaderParameterLayoutOf<render::MeshPassParameters>(), stages,
        BindingNames(), &reason, &IsPoolResource);
    auto pool = render::ShaderResourceMap::Build(
        allocator_, shader::ShaderParameterLayoutOf<render::VirtualShadowDrawParameters>(), stages,
        BindingNames(), &reason, &IsMeshResource);
    if (!test_.Check(slotMap && mesh && pool, "the mesh depth shaders have their resources")) {
        printf("    %s\n", reason != nullptr ? reason : "no reason");
        return false;
    }

    slotMap_ = slotMap.Value();
    auto meshMap = UniquePtr<render::ShaderResourceMap>::TryMake(allocator_, Move(mesh.Value()));
    auto poolMap = UniquePtr<render::ShaderResourceMap>::TryMake(allocator_, Move(pool.Value()));
    if (!test_.Check(meshMap && poolMap, "the resource maps allocate")) {
        return false;
    }

    meshMap_ = Move(meshMap.Value());
    poolMap_ = Move(poolMap.Value());
    return true;
}

bool MeshRun::Open() noexcept {
    return stage_.Open(shaders_) && OpenShaders() &&
           test_.Check(meshes_.Open(shaders_).IsOk(), "the mesh list shaders open") &&
           test_.Check(shape_.MakeSphere(64, 128) && AddScene(), "the instances are written");
}

bool MeshRun::AddScene() noexcept {
    const Mat4d turn = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7));
    const Vec3d base = PolytePlace(0.0, 0.0);
    groups_[render::InstanceGroupDistanceFloat4].w =
        static_cast<float>(GroupDistance * GroupDistance);
    for (uint32 row = 0; row < InstanceCount; ++row) {
        const MeshInstance& instance = MeshInstances[row];
        const double size = math::Abs(instance.scale);
        PolyteShadowSphere& sphere = spheres_[row];
        sphere.center = base + instance.offset;
        sphere.radius = 100.0 * size;
        sphere.still = instance.still;
        sphere.slack = instance.slack;
        sphere.missing = instance.missing;
        // 방향광만 화면의 카메라에서 거리를 잰다.
        sphere.localOnly = instance.grouped && instance.offset.Length() > GroupDistance;
        const Mat4d linear = Mat4d::Scale(Vec3d(instance.scale, size, size)) * turn;
        if (!AppendPolyteInstance(scene_, linear, sphere.center, 0)) {
            return false;
        }

        // 묶음 번호 + 1이다.
        scene_[usize{row} * render::GpuSceneInstanceFloat4Count +
               render::GpuSceneBoundsExtentFloat4]
            .w = instance.grouped ? 1.0f : 0.0f;
    }

    uint32 first = 0;
    for (uint32 section = 0; section < PolyteTestShape::SectionCount; ++section) {
        uint32 count = 0;
        for (const uint16 of : shape_.sections) {
            count += of == section ? 3u : 0u;
        }

        templates_[UprightDraw + section].indexCount = count;
        templates_[UprightDraw + section].firstIndex = first;
        templates_[MirroredDraw + section] = templates_[UprightDraw + section];
        first += count;
    }

    return true;
}

bool MeshRun::BuildCandidates() noexcept {
    candidates_.Clear();
    bool ok = true;
    for (uint32 light = 0; light < VirtualShadowTestLightCount; ++light) {
        const uint32 number = stage_.LightNumber(light);
        lights_[light].firstMap = stage_.Maps().FirstMap(number);
        lights_[light].firstCamera = 0;
        lights_[light].cameraCount = light == VirtualShadowTestSun ? 1u : 0u;
        for (uint32 row = 0; row < InstanceCount; ++row) {
            const PolyteShadowSphere& sphere = spheres_[row];
            render::VirtualShadowMeshCandidate candidate;
            candidate.row = row | (sphere.still ? polyte_layout::PolyteDrawsStatic : 0u);
            candidate.light = light;
            candidate.maps = render::VirtualShadowMapsTouching(stage_.MapsOf(light), sphere.center,
                                                               sphere.radius);
            candidate.firstDraw = MeshInstances[row].missing       ? MissingDraw
                                  : MeshInstances[row].scale < 0.0 ? MirroredDraw
                                                                   : UprightDraw;
            candidate.drawCount = MeshInstances[row].missing ? 1u : PolyteTestShape::SectionCount;
            ok = ok && (candidate.maps == 0 || candidates_.TryPushBack(candidate).IsOk());
        }
    }

    draws_.candidates = candidates_.View();
    draws_.drawLists = Span<const uint32>(DrawLists);
    draws_.lights = Span<const render::VirtualShadowMeshLight>(lights_);
    draws_.cameras = Span<const shader::ShaderFloat3>(&camera_, 1);
    draws_.drawCount = DrawCount;
    return test_.Check(ok && !candidates_.IsEmpty(), "the candidates are listed");
}

bool MeshRun::UploadMesh(render::RenderGraph& graph, DrawRecord& record) noexcept {
    graphics::BufferDesc vertices;
    vertices.size = shape_.positions.Size() * sizeof(Vec3);
    vertices.usage = graphics::BufferUsage::Vertex;
    graphics::BufferDesc indices;
    indices.size = shape_.indices.Size() * sizeof(uint32);
    indices.usage = graphics::BufferUsage::Index;
    auto vertexBuffer = graph.CreateBuffer(vertices, "SelfTestVertices");
    auto indexBuffer = graph.CreateBuffer(indices, "SelfTestIndices");
    if (!vertexBuffer || !indexBuffer) {
        return false;
    }

    record.vertices = vertexBuffer.Value();
    record.indices = indexBuffer.Value();
    return graph
               .UploadBuffer(record.vertices, Span<const uint8>(reinterpret_cast<const uint8*>(
                                                                    shape_.positions.Data()),
                                                                vertices.size))
               .IsOk() &&
           graph
               .UploadBuffer(record.indices, Span<const uint8>(reinterpret_cast<const uint8*>(
                                                                   shape_.indices.Data()),
                                                               indices.size))
               .IsOk();
}

bool MeshRun::AddDraws(const render::SceneGpuFrame& frame,
                       const render::VirtualShadowPageBuffers& pages, render::GraphBufferView scene,
                       const render::VirtualShadowMeshList& list) noexcept {
    render::RenderGraph& graph = frame.graph;
    DrawRecord record;
    if (!test_.Check(UploadMesh(graph, record), "the mesh is uploaded")) {
        return false;
    }

    graphics::VertexAttribute attribute;
    attribute.location = render::RenderMeshPositionLocation;
    attribute.format = graphics::VertexFormat::Float3;
    graphics::VertexStream stream;
    stream.stride = sizeof(Vec3);
    render::GraphicsPipelineRequest request;
    request.set = &shaders_;
    request.vertexEntry = vertexEntry_;
    request.pixelEntry = pixelEntry_;
    request.state.layout.attributes = Span<const graphics::VertexAttribute>(&attribute, 1);
    request.state.layout.streams = Span<const graphics::VertexStream>(&stream, 1);
    request.state.topology = graphics::PrimitiveTopology::TriangleList;
    request.state.raster = render::BackFaceCull();
    request.state.drawConstantBytes = sizeof(render::MeshDrawConstants);
    request.state.bindings = BindingNames();
    auto upright = frame.cache.FindOrCreate(request);
    request.state.raster = render::FrontFaceCull();
    auto mirrored = frame.cache.FindOrCreate(request);
    if (!test_.Check(upright && mirrored, "the mesh depth pipelines are created")) {
        return false;
    }

    graphics::TextureViewDesc depthsDesc;
    depthsDesc.dimension = graphics::TextureViewDimension::Texture2DArray;
    depthsDesc.mipCount = 1;
    depthsDesc.access = graphics::ViewAccess::ReadWrite;
    graphics::BufferViewDesc tableDesc;
    tableDesc.kind = graphics::BufferViewKind::Raw;
    auto depths = graph.CreateTextureView(pages.depths, depthsDesc);
    auto table = graph.CreateBufferView(pages.table, tableDesc);
    auto* const mesh = graph.AllocateParameters<render::MeshPassParameters>();
    auto* const pool = graph.AllocateParameters<render::VirtualShadowDrawParameters>();
    if (!test_.Check(depths && table && mesh != nullptr && pool != nullptr,
                     "the draw resources are made")) {
        return false;
    }

    mesh->sceneResources.instanceData.view = scene;
    mesh->sceneResources.instanceIndices.view = list.instances;
    pool->virtualShadowMaps.view = pages.maps;
    pool->virtualShadowTable.view = table.Value();
    pool->virtualShadowDepths.view = depths.Value();
    record.upright = upright.Value();
    record.mirrored = mirrored.Value();
    record.slotMap = &slotMap_;
    record.meshMap = meshMap_.Get();
    record.poolMap = poolMap_.Get();
    record.bindings = &stage_.Bindings();
    record.mesh = mesh;
    record.pool = pool;
    record.arguments = list.arguments;
    record.failures = &drawFailures_;
    constexpr uint32 LargestWindow = VirtualShadowLargeWindowPages * VirtualShadowPageTexels;
    render::GraphPassAccesses accesses(graph);
    accesses.EmptyTarget({LargestWindow, LargestWindow})
        .Buffer(record.vertices, graphics::ResourceAccess::VertexOrIndex)
        .Buffer(record.indices, graphics::ResourceAccess::VertexOrIndex)
        .Buffer(record.arguments, graphics::ResourceAccess::IndirectArgs)
        .BufferView(scene, graphics::ResourceAccess::SrvGraphics)
        .BufferView(list.instances, graphics::ResourceAccess::SrvGraphics)
        .BufferView(pages.maps, graphics::ResourceAccess::SrvGraphics)
        .BufferView(table.Value(), graphics::ResourceAccess::SrvGraphics)
        .TextureView(depths.Value(), graphics::ResourceAccess::UavGraphics);
    auto added = graph.AddPass(
        DrawPassName, render::GraphPassKind::Raster, render::GraphPassFlags::None, accesses,
        [record](render::GraphPassContext& pass) noexcept { ExecuteDraws(pass, record); });
    return test_.Check(added.IsOk(), "the draws are recorded");
}

bool MeshRun::AddPasses(const render::SceneGpuFrame& frame) noexcept {
    render::RenderGraph& graph = frame.graph;
    meshes_.RequestReadback(frame);
    const render::VirtualShadowPageBuffers* const pages = stage_.AddPages(frame);
    if (pages == nullptr) {
        return false;
    }

    auto scene = render::UploadFloat4Buffer(graph, scene_.View(), "SelfTestScene");
    auto groups =
        render::UploadFloat4Buffer(graph, Span<const ShaderFloat4>(groups_), "SelfTestGroups");
    if (!test_.Check(scene && groups && meshes_.BeginFrame(frame, 1), "the mesh frame begins")) {
        return false;
    }

    render::VirtualShadowMeshViewInputs inputs;
    inputs.draws = draws_;
    inputs.templates = Span<const render::VirtualShadowMeshTemplate>(templates_);
    inputs.scene = scene.Value();
    inputs.instanceGroups = groups.Value();
    inputs.pages = pages;
    inputs.poolPages = VirtualShadowTestStage::PoolPages;
    inputs.camera = stage_.View().cameraLocation;
    inputs.scans = &stage_.Scans();
    capacity_ = meshes_.Capacity();
    auto list = meshes_.AddView(frame, inputs);
    if (!test_.Check(list.IsOk(), "the mesh list is made") ||
        !AddDraws(frame, *pages, scene.Value(), list.Value()) || !stage_.EndPages(frame)) {
        return false;
    }

    const auto exportBuffer = [&graph](render::GraphBuffer buffer,
                                       render::RenderHandle& out) noexcept {
        auto exported = graph.ExportBuffer(buffer, graphics::ResourceAccess::CopySource);
        out = exported ? exported.Value() : render::RenderHandle{};
        return exported.IsOk();
    };
    return test_.Check(
        meshes_.EndFrame(frame).IsOk() && exportBuffer(list.Value().arguments, argumentsHandle_) &&
            exportBuffer(list.Value().instanceBuffer, instancesHandle_) &&
            exportBuffer(pages->table, tableHandle_) && exportBuffer(pages->flags, flagsHandle_),
        "the mesh frame ends");
}

// 자리마다의 인자와 항목을 읽어 items_에 모은다. 용량을 벗어난 자리는 거짓이다.
bool MeshRun::ReadList() noexcept {
    constexpr uint32 ArgumentWords =
        VirtualShadowMeshDrawArguments + SlotCount * VirtualShadowMeshDrawArgumentWords;
    constexpr uint32 HeadWords = SlotCount * VirtualShadowMeshHeadWords;
    uint32 arguments[ArgumentWords] = {};
    const usize instanceWords = HeadWords + usize{capacity_} * VirtualShadowMeshInstanceWords;
    if (!test_.Check(words_.TryResize(instanceWords).IsOk() &&
                         renderer_.ReadWords(argumentsHandle_, 0, Span<uint32>(arguments)) &&
                         renderer_.ReadWords(instancesHandle_, 0,
                                             Span<uint32>(words_.Data(), instanceWords)),
                     "the mesh list reads back")) {
        return false;
    }

    items_.Clear();
    uint32 broken = 0;
    for (uint32 slot = 0; slot < SlotCount; ++slot) {
        const uint32* const draw =
            arguments + VirtualShadowMeshDrawArguments + slot * VirtualShadowMeshDrawArgumentWords;
        const uint32* const head = &words_[usize{slot} * VirtualShadowMeshHeadWords];
        const render::VirtualShadowMeshTemplate& source =
            templates_[slot / VirtualShadowMeshWindowSizes];
        const uint32 count = draw[1];
        const bool fits =
            head[0] >= HeadWords && count <= capacity_ &&
            uint64{head[0]} + uint64{count} * VirtualShadowMeshInstanceWords <= instanceWords;
        if (!fits || draw[0] != source.indexCount || draw[2] != source.firstIndex || draw[3] != 0 ||
            draw[4] != 0 || head[1] != source.instances) {
            ++broken;
            continue;
        }

        sizes_[slot % VirtualShadowMeshWindowSizes] += count;
        for (uint32 index = 0; index < count; ++index) {
            const uint32* const words =
                &words_[head[0] + usize{index} * VirtualShadowMeshInstanceWords];
            if (!items_.TryPushBack({slot, words[0], words[1], words[2], true})) {
                return test_.Check(false, "the read items allocate");
            }
        }
    }

    return test_.Check(broken == 0, "each slot has its draw arguments and a range in the list");
}

bool IsBefore(const VirtualShadowMeshReferenceItem& left,
              const VirtualShadowMeshReferenceItem& right) noexcept {
    if (left.slot != right.slot) {
        return left.slot < right.slot;
    }

    if (left.row != right.row) {
        return left.row < right.row;
    }

    return left.window != right.window ? left.window < right.window : left.map < right.map;
}

void MeshRun::CompareList() noexcept {
    const usize tableWords = stage_.Maps().Blocks().Size() * VirtualShadowBlockCells;
    const bool read =
        table_.TryResize(tableWords).IsOk() && flags_.TryResize(stage_.Maps().FlagWords()).IsOk() &&
        renderer_.ReadWords(tableHandle_, 0, Span<uint32>(table_.Data(), table_.Size())) &&
        renderer_.ReadWords(flagsHandle_, 0, Span<uint32>(flags_.Data(), flags_.Size()));
    if (!test_.Check(read, "the page table reads back") || !ReadList()) {
        return;
    }

    render::VirtualShadowMeshReferenceInputs inputs;
    inputs.draws = draws_;
    inputs.camera = stage_.View().cameraLocation;
    inputs.maps = stage_.Maps().Maps();
    inputs.table = table_.View();
    inputs.flags = flags_.View();
    inputs.scene = scene_.View();
    inputs.instanceGroups = Span<const ShaderFloat4>(groups_);
    expected_.Clear();
    if (!test_.Check(render::BuildVirtualShadowMeshReference(inputs, expected_).IsOk(),
                     "the reference list is built")) {
        return;
    }

    items_.Sort(&IsBefore);
    uint32 certain = 0;
    uint32 missing = 0;
    uint32 extra = 0;
    usize next = 0;
    for (const VirtualShadowMeshReferenceItem& item : expected_) {
        while (next < items_.Size() && IsBefore(items_[next], item)) {
            ++extra;
            ++next;
        }

        const bool found = next < items_.Size() && !IsBefore(item, items_[next]);
        next += found ? 1u : 0u;
        certain += item.certain ? 1u : 0u;
        missing += item.certain && !found ? 1u : 0u;
    }

    extra += static_cast<uint32>(items_.Size() - next);
    const bool overflowed = certain > capacity_;
    printf("    %s %s: %zu list entries of at most %u, %u certain and %zu possible, missing %u, "
           "extra %u\n",
           test_.backend, test_.area, items_.Size(), capacity_, certain, expected_.Size(), missing,
           extra);
    (void)test_.Check(extra == 0, "the list has only entries of the reference");
    if (overflowed) {
        overflowItems_ = certain;
        (void)test_.Check(items_.Size() == capacity_, "a full list holds as much as it can");
    } else {
        (void)test_.Check(missing == 0, "the list has each entry of the reference");
    }
}

bool MeshRun::RunFrame(bool comparesDepth, uint32 capacity) noexcept {
    meshes_.Collect(renderer_.Device());
    if (capacity != 0) {
        meshes_.SetCapacity(capacity);
    }

    drawFailures_ = 0;
    bool ok = stage_.BeginFrame(Span<const PolyteShadowSphere>(spheres_)) && BuildCandidates();
    ok = ok && renderer_.RunFrame([this](const render::SceneGpuFrame& frame) noexcept {
        return AddPasses(frame);
    });
    if (ok) {
        (void)test_.Check(drawFailures_ == 0, "each draw binds its resources");
        CompareList();
    }

    if (ok && comparesDepth) {
        PolyteShadowTally tally;
        stage_.Compare(Span<const PolyteShadowSphere>(spheres_), tally);
        total_.covered += tally.covered;
        total_.coveredStatic += tally.coveredStatic;
        total_.clamped += tally.clamped;
    }

    render::RenderHandle* const handles[] = {&argumentsHandle_, &instancesHandle_, &tableHandle_,
                                             &flagsHandle_};
    for (render::RenderHandle* const handle : handles) {
        renderer_.Retire(*handle);
        *handle = render::RenderHandle{};
    }

    return test_.Check(renderer_.EndFrame(), "the arena resets") && ok;
}

void MeshRun::CheckGrowth() noexcept {
    (void)test_.Check(overflowItems_ > SmallCapacity, "a frame overflows the small list");
    (void)test_.Check(meshes_.Capacity() >= overflowItems_ && capacity_ >= overflowItems_,
                      "the list grows to hold what it lost");
}

void MeshRun::Close() noexcept {
    // 시험이 빈 채로 통과하지 않는다.
    (void)test_.Check(total_.covered > 100000 && total_.coveredStatic > 50000 &&
                          total_.clamped > 1000,
                      "the spheres cover enough texels");
    (void)test_.Check(sizes_[0] != 0 && sizes_[1] != 0, "more than one window size is drawn");
    meshes_.Release(renderer_.Device(), renderer_.Retired());
    stage_.Close();
    renderer_.Close();
}

} // namespace virtual_shadow_mesh_self_test

uint32 RunVirtualShadowMeshChecks(const char* name, graphics::Device& device,
                                  Allocator& allocator) noexcept {
    using namespace virtual_shadow_mesh_self_test;
    PolyteTestLog test;
    test.backend = name;
    test.area = "virtual shadow meshes";
    // 셰이더가 같은 장치에서만 컴파일된다(VirtualShadowShaderTypeDescs.h).
    if (!render::PolyteCapsOf(device).supported) {
        printf("  [NOT RUN] %s virtual shadow meshes: the device has no virtual shadows\n", name);
        return 0;
    }

    render::ShaderSet* const set = shaders::ActiveSet();
    if (!test.Check(set != nullptr, "the active engine shader set is ready")) {
        return test.failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    {
        MeshRun run(test, device, allocator, *set);
        bool ok = run.Open();
        for (uint32 frame = 0; ok && frame < DrawFrames; ++frame) {
            ok = run.RunFrame(true);
        }

        // 넘친 목록은 정적 층의 페이지를 비워 두므로 그 뒤로는 깊이를 보지 않는다.
        ok = ok && run.RunFrame(false, SmallCapacity);
        for (uint32 frame = 0; ok && frame < GrowthFrames; ++frame) {
            ok = run.RunFrame(false);
        }

        if (ok) {
            run.CheckGrowth();
        }

        run.Close();
    }

    (void)test.Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return test.failures;
}
#else
uint32 RunVirtualShadowMeshChecks(const char* name, graphics::Device&, Allocator&) noexcept {
    printf("  [NOT RUN] %s virtual shadow meshes: this build has no Polyte builder\n", name);
    return 0;
}
#endif

} // namespace sandbox
