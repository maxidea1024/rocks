#include "PolyteMaterialClusterSelfTest.h"

#include <stdio.h>

#if SANDBOX_POLYTE_BUILD
#include "PolyteTestMesh.h"
#include "PolyteTestRenderer.h"
#include "SandboxShaders.h"
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <PolyteData/PolytePageView.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteMaterialClusterGpu.h>
#include <Renderer/PolyteRasterArgsGpu.h>
#include <Renderer/PolyteRasterGpu.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteLayout.h>
#include <Shared/PolyteShadingLayout.h>
#include <Shared/PolyteVisibilityLayout.h>
#endif

namespace sandbox {

using namespace rocks;

#if SANDBOX_POLYTE_BUILD
namespace {

namespace layout = polyte_layout;
using shader::ShaderFloat4;

constexpr uint32 ClusterListCapacity = 65536;
constexpr uint32 ClusterSections = PolyteTestShape::SectionCount;
// 이보다 먼 구는 이전 HZB가 가린다(cm).
constexpr double ClusterWallDistance = 850.0;
constexpr uint32 ClusterStages = 2;

constexpr uint32 MaterialState(uint32 bin, uint32 flags = 0) noexcept {
    return bin << layout::PolyteSectionBinShift | layout::PolyteSectionMaterialRaster | flags;
}

constexpr uint32 FixedState(uint32 bin) noexcept {
    return bin << layout::PolyteSectionBinShift;
}

struct ClusterInstance {
    double ahead = 0.0;
    double side = 0.0;
    // 0은 촘촘한 구(voxel 경우는 잎 다발), 1은 삼각형이 커서 하드웨어로 가는 구다.
    uint32 mesh = 0;
    uint32 states[ClusterSections] = {};
    // culling 후보에 붙는 플래그다.
    uint32 flags = 0;
};

constexpr ClusterInstance ClusterInstances[] = {
    {500.0, -120.0, 0, {MaterialState(2), FixedState(1)}},
    // 두 섹션이 bin 하나를 쓴다.
    {560.0, 170.0, 0, {MaterialState(2), MaterialState(2)}},
    {600.0, -400.0, 1, {MaterialState(3), MaterialState(6, layout::PolyteSectionTwoSided)}},
    {640.0, 420.0, 0, {MaterialState(3, layout::PolyteSectionHidden), MaterialState(6)}},
    {700.0, 30.0, 1, {FixedState(1), FixedState(1)}},
    // 미는 섹션의 삼각형은 다른 목록이 그린다(9.4절). voxel은 밀지 않으므로 여기에 든다.
    {680.0, -260.0, 0, {MaterialState(6, layout::PolyteSectionDisplaced), MaterialState(3)}},
    // 깊이만 그리는 view에 셰이더가 없는(칸이 0인) 미는 섹션이다. 그런 view에서는 고정 기능이 밀지
    // 않고 그린다.
    {760.0, 180.0, 0, {MaterialState(4, layout::PolyteSectionDisplaced), MaterialState(3)}},
    {720.0,
     -80.0,
     0,
     {MaterialState(4, layout::PolyteSectionDisplaced),
      MaterialState(4, layout::PolyteSectionDisplaced)}},
    // 그림자를 끈 섹션은 그림자를 그리는 후보에서만 빠진다.
    {1000.0,
     300.0,
     0,
     {MaterialState(6, layout::PolyteSectionNoShadow), MaterialState(3)},
     layout::PolyteDrawsShadow},
    {1200.0, -500.0, 1, {MaterialState(2, layout::PolyteSectionNoShadow), MaterialState(3)}},
    {4000.0, 100.0, 0, {MaterialState(6), MaterialState(6)}}};
constexpr usize ClusterInstanceCount = sizeof(ClusterInstances) / sizeof(ClusterInstances[0]);
// 5는 아무 섹션도 쓰지 않는다.
constexpr uint32 ClusterBinLimit = 7;
// 깊이만 그리는 view의 칸이다(5.8.1절). bin 2와 6은 칸 하나를 함께 쓴다.
constexpr uint32 ClusterColumns = 3;
constexpr uint32 ClusterBinRemap[ClusterBinLimit] = {0, 0, 1, 2, 0, 0, 1};
// 고정 기능 섹션(bin 1)도 칸을 갖는다(5.8.4절).
constexpr uint32 ClusterEveryBinRemap[ClusterBinLimit] = {0, 2, 1, 2, 0, 0, 1};
// 원근과 직교다.
constexpr uint32 ClusterViews = 2;
// 깊이만 그리는 view에는 voxel 칸이 하나 더 있을 수 있다(10.6.5절).
constexpr uint32 ClusterMaxRows = 8;
static_assert(ClusterBinLimit <= ClusterMaxRows &&
              ClusterViews * (ClusterColumns + 1) <= ClusterMaxRows);

struct ClusterCase {
    const char* name = "";
    // Main과 Post가 나눠 고른다.
    bool twoStages = false;
    uint32 capacity = ClusterListCapacity;
    // 모든 섹션을 view와 칸으로 나눈다.
    bool columns = false;
    // 고정 기능 섹션도 자기 bin의 칸에 넣는다. columns와 함께 쓴다.
    bool everyBin = false;
    // 촘촘한 구 대신 voxel로 줄인 잎 다발을 고른다.
    bool voxels = false;
    // 두 view가 줄을 함께 쓰고, 고정 기능과 voxel의 칸에는 하드웨어로 그릴 cluster만 든다(가상
    // 그림자). columns와 함께 쓴다.
    bool sharedRows = false;

