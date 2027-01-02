#include "VirtualShadowMeshSelfTest.h"

#include <stdio.h>

#if SANDBOX_POLYTE_BUILD
#include "PolyteShadowExpectation.h"
#include "PolyteTestRenderer.h"
#include "PolyteTestShape.h"
#include "SandboxShaders.h"
#include "VirtualShadowTestHzb.h"
#include "VirtualShadowTestPass.h"
#include "VirtualShadowTestReads.h"
#include "VirtualShadowTestStage.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/InstanceRunBatcher.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowCoarsePages.h>
#include <Renderer/VirtualShadowInvalidation.h>
#include <Renderer/VirtualShadowMeshDraws.h>
#include <Renderer/VirtualShadowMeshGpu.h>
#include <Renderer/VirtualShadowMeshInputs.h>
#include <Renderer/VirtualShadowMeshReference.h>
#include <Renderer/VirtualShadowPageReference.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <Renderer/VirtualShadowTables.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderTypes.h>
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
constexpr uint32 DrawFrames = VirtualShadowTestStage::MinFrames;
constexpr uint32 GrowthFrames = 5;
// 방향광의 단계 8, 9, 10이 카메라에서 64, 128, 256 cm까지의 움직이는 물체를 받게 하는 bias다.
constexpr double DepthEndBias = 3.0;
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
    // 제자리에서 변하는 물체로 넣는다. 덮는 페이지에 표시가 남아야 한다.
    bool deforms = false;
    // 흔들림이 거리로 꺼지는 물체의 끄는 거리(cm)다. 방향광의 성긴 단계에서만 정적이다.
    double offsetDisableDistance = 0.0;

    // 이 맵에서 제자리에서 변하는가다.
    bool DeformsIn(const render::VirtualShadowMap& map) const noexcept {
        const double distance = offsetDisableDistance;
        return deforms || (distance != 0.0 && distance * distance >= map.worldOffsetRange);
    }
};

const MeshInstance MeshInstances[] = {
    {Vec3d(300.0, 100.0, -200.0), 1.0, true},
    // 점광원에서 앞의 구를 조금 가린다.
    {Vec3d(150.0, 40.0, -60.0), 0.5},
    {Vec3d(-350.0, 200.0, 50.0), 0.5, false, false, false, 0.0, true},
    {Vec3d(100.0, -450.0, 100.0), -1.0, true},
    {Vec3d(500.0, 400.0, -100.0), -0.8, false, false, false, 0.0, true},
    // 묶음의 하나는 그리기 거리의 안, 하나는 밖이다.
    {Vec3d(-200.0, -500.0, -300.0), 1.0, false, true},
    {Vec3d(-700.0, 400.0, 0.0), 1.0, true, true},
    // 거친 mip에서는 texel 몇 개뿐이다.
    {Vec3d(150.0, 250.0, 100.0), 0.15, true},
    {Vec3d(-400.0, 0.0, 0.0) - VirtualShadowTestSunDirection * VirtualShadowTestHighDistance, 2.0,
     true, false, false, 0.2},
    // 그려졌다면 첫 구를 가린다.
    {Vec3d(270.0, 90.0, -170.0), 1.2, false, false, true},
    // 단계 8에서는 흔들리고 9와 10에서는 서 있다. 뒤의 것은 쉬지 않는 물체라 어디서도 정적이
    // 아니다.
    {Vec3d(-100.0, 550.0, -150.0), 0.9, true, false, false, 0.0, false, 50.0},
    {Vec3d(600.0, -300.0, 0.0), 0.7, false, false, false, 0.0, false, 50.0}};

