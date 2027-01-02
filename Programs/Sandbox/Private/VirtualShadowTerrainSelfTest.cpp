#include "VirtualShadowTerrainSelfTest.h"

#include <stdio.h>

#if SANDBOX_POLYTE_BUILD
#include "PolyteTestRenderer.h"
#include "SandboxShaders.h"
#include "VirtualShadowPlaneCheck.h"
#include "VirtualShadowTestPass.h"
#include "VirtualShadowTestStage.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Graphics/ShaderBindings.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/InstanceRunBatcher.h>
#include <Renderer/MaterialVertexLayout.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainRecord.h>
#include <Renderer/TerrainSharedGeometry.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowMeshGpu.h>
#include <Renderer/VirtualShadowMeshInputs.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/InstanceGroupLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/TerrainRecordLayout.h>
#include <Shared/VirtualShadowMeshLayout.h>
#endif

namespace sandbox {

using namespace rocks;

#if SANDBOX_POLYTE_BUILD
namespace virtual_shadow_terrain_self_test {

using namespace render::virtual_shadow_layout;
using shader::ShaderFloat4;

TraceScopeName DrawPassName("SelfTest.VirtualShadowTerrain");

constexpr uint32 DrawFrames = VirtualShadowTestStage::MinFrames;
constexpr uint32 TileCount = VirtualShadowTestPlane::SideTiles * VirtualShadowTestPlane::SideTiles;
constexpr uint32 SubsectionQuads = 7;
constexpr uint32 SubsectionVertices = SubsectionQuads + 1;
constexpr uint32 Subsections = 2;
constexpr uint32 TileQuads = SubsectionQuads * Subsections;
constexpr uint32 HeightmapSide = SubsectionVertices * Subsections;
constexpr double QuadSize = 40.0;
constexpr double TileSize = QuadSize * TileQuads;
// 칸 하나마다 오르는 높이(cm)다. heightmap의 값 하나가 1 cm다.
constexpr int32 RiseX = 8;
constexpr int32 RiseY = -4;
constexpr double HeightUnit = 128.0;
constexpr int32 HeightZero = 32768;
// 끝 조각만 동적 층에 그린다.
constexpr uint32 StillTiles = 0b0111u;
// LOD 블록(칸마다 float 하나)이 float4 하나에 들고 레코드가 뒤따른다.
constexpr uint32 FirstRecord = 1;
constexpr uint32 DrawLists[TileCount] = {0, 1, 2, 3};

struct TerrainRecordArguments {
    graphics::PipelineHandle pipeline;
    VirtualShadowTestPassValues values;
    render::GraphBuffer vertices;
    render::GraphBuffer indices;
    render::GraphTexture heightmap;
    uint32 heightmapSlot = 0;
    uint32 samplerSlot = 0;
};

void ExecuteDraws(render::GraphPassContext& pass, const TerrainRecordArguments& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Point;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    for (uint32 size = 0; size < VirtualShadowMeshWindowSizes; ++size) {
        VirtualShadowTestPass::SetWindow(commands, size);
        for (uint32 tile = 0; tile < TileCount; ++tile) {
            const uint32 slot = tile * VirtualShadowMeshWindowSizes + size;
            commands.SetPipeline(record.pipeline);
            render::MeshDrawConstants constants{};
            constants.vertexInputRecord = FirstRecord + tile * render::TerrainRecordFloat4Count;
            if (!VirtualShadowTestPass::Bind(pass, record.values, slot, constants)) {
                continue;
            }

            commands.SetTexture(graphics::ShaderStage::Vertex, record.heightmapSlot,
                                pass.Texture(record.heightmap));
            if (!commands.SetSampler(graphics::ShaderStage::Vertex, record.samplerSlot, &sampler)) {
                ++*record.values.failures;
                continue;
            }

            const graphics::VertexBufferBinding stream{pass.Buffer(record.vertices), 0};
            commands.SetVertexBuffers(0, Span<const graphics::VertexBufferBinding>(&stream, 1));
            commands.SetIndexBuffer(pass.Buffer(record.indices), graphics::IndexFormat::UInt16, 0);
            commands.DrawIndexedIndirect(pass.Buffer(record.values.list.arguments),
                                         render::VirtualShadowMeshArgumentOffset(slot));
        }
    }
}

class TerrainRun {
public:
    TerrainRun(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
               render::ShaderSet& shaders) noexcept
        : test_(test), shaders_(shaders), renderer_(test, device, allocator, shaders),
          stage_(test, renderer_, allocator), pass_(test, allocator), meshes_(allocator),
          geometry_(allocator), scene_(allocator), runs_(allocator), groups_(allocator) {
    }