    // view의 마지막 칸이 voxel이다.
    constexpr bool HasVoxelColumn() const noexcept {
        return columns && voxels && !everyBin;
    }

    // view 하나의 칸 수다.
    constexpr uint32 ColumnCount() const noexcept {
        return ClusterColumns + (HasVoxelColumn() ? 1u : 0u);
    }

    // 줄 하나의 정점 수다. bin을 모두 그리는 목록에는 voxel이 섞인다.
    constexpr uint32 DrawVertices(uint32 row) const noexcept {
        const bool draws =
            columns && voxels && (everyBin || row % ColumnCount() == ColumnCount() - 1);
        return draws ? layout::PolyteVoxelDrawVertices : layout::PolyteClusterDrawVertices;
    }

    constexpr Span<const uint32> Remap() const noexcept {
        return Span<const uint32>(everyBin ? ClusterEveryBinRemap : ClusterBinRemap,
                                  ClusterBinLimit);
    }

    constexpr uint32 Rows() const noexcept {
        return columns ? (sharedRows ? 1u : ClusterViews) * ColumnCount() : ClusterBinLimit;
    }

    // 목록 앞의 상태다. 목록의 끝을 세는 줄이 하나 더 있다.
    constexpr usize StateWords() const noexcept {
        return (usize{Rows()} + 1) * layout::PolyteBinStateWords;
    }

    // 칸으로 나눌 때는 보이는 목록만큼의 자리가 더 있다.
    constexpr uint32 ListCapacity() const noexcept {
        return capacity + (columns ? ClusterListCapacity : 0u);
    }
};

struct ClusterLists {
    explicit ClusterLists(Allocator& allocator) noexcept : bins(allocator), arguments(allocator) {
    }

    Array<uint32> bins;
    Array<uint32> arguments;
};

// 보이는 목록의 자리 하나가 드는 줄들이다.
class ClusterBinReader {
public:
    ClusterBinReader(Allocator& allocator, Span<const uint32> pages,
                     const ClusterCase& drawn) noexcept
        : pages_(pages), drawn_(drawn), views_(allocator), viewOf_(allocator) {
    }