// 막는 물체를 보는 장면이다. 앞의 둘을 먼저 그려 HZB(Docs/Design/VirtualShadows 11장)를 채우고,
// 나머지를 그것으로 거른다. 첫 구가 점광원과 방향광의 것을, 둘째 구가 spot의 것을 막는다.
constexpr uint32 OcclusionBlockers = 2;
const MeshInstance OcclusionInstances[] = {
    {Vec3d(20.0, 0.0, 100.0), 0.7, true},
    {Vec3d(-612.0, 0.0, 216.0), 1.0, true},
    // 첫 구 바로 아래라 점광원에서 보이지 않는다.
    {Vec3d(20.0, 0.0, -300.0), 1.0, true},
    {Vec3d(120.0, 90.0, -300.0), -0.4, true},
    {Vec3d(20.0, 110.0, -260.0), 0.3},
    // 가려져도 덮는 페이지에는 표시가 남아야 한다.
    {Vec3d(-80.0, -60.0, -320.0), 0.5, false, false, false, 0.0, true},
    // 방향광에서 첫 구의 뒤다.
    {Vec3d(20.0, 180.0, -140.0), 0.3, true},
    {Vec3d(20.0, 420.0, -460.0), 0.4},
    // spot에서 둘째 구의 뒤다.
    {Vec3d(156.0, 0.0, -8.0), 0.8, true},
    {Vec3d(-250.0, 30.0, 110.0), 0.5},
    // 아무것도 막지 않는다.
    {Vec3d(-300.0, -450.0, 0.0), 1.0, true}};

// 셰이더가 구간을 펴는 갈림을 모두 지나게 하는, 묶음마다의 구간 수다(Docs/Design/VirtualShadows
// 14.5절): 넷보다 적음, 넷부터, 64개. 마지막 묶음은 구간 하나다. 남는 자리는 아무 맵에도 그리지
// 않는 구간으로 채운다.
constexpr uint32 BatchRuns[] = {3, 4, render::InstanceRun::BatchSize - 1,
                                render::InstanceRun::BatchSize, 9};

// 그릴 인스턴스의 이어진 구간이다.
struct DrawnRun {
    uint32 firstRow = 0;
    uint32 count = 0;
    uint32 group = 0;
    uint32 maps = 0;
};

// 그리기 목록 하나에 주는 구간이다.
struct MeshRunList {
    explicit MeshRunList(Allocator& allocator) noexcept
        : drawn(allocator), groups(allocator), batcher(allocator) {
    }

    Array<DrawnRun> drawn;
    Array<render::VirtualShadowMeshGroup> groups;
    render::InstanceRunBatcher batcher;
};

constexpr uint32 MaxInstances = PolyteShadowExpectation::MaxSpheres;
static_assert(sizeof(MeshInstances) / sizeof(MeshInstances[0]) <= MaxInstances);
static_assert(sizeof(OcclusionInstances) / sizeof(OcclusionInstances[0]) <= MaxInstances);

// 그리는 pass 하나의 값이다.
struct DrawRecord {
    graphics::PipelineHandle upright;
    graphics::PipelineHandle mirrored;
    VirtualShadowTestPassValues values;
    render::GraphBuffer vertices;
    render::GraphBuffer indices;
};

void ExecuteDraws(render::GraphPassContext& pass, const DrawRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    for (uint32 size = 0; size < VirtualShadowMeshWindowSizes; ++size) {
        VirtualShadowTestPass::SetWindow(commands, size);
        for (uint32 draw = 0; draw < DrawCount; ++draw) {
            const uint32 slot = draw * VirtualShadowMeshWindowSizes + size;
            const bool mirrored = draw >= MirroredDraw && draw < MissingDraw;
            commands.SetPipeline(mirrored ? record.mirrored : record.upright);
            if (!VirtualShadowTestPass::Bind(pass, record.values, slot, {})) {
                continue;
            }

            const graphics::VertexBufferBinding stream{pass.Buffer(record.vertices), 0};
            commands.SetVertexBuffers(0, Span<const graphics::VertexBufferBinding>(&stream, 1));
            commands.SetIndexBuffer(pass.Buffer(record.indices), graphics::IndexFormat::UInt32, 0);
            commands.DrawIndexedIndirect(pass.Buffer(record.values.list.arguments),
                                         render::VirtualShadowMeshArgumentOffset(slot));
        }
    }
}