    bool Open() noexcept;
    bool RunFrame() noexcept;
    void Close() noexcept;

private:
    bool AddTiles() noexcept;
    void FillHeightmap() noexcept;
    bool BuildRuns() noexcept;
    bool AddPasses(const render::SceneGpuFrame& frame) noexcept;
    bool UploadTerrain(render::RenderGraph& graph, TerrainRecordArguments& record) noexcept;
    bool AddDraws(const render::SceneGpuFrame& frame, const render::VirtualShadowPageBuffers& pages,
                  render::GraphBufferView scene,
                  const render::VirtualShadowMeshList& list) noexcept;

    PolyteTestLog& test_;
    render::ShaderSet& shaders_;
    PolyteTestRenderer renderer_;
    VirtualShadowTestStage stage_;
    VirtualShadowTestPass pass_;
    render::VirtualShadowMeshGpu meshes_;
    uint32 heightmapSlot_ = 0;
    uint32 samplerSlot_ = 0;
    VirtualShadowTestPlane plane_;
    render::TerrainSharedGeometry geometry_;
    // R과 G가 높이의 위와 아래 byte다.
    uint8 heightmap_[HeightmapSide * HeightmapSide * 4] = {};
    ShaderFloat4 terrainData_[FirstRecord + TileCount * render::TerrainRecordFloat4Count] = {};
    Array<ShaderFloat4> scene_;
    // 조각을 감싸는 구다.
    PolyteShadowSphere bounds_[TileCount];
    render::InstanceRunBatcher runs_;
    Array<render::VirtualShadowMeshGroup> groups_;
    render::VirtualShadowMeshLight lights_[VirtualShadowTestLightCount];
    render::VirtualShadowMeshTemplate templates_[TileCount];
    render::VirtualShadowMeshDrawView draws_;
    uint32 drawFailures_ = 0;
    VirtualShadowPlaneTally tally_;
};

bool TerrainRun::Open() noexcept {
    if (!stage_.Open(shaders_) || !pass_.Open(shaders_, render::TerrainVertexInputName.hash)) {
        return false;
    }

    auto heightmap = graphics::FindTextureSlot(pass_.VertexLayout(), "TerrainHeightmap");
    auto sampler = graphics::FindSamplerSlot(pass_.VertexLayout(), "TerrainHeightmapSampler");
    if (!test_.Check(heightmap && sampler, "the terrain shader reads the heightmap")) {
        return false;
    }

    heightmapSlot_ = heightmap.Value();
    samplerSlot_ = sampler.Value();
    FillHeightmap();
    return test_.Check(meshes_.Open(shaders_).IsOk(), "the mesh list shaders open") &&
           test_.Check(
               render::BuildTerrainSharedGeometry(SubsectionQuads, Subsections, geometry_).IsOk() &&
                   !geometry_.use32BitIndices && AddTiles(),
               "the terrain is written");
}

// 조각의 높이는 모두 같고, 조각의 자리가 높이를 이어 준다. subsection의 이웃한 변은 같은 정점을 두
// 번 갖는다.
void TerrainRun::FillHeightmap() noexcept {
    for (uint32 y = 0; y < HeightmapSide; ++y) {
        for (uint32 x = 0; x < HeightmapSide; ++x) {
            const int32 quadX = static_cast<int32>(x - x / SubsectionVertices);
            const int32 quadY = static_cast<int32>(y - y / SubsectionVertices);
            const uint32 height = static_cast<uint32>(HeightZero + RiseX * quadX + RiseY * quadY);
            uint8* const texel = &heightmap_[(y * HeightmapSide + x) * 4];
            texel[0] = static_cast<uint8>(height >> 8);
            texel[1] = static_cast<uint8>(height & 0xffu);
            texel[2] = 128;
            texel[3] = 128;
        }
    }
}

bool TerrainRun::AddTiles() noexcept {
    plane_.corner = PolytePlace(0.0, 0.0) + Vec3d(-TileSize, -TileSize, -306.0);
    plane_.tileSize = TileSize;
    plane_.slope = Vec2d(RiseX / QuadSize, RiseY / QuadSize);
    plane_.stillTiles = StillTiles;
    plane_.push = static_cast<double>(VirtualShadowTerrainPush);
    const Mat4d linear = Mat4d::Scale(Vec3d(QuadSize, QuadSize, HeightUnit));
    render::TerrainLodGroup group;
    group.size = IntVec2(VirtualShadowTestPlane::SideTiles, VirtualShadowTestPlane::SideTiles);
    // 조각 안에서 높이의 가운데와 반폭(cm)이다.
    const double middle = 0.5 * TileQuads * (RiseX + RiseY);
    const double half = 0.5 * TileQuads * (RiseX - RiseY);
    for (uint32 tile = 0; tile < TileCount; ++tile) {
        const uint32 tileX = tile % VirtualShadowTestPlane::SideTiles;
        const uint32 tileY = tile / VirtualShadowTestPlane::SideTiles;
        const Vec3d offset(TileSize * tileX, TileSize * tileY, 0.0);
        const Vec3d place = plane_.corner + offset +
                            Vec3d(0.0, 0.0, plane_.slope.x * offset.x + plane_.slope.y * offset.y);
        if (!AppendPolyteInstance(scene_, linear, place, 0)) {
            return false;
        }

        // 상자는 local 좌표다.
        ShaderFloat4* const entry = &scene_[usize{tile} * render::GpuSceneInstanceFloat4Count];
        const float halfQuads = 0.5f * TileQuads;
        entry[render::GpuSceneBoundsCenterFloat4] = {halfQuads, halfQuads,
                                                     static_cast<float>(middle / HeightUnit), 0.0f};
        entry[render::GpuSceneBoundsExtentFloat4] = {halfQuads, halfQuads,
                                                     static_cast<float>(half / HeightUnit), 0.0f};
        PolyteShadowSphere& bounds = bounds_[tile];
        bounds.center = place + Vec3d(0.5 * TileSize, 0.5 * TileSize, middle);
        bounds.radius = Vec3d(0.5 * TileSize, 0.5 * TileSize, half).Length();
        render::TerrainRenderDesc desc;
        desc.componentSizeQuads = TileQuads;
        desc.subsectionSizeQuads = SubsectionQuads;
        desc.numSubsections = Subsections;
        desc.heightmapSize = IntVec2(HeightmapSide, HeightmapSide);
        desc.heightmapScaleBias = Vec4(1.0f / HeightmapSide, 1.0f / HeightmapSide, 0.0f, 0.0f);
        desc.gridCoord = IntVec2(static_cast<int32>(tileX), static_cast<int32>(tileY));
        desc.lastLodIndex = render::TerrainMaxLodIndex(SubsectionQuads);
        render::PackTerrainRecord(
            desc, group, tile,
            &terrainData_[FirstRecord + tile * render::TerrainRecordFloat4Count]);
        templates_[tile].indexCount = geometry_.lods[0].count;
        templates_[tile].firstIndex = geometry_.lods[0].first;
    }

    return true;
}

bool TerrainRun::BuildRuns() noexcept {
    runs_.Clear();
    groups_.Clear();
    bool ok = true;
    for (uint32 light = 0; light < VirtualShadowTestLightCount; ++light) {
        lights_[light] = {};
        lights_[light].firstMap = stage_.Maps().FirstMap(stage_.LightNumber(light));
        for (uint32 tile = 0; tile < TileCount; ++tile) {
            render::VirtualShadowMeshGroup group;
            group.flags = (StillTiles >> tile & 1u) != 0 ? polyte_layout::PolyteDrawsStatic : 0u;
            group.light = light;
            group.firstDraw = tile;
            group.drawCount = 1;
            const uint32 maps = render::VirtualShadowMapsTouching(
                stage_.MapsOf(light), bounds_[tile].center, bounds_[tile].radius);
            const uint32 index = static_cast<uint32>(groups_.Size());
            ok = ok && (maps == 0 || (groups_.TryPushBack(group).IsOk() &&
                                      runs_.Add(tile, 1, index, maps).IsOk()));
        }
    }

    ok = ok && runs_.Finish().IsOk();
    draws_.batches = runs_.Batches();
    draws_.runs = runs_.Runs();
    draws_.groups = groups_.View();
    draws_.drawLists = Span<const uint32>(DrawLists);
    draws_.lights = Span<const render::VirtualShadowMeshLight>(lights_);
    draws_.drawCount = TileCount;
    return test_.Check(ok && !groups_.IsEmpty(), "the tiles are listed");
}

bool TerrainRun::UploadTerrain(render::RenderGraph& graph,
                               TerrainRecordArguments& record) noexcept {
    graphics::BufferDesc vertices;
    vertices.size = geometry_.vertices.Size();
    vertices.usage = graphics::BufferUsage::Vertex;
    graphics::BufferDesc indices;
    indices.size = geometry_.indices.Size();
    indices.usage = graphics::BufferUsage::Index;
    graphics::TextureDesc heightmap;
    heightmap.width = HeightmapSide;
    heightmap.height = HeightmapSide;
    heightmap.format = graphics::PixelFormat::RGBA8Unorm;
    heightmap.usage = graphics::TextureUsage::Sampled;
    auto vertexBuffer = graph.CreateBuffer(vertices, "SelfTestTerrainVertices");
    auto indexBuffer = graph.CreateBuffer(indices, "SelfTestTerrainIndices");
    auto texture = graph.CreateTexture(heightmap, "SelfTestHeightmap");
    if (!vertexBuffer || !indexBuffer || !texture) {
        return false;
    }

    record.vertices = vertexBuffer.Value();
    record.indices = indexBuffer.Value();
    record.heightmap = texture.Value();
    return graph.UploadBuffer(record.vertices, geometry_.vertices.View()).IsOk() &&
           graph.UploadBuffer(record.indices, geometry_.indices.View()).IsOk() &&
           graph.UploadTexture(record.heightmap, 0, Span<const uint8>(heightmap_)).IsOk();
}

bool TerrainRun::AddDraws(const render::SceneGpuFrame& frame,
                          const render::VirtualShadowPageBuffers& pages,
                          render::GraphBufferView scene,
                          const render::VirtualShadowMeshList& list) noexcept {
    render::RenderGraph& graph = frame.graph;
    TerrainRecordArguments record;
    auto terrainData = render::UploadFloat4Buffer(graph, Span<const ShaderFloat4>(terrainData_),
                                                  "SelfTestTerrainData");
    if (!test_.Check(UploadTerrain(graph, record) && terrainData, "the terrain is uploaded")) {
        return false;
    }

    render::MaterialVertexLayout layout;
    render::BuildTerrainVertexLayout(layout);
    auto pipeline = pass_.FindPipeline(
        frame.cache,
        Span<const graphics::VertexAttribute>(layout.attributes, layout.attributeCount),
        Span<const graphics::VertexStream>(layout.streams, layout.streamCount),
        render::BackFaceCull());
    if (!test_.Check(pipeline.IsOk(), "the terrain depth pipeline is created") ||
        !pass_.MakeValues(graph, pages, list, scene, stage_.Bindings(), record.values)) {
        return false;
    }

    record.pipeline = pipeline.Value();
    record.values.failures = &drawFailures_;
    record.values.mesh->sceneResources.terrainData.view = terrainData.Value();
    record.heightmapSlot = heightmapSlot_;
    record.samplerSlot = samplerSlot_;
    render::GraphPassAccesses accesses(graph);
    VirtualShadowTestPass::Declare(accesses, record.values);
    accesses.Buffer(record.vertices, graphics::ResourceAccess::VertexOrIndex)
        .Buffer(record.indices, graphics::ResourceAccess::VertexOrIndex)
        .BufferView(terrainData.Value(), graphics::ResourceAccess::SrvGraphics)
        .Texture(record.heightmap, graphics::ResourceAccess::SrvGraphics);
    auto added = graph.AddPass(
        DrawPassName, render::GraphPassKind::Raster, render::GraphPassFlags::None, accesses,
        [record](render::GraphPassContext& pass) noexcept { ExecuteDraws(pass, record); });
    return test_.Check(added.IsOk(), "the draws are recorded");
}

bool TerrainRun::AddPasses(const render::SceneGpuFrame& frame) noexcept {
    render::RenderGraph& graph = frame.graph;
    meshes_.RequestReadback(frame);
    const render::VirtualShadowPageBuffers* const pages = stage_.AddPages(frame);
    if (pages == nullptr) {
        return false;
    }

    const ShaderFloat4 noGroups[render::InstanceGroupFloat4Count] = {};
    auto scene = render::UploadFloat4Buffer(graph, scene_.View(), "SelfTestScene");
    auto groups =
        render::UploadFloat4Buffer(graph, Span<const ShaderFloat4>(noGroups), "SelfTestGroups");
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
    auto list = meshes_.AddView(frame, inputs);
    return test_.Check(list.IsOk(), "the terrain list is made") &&
           AddDraws(frame, *pages, scene.Value(), list.Value()) && stage_.EndPages(frame) &&
           test_.Check(meshes_.EndFrame(frame).IsOk(), "the mesh frame ends");
}

bool TerrainRun::RunFrame() noexcept {
    meshes_.Collect(renderer_.Device());
    drawFailures_ = 0;
    bool ok = stage_.BeginFrame(Span<const PolyteShadowSphere>(bounds_)) && BuildRuns();
    ok = ok && renderer_.RunFrame([this](const render::SceneGpuFrame& frame) noexcept {
        return AddPasses(frame);
    });
    if (ok) {
        (void)test_.Check(drawFailures_ == 0, "each draw binds its resources");
        const uint32 wrong = tally_.wrong;
        VirtualShadowPlaneCheck check(plane_, tally_);
        const uint32 pages = stage_.VisitPages(check);
        printf(
            "    %s %s: %u pages, so far %u texels, %u covered (%u static, %u local), wrong %u\n",
            test_.backend, test_.area, pages, tally_.texels, tally_.covered, tally_.coveredStatic,
            tally_.coveredLocal, tally_.wrong);
        (void)test_.Check(tally_.wrong == wrong, "the depth of each page matches the plane");
    }

    return test_.Check(renderer_.EndFrame(), "the arena resets") && ok;
}

void TerrainRun::Close() noexcept {
    // 시험이 빈 채로 통과하지 않는다.
    (void)test_.Check(tally_.coveredStatic > 50000 && tally_.coveredLocal > 50000 &&
                          tally_.covered > tally_.coveredLocal + 50000 &&
                          tally_.texels > tally_.covered,
                      "the terrain covers enough texels of both kinds of maps");
    meshes_.Release(renderer_.Device(), renderer_.Retired());
    stage_.Close();
    renderer_.Close();
}

} // namespace virtual_shadow_terrain_self_test

uint32 RunVirtualShadowTerrainChecks(const char* name, graphics::Device& device,
                                     Allocator& allocator) noexcept {
    using namespace virtual_shadow_terrain_self_test;
    PolyteTestLog test;
    test.backend = name;
    test.area = "virtual shadow terrain";
    // 셰이더가 같은 장치에서만 컴파일된다(VirtualShadowShaderTypeDescs.h).
    if (!render::PolyteCapsOf(device).supported) {
        printf("  [NOT RUN] %s virtual shadow terrain: the device has no virtual shadows\n", name);
        return 0;
    }

    render::ShaderSet* const set = shaders::ActiveSet();
    if (!test.Check(set != nullptr, "the active engine shader set is ready")) {
        return test.failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    {
        TerrainRun run(test, device, allocator, *set);
        bool ok = run.Open();
        for (uint32 frame = 0; ok && frame < DrawFrames; ++frame) {
            ok = run.RunFrame();
        }

        run.Close();
    }

    (void)test.Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return test.failures;
}
#else
uint32 RunVirtualShadowTerrainChecks(const char* name, graphics::Device&, Allocator&) noexcept {
    printf("  [NOT RUN] %s virtual shadow terrain: this build has no Polyte builder\n", name);
    return 0;
}
#endif

} // namespace sandbox