    // item은 보이는 목록의 원소다. 그리는 섹션마다 한 번 visit(줄)을 부르고, 거짓이면 page가
    // 깨졌다.
    template <typename Visit>
    bool Run(const uint32* item, const Visit& visit) noexcept {
        const usize instance = item[0] & layout::PolyteRowMask;
        const uint32 number = item[1] & layout::PolytePlaceClusterBits;
        const uint32 view = item[2] & layout::PolyteItemViewMask;
        const PolytePageView* const page = FindPage(item[1] >> layout::PolytePlaceUnitShift);
        if (instance >= ClusterInstanceCount || page == nullptr || number >= page->ClusterCount() ||
            view >= (drawn_.columns ? ClusterViews : 1u)) {
            return false;
        }

        const PolytePageCluster cluster = page->Cluster(number);
        const bool voxels = cluster.brickCount != 0;
        voxelClusters_ += voxels ? 1u : 0u;
        const uint32 ranges = cluster.sectionRangeCount;
        for (uint32 range = 0; range < ranges; ++range) {
            const uint32 section = page->SectionRange(number, range).section;
            const uint32 state = ClusterInstances[instance].states[section];
            const uint32 bin = state >> layout::PolyteSectionBinShift;
            const bool material = (state & layout::PolyteSectionMaterialRaster) != 0;
            // 그리는 pass에 머티리얼 셰이더가 있는가다.
            const bool shaded = !drawn_.columns || drawn_.Remap()[bin] != 0;
            const bool displaced = (state & layout::PolyteSectionDisplaced) != 0 && shaded;
            // 작은 삼각형을 채우는 compute가 그리는 섹션이다(VirtualShadows 12.2절).
            const bool computed = drawn_.sharedRows &&
                                  (item[2] & layout::PolyteItemHardware) == 0 &&
                                  (voxels || !material || !shaded);
            // 메인 view의 voxel은 고정 기능 래스터가 이미 그렸다(10.6.4절).
            const bool noShadow = (state & layout::PolyteSectionNoShadow) != 0 &&
                                  (item[0] & layout::PolyteDrawsShadow) != 0;
            if ((state & layout::PolyteSectionHidden) != 0 || noShadow || computed ||
                (!drawn_.columns && (!material || voxels)) ||
                (displaced && !voxels && !drawn_.everyBin)) {
                continue;
            }

            const uint32 count = drawn_.ColumnCount();
            const uint32 column = voxels && !drawn_.everyBin    ? count - 1
                                  : material || drawn_.everyBin ? drawn_.Remap()[bin]
                                                                : 0u;
            const uint32 firstRow = drawn_.sharedRows ? 0u : view * count;
            visit(drawn_.columns ? firstRow + column : bin);
        }

        return true;
    }

    // Run이 읽은 voxel cluster의 수다.
    uint32 VoxelClusters() const noexcept {
        return voxelClusters_;
    }

private:
    const PolytePageView* FindPage(uint32 unit) noexcept {
        if (const usize* known = viewOf_.Find(unit)) {
            return &views_[*known];
        }

        const usize first = usize{unit} * layout::PolyteRootPageWords;
        if (first >= pages_.Size()) {
            return nullptr;
        }

        const usize count =
            math::Min(usize{layout::PolyteStreamingPageWords}, pages_.Size() - first);
        auto view = PolytePageView::Open(pages_.Slice(first, count), ClusterSections);
        if (!view || !viewOf_.FindOrAdd(unit, views_.Size()) || !views_.TryPushBack(view.Value())) {
            return nullptr;
        }

        return &views_[views_.Size() - 1];
    }

    Span<const uint32> pages_;
    ClusterCase drawn_;
    Array<PolytePageView> views_;
    HashMap<uint32, usize> viewOf_;
    uint32 voxelClusters_ = 0;
};

class PolyteMaterialClusterRun {
public:
    PolyteMaterialClusterRun(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
                             render::ShaderSet& shaders) noexcept
        : test_(test), renderer_(test, device, allocator, shaders), culling_(allocator),
          raster_(allocator), clusters_(allocator), scene_(allocator), candidates_(allocator),
          bothViews_(allocator), sections_(allocator), visible_(allocator),
          lists_{ClusterLists(allocator), ClusterLists(allocator)}, allocator_(allocator) {
    }

    bool Open(render::ShaderSet& shaders, PolyteTestMesh& fine, PolyteTestMesh& coarse) noexcept;
    void Run(const ClusterCase& drawn) noexcept;
    void Close() noexcept;

private:
    struct Exported {
        render::RenderHandle state;
        render::RenderHandle visible;
        render::RenderHandle bins[ClusterStages];
        render::RenderHandle arguments[ClusterStages];
    };