class MeshRun {
public:
    // instances의 앞 blockers개는 먼저 그려 나머지를 거르는 데 쓴다. 0이면 거르지 않는다.
    MeshRun(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
            render::ShaderSet& shaders, Span<const MeshInstance> instances,
            uint32 blockers) noexcept
        : test_(test), shaders_(shaders), renderer_(test, device, allocator, shaders),
          stage_(test, renderer_, allocator), pass_(test, allocator),
          reads_(test, renderer_, allocator), hzb_(test, renderer_), meshes_(allocator),
          shape_(allocator), scene_(allocator), instances_(instances), blockers_(blockers),
          runs_(allocator), blockerRuns_(allocator), words_(allocator), table_(allocator),
          flags_(allocator), items_(allocator), expected_(allocator) {
    }

    bool Open() noexcept;
    // comparesDepth가 거짓이면 목록만 견주고 그림자를 읽지 않는다. capacity가 0이 아니면 목록의
    // 용량을 그만큼으로 줄인다.
    bool RunFrame(bool comparesDepth, uint32 capacity = 0) noexcept;
    void CheckGrowth() noexcept;
    // 같은 페이지의 목록을 깊이의 끝 없이 만들고, 끝을 두고 다시 만든다.
    bool RunDepthEnd() noexcept;
    // 막는 구들을 옮기고 비우며 모든 페이지를 다시 그린다. 지난 HZB로 거르면 그림자가 빠진다.
    bool RunMovedBlockers() noexcept;
    void Close() noexcept;

private:
    bool AddScene() noexcept;
    bool BuildRuns() noexcept;
    // [first, last)의 물체를 구간으로 넣고 그 그리기를 준다.
    bool BuildDraws(uint32 first, uint32 last, MeshRunList& out,
                    render::VirtualShadowMeshDrawView& draws) noexcept;
    // out.drawn을 BatchRuns의 모양으로 묶는다.
    bool BatchDraws(MeshRunList& out) noexcept;
    bool AddPasses(const render::SceneGpuFrame& frame) noexcept;
    bool AddDraws(const render::SceneGpuFrame& frame, const render::VirtualShadowPageBuffers& pages,
                  render::GraphBufferView scene,
                  const render::VirtualShadowMeshList& list) noexcept;
    bool UploadMesh(render::RenderGraph& graph, DrawRecord& record) noexcept;
    bool ReadList() noexcept;
    void CompareList() noexcept;
    void CompareStale() noexcept;

    PolyteTestLog& test_;
    render::ShaderSet& shaders_;
    PolyteTestRenderer renderer_;
    VirtualShadowTestStage stage_;
    VirtualShadowTestPass pass_;
    VirtualShadowTestReads reads_;
    VirtualShadowTestHzb hzb_;
    render::VirtualShadowMeshGpu meshes_;
    PolyteTestShape shape_;
    Array<ShaderFloat4> scene_;
    ShaderFloat4 groups_[render::InstanceGroupFloat4Count] = {};
    Span<const MeshInstance> instances_;
    uint32 blockers_ = 0;
    // 막는 구들을 옮긴 거리다.
    Vec3d moved_;
    // 막는 구들을 그린 뒤 HZB를 만드는가다.
    bool buildsHzb_ = true;
    PolyteShadowSphere spheres_[MaxInstances];
    // 이 프레임의 그리기다. blocker가 붙은 것은 먼저 그리는 구들의 것이다.
    MeshRunList runs_;
    MeshRunList blockerRuns_;
    render::VirtualShadowMeshLight lights_[VirtualShadowTestLightCount];
    shader::ShaderFloat3 camera_{};
    render::VirtualShadowMeshTemplate templates_[DrawCount];
    render::VirtualShadowMeshDrawView draws_;
    render::VirtualShadowMeshDrawView blockerDraws_;
    uint32 capacity_ = 0;
    uint32 drawFailures_ = 0;
    bool readsShadows_ = false;
    // 그래프가 끝난 뒤에 읽는 것이다.
    render::RenderHandle argumentsHandle_;
    render::RenderHandle instancesHandle_;
    render::RenderHandle flagsHandle_;
    Array<uint32> words_;
    Array<uint32> table_;
    Array<uint32> flags_;
    Array<VirtualShadowMeshReferenceItem> items_;
    Array<VirtualShadowMeshReferenceItem> expected_;
    // 넘친 프레임에 꼭 있어야 했던 항목의 수다.
    uint32 overflowItems_ = 0;
    PolyteShadowTally total_;
    // 변하는 물체의 표시가 있던 페이지와 없던 페이지의 수다.
    uint32 stalePages_ = 0;
    uint32 steadyPages_ = 0;
    // 가려져 목록에서 빠진 항목의 수와, GPU가 가려졌다고 센 수다.
    uint32 hiddenItems_ = 0;
    uint32 hiddenCount_ = 0;
    // 창 크기마다 지금까지 그린 항목의 수다.
    uint32 sizes_[VirtualShadowMeshWindowSizes] = {};
};

bool MeshRun::Open() noexcept {
    stage_.SetOcclusion(blockers_ != 0);
    return stage_.Open(shaders_) && pass_.Open(shaders_, render::StaticMeshVertexInputName.hash) &&
           test_.Check(meshes_.Open(shaders_).IsOk(), "the mesh list shaders open") &&
           test_.Check(shape_.MakeSphere(64, 128) && AddScene(), "the instances are written");
}

bool MeshRun::AddScene() noexcept {
    const Mat4d turn = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7));
    const Vec3d base = PolytePlace(0.0, 0.0);
    groups_[render::InstanceGroupDistanceFloat4].w =
        static_cast<float>(GroupDistance * GroupDistance);
    scene_.Clear();
    for (uint32 row = 0; row < instances_.Size(); ++row) {
        const MeshInstance& instance = instances_[row];
        const double size = math::Abs(instance.scale);
        PolyteShadowSphere& sphere = spheres_[row];
        sphere.center = base + instance.offset + (row < blockers_ ? moved_ : Vec3d());
        sphere.radius = 100.0 * size;
        sphere.still = instance.still;
        sphere.slack = instance.slack;
        sphere.missing = instance.missing;
        sphere.offsetDisableDistance = instance.offsetDisableDistance;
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
        scene_[usize{row} * render::GpuSceneInstanceFloat4Count + render::GpuSceneWorldOffsetFloat4]
            .y =
            static_cast<float>(instance.offsetDisableDistance * instance.offsetDisableDistance);
    }

    // 묶음의 빈 자리를 채우는 행이다. 그려지면 견줄 때 드러나게 첫 구와 겹치는 물체를 둔다.
    for (uint32 row = 0; row < render::InstanceRun::BatchSize; ++row) {
        if (!AppendPolyteInstance(scene_, turn, base + instances_[0].offset, 0)) {
            return false;
        }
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

bool MeshRun::BuildRuns() noexcept {
    return BuildDraws(blockers_, static_cast<uint32>(instances_.Size()), runs_, draws_) &&
           (blockers_ == 0 || BuildDraws(0, blockers_, blockerRuns_, blockerDraws_));
}

bool MeshRun::BuildDraws(uint32 first, uint32 last, MeshRunList& out,
                         render::VirtualShadowMeshDrawView& draws) noexcept {
    out.drawn.Clear();
    out.groups.Clear();
    bool ok = true;
    for (uint32 light = 0; light < VirtualShadowTestLightCount; ++light) {
        const uint32 number = stage_.LightNumber(light);
        lights_[light].firstMap = stage_.Maps().FirstMap(number);
        lights_[light].firstCamera = 0;
        lights_[light].cameraCount = light == VirtualShadowTestSun ? 1u : 0u;
        for (uint32 row = first; row < last; ++row) {
            const MeshInstance& instance = instances_[row];
            const PolyteShadowSphere& sphere = spheres_[row];
            const uint32 maps = render::VirtualShadowMapsTouching(stage_.MapsOf(light),
                                                                  sphere.center, sphere.radius);
            if (maps == 0) {
                continue;
            }

            render::VirtualShadowMeshGroup group;
            const bool byDistance = instance.offsetDisableDistance != 0.0;
            group.flags = (sphere.still ? polyte_layout::PolyteDrawsStatic : 0u) |
                          (instance.deforms || byDistance ? polyte_layout::PolyteDeforms : 0u) |
                          (byDistance ? polyte_layout::PolyteOffsetByDistance : 0u);
            group.light = light;
            group.firstDraw = instance.missing       ? MissingDraw
                              : instance.scale < 0.0 ? MirroredDraw
                                                     : UprightDraw;
            group.drawCount = instance.missing ? 1u : PolyteTestShape::SectionCount;
            // 값이 같은 이웃 행은 구간 하나로 잇는다. 맵은 닿는 것을 모두 넣는다. 상자는 셰이더가
            // 인스턴스마다 본다.
            if (!out.drawn.IsEmpty()) {
                DrawnRun& before = out.drawn.Last();
                const render::VirtualShadowMeshGroup& kept = out.groups.Last();
                if (before.firstRow + before.count == row && kept.flags == group.flags &&
                    kept.light == group.light && kept.firstDraw == group.firstDraw) {
                    ++before.count;
                    before.maps |= maps;
                    continue;
                }
            }

            const uint32 index = static_cast<uint32>(out.groups.Size());
            ok = ok && out.groups.TryPushBack(group).IsOk() &&
                 out.drawn.TryPushBack(DrawnRun{row, 1, index, maps}).IsOk();
        }
    }

    ok = ok && BatchDraws(out);
    draws.batches = out.batcher.Batches();
    draws.runs = out.batcher.Runs();
    draws.groups = out.groups.View();
    draws.drawLists = Span<const uint32>(DrawLists);
    draws.lights = Span<const render::VirtualShadowMeshLight>(lights_);
    draws.cameras = Span<const shader::ShaderFloat3>(&camera_, 1);
    draws.drawCount = DrawCount;
    return test_.Check(ok && !out.drawn.IsEmpty(), "the instances are listed");
}

bool MeshRun::BatchDraws(MeshRunList& out) noexcept {
    const uint32 emptyRow = static_cast<uint32>(instances_.Size());
    render::InstanceRunBatcher& batcher = out.batcher;
    batcher.Clear();
    bool ok = true;
    usize next = 0;
    for (usize number = 0; out.drawn.Size() - next > 1; ++number) {
        const uint32 wanted = BatchRuns[number % (sizeof(BatchRuns) / sizeof(BatchRuns[0]))];
        const usize taken = out.drawn.Size() - next == 2 ? 1 : 2;
        // 구간이 많은 묶음에는 긴 구간이 들 자리가 없다. 하나씩 나눠 넣는다.
        const bool splits = wanted >= render::InstanceRun::BatchSize - 1;
        uint32 room = render::InstanceRun::BatchSize;
        uint32 empty = wanted;
        for (const DrawnRun& run : out.drawn.View().Slice(next, taken)) {
            room -= run.count;
            empty -= splits ? run.count : 1u;
        }

        const auto addEmpty = [&]() noexcept {
            if (empty != 0) {
                const uint32 count = room - (empty - 1);
                ok = ok && batcher.Add(emptyRow, count, 0, 0).IsOk();
                room -= count;
                --empty;
            }
        };
        for (const DrawnRun& run : out.drawn.View().Slice(next, taken)) {
            addEmpty();
            const uint32 pieces = splits ? run.count : 1u;
            for (uint32 piece = 0; piece < pieces; ++piece) {
                ok =
                    ok && batcher.Add(run.firstRow + piece, run.count / pieces, run.group, run.maps)
                              .IsOk();
            }
        }

        while (empty != 0) {
            addEmpty();
        }

        next += taken;
        ok = ok && batcher.Batches().Size() == number + 1 &&
             (batcher.Batches()[number] & render::InstanceRun::CountMask) == wanted;
    }

    for (const DrawnRun& run : out.drawn.View().Slice(next, out.drawn.Size() - next)) {
        ok = ok && batcher.Add(run.firstRow, run.count, run.group, run.maps).IsOk();
    }

    return ok && batcher.Finish().IsOk();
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
    const Span<const graphics::VertexAttribute> attributes(&attribute, 1);
    const Span<const graphics::VertexStream> streams(&stream, 1);
    auto upright = pass_.FindPipeline(frame.cache, attributes, streams, render::BackFaceCull());
    auto mirrored = pass_.FindPipeline(frame.cache, attributes, streams, render::FrontFaceCull());
    if (!test_.Check(upright && mirrored, "the mesh depth pipelines are created") ||
        !pass_.MakeValues(graph, pages, list, scene, stage_.Bindings(), record.values)) {
        return false;
    }

    record.upright = upright.Value();
    record.mirrored = mirrored.Value();
    record.values.failures = &drawFailures_;
    render::GraphPassAccesses accesses(graph);
    VirtualShadowTestPass::Declare(accesses, record.values);
    accesses.Buffer(record.vertices, graphics::ResourceAccess::VertexOrIndex)
        .Buffer(record.indices, graphics::ResourceAccess::VertexOrIndex);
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
    if (!test_.Check(scene && groups && meshes_.BeginFrame(frame, blockers_ != 0 ? 2u : 1u),
                     "the mesh frame begins")) {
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
    if (blockers_ != 0) {
        inputs.draws = blockerDraws_;
        auto blockers = meshes_.AddView(frame, inputs);
        if (!test_.Check(blockers.IsOk(), "the occluder list is made") ||
            !AddDraws(frame, *pages, scene.Value(), blockers.Value()) ||
            (buildsHzb_ && (!hzb_.AddMarks(frame, *pages, VirtualShadowTestStage::PoolPages) ||
                            !test_.Check(stage_.Pages().BuildHzb(frame, true).IsOk(),
                                         "the occlusion texture is built")))) {
            return false;
        }

        inputs.draws = draws_;
    }

    auto list = meshes_.AddView(frame, inputs);
    if (!test_.Check(list.IsOk(), "the mesh list is made") ||
        !AddDraws(frame, *pages, scene.Value(), list.Value()) || !stage_.EndPages(frame) ||
        (readsShadows_ && !reads_.AddPass(frame, *pages))) {
        return false;
    }

    const auto exportBuffer = [&graph](render::GraphBuffer buffer,
                                       render::RenderHandle& out) noexcept {
        auto exported = graph.ExportBuffer(buffer, graphics::ResourceAccess::CopySource);
        out = exported ? exported.Value() : render::RenderHandle{};
        return exported.IsOk();
    };
    return test_.Check(meshes_.EndFrame(frame).IsOk() &&
                           exportBuffer(list.Value().arguments, argumentsHandle_) &&
                           exportBuffer(list.Value().instanceBuffer, instancesHandle_) &&
                           exportBuffer(pages->flags, flagsHandle_),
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
    (void)test_.Check(draws_.batches.Size() > sizeof(BatchRuns) / sizeof(BatchRuns[0]),
                      "the batches have every shape");
    const usize tableWords = stage_.Maps().Blocks().Size() * VirtualShadowBlockCells;
    const bool read =
        table_.TryResize(tableWords).IsOk() && flags_.TryResize(stage_.Maps().FlagWords()).IsOk() &&
        renderer_.ReadWords(stage_.Table(), 0, Span<uint32>(table_.Data(), table_.Size())) &&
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
        // 막는 구가 있으면 가려진 것이 빠진다. 빠져도 되는 것인지는 깊이를 견줘 안다.
        hiddenItems_ += missing;
        (void)test_.Check(missing == 0 || (blockers_ != 0 && buildsHzb_),
                          "the list has each entry of the reference");
    }
}

// 변하는 물체가 이번에 그려진 페이지에는 표시가 있고, 그런 물체가 닿지 않는 페이지에는 없다. 받는
// 곳 mask로 매 프레임 다시 그리는 맵에는 늘 없다. 이번에 요청하지 않은 페이지는 그린 창 안에 있어도
// 그려지지 않고, 지역 광원은 지난 표시도 푼다(다시 요청되면 새로 그린다).
void MeshRun::CompareStale() noexcept {
    // 물체의 상자는 구를 감싸고 돌아가 있다. 그 상자를 감싸는 구의 배율이고, 여유는 texel이다.
    constexpr double BoxRadius = 1.7321;
    constexpr double Slack = 2.0;
    const Span<const render::VirtualShadowMap> maps = stage_.Maps().Maps();
    const Span<const uint32> records = stage_.Records();
    const Vec3d camera = stage_.View().cameraLocation;
    uint32 missing = 0;
    uint32 extra = 0;
    for (usize base = 0; base < records.Size(); base += VirtualShadowRecordWords) {
        const uint32 number = records[base + VirtualShadowRecordMap];
        if (number >= maps.Size()) {
            continue;
        }

        const uint32 state = records[base + VirtualShadowRecordState];
        const uint32 x = state & 0xffu;
        const uint32 y = state >> VirtualShadowRecordPageYShift & 0xffu;
        const uint32 mip = state >> VirtualShadowRecordMipShift & 0xfu;
        const render::VirtualShadowMap& map = maps[number];
        const bool keepsMarks = !render::CullsByVirtualShadowMask(map);
        const uint32 cell = map.table + render::VirtualShadowMipOffset(map.firstMip, mip) +
                            y * (VirtualShadowMapPages >> mip) + x;
        const bool requested = (table_[cell] & VirtualShadowTableHere) != 0;
        bool drawn = false;
        for (const VirtualShadowMeshReferenceItem& item : expected_) {
            const uint32 word = item.window;
            const uint32 left = word & VirtualShadowMeshWindowPageMask;
            const uint32 top =
                word >> VirtualShadowMeshWindowPageYShift & VirtualShadowMeshWindowPageMask;
            drawn = drawn ||
                    (item.certain && instances_[item.row].DeformsIn(map) && item.map == number &&
                     (word >> VirtualShadowMeshWindowMipShift & VirtualShadowMeshWindowMipMask) ==
                         mip &&
                     x >= left && y >= top &&
                     x - left <= (word >> VirtualShadowMeshWindowWidthShift &
                                  VirtualShadowMeshWindowSizeMask) &&
                     y - top <= (word >> VirtualShadowMeshWindowHeightShift &
                                 VirtualShadowMeshWindowSizeMask));
        }

        bool isNear = false;
        for (uint32 row = 0; row < instances_.Size(); ++row) {
            if (!instances_[row].DeformsIn(map)) {
                continue;
            }

            render::VirtualShadowInvalidation box;
            box.center = spheres_[row].center;
            box.extent = Vec3::Splat(static_cast<float>(spheres_[row].radius * BoxRadius));
            const render::VirtualShadowInvalidatedPages pages =
                render::VirtualShadowInvalidatedPagesOf(map, mip, box, camera, Slack);
            isNear = isNear || (pages.any && x >= pages.firstX && x <= pages.lastX &&
                                y >= pages.firstY && y <= pages.lastY);
        }

        const bool stale = (state & VirtualShadowDynamicStale) != 0;
        stalePages_ += stale ? 1u : 0u;
        steadyPages_ += stale ? 0u : 1u;
        missing += keepsMarks && requested && drawn && !stale ? 1u : 0u;
        extra += stale && (!keepsMarks || !isNear) ? 1u : 0u;
    }

    if (missing != 0 || extra != 0) {
        printf("    %u pages miss the mark of a changing object, %u have one without it\n", missing,
               extra);
    }

    (void)test_.Check(missing == 0 && extra == 0,
                      "the pages under a changing object are marked to be drawn again");
}

bool MeshRun::RunFrame(bool comparesDepth, uint32 capacity) noexcept {
    meshes_.Collect(renderer_.Device());
    hiddenCount_ += meshes_.HiddenItems();
    if (capacity != 0) {
        meshes_.SetCapacity(capacity);
    }

    drawFailures_ = 0;
    readsShadows_ = comparesDepth;
    const Span<const PolyteShadowSphere> spheres(spheres_, instances_.Size());
    bool ok = stage_.BeginFrame(spheres) && BuildRuns() &&
              (!readsShadows_ || reads_.Build(stage_, spheres));
    ok = ok && renderer_.RunFrame([this](const render::SceneGpuFrame& frame) noexcept {
        return AddPasses(frame);
    });
    if (ok) {
        (void)test_.Check(drawFailures_ == 0, "each draw binds its resources");
        CompareList();
    }

    if (ok && comparesDepth) {
        PolyteShadowTally tally;
        stage_.Compare(spheres, tally);
        CompareStale();
        total_.covered += tally.covered;
        total_.coveredStatic += tally.coveredStatic;
        total_.clamped += tally.clamped;
        reads_.Compare(stage_, spheres, table_.View());
    }

    render::RenderHandle* const handles[] = {&argumentsHandle_, &instancesHandle_, &flagsHandle_};
    for (render::RenderHandle* const handle : handles) {
        renderer_.Retire(*handle);
        *handle = render::RenderHandle{};
    }

    return test_.Check(renderer_.EndFrame(), "the arena resets") && ok;
}

bool MeshRun::RunMovedBlockers() noexcept {
    struct Move {
        Vec3d offset;
        bool buildsHzb = true;
    };

    // 셋째는 HZB를 만들지 않는 프레임이다. 다시 그리는 페이지의 지난 HZB는 믿지 않아야 한다.
    const Move moves[] = {{Vec3d(0.0, -900.0, 700.0), true},
                          {Vec3d(), true},
                          {Vec3d(0.0, -900.0, 700.0), false},
                          {Vec3d(300.0, 200.0, -50.0), true}};
    stage_.HoldMarks();
    stage_.SetRedrawsAll(true);
    for (const Move& move : moves) {
        moved_ = move.offset;
        buildsHzb_ = move.buildsHzb;
        if (!test_.Check(AddScene(), "the occluders are moved") || !RunFrame(true)) {
            return false;
        }
    }

    return true;
}

bool MeshRun::RunDepthEnd() noexcept {
    stage_.HoldMarks();
    // 첫 프레임이 정적 층을 채운다. 그 뒤로는 움직이는 물체만 그린다.
    if (!RunFrame(false) || !RunFrame(false)) {
        return false;
    }

    const usize every = expected_.Size();
    stage_.SetDynamicDepthBias(DepthEndBias);
    if (!RunFrame(false)) {
        return false;
    }

    // 목록이 기준과 같은지는 RunFrame이 본다. 여기서는 끝이 정말 거른 것이 있는지를 본다.
    printf("    %s %s: %zu list entries, %zu with an end to the depth\n", test_.backend, test_.area,
           every, expected_.Size());
    return test_.Check(expected_.Size() < every, "the end of the depth drops moving objects");
}

void MeshRun::CheckGrowth() noexcept {
    (void)test_.Check(overflowItems_ > SmallCapacity, "a frame overflows the small list");
    (void)test_.Check(meshes_.Capacity() >= overflowItems_ && capacity_ >= overflowItems_,
                      "the list grows to hold what it lost");
}

void MeshRun::Close() noexcept {
    // 시험이 빈 채로 통과하지 않는다.
    (void)test_.Check(total_.covered > 100000 && total_.coveredStatic > 50000,
                      "the spheres cover enough texels");
    (void)test_.Check(sizes_[0] != 0 && sizes_[1] != 0, "more than one window size is drawn");
    (void)test_.Check(stalePages_ > 10 && steadyPages_ > 10,
                      "changing objects cover some of the pages");
    if (blockers_ == 0) {
        // 막는 구의 장면에는 가까운 면보다 앞인 구가 없다.
        (void)test_.Check(total_.clamped > 1000, "the clamped sphere covers enough texels");
        (void)test_.Check(hiddenCount_ == 0, "nothing is hidden without an occlusion texture");
    } else {
        printf("    %s %s: %u list entries hidden, %u counted\n", test_.backend, test_.area,
               hiddenItems_, hiddenCount_);
        (void)test_.Check(hiddenItems_ > 10 && hiddenCount_ > 0,
                          "the occluders hide some of the meshes");
    }

    // 읽기의 경우는 막는 구가 없는 장면이 모두 본다.
    reads_.CheckTotals(blockers_ == 0);
    reads_.Close();
    hzb_.Close();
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
        MeshRun run(test, device, allocator, *set, MeshInstances, 0);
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
            (void)run.RunDepthEnd();
        }

        run.Close();
    }

    {
        test.area = "virtual shadow meshes behind occluders";
        MeshRun run(test, device, allocator, *set, OcclusionInstances, OcclusionBlockers);
        bool ok = run.Open();
        for (uint32 frame = 0; ok && frame < DrawFrames; ++frame) {
            ok = run.RunFrame(true);
        }

        (void)(ok && run.RunMovedBlockers());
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