    bool AddScene() noexcept;
    bool AddPasses(const render::SceneGpuFrame& frame, const ClusterCase& drawn,
                   Exported& out) noexcept;
    bool AddStage(const render::SceneGpuFrame& frame, const render::PolyteRasterInputs& draw,
                  const render::PolyteVisibilityTarget& target, uint32 stage,
                  Exported& out) noexcept;
    // 모든 섹션을 view와 칸으로 나눈다. 그리지는 않는다.
    bool AddColumns(const render::SceneGpuFrame& frame, const render::PolyteRasterInputs& draw,
                    const ClusterCase& drawn, Exported& out) noexcept;
    bool ExportClusters(const render::SceneGpuFrame& frame,
                        const render::PolyteMaterialClusterInputs& inputs, uint32 stage,
                        Exported& out) noexcept;
    bool Read(const Exported& from, const ClusterCase& drawn) noexcept;
    // 단계 하나가 고른 cluster의 줄마다 자리를 expected에 넣는다(자리 차례).
    bool CollectExpected(uint32 stage, const ClusterCase& drawn,
                         Array<uint32> (&expected)[ClusterMaxRows], uint32& shared) noexcept;
    uint32 CompareStage(uint32 stage, const ClusterCase& drawn) noexcept;

    PolyteTestLog& test_;
    PolyteTestRenderer renderer_;
    render::PolyteCullGpu culling_;
    render::PolyteRasterGpu raster_;
    render::PolyteMaterialClusterGpu clusters_;
    render::PolyteRasterArgsGpu arguments_;
    render::PolyteCullView views_[ClusterViews];
    Array<ShaderFloat4> scene_;
    // view 하나와 두 view의 후보다.
    Array<render::PolyteCullCandidate> candidates_;
    Array<render::PolyteCullCandidate> bothViews_;
    Array<uint32> sections_;
    // 읽어 온 결과다.
    uint32 state_[layout::PolyteStateWords] = {};
    Array<uint32> visible_;
    ClusterLists lists_[ClusterStages];
    Allocator& allocator_;
};

bool PolyteMaterialClusterRun::Open(render::ShaderSet& shaders, PolyteTestMesh& fine,
                                    PolyteTestMesh& coarse) noexcept {
    return test_.Check(culling_.Open(shaders).IsOk() && raster_.Open(shaders).IsOk() &&
                           clusters_.Open(shaders).IsOk() &&
                           arguments_.Open(allocator_, shaders).IsOk(),
                       "the culling, raster and binning shaders open") &&
           renderer_.Track(0, fine) && renderer_.Track(1, coarse) && renderer_.LoadEveryPage() &&
           test_.Check(AddScene(), "the instances are written");
}

bool PolyteMaterialClusterRun::AddScene() noexcept {
    for (const ClusterInstance& instance : ClusterInstances) {
        const uint32 row = static_cast<uint32>(candidates_.Size());
        const uint32 start = static_cast<uint32>(sections_.Size());
        if (!AppendPolyteInstance(scene_, Mat4d::Identity(),
                                  PolytePlace(instance.ahead, instance.side),
                                  renderer_.MeshRow(instance.mesh)) ||
            !candidates_.TryPushBack(render::PolyteCullCandidate{row | instance.flags, 0}) ||
            !sections_.TryAppend(Span<const uint32>(instance.states))) {
            return false;
        }

        const usize entry = usize{row} * render::GpuSceneInstanceFloat4Count;
        scene_[entry + render::GpuSceneWorldOffsetFloat4].w = static_cast<float>(start + 1);
    }

    for (uint32 view = 0; view < ClusterViews; ++view) {
        views_[view] = MakePolyteTestView(view != 0);
        for (const render::PolyteCullCandidate& candidate : candidates_) {
            if (!bothViews_.TryPushBack(render::PolyteCullCandidate{candidate.row, view})) {
                return false;
            }
        }
    }

    return true;
}

bool PolyteMaterialClusterRun::ExportClusters(const render::SceneGpuFrame& frame,
                                              const render::PolyteMaterialClusterInputs& inputs,
                                              uint32 stage, Exported& out) noexcept {
    const auto made = clusters_.AddClusters(frame, inputs);
    if (!test_.Check(made.IsOk() && !made.Value().IsEmpty(), "the binning is recorded")) {
        return false;
    }

    constexpr graphics::ResourceAccess ReadBack = graphics::ResourceAccess::CopySource;
    const auto bins = frame.graph.ExportBuffer(made.Value().bins, ReadBack);
    const auto draws = frame.graph.ExportBuffer(made.Value().arguments, ReadBack);
    out.bins[stage] = bins ? bins.Value() : render::RenderHandle{};
    out.arguments[stage] = draws ? draws.Value() : render::RenderHandle{};
    return test_.Check(bins && draws, "the bin lists are exported");
}

bool PolyteMaterialClusterRun::AddColumns(const render::SceneGpuFrame& frame,
                                          const render::PolyteRasterInputs& draw,
                                          const ClusterCase& drawn, Exported& out) noexcept {
    const auto arguments = arguments_.AddArguments(frame, *draw.culled);
    const auto remap = render::UploadUintBuffer(frame.graph, drawn.Remap(), "PolyteTestBinRemap");
    if (!test_.Check(arguments.IsOk() && remap.IsOk(), "the raster arguments are recorded")) {
        return false;
    }

    render::PolyteMaterialClusterInputs inputs;
    inputs.culled = draw.culled;
    inputs.meshes = draw.meshes;
    inputs.sections = draw.sections;
    inputs.rasterArguments = arguments.Value();
    inputs.columns = drawn.ColumnCount();
    inputs.viewCount = ClusterViews;
    inputs.binRemap = remap.Value();
    inputs.everyBin = drawn.everyBin;
    inputs.sharedRows = drawn.sharedRows;
    inputs.voxels = draw.culled->hasVoxels;
    return ExportClusters(frame, inputs, 0, out);
}

bool PolyteMaterialClusterRun::AddStage(const render::SceneGpuFrame& frame,
                                        const render::PolyteRasterInputs& draw,
                                        const render::PolyteVisibilityTarget& target, uint32 stage,
                                        Exported& out) noexcept {
    const auto arguments = raster_.AddRaster(frame, draw, target);
    if (!test_.Check(arguments.IsOk(), "the raster passes are recorded")) {
        return false;
    }

    render::PolyteMaterialClusterInputs inputs;
    inputs.culled = draw.culled;
    inputs.meshes = draw.meshes;
    inputs.sections = draw.sections;
    inputs.rasterArguments = arguments.Value();
    inputs.binLimit = ClusterBinLimit;
    return ExportClusters(frame, inputs, stage, out);
}

bool PolyteMaterialClusterRun::AddPasses(const render::SceneGpuFrame& frame,
                                         const ClusterCase& drawn, Exported& out) noexcept {
    render::RenderGraph& graph = frame.graph;
    auto scene = render::UploadFloat4Buffer(graph, scene_.View(), "PolyteTestScene");
    auto noValues = UploadNoInstanceValues(graph);
    auto sections = render::UploadUintBuffer(graph, sections_.View(), "PolyteTestSections");
    graphics::TextureDesc depthDesc;
    depthDesc.width = static_cast<uint32>(PolyteTestScreen.x);
    depthDesc.height = static_cast<uint32>(PolyteTestScreen.y);
    depthDesc.format = graphics::PixelFormat::D32Float;
    depthDesc.usage = graphics::TextureUsage::DepthStencil;
    auto depth = graph.CreateTexture(depthDesc, "PolyteTestDepth");
    auto target = raster_.CreateTarget(frame, PolyteTestScreen);
    auto wall = MakePolyteTestHzb(graph, views_[0].current,
                                  static_cast<float>(PolyteTestNear / ClusterWallDistance));
    auto open = MakePolyteTestHzb(graph, views_[0].current, 0.0f);
    if (!test_.Check(scene && noValues && sections && depth && target && wall && open,
                     "the test inputs are made")) {
        return false;
    }

    culling_.SetCapacity(render::PolyteCullCapacity{ClusterListCapacity, ClusterListCapacity,
                                                    ClusterListCapacity, drawn.capacity});
    views_[0].occlusion = drawn.twoStages;
    render::PolyteCullInputs inputs;
    inputs.scene = scene.Value();
    inputs.instanceGroups = noValues.Value();
    inputs.instanceCustomData = noValues.Value();
    inputs.meshes = renderer_.Binding();
    inputs.candidates = drawn.columns ? bothViews_.View() : candidates_.View();
    inputs.views = Span<const render::PolyteCullView>(views_, drawn.columns ? ClusterViews : 1u);
    inputs.previousHzb = drawn.twoStages ? wall.Value() : render::GraphTextureView{};
    // 가까운 다발(약 5 m)도 voxel이 되게 한다. 거친 단계의 칸은 몇 cm다.
    render::PolyteSettings settings = renderer_.Polyte().Settings();
    settings.maxPixelsPerEdge = drawn.voxels ? 16.0f : settings.maxPixelsPerEdge;
    auto culled = culling_.AddMain(frame, settings, inputs);
    if (!test_.Check(culled.IsOk() && !culled.Value().IsEmpty(), "the culling is recorded") ||
        !test_.Check(culled.Value().hasVoxels == drawn.voxels,
                     "the culling knows whether a mesh has voxels")) {
        return false;
    }

    render::PolyteRasterInputs draw;
    draw.culled = &culled.Value();
    draw.meshes = renderer_.Binding();
    draw.sections = sections.Value();
    draw.depth = depth.Value();
    draw.depthFormat = depthDesc.format;
    draw.clearDepth = true;
    bool ok = drawn.columns ? AddColumns(frame, draw, drawn, out)
                            : AddStage(frame, draw, target.Value(), 0, out);
    if (drawn.twoStages) {
        draw.clearDepth = false;
        ok = ok &&
             test_.Check(culling_.AddPost(frame, open.Value()).IsOk(),
                         "the second culling is recorded") &&
             AddStage(frame, draw, target.Value(), 1, out);
    }

    constexpr graphics::ResourceAccess ReadBack = graphics::ResourceAccess::CopySource;
    auto state = graph.ExportBuffer(culled.Value().state, ReadBack);
    auto visible = graph.ExportBuffer(culled.Value().visible, ReadBack);
    out.state = state ? state.Value() : render::RenderHandle{};
    out.visible = visible ? visible.Value() : render::RenderHandle{};
    return ok && test_.Check(state && visible, "the lists are exported");
}

bool PolyteMaterialClusterRun::Read(const Exported& from, const ClusterCase& drawn) noexcept {
    bool ok = renderer_.ReadWords(from.state, 0, Span<uint32>(state_)) &&
              visible_.TryResize(usize{ClusterListCapacity} * layout::PolyteItemWords) &&
              renderer_.ReadWords(from.visible, 0, visible_.View());
    for (uint32 stage = 0; ok && stage < (drawn.twoStages ? ClusterStages : 1u); ++stage) {
        ClusterLists& lists = lists_[stage];
        ok = lists.bins.TryResize(drawn.StateWords() + drawn.ListCapacity()) &&
             lists.arguments.TryResize(usize{drawn.Rows()} * layout::PolyteBinArgumentWords) &&
             renderer_.ReadWords(from.bins[stage], 0, lists.bins.View()) &&
             renderer_.ReadWords(from.arguments[stage], 0, lists.arguments.View());
    }

    return test_.Check(ok, "the lists read back");
}

bool PolyteMaterialClusterRun::CollectExpected(uint32 stage, const ClusterCase& drawn,
                                               Array<uint32> (&expected)[ClusterMaxRows],
                                               uint32& shared) noexcept {
    // 소프트웨어는 앞에서, 하드웨어는 뒤에서 쌓인다. Main의 수는 Post가 시작한 자리다.
    const uint32 split[2] = {state_[layout::PolyteStateMainSoftware],
                             state_[layout::PolyteStateMainHardware]};
    const uint32 total[2] = {state_[layout::PolyteStateSoftware],
                             state_[layout::PolyteStateHardware]};
    ClusterBinReader reader(allocator_, renderer_.Pages(), drawn);
    for (uint32 place = 0; place < ClusterListCapacity; ++place) {
        const uint32 behind = ClusterListCapacity - 1 - place;
        const uint32 kind = place < total[0] ? 0u : 1u;
        const uint32 order = kind == 0 ? place : behind;
        if (order >= total[kind] || (order >= split[kind] ? 1u : 0u) != stage) {
            continue;
        }

        uint32 taken = 0;
        bool ok = true;
        uint32 sectionsInBins = 0;
        const bool read =
            reader.Run(&visible_[usize{place} * layout::PolyteItemWords], [&](uint32 bin) noexcept {
                ++sectionsInBins;
                if ((taken >> bin & 1u) == 0) {
                    taken |= 1u << bin;
                    ok = ok && expected[bin].TryPushBack(place).IsOk();
                }
            });
        if (!read || !ok) {
            return false;
        }

        shared += sectionsInBins > 1 && (taken & (taken - 1)) == 0 ? 1u : 0u;
    }

    printf("    %s Polyte material clusters %s, stage %u: %u of voxels\n", test_.backend,
           drawn.name, stage, reader.VoxelClusters());
    return test_.Check(drawn.voxels == (reader.VoxelClusters() != 0),
                       "only the voxel mesh gives voxel clusters");
}

// 필요한 목록의 길이를 돌려준다.
uint32 PolyteMaterialClusterRun::CompareStage(uint32 stage, const ClusterCase& drawn) noexcept {
    Array<uint32> expected[ClusterMaxRows] = {Array<uint32>(allocator_), Array<uint32>(allocator_),
                                              Array<uint32>(allocator_), Array<uint32>(allocator_),
                                              Array<uint32>(allocator_), Array<uint32>(allocator_),
                                              Array<uint32>(allocator_), Array<uint32>(allocator_)};
    uint32 shared = 0;
    // 한 번에 고르면 Main의 수가 0이라 모두 뒤 단계로 보인다.
    if (!test_.Check(CollectExpected(drawn.twoStages ? stage : 1u, drawn, expected, shared),
                     "the CPU reads the visible clusters")) {
        return 0;
    }

    const ClusterLists& lists = lists_[stage];
    const usize begin = drawn.StateWords();
    const usize end = begin + drawn.ListCapacity();
    uint32 wanted = 0;
    uint32 fitted = 0;
    uint32 wrong = 0;
    Array<uint32> written(allocator_);
    for (uint32 bin = 0; bin < drawn.Rows(); ++bin) {
        const uint32 count = static_cast<uint32>(expected[bin].Size());
        const uint32* const state = &lists.bins[usize{bin} * layout::PolyteBinStateWords];
        const uint32* const arguments =
            &lists.arguments[usize{bin} * layout::PolyteBinArgumentWords];
        const uint32 drawnCount = arguments[1];
        wrong += state[layout::PolyteBinStateCount] != count ? 1u : 0u;
        wrong += arguments[0] != drawn.DrawVertices(bin) || arguments[2] != 0 ||
                         arguments[3] != 0 || drawnCount > count
                     ? 1u
                     : 0u;
        wanted += count;
        fitted += drawnCount;
        if (drawnCount == 0) {
            continue;
        }

        // 넘친 목록은 앞부분만 들어 있다. 어느 cluster가 남는지는 정해져 있지 않다.
        const usize start = state[layout::PolyteBinStateStart];
        written.Clear();
        if (start < begin || start + drawnCount > end ||
            !written.TryAppend(lists.bins.View().Slice(start, drawnCount))) {
            ++wrong;
            continue;
        }

        algo::Sort(written.View());
        usize next = 0;
        for (const uint32 place : written) {
            while (next < count && expected[bin][next] < place) {
                ++next;
            }

            wrong += next == count || expected[bin][next] != place ? 1u : 0u;
            ++next;
        }
    }

    printf("    %s Polyte material clusters %s, stage %u: %u wanted, %u drawn, %u with one bin in "
           "several sections, wrong %u\n",
           test_.backend, drawn.name, stage, wanted, fitted, shared, wrong);
    (void)test_.Check(wrong == 0, "every bin lists its clusters once");
    (void)test_.Check(wanted != 0 && fitted == math::Min(wanted, drawn.ListCapacity()),
                      "the lists fill the capacity");
    // 메인 view의 목록에는 voxel이 들지 않아 잎 다발은 그런 cluster를 주지 않는다.
    (void)test_.Check(stage != 0 || shared != 0 || (drawn.voxels && !drawn.columns),
                      "some clusters use one bin twice");
    return wanted;
}

void PolyteMaterialClusterRun::Run(const ClusterCase& drawn) noexcept {
    Exported exported;
    bool ok = renderer_.RunFrame([&](const render::SceneGpuFrame& frame) noexcept {
        return AddPasses(frame, drawn, exported);
    });
    ok = ok && Read(exported, drawn);
    renderer_.Retire(exported.state);
    renderer_.Retire(exported.visible);
    for (uint32 stage = 0; stage < ClusterStages; ++stage) {
        renderer_.Retire(exported.bins[stage]);
        renderer_.Retire(exported.arguments[stage]);
    }

    if (!renderer_.EndFrame() || !ok) {
        return;
    }

    (void)test_.Check(state_[layout::PolyteStateSoftware] != 0 &&
                          state_[layout::PolyteStateHardware] != 0,
                      "both rasterizers have clusters");
    uint32 most = CompareStage(0, drawn);
    if (drawn.twoStages) {
        most = math::Max(most, CompareStage(1, drawn));
    }

    // 칸으로 나눌 때는 따로 있는 자리를 넘은 수만 남긴다.
    const uint32 reserved = drawn.ListCapacity() - drawn.capacity;
    (void)test_.Check(state_[layout::PolyteStateMaterialClusters] ==
                          most - math::Min(most, reserved),
                      "the counter keeps the wanted length");
}

void PolyteMaterialClusterRun::Close() noexcept {
    culling_.Release(renderer_.Device(), renderer_.Retired());
    renderer_.Close();
}

} // namespace

uint32 RunPolyteMaterialClusterChecks(const char* name, graphics::Device& device,
                                      Allocator& allocator) noexcept {
    PolyteTestLog test;
    test.backend = name;
    test.area = "Polyte material clusters";
    if (!render::PolyteCapsOf(device).supported) {
        printf("  [NOT RUN] %s Polyte material clusters: the device has no 64 bit image atomics "
               "for Polyte\n",
               name);
        return 0;
    }

    render::ShaderSet* set = shaders::ActiveSet();
    if (!test.Check(set != nullptr, "the active engine shader set is ready")) {
        return test.failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    PolyteTestShape shape(allocator);
    PolyteTestShape coarseShape(allocator);
    PolyteTestMesh fine(allocator);
    PolyteTestMesh coarse(allocator);
    PolyteTestShape leaves(allocator);
    PolyteTestMesh bundle(allocator);
    PolyteTestMesh coarseBeside(allocator);
    PolyteVoxelSettings voxels;
    voxels.enabled = true;
    voxels.level = 1;
    if (!test.Check(shape.MakeSphere(96, 192) && coarseShape.MakeSphere(12, 24) &&
                        leaves.MakeLeaves(3000, 12.0f) && fine.Build(shape, false) &&
                        coarse.Build(coarseShape, false) && bundle.BuildVoxels(leaves, voxels) &&
                        coarseBeside.Build(coarseShape, false),
                    "the test meshes are built")) {
        return test.failures;
    }

    {
        PolyteMaterialClusterRun run(test, device, allocator, *set);
        if (run.Open(*set, fine, coarse)) {
            const ClusterCase cases[] = {{"in one stage", false, ClusterListCapacity},
                                         {"in two stages", true, ClusterListCapacity},
                                         {"with a short list", false, 50},
                                         {"for two depth views", false, 50, true},
                                         {"for two color views", false, 50, true, true},
                                         {"for shared rows", false, 50, true, false, false, true}};
            for (const ClusterCase& drawn : cases) {
                run.Run(drawn);
            }
        }

        run.Close();
    }

    {
        PolyteMaterialClusterRun run(test, device, allocator, *set);
        if (run.Open(*set, bundle, coarseBeside)) {
            const ClusterCase cases[] = {
                {"with voxels", false, ClusterListCapacity, false, false, true},
                {"with voxels in two stages", true, ClusterListCapacity, false, false, true},
                {"with voxels for two depth views", false, 50, true, false, true},
                {"with voxels for two color views", false, 50, true, true, true},
                {"with voxels for shared rows", false, 50, true, false, true, true}};
            for (const ClusterCase& drawn : cases) {
                run.Run(drawn);
            }
        }

        run.Close();
    }

    (void)test.Check(fine.IsReleased() && coarse.IsReleased() && bundle.IsReleased() &&
                         coarseBeside.IsReleased(),
                     "the renderer released every source");
    (void)test.Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return test.failures;
}
#else
uint32 RunPolyteMaterialClusterChecks(const char* name, graphics::Device&, Allocator&) noexcept {
    printf("  [NOT RUN] %s Polyte material clusters: this build has no Polyte builder\n", name);
    return 0;
}
#endif

} // namespace sandbox
