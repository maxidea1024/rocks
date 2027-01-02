#include "VirtualShadowPagesSelfTest.h"
#include "VirtualShadowTestSettings.h"

#include "SandboxShaders.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/Memory.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LightGridGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualShadowHzbReference.h>
#include <Renderer/VirtualShadowInvalidation.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowPageReference.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <stdio.h>

namespace rocks::virtual_shadow_pages_self_test {

using namespace render::virtual_shadow_layout;
using Reference = render::VirtualShadowPageReference;

TraceScopeName RecordsCopyPass("SelfTest.VirtualShadowRecordsCopy");
TraceScopeName HzbStatePass("SelfTest.VirtualShadowHzbStates");
TraceScopeName PoolFillPass("SelfTest.VirtualShadowPoolFill");

constexpr uint32 MaxViews = 2;
constexpr uint64 SunKey = 100;
constexpr uint32 MarksPerView = 40;
constexpr uint32 CellMarksPerView = 90;
constexpr uint32 InvalidationsPerFrame = 12;
// 화면마다 HZB의 상태를 고쳐 쓰는 페이지의 수와 그 간격이다. 풀의 크기와 서로소라 겹치지 않는다.
constexpr uint32 HzbWritesPerView = 32;
constexpr uint32 HzbWriteStride = 17;
// 채우는 CS(VirtualShadowPool.rsf)의 그룹 한 변이다.
constexpr uint32 FillGroupSide = 8;
// 통계는 두 프레임 뒤에 온다: 다음 프레임이 요청하고 그다음 프레임이 읽는다.
constexpr uint32 StatsDelay = 2;
// 첫 전구와 해가 이만큼의 목록마다 쉬지 않고 움직이다 멈춘다.
constexpr uint32 MovingFrames = 6;

// 풀을 채우는 CS(VirtualShadowPool.rsf)와 같은 값이다.
uint32 PoolPattern(uint32 x, uint32 y, uint32 layer) noexcept {
    return (layer + 1) << 28 | ((x * 0x9e3779b1u) ^ (y * 0x85ebca77u)) >> 4;
}

// 페이지 하나의 한 층에 든 것이다. 채우기와 초기화만 하므로 이 셋뿐이다.
enum class LayerContent : uint8 {
    Empty,
    // 정적 층과 동적 층의 무늬다. 복사하면 동적 층에도 정적 층의 무늬가 든다.
    StaticPattern,
    DynamicPattern,
};

struct PageContent {
    LayerContent fixed = LayerContent::Empty;
    LayerContent moving = LayerContent::Empty;
    // HZB를 만들 때 원본에 들어 있던 것이다. 만든 적이 없으면 hasHzb가 거짓이다.
    LayerContent hzb = LayerContent::Empty;
    bool hasHzb = false;
};

struct ViewMarks {
    explicit ViewMarks(Allocator& allocator) noexcept : marks(allocator), cells(allocator) {
    }

    Array<render::VirtualShadowPageMark> marks;
    Array<render::VirtualShadowCellMark> cells;
    // HZB를 만드는 차례와, 그것이 이 화면의 마지막인가다. 부르지 않거나 마지막을 알리지 않는
    // 화면도 있다.
    bool builds[2] = {};
    uint32 buildCount = 0;
    // 준비한 뒤에 그린 것처럼 고쳐 쓸 HZB의 상태와, 첫 페이지다.
    uint32 hzbStates[HzbWritesPerView] = {};
    uint32 hzbFirst = 0;
    render::VirtualShadowRunNumbers numbers;
    render::RenderHandle flags;
    render::RenderHandle state;
    render::RenderHandle initPages;
};

struct CaseDesc {
    const char* label = "";
    uint32 poolPages = render::VirtualShadowMinPages;
    uint32 maxPageAge = 0;
    uint32 frames = 0;
    // 해의 단계 범위다. 17부터는 거친 페이지가 세 프레임에 한 번 다시 그려진다.
    int32 firstLevel = 8;
    int32 lastLevel = 10;
};

class PagesTest {
public:
    PagesTest(const char* name, graphics::Device& device, Allocator& allocator,
              render::ShaderSet& shaders) noexcept
        : name_(name), device_(device), allocator_(allocator), shaders_(shaders),
          handles_(allocator), pool_(allocator, device), arena_(allocator),
          cache_(allocator, device), retired_(allocator), maps_(allocator), pages_(allocator),
          views_{ViewMarks(allocator), ViewMarks(allocator)}, records_(allocator),
          words_(allocator), expectedStats_(allocator), invalidations_(allocator),
          contents_(allocator), staticHzb_(allocator), dynamicHzb_(allocator),
          hzbPages_(allocator) {
    }

    bool Open() noexcept;
    void RunCase(const CaseDesc& desc) noexcept;
    // GPU가 모르는 목록 하나를 만든다. 다음 프레임은 지난 페이지를 옮길 수 없다.
    void SkipList() noexcept;
    void Close() noexcept;

    bool Check(bool condition, const char* what) noexcept;

    uint32 Failures() const noexcept {
        return failures_;
    }

private:
    bool BuildMaps(const CaseDesc& desc) noexcept;
    bool BuildMarks() noexcept;
    bool BuildCells(uint32 view) noexcept;
    // 받는 곳 mask를 넓히는 폭이 0이 아니게 한다. 원점은 첫 화면의 카메라다.
    render::VirtualShadowScreen Screen() const noexcept {
        render::VirtualShadowScreen screen;
        screen.camera = camera_;
        screen.pixelSize = 0.001;
        screen.normalBias = 0.0005;
        screen.screenReach = 0.004;
        return screen;
    }

    bool BuildInvalidations() noexcept;
    bool Record(const CaseDesc& desc, bool restoreRecords, bool fill) noexcept;
    bool AddRecordsCopy(render::RenderGraph& graph, render::GraphBuffer records) noexcept;
    bool AddHzbStates(render::RenderGraph& graph, render::GraphBuffer records,
                      const ViewMarks& view, uint32 poolPages) noexcept;
    bool AddFill(render::RenderGraph& graph, render::GraphTexture depths,
                 uint32 poolPages) noexcept;
    bool AddNote(const render::SceneGpuFrame& frame,
                 const render::VirtualShadowRedrawGpu& redraw) noexcept;
    bool Compare(const CaseDesc& desc, Reference& reference, bool fill) noexcept;
    bool CompareInit(const Reference& reference, ViewMarks& view, Array<uint32>& modes) noexcept;
    void ComparePool(uint32 poolPages, Span<const uint32> modes) noexcept;
    // 이 화면이 초기화한 페이지와 HZB를 만든 페이지를 적는다.
    bool FollowView(Reference& reference, const ViewMarks& view, bool firstView,
                    bool fill) noexcept;
    bool PreparePatternHzbs(uint32 poolPages) noexcept;
    void CompareHzb(uint32 poolPages) noexcept;
    void CompareRecords(const Reference& reference) noexcept;
    void CompareOrder(const Reference& reference) noexcept;
    void CompareRedraw(const Reference& reference) noexcept;
    void CompareStats() noexcept;
    void MarkDrawnPages(Reference& reference) noexcept;
    bool ReadWords(render::RenderHandle handle, usize count) noexcept;
    bool CompareWords(render::RenderHandle handle, Span<const uint32> expected,
                      const char* what) noexcept;
    void Retire(render::RenderHandle& handle) noexcept;
    void RetireAll() noexcept;

    const char* name_;
    graphics::Device& device_;
    Allocator& allocator_;
    render::ShaderSet& shaders_;
    render::RenderHandleTable handles_;
    render::GraphResourcePool pool_;
    FrameArena arena_;
    render::PipelineCache cache_;
    Array<render::RenderHandle> retired_;
    render::LightGridPipelines scans_;
    graphics::PipelineHandle fill_;
    render::VirtualShadowMapList maps_;
    render::VirtualShadowPagesGpu pages_;
    RandomStream random_{4711};
    Vec3d camera_;
    uint32 viewCount_ = 0;
    uint32 frame_ = 0;
    uint32 listsBuilt_ = 0;
    uint32 failures_ = 0;
    ViewMarks views_[MaxViews];
    // 지난 프레임이 끝난 뒤의 기록이다. "그렸다"를 더해 다음 프레임에 되돌려 넣는다.
    Array<uint32> records_;
    Array<uint32> words_;
    Array<render::VirtualShadowPageStats> expectedStats_;
    Array<render::VirtualShadowInvalidation> invalidations_;
    // 풀의 페이지마다 지금 든 것이다.
    Array<PageContent> contents_;
    // 두 무늬로 채운 풀의 HZB다. 풀의 크기가 바뀔 때 다시 만든다.
    render::VirtualShadowHzbReference staticHzb_;
    render::VirtualShadowHzbReference dynamicHzb_;
    uint32 patternPages_ = 0;
    Array<Reference::HzbPage> hzbPages_;
    // 다른 무작위 값의 차례를 바꾸지 않도록 따로 쓴다.
    RandomStream hzbRandom_{97};
    // 이 프레임에 HZB를 두는가와, 지금 있는 HZB 텍스처의 페이지 수(없으면 0)다.
    bool occlusion_ = false;
    bool newHzb_ = false;
    uint32 hzbPoolPages_ = 0;
    // HZB를 만든 페이지, 그 가운데 정적 층으로 만든 것, 지난 HZB만 남은 것으로 적힌 페이지의 수다.
    uint32 hzbBuilt_ = 0;
    uint32 hzbStaticBuilt_ = 0;
    uint32 hzbPreviousSeen_ = 0;
    // 무효화가 버린 층과 낡았다고 적힌 페이지의 수다. 시험이 빈 채로 통과하지 않게 한다.
    uint32 staleSeen_ = 0;
    uint32 invalidationsUsed_ = 0;
    // 쉬는 광원과, 정적 층을 쓰지 않는 맵의 수다.
    uint32 idleSeen_ = 0;
    uint32 uncachedSeen_ = 0;
    // 물체의 변화를 미루는 맵의 페이지 가운데 그대로 쓴 것과 다시 그린 것의 수다.
    uint32 frozenKept_ = 0;
    uint32 frozenDrawn_ = 0;
    // 요청한 페이지에 켠 칸 표시와, 페이지가 없는 단계에 켠 것의 수다.
    uint32 cellMarks_ = 0;
    uint32 finerCellMarks_ = 0;
    // 움직인 만큼이다.
    double lightTurn_ = 0.0;
    double lampShift_ = 0.0;
    double sunTurn_ = 0.6;
    // 이 프레임이 지난 페이지를 모두 다시 그리는가다(VirtualShadowPagesInputs::redrawAll).
    bool redrawAll_ = false;
    // 이 프레임의 목록이 넘쳤는가와, 넘친 프레임과 그 때문에 창이 열린 프레임의 수다.
    bool listOverflowed_ = false;
    uint32 listOverflows_ = 0;
    uint32 redrawFrames_ = 0;
    // 지금까지 올라온 Polyte page의 번호로 넘기는 값과, 성기다고 적혀 다시 그린 층의 수다.
    uint32 polyteRevision_ = 1;
    // 이 프레임이 성긴 층을 다시 그리는가다(VirtualShadowPagesInputs::invalidateOnLodDelta).
    bool refinesPages_ = true;
    uint32 refinedLayers_ = 0;
    bool overflowed_ = false;
    bool copied_ = false;
    // 이 프레임에 고쳐 쓴 HZB 상태의 수다.
    uint32 hzbWritten_ = 0;
};

bool PagesTest::Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures_;
        printf("  [FAIL] %s virtual shadow pages, frame %u: %s\n", name_, frame_, what);
    }

    return condition;
}

bool PagesTest::Open() noexcept {
    graphics::ComputePipelineDesc fillDesc;
    fillDesc.bindings.writableTextures[0] = "Pool";
    auto fill = ::sandbox::shaders::CreateComputePipeline(
        device_, ::sandbox::shaders::VirtualShadowPoolFillCS, fillDesc);
    fill_ = fill ? fill.Value() : graphics::PipelineHandle{};
    return Check(fill.IsOk(), "the pool fill pipeline is created") &&
           Check(render::PrepareLightGridPipelines(shaders_, cache_, scans_).IsOk(),
                 "the scan pipelines are created") &&
           Check(pages_.Open(shaders_).IsOk(), "the page shaders open");
}

bool PagesTest::BuildMaps(const CaseDesc& desc) noexcept {
    render::VirtualShadowSettings settings = sandbox::PlainVirtualShadowSettings();
    settings.firstClipmapLevel = desc.firstLevel;
    settings.lastClipmapLevel = desc.lastLevel;
    camera_ = camera_ + Vec3d(random_.NextFloatInRange(-900.0f, 900.0f),
                              random_.NextFloatInRange(-900.0f, 900.0f), 0.0);
    viewCount_ = 1 + random_.NextUInt32Below(MaxViews);
    maps_.Begin(settings);
    bool ok = true;
    // 프레임 번호는 건너뛰기도 하므로, 이어서 만든 목록의 수로 움직이는 구간을 정한다.
    const uint32 phase = listsBuilt_++ / MovingFrames % 3;
    const bool lampMoves = phase == 1;
    const bool sunMoves = phase == 2;
    lightTurn_ += lampMoves || sunMoves ? 1.0 : 0.0;
    lampShift_ = lampMoves ? lightTurn_ : lampShift_;
    sunTurn_ = sunMoves ? 0.6 + lightTurn_ * 0.001 : sunTurn_;
    const auto lampOf = [this](uint64 lamp) noexcept {
        render::RenderLightDesc light;
        light.kind = render::RenderLightKind::Point;
        light.position =
            Vec3d(static_cast<double>(lamp) * 100.0, lamp == 0 ? lampShift_ : 0.0, 0.0);
        light.attenuationRadius = 800.0;
        return light;
    };
    const uint32 lamps = random_.NextUInt32Below(4);
    for (uint32 lamp = 0; lamp < lamps; ++lamp) {
        // 둘째 전구는 늘 마지막 mip만 읽는다. 이어서 보이는 동안 물체의 변화를 미룬다.
        const double finest = random_.NextFloatInRange(0.0f, 4.0f);
        ok = ok && maps_.AddLocalLight(lamp, lampOf(lamp), lamp == 1 ? 9.0 : finest, 10.0).IsOk();
    }

    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(0.0, math::Sin(sunTurn_), -math::Cos(sunTurn_));
    sun.tangent = Vec3d(1.0, 0.0, 0.0);
    sun.sourceRadius = 0.005f;
    for (uint32 view = 0; view < viewCount_; ++view) {
        const Vec3d eye = camera_ + Vec3d(view * 3000.0, 0.0, 0.0);
        ok = ok && maps_.AddClipmap(SunKey, view, view + 1, sun, eye).IsOk();
    }

    // 이번에 빠진 전구와 화면은 잠시 쉰다. 페이지가 그대로 이어지고 무효화를 받는다.
    Array<render::VirtualShadowMissingLight> missing(allocator_);
    ok = ok && maps_.FindMissing(missing).IsOk();
    for (const render::VirtualShadowMissingLight& light : missing) {
        const auto kept = maps_.KeepIdle(light, light.viewKey != 0 ? sun : lampOf(light.lightKey));
        ok = ok && kept.IsOk();
        idleSeen_ += kept && kept.Value() ? 1u : 0u;
    }

    ok = ok && maps_.Finish().IsOk();
    for (const render::VirtualShadowMap& map : maps_.Maps()) {
        uncachedSeen_ += map.usesStaticLayer ? 0u : 1u;
    }

    return Check(ok, "the map list is built");
}

bool PagesTest::BuildMarks() noexcept {
    const Span<const render::VirtualShadowMap> maps = maps_.Maps();
    const uint32 mapCount = static_cast<uint32>(maps.Size());
    for (uint32 view = 0; view < viewCount_; ++view) {
        // 0번: 부르지 않음, 1번: 마지막이 아닌 것 하나, 2번: 마지막 하나, 3번: 둘.
        const uint32 order = hzbRandom_.NextUInt32Below(4);
        views_[view].buildCount = order == 0 ? 0 : order == 3 ? 2 : 1;
        views_[view].builds[0] = order == 2;
        views_[view].builds[1] = true;
        views_[view].hzbFirst = hzbRandom_.NextUInt32Below(render::VirtualShadowMinPages);
        for (uint32& state : views_[view].hzbStates) {
            state = hzbRandom_.NextUInt32Below(
                (VirtualShadowHzbReady | VirtualShadowHzbPrevious | VirtualShadowHzbChanged) + 1);
        }

        Array<render::VirtualShadowPageMark>& marks = views_[view].marks;
        marks.Clear();
        while (marks.Size() < MarksPerView) {
            const uint32 number = random_.NextUInt32Below(mapCount);
            const render::VirtualShadowMap& map = maps[number];
            if (map.idle || (map.view != render::VirtualShadowAllViews && map.view != view)) {
                continue;
            }

            render::VirtualShadowPageMark mark;
            mark.map = number;
            mark.mip =
                map.clipmap
                    ? 0
                    : map.firstMip + random_.NextUInt32Below(VirtualShadowMipCount - map.firstMip);
            mark.detail = random_.NextUInt32Below(4) != 0;
            const uint32 side = VirtualShadowMapPages >> mark.mip;
            mark.firstX = random_.NextUInt32Below(side);
            mark.firstY = random_.NextUInt32Below(side);
            mark.lastX = math::Min(mark.firstX + random_.NextUInt32Below(6), side - 1);
            mark.lastY = math::Min(mark.firstY + random_.NextUInt32Below(6), side - 1);
            if (!Check(marks.TryPushBack(mark).IsOk(), "the marks allocate")) {
                return false;
            }
        }

        if (!BuildCells(view)) {
            return false;
        }
    }

    return true;
}

// 요청한 페이지의 칸과, 그 페이지가 대신하는 더 또렷한 단계의 칸을 켠다. 뒤의 것은 페이지가
// 없으므로 mask가 요청한 페이지로 옮겨 가야 한다.
bool PagesTest::BuildCells(uint32 view) noexcept {
    constexpr int32 Side = static_cast<int32>(VirtualShadowMapPages * VirtualShadowMaskCells);
    constexpr int32 Cells = static_cast<int32>(VirtualShadowMaskCells);
    const Span<const render::VirtualShadowMap> maps = maps_.Maps();
    const Span<const render::VirtualShadowPageMark> marks = views_[view].marks.View();
    Array<render::VirtualShadowCellMark>& cells = views_[view].cells;
    cells.Clear();
    for (uint32 count = 0; count < CellMarksPerView; ++count) {
        const render::VirtualShadowPageMark& mark =
            marks[random_.NextUInt32Below(static_cast<uint32>(marks.Size()))];
        // mask가 없는 맵의 표시는 아무 일도 하지 않는다.
        if (!maps[mark.map].clipmap) {
            continue;
        }

        render::VirtualShadowCellMark cell;
        cell.map = mark.map;
        int32 x = static_cast<int32>(mark.firstX) * Cells;
        int32 y = static_cast<int32>(mark.firstY) * Cells;
        const bool finer = random_.NextUInt32Below(2) == 0 && mark.map > 0 &&
                           maps[mark.map - 1].clipmap && maps[mark.map - 1].stepsLeft > 0;
        if (finer) {
            --cell.map;
            const IntVec2 next = maps[cell.map].nextOffset;
            x = (x - next.x * Cells) * 2;
            y = (y - next.y * Cells) * 2;
        }

        x += static_cast<int32>(random_.NextUInt32Below(64)) - 16;
        y += static_cast<int32>(random_.NextUInt32Below(64)) - 16;
        const int32 lastX = x + static_cast<int32>(random_.NextUInt32Below(24));
        const int32 lastY = y + static_cast<int32>(random_.NextUInt32Below(24));
        if (x < 0 || y < 0 || lastX >= Side || lastY >= Side) {
            continue;
        }

        cell.firstX = static_cast<uint32>(x);
        cell.firstY = static_cast<uint32>(y);
        cell.lastX = static_cast<uint32>(lastX);
        cell.lastY = static_cast<uint32>(lastY);
        cellMarks_ += finer ? 0u : 1u;
        finerCellMarks_ += finer ? 1u : 0u;
        if (!Check(cells.TryPushBack(cell).IsOk(), "the cell marks allocate")) {
            return false;
        }
    }

    return true;
}

// 맵 둘레의 임의의 상자다. 페이지 경계에 닿아 단정밀도로 갈리는 것은 뺀다.
bool PagesTest::BuildInvalidations() noexcept {
    // 모호한지 보는 폭(texel)이다. 광원 바로 앞의 상자에서 셰이더의 오차보다 넉넉하다.
    constexpr double Slack = 0.5;
    const auto next = [this]() noexcept { return random_.NextFloatInRange(-1.0f, 1.0f); };
    invalidations_.Clear();
    const Span<const render::VirtualShadowMap> maps = maps_.Maps();
    for (uint32 count = 0; count < InvalidationsPerFrame; ++count) {
        const uint32 number = random_.NextUInt32Below(static_cast<uint32>(maps.Size()));
        const render::VirtualShadowMap& map = maps[number];
        const double reach = map.clipmap ? static_cast<double>(1u << (map.level + 1)) : 800.0;
        // 작은 상자가 많게 한다.
        const double size = reach / static_cast<double>(1u << random_.NextUInt32Below(10));
        render::VirtualShadowInvalidation box;
        box.center = map.projection.origin + Vec3d(next(), next(), next()) * reach;
        box.extent = Vec3(static_cast<float>(size * math::Abs(next())),
                          static_cast<float>(size * math::Abs(next())),
                          static_cast<float>(size * math::Abs(next())));
        box.firstMap = number;
        box.maps = number + 1 < maps.Size() && random_.NextUInt32Below(2) == 0 ? 3u : 1u;
        box.touchesStatic = random_.NextUInt32Below(2) == 0;
        box.wholeMaps = random_.NextUInt32Below(40) == 0;
        bool ambiguous = false;
        for (uint32 step = 0; step < (box.maps == 3u ? 2u : 1u); ++step) {
            const render::VirtualShadowMap& each = maps[number + step];
            const uint32 mips = each.clipmap ? 1 : VirtualShadowMipCount;
            for (uint32 mip = each.firstMip; mip < mips; ++mip) {
                ambiguous =
                    ambiguous ||
                    render::VirtualShadowInvalidatedPagesOf(each, mip, box, camera_, Slack) !=
                        render::VirtualShadowInvalidatedPagesOf(each, mip, box, camera_, -Slack);
            }
        }

        if (!ambiguous && !Check(invalidations_.TryPushBack(box).IsOk(), "the boxes allocate")) {
            return false;
        }
    }

    invalidationsUsed_ += static_cast<uint32>(invalidations_.Size());
    return true;
}

bool PagesTest::AddRecordsCopy(render::RenderGraph& graph, render::GraphBuffer records) noexcept {
    graphics::BufferDesc desc;
    desc.size = records_.Size() * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto source = graph.CreateBuffer(desc, "SelfTestRecords");
    if (!source ||
        !graph.UploadBuffer(
            source.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(records_.Data()), desc.size))) {
        return false;
    }

    const render::GraphBuffer from = source.Value();
    const uint64 bytes = desc.size;
    render::GraphPassAccesses accesses(graph);
    accesses.Buffer(from, graphics::ResourceAccess::CopySource)
        .Buffer(records, graphics::ResourceAccess::CopyDestination);
    copied_ = false;
    bool* const copied = &copied_;
    return graph
        .AddPass(RecordsCopyPass, render::GraphPassKind::Copy, render::GraphPassFlags::None,
                 accesses,
                 [from, records, bytes, copied](render::GraphPassContext& pass) noexcept {
                     *copied = pass.Commands()
                                   .CopyBuffer(pass.Buffer(records), 0, pass.Buffer(from), 0, bytes)
                                   .IsOk();
                 })
        .IsOk();
}

// 페이지마다 기록의 word 하나를 바꾼다. 그 페이지를 쓰는지는 보지 않는다. 쓰지 않는 페이지의 값은
// 새로 줄 때 지워져야 한다.
bool PagesTest::AddHzbStates(render::RenderGraph& graph, render::GraphBuffer records,
                             const ViewMarks& view, uint32 poolPages) noexcept {
    graphics::BufferDesc desc;
    desc.size = sizeof(view.hzbStates);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto source = graph.CreateBuffer(desc, "SelfTestHzbStates");
    if (!source ||
        !graph.UploadBuffer(source.Value(),
                            Span<const uint8>(reinterpret_cast<const uint8*>(view.hzbStates),
                                              sizeof(view.hzbStates)))) {
        return false;
    }

    const render::GraphBuffer from = source.Value();
    const uint32 first = view.hzbFirst;
    render::GraphPassAccesses accesses(graph);
    accesses.Buffer(from, graphics::ResourceAccess::CopySource)
        .Buffer(records, graphics::ResourceAccess::CopyDestination);
    uint32* const written = &hzbWritten_;
    return graph
        .AddPass(
            HzbStatePass, render::GraphPassKind::Copy, render::GraphPassFlags::None, accesses,
            [from, records, first, poolPages, written](render::GraphPassContext& pass) noexcept {
                for (uint32 index = 0; index < HzbWritesPerView; ++index) {
                    const uint32 page = (first + index * HzbWriteStride) % poolPages;
                    const uint64 word =
                        uint64{page} * VirtualShadowRecordWords + VirtualShadowRecordHzb;
                    *written += pass.Commands()
                                        .CopyBuffer(pass.Buffer(records), word * sizeof(uint32),
                                                    pass.Buffer(from), index * sizeof(uint32),
                                                    sizeof(uint32))
                                        .IsOk()
                                    ? 1u
                                    : 0u;
                }
            })
        .IsOk();
}

bool PagesTest::AddFill(render::RenderGraph& graph, render::GraphTexture depths,
                        uint32 poolPages) noexcept {
    graphics::TextureViewDesc desc;
    desc.dimension = graphics::TextureViewDimension::Texture2DArray;
    desc.mipCount = 1;
    desc.access = graphics::ViewAccess::ReadWrite;
    auto view = graph.CreateTextureView(depths, desc);
    if (!view) {
        return false;
    }

    const uint32 row = render::VirtualShadowPoolRowPages(poolPages);
    const uint32 rows = (poolPages + row - 1) / row;
    const uint32 groupsX = row * VirtualShadowPageTexels / FillGroupSide;
    const uint32 groupsY = rows * VirtualShadowPageTexels / FillGroupSide;
    const render::GraphTextureView target = view.Value();
    const graphics::PipelineHandle pipeline = fill_;
    render::GraphPassAccesses accesses(graph);
    accesses.TextureView(target, graphics::ResourceAccess::UavCompute);
    return graph
        .AddPass(PoolFillPass, render::GraphPassKind::Compute, render::GraphPassFlags::None,
                 accesses,
                 [target, pipeline, groupsX, groupsY](render::GraphPassContext& pass) noexcept {
                     pass.Commands().SetPipeline(pipeline);
                     pass.Commands().SetWritableTexture(0, pass.View(target));
                     pass.Commands().Dispatch(groupsX, groupsY);
                 })
        .IsOk();
}

// 목록 여덟의 수를 올리고 넘친 것을 적게 한다. 수가 용량과 같은 것은 넘친 것이 아니다.
bool PagesTest::AddNote(const render::SceneGpuFrame& frame,
                        const render::VirtualShadowRedrawGpu& redraw) noexcept {
    uint32 counters[VirtualShadowOverflowLists + 1] = {};
    render::VirtualShadowListCount counts[VirtualShadowOverflowLists];
    const uint32 used = 1 + random_.NextUInt32Below(VirtualShadowOverflowLists);
    for (uint32 index = 0; index < used; ++index) {
        // 첫 word는 비워 두고 뒤에서부터 채운다. 자리를 잘못 읽으면 드러난다.
        counts[index] = {VirtualShadowOverflowLists - index, 1 + random_.NextUInt32Below(1000)};
        counters[counts[index].word] = counts[index].limit - random_.NextUInt32Below(2);
    }

    counters[0] = 5000;
    if (random_.NextUInt32Below(5) == 0) {
        const render::VirtualShadowListCount& full = counts[random_.NextUInt32Below(used)];
        counters[full.word] = full.limit + 1 + random_.NextUInt32Below(100);
        listOverflowed_ = true;
    }

    graphics::BufferDesc desc;
    desc.size = sizeof(counters);
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
    auto buffer = frame.graph.CreateBuffer(desc, "SelfTest.ListCounters");
    return buffer.IsOk() &&
           frame.graph
               .UploadBuffer(
                   buffer.Value(),
                   Span<const uint8>(reinterpret_cast<const uint8*>(counters), sizeof(counters)))
               .IsOk() &&
           redraw
               .Note(frame, buffer.Value(),
                     Span<const render::VirtualShadowListCount>(counts, used))
               .IsOk();
}

bool PagesTest::Record(const CaseDesc& desc, bool restoreRecords, bool fill) noexcept {
    render::RenderGraphDesc graphDesc;
    graphDesc.device = &device_;
    graphDesc.handles = &handles_;
    graphDesc.pool = &pool_;
    graphDesc.arena = &arena_;
    graphDesc.frame = frame_;
    render::RenderGraph graph(graphDesc);
    const render::SceneGpuFrame frame{device_, handles_, graph, cache_, shaders_, retired_, frame_};
    pages_.RequestReadback(frame);
    render::VirtualShadowPagesInputs inputs;
    inputs.maps = &maps_;
    inputs.viewCount = viewCount_;
    inputs.poolPages = desc.poolPages;
    inputs.maxPageAge = desc.maxPageAge;
    inputs.frame = frame_;
    inputs.scans = &scans_;
    inputs.invalidations = invalidations_.View();
    inputs.redrawAll = redrawAll_;
    inputs.polyteRevision = polyteRevision_;
    inputs.invalidateOnLodDelta = refinesPages_;
    inputs.occlusion = occlusion_;
    if (!Check(pages_.BeginFrame(frame, inputs).IsOk(), "the frame begins")) {
        return false;
    }

    const auto exportBuffer = [&graph](render::GraphBuffer buffer,
                                       render::RenderHandle& out) noexcept {
        auto exported = graph.ExportBuffer(buffer, graphics::ResourceAccess::CopySource);
        out = exported ? exported.Value() : render::RenderHandle{};
        return exported.IsOk();
    };
    for (uint32 view = 0; view < viewCount_; ++view) {
        ViewMarks& target = views_[view];
        auto buffers = pages_.BeginView(frame, view, Screen());
        if (!Check(buffers.IsOk(), "the view begins")) {
            return false;
        }

        target.numbers = pages_.Numbers();
        bool ok = true;
        if (view == 0 && restoreRecords) {
            ok = AddRecordsCopy(graph, buffers.Value().records);
        }

        if (view == 0 && fill) {
            ok = ok && AddFill(graph, buffers.Value().depths, desc.poolPages);
        }

        ok = ok && pages_.FinishView(frame, target.marks.View(), target.cells.View()).IsOk() &&
             AddNote(frame, *buffers.Value().redraw) &&
             buffers.Value().hzb.IsNull() == !occlusion_ &&
             AddHzbStates(graph, buffers.Value().records, target, desc.poolPages);
        for (uint32 build = 0; build < target.buildCount; ++build) {
            ok = ok && pages_.BuildHzb(frame, target.builds[build]).IsOk();
        }

        ok = ok && exportBuffer(buffers.Value().flags, target.flags) &&
             exportBuffer(pages_.State(), target.state) &&
             exportBuffer(pages_.InitPages(), target.initPages);
        if (!Check(ok, "the page passes are recorded")) {
            return false;
        }
    }

    hzbWritten_ = 0;
    if (!Check(pages_.EndFrame(frame).IsOk(), "the frame ends")) {
        return false;
    }

    const auto executed = graph.Execute();
    if (!executed) {
        printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
               graph.LastError().Data());
    }

    return Check(executed.IsOk() && device_.WaitIdle().IsOk(), "the graph executes") &&
           Check(hzbWritten_ == viewCount_ * HzbWritesPerView,
                 "the occlusion states are written") &&
           Check(!restoreRecords || copied_, "the page records are copied back");
}

bool PagesTest::ReadWords(render::RenderHandle handle, usize count) noexcept {
    auto buffer = handles_.Buffer(handle);
    return Check(buffer.IsOk() && words_.TryResize(count).IsOk() &&
                     device_
                         .ReadBuffer(buffer.Value(), 0,
                                     Span<uint8>(reinterpret_cast<uint8*>(words_.Data()),
                                                 count * sizeof(uint32)))
                         .IsOk(),
                 "a result reads back");
}

bool PagesTest::CompareWords(render::RenderHandle handle, Span<const uint32> expected,
                             const char* what) noexcept {
    if (!ReadWords(handle, expected.Size())) {
        return false;
    }

    uint32 wrong = 0;
    for (usize word = 0; word < expected.Size(); ++word) {
        if (words_[word] != expected[word] && wrong++ == 0) {
            printf("    word %zu is 0x%08x, the reference 0x%08x\n", word, words_[word],
                   expected[word]);
        }
    }

    if (wrong != 0) {
        printf("    %u of %zu words are wrong\n", wrong, expected.Size());
    }

    return Check(wrong == 0, what);
}

bool PagesTest::CompareInit(const Reference& reference, ViewMarks& view,
                            Array<uint32>& modes) noexcept {
    if (!ReadWords(view.state, VirtualShadowStateWords)) {
        return false;
    }

    const uint32 count = words_[VirtualShadowStateInitPages];
    const bool counts = words_[VirtualShadowStateFree] == reference.FreePages() &&
                        words_[VirtualShadowStateNew] == reference.NewRequests() &&
                        words_[VirtualShadowStateFailed] == reference.FailedRequests();
    if (!counts) {
        printf("    free %u, new %u, failed %u; the reference %u, %u, %u\n",
               words_[VirtualShadowStateFree], words_[VirtualShadowStateNew],
               words_[VirtualShadowStateFailed], reference.FreePages(), reference.NewRequests(),
               reference.FailedRequests());
    }

    (void)Check(counts, "the page counts match the reference");
    (void)Check(words_[VirtualShadowStateArguments] == VirtualShadowInitTiles &&
                    words_[VirtualShadowStateArguments + 2] == 1,
                "the arguments of the clear cover each page");
    if (!Check(count == reference.InitPages().Size(), "as many pages are cleared") || count == 0) {
        return count == 0;
    }

    if (!ReadWords(view.initPages, count)) {
        return false;
    }

    // 차례는 정해져 있지 않다. 페이지마다 방법 + 1을 적어 견준다.
    constexpr uint32 PageMask = (1u << VirtualShadowInitModeShift) - 1;
    uint32 wrong = 0;
    Array<uint32> found(allocator_);
    if (!Check(found.TryResize(modes.Size()).IsOk(), "the modes allocate")) {
        return false;
    }

    for (const uint32 item : words_.View().Left(count)) {
        const uint32 page = item & PageMask;
        if (page >= found.Size() || found[page] != 0) {
            ++wrong;
            continue;
        }

        found[page] = (item >> VirtualShadowInitModeShift) + 1;
    }

    for (const Reference::InitPage& page : reference.InitPages()) {
        wrong += found[page.page] != page.mode + 1 ? 1u : 0u;
        // 한 프레임에 두 번 초기화하면 앞의 것이 비운 뒤의 상태를 물려받는다.
        if (modes[page.page] != VirtualShadowInitBoth + 1) {
            modes[page.page] = page.mode + 1;
        }
    }

    return Check(wrong == 0, "the cleared pages match the reference");
}

void PagesTest::ComparePool(uint32 poolPages, Span<const uint32> modes) noexcept {
    const uint32 row = render::VirtualShadowPoolRowPages(poolPages);
    const uint32 width = row * VirtualShadowPageTexels;
    const uint32 height = (poolPages + row - 1) / row * VirtualShadowPageTexels;
    const usize texels = usize{width} * height;
    auto texture = handles_.Texture(pages_.Depths());
    if (!Check(texture.IsOk() && words_.TryResize(texels * VirtualShadowPoolLayers).IsOk() &&
                   device_
                       .ReadTexture(texture.Value(), 0, 0,
                                    Span<uint8>(reinterpret_cast<uint8*>(words_.Data()),
                                                words_.Size() * sizeof(uint32)))
                       .IsOk(),
               "the pool reads back")) {
        return;
    }

    uint32 wrong = 0;
    for (uint32 y = 0; y < height; ++y) {
        for (uint32 x = 0; x < width; ++x) {
            const uint32 page = y / VirtualShadowPageTexels * row + x / VirtualShadowPageTexels;
            const uint32 mode = page < poolPages ? modes[page] : 0;
            uint32 fixed = PoolPattern(x, y, VirtualShadowPoolStaticLayer);
            uint32 moving = PoolPattern(x, y, VirtualShadowPoolDynamicLayer);
            if (mode == VirtualShadowInitBoth + 1) {
                fixed = 0;
                moving = 0;
            } else if (mode == VirtualShadowInitCopyStatic + 1) {
                moving = fixed;
            } else if (mode == VirtualShadowInitDynamic + 1) {
                moving = 0;
            }

            const usize texel = usize{y} * width + x;
            if ((words_[texels * VirtualShadowPoolDynamicLayer + texel] != moving ||
                 words_[texels * VirtualShadowPoolStaticLayer + texel] != fixed) &&
                wrong++ == 0) {
                printf("    texel (%u, %u) of page %u (mode %u) holds 0x%08x and 0x%08x\n", x, y,
                       page, mode, words_[texels * VirtualShadowPoolDynamicLayer + texel],
                       words_[texels * VirtualShadowPoolStaticLayer + texel]);
            }
        }
    }

    (void)Check(wrong == 0, "only the cleared pages change in the pool");
}

bool PagesTest::PreparePatternHzbs(uint32 poolPages) noexcept {
    if (patternPages_ == poolPages) {
        return true;
    }

    Array<float> depths(allocator_);
    if (!Check(
            staticHzb_.Resize(poolPages).IsOk() && dynamicHzb_.Resize(poolPages).IsOk() &&
                depths.TryResize(usize{VirtualShadowPageTexels} * VirtualShadowPageTexels).IsOk(),
            "the reference occlusion textures allocate")) {
        return false;
    }

    const uint32 row = render::VirtualShadowPoolRowPages(poolPages);
    for (uint32 page = 0; page < poolPages; ++page) {
        const uint32 left = page % row * VirtualShadowPageTexels;
        const uint32 top = page / row * VirtualShadowPageTexels;
        for (uint32 layer = 0; layer < VirtualShadowPoolLayers; ++layer) {
            for (uint32 texel = 0; texel < depths.Size(); ++texel) {
                depths[texel] = platform::BitCast<float>(
                    PoolPattern(left + texel % VirtualShadowPageTexels,
                                top + texel / VirtualShadowPageTexels, layer));
            }

            (layer == VirtualShadowPoolStaticLayer ? staticHzb_ : dynamicHzb_)
                .Build(page, depths.View());
        }
    }

    patternPages_ = poolPages;
    return true;
}

bool PagesTest::FollowView(Reference& reference, const ViewMarks& view, bool firstView,
                           bool fill) noexcept {
    if (firstView && fill) {
        for (PageContent& page : contents_) {
            page.fixed = LayerContent::StaticPattern;
            page.moving = LayerContent::DynamicPattern;
        }
    }

    for (const Reference::InitPage& page : reference.InitPages()) {
        PageContent& content = contents_[page.page];
        if (page.mode == VirtualShadowInitBoth) {
            content.fixed = LayerContent::Empty;
        }

        content.moving =
            page.mode == VirtualShadowInitCopyStatic ? content.fixed : LayerContent::Empty;
    }

    for (uint32 index = 0; index < HzbWritesPerView; ++index) {
        const uint32 page =
            (view.hzbFirst + index * HzbWriteStride) % static_cast<uint32>(contents_.Size());
        const uint32 state = view.hzbStates[index];
        reference.SetHzbState(page, (state & VirtualShadowHzbReady) != 0,
                              (state & VirtualShadowHzbPrevious) != 0,
                              (state & VirtualShadowHzbChanged) != 0);
    }

    // HZB를 끈 프레임에는 만들라고 해도 아무 일도 없다.
    for (uint32 build = 0; occlusion_ && build < view.buildCount; ++build) {
        hzbPages_.Clear();
        if (!Check(reference.BuildHzbPages(maps_.Maps(), view.builds[build], hzbPages_).IsOk(),
                   "the pages with a new occlusion texture are listed")) {
            return false;
        }

        for (const Reference::HzbPage& page : hzbPages_) {
            PageContent& content = contents_[page.page];
            content.hzb = page.staticLayer ? content.fixed : content.moving;
            content.hasHzb = true;
            hzbStaticBuilt_ += page.staticLayer ? 1u : 0u;
        }

        hzbBuilt_ += static_cast<uint32>(hzbPages_.Size());
    }

    return true;
}

// 만든 페이지의 texel만 본다. 만들지 않은 페이지의 것은 정해지지 않았다.
void PagesTest::CompareHzb(uint32 poolPages) noexcept {
    const uint32 row = render::VirtualShadowPoolRowPages(poolPages);
    const uint32 rows = (poolPages + row - 1) / row;
    auto texture = handles_.Texture(pages_.Hzb());
    if (!Check(texture.IsOk(), "the occlusion texture is kept")) {
        return;
    }

    for (uint32 mip = 0; mip < VirtualShadowHzbMips; ++mip) {
        const uint32 side = VirtualShadowHzbPageTexels >> mip;
        const uint32 width = row * side;
        if (!Check(words_.TryResize(usize{width} * rows * side).IsOk() &&
                       device_
                           .ReadTexture(texture.Value(), mip, 0,
                                        Span<uint8>(reinterpret_cast<uint8*>(words_.Data()),
                                                    words_.Size() * sizeof(uint32)))
                           .IsOk(),
                   "the occlusion texture reads back")) {
            return;
        }

        uint32 wrong = 0;
        for (uint32 page = 0; page < poolPages; ++page) {
            const PageContent& content = contents_[page];
            if (!content.hasHzb) {
                continue;
            }

            for (uint32 texel = 0; texel < side * side; ++texel) {
                const uint32 x = texel % side;
                const uint32 y = texel / side;
                float expected = 0.0f;
                if (content.hzb == LayerContent::StaticPattern) {
                    expected = staticHzb_.At(page, mip, x, y);
                } else if (content.hzb == LayerContent::DynamicPattern) {
                    expected = dynamicHzb_.At(page, mip, x, y);
                }

                const uint32 bits = platform::BitCast<uint32>(expected);
                const uint32 found =
                    words_[(usize{page / row} * side + y) * width + page % row * side + x];
                if (found != bits && wrong++ == 0) {
                    printf("    mip %u, texel (%u, %u) of page %u (content %u) holds 0x%08x, the "
                           "reference 0x%08x\n",
                           mip, x, y, page, static_cast<uint32>(content.hzb), found, bits);
                }
            }
        }

        (void)Check(wrong == 0, "the occlusion texture matches the reference");
    }
}

void PagesTest::CompareRecords(const Reference& reference) noexcept {
    const Span<const Reference::Page> pages = reference.Pages();
    if (!ReadWords(pages_.Records(), pages.Size() * VirtualShadowRecordWords)) {
        return;
    }

    uint32 wrong = 0;
    for (usize number = 0; number < pages.Size(); ++number) {
        const Reference::Page& page = pages[number];
        const uint32* const row = words_.Data() + number * VirtualShadowRecordWords;
        bool same = row[VirtualShadowRecordMap] == (page.used ? page.map : VirtualShadowNone);
        uint32 state = 0;
        const uint32 hzb = (page.hzbReady ? VirtualShadowHzbReady : 0u) |
                           (page.hzbPrevious ? VirtualShadowHzbPrevious : 0u) |
                           (page.hzbChanged ? VirtualShadowHzbChanged : 0u);
        if (page.used) {
            state = page.x | page.y << VirtualShadowRecordPageYShift |
                    page.mip << VirtualShadowRecordMipShift |
                    (page.staticValid ? VirtualShadowStaticValid : 0u) |
                    (page.dynamicValid ? VirtualShadowDynamicValid : 0u) |
                    (page.dynamicStale ? VirtualShadowDynamicStale : 0u) |
                    (page.staticClean ? VirtualShadowStaticClean : 0u) |
                    (page.dynamicClean ? VirtualShadowDynamicClean : 0u) |
                    (page.drawnDetail ? VirtualShadowDrawnDetail : 0u) |
                    (page.coarseRequest ? VirtualShadowCoarseRequest : 0u) |
                    (page.staticLodPending ? VirtualShadowStaticLodPending : 0u) |
                    (page.dynamicLodPending ? VirtualShadowDynamicLodPending : 0u);
            same = same && (row[VirtualShadowRecordState] & ~VirtualShadowGroupMask) == state &&
                   row[VirtualShadowRecordRequested] == page.requested &&
                   row[VirtualShadowRecordDrawn] == page.drawn &&
                   row[VirtualShadowRecordStaticDrawn] == page.staticDrawn &&
                   row[VirtualShadowRecordStaticLodPage] == page.staticLodPage &&
                   row[VirtualShadowRecordDynamicLodPage] == page.dynamicLodPage &&
                   row[VirtualShadowRecordHzb] == hzb;
            hzbPreviousSeen_ += page.hzbPrevious ? 1u : 0u;
        }

        staleSeen_ += page.used && page.dynamicStale ? 1u : 0u;
        if (!same && wrong++ == 0) {
            printf("    page %zu: map %u, state 0x%08x, requested %u, drawn %u, static %u, "
                   "hzb %u; the reference %u, 0x%08x, %u, %u, %u, %u\n",
                   number, row[VirtualShadowRecordMap], row[VirtualShadowRecordState],
                   row[VirtualShadowRecordRequested], row[VirtualShadowRecordDrawn],
                   row[VirtualShadowRecordStaticDrawn], row[VirtualShadowRecordHzb],
                   page.used ? page.map : VirtualShadowNone, state, page.requested, page.drawn,
                   page.staticDrawn, hzb);
        }
    }

    (void)Check(wrong == 0, "the page records match the reference");
    (void)Check(records_.TryResize(words_.Size()).IsOk(), "the records are kept");
    for (usize word = 0; word < records_.Size(); ++word) {
        records_[word] = words_[word];
    }
}

void PagesTest::CompareOrder(const Reference& reference) noexcept {
    const usize count = reference.Order().Size();
    if (!ReadWords(pages_.Order(), VirtualShadowOrderPages + count)) {
        return;
    }

    const uint32 head = words_[VirtualShadowOrderHead];
    uint32 wrong = 0;
    for (usize index = 0; index < count; ++index) {
        wrong +=
            words_[VirtualShadowOrderPages + (head + index) % count] != reference.Order()[index]
                ? 1u
                : 0u;
    }

    (void)Check(wrong == 0, "the order of the pages matches the reference");
}

void PagesTest::CompareRedraw(const Reference& reference) noexcept {
    const render::VirtualShadowRedrawReference::State& state = reference.Redraw().Current();
    uint32 expected[VirtualShadowRedrawGrew + 1] = {};
    expected[VirtualShadowRedrawNoted] = state.noted ? 1u : 0u;
    expected[VirtualShadowRedrawFrame] = state.frame;
    expected[VirtualShadowRedrawFirst] = state.first;
    expected[VirtualShadowRedrawLast] = state.last;
    expected[VirtualShadowRedrawAgain] = state.again ? 1u : 0u;
    expected[VirtualShadowRedrawNext] = state.next;
    expected[VirtualShadowRedrawLength] = state.length;
    expected[VirtualShadowRedrawLeft] = state.left;
    expected[VirtualShadowRedrawCursor] = state.cursor;
    expected[VirtualShadowRedrawStart] = state.start;
    expected[VirtualShadowRedrawCount] = state.count;
    expected[VirtualShadowRedrawCeiling] = state.ceiling;
    expected[VirtualShadowRedrawGrew] = state.grew ? 1u : 0u;
    (void)CompareWords(pages_.Redraw(), Span<const uint32>(expected),
                       "the pages to redraw after a full list match the reference");
    listOverflows_ += state.noted ? 1u : 0u;
    redrawFrames_ += state.count != 0 ? 1u : 0u;
}

// 쓰고 있는 페이지의 일부에 무엇을 그린 것처럼 한다. 그러면 다음에 정적 층을 복사한다. 일부는
// 변하는 물체가 그려진 것으로, page가 덜 올라와 성기게 그린 것으로, 또는 Polyte를 그려 HZB를 다시
// 만들어야 하는 것으로 적는다.
void PagesTest::MarkDrawnPages(Reference& reference) noexcept {
    for (uint32 page = 0; page < reference.Pages().Size(); ++page) {
        if (!reference.Pages()[page].used || random_.NextUInt32Below(3) == 0) {
            continue;
        }

        const bool staticLayer = random_.NextUInt32Below(2) == 0;
        uint32* const record = &records_[usize{page} * VirtualShadowRecordWords];
        if (hzbRandom_.NextUInt32Below(2) == 0) {
            const bool usesStatic = maps_.Maps()[reference.Pages()[page].map].usesStaticLayer;
            reference.MarkPolyteDrawn(page, staticLayer, usesStatic);
            // HZB는 원본 층에 그렸을 때만 다시 만든다(11.2절).
            record[VirtualShadowRecordHzb] |=
                staticLayer || !usesStatic ? VirtualShadowHzbChanged : 0u;
        } else {
            reference.MarkDrawn(page, staticLayer);
        }

        uint32& state = record[VirtualShadowRecordState];
        state &= ~(staticLayer ? VirtualShadowStaticClean : VirtualShadowDynamicClean);
        if (random_.NextUInt32Below(4) == 0) {
            reference.MarkStale(page);
            state |= VirtualShadowDynamicStale;
        }

        if (random_.NextUInt32Below(3) == 0) {
            const bool toStatic = random_.NextUInt32Below(2) == 0;
            reference.MarkLodPending(page, toStatic, polyteRevision_);
            state |= toStatic ? VirtualShadowStaticLodPending : VirtualShadowDynamicLodPending;
            record[toStatic ? VirtualShadowRecordStaticLodPage
                            : VirtualShadowRecordDynamicLodPage] = polyteRevision_;
        }
    }
}

void PagesTest::CompareStats() noexcept {
    if (expectedStats_.Size() < StatsDelay) {
        return;
    }

    const render::VirtualShadowPageStats& wanted =
        expectedStats_[expectedStats_.Size() - StatsDelay];
    const render::VirtualShadowPageStats& stats = pages_.Stats();
    const bool same = stats.poolPages == wanted.poolPages && stats.usedPages == wanted.usedPages &&
                      stats.newPages == wanted.newPages &&
                      stats.failedRequests == wanted.failedRequests &&
                      stats.initializedPages == wanted.initializedPages;
    if (!same) {
        printf("    pool %u, used %u, new %u, failed %u, cleared %u; expected %u, %u, %u, %u, "
               "%u\n",
               stats.poolPages, stats.usedPages, stats.newPages, stats.failedRequests,
               stats.initializedPages, wanted.poolPages, wanted.usedPages, wanted.newPages,
               wanted.failedRequests, wanted.initializedPages);
    }

    (void)Check(same, "the counts of an earlier frame arrive");
}

bool PagesTest::Compare(const CaseDesc& desc, Reference& reference, bool fill) noexcept {
    Array<uint32> modes(allocator_);
    if (!Check(modes.TryResize(desc.poolPages).IsOk(), "the modes allocate")) {
        return false;
    }

    render::VirtualShadowPageStats stats;
    stats.poolPages = desc.poolPages;
    bool ok = true;
    for (uint32 view = 0; ok && view < viewCount_; ++view) {
        ViewMarks& target = views_[view];
        render::VirtualShadowPageRun run{&maps_, view, target.marks.View(), target.numbers, frame_};
        run.invalidations = invalidations_.View();
        run.camera = camera_;
        run.redrawAll = redrawAll_;
        run.invalidateOnLodDelta = refinesPages_;
        run.polyteRevision = polyteRevision_;
        run.cells = target.cells.View();
        run.screen = Screen();
        run.resetHzb = newHzb_;
        ok = Check(reference.Run(run).IsOk(), "the reference runs");
        if (ok) {
            (void)CompareInit(reference, target, modes);
            ok = FollowView(reference, target, view == 0, fill);
            (void)CompareWords(target.flags, reference.Flags(),
                               "the page flags and masks match the reference");
            const uint32 given = reference.NewRequests() - reference.FailedRequests();
            stats.newPages += given;
            stats.failedRequests += reference.FailedRequests();
            refinedLayers_ += reference.RefinedLayers();
            stats.initializedPages += static_cast<uint32>(reference.InitPages().Size());
            stats.usedPages = desc.poolPages - reference.FreePages() + given;
        }

        Retire(target.flags);
        Retire(target.state);
        Retire(target.initPages);
    }

    if (listOverflowed_) {
        reference.NoteOverflow();
    }

    for (const Reference::Page& page : reference.Pages()) {
        if (ok && page.used && maps_.Maps()[page.map].frozen &&
            page.requested >= views_[0].numbers.run) {
            ++(page.drawn == frame_ ? frozenDrawn_ : frozenKept_);
        }
    }

    if (ok) {
        CompareRedraw(reference);
        (void)CompareWords(pages_.Table(), reference.Table(),
                           "the page table matches the reference");
        CompareRecords(reference);
        CompareOrder(reference);
        if (fill) {
            ComparePool(desc.poolPages, modes.View());
            if (occlusion_) {
                CompareHzb(desc.poolPages);
            }
        }
    }

    overflowed_ = overflowed_ || stats.failedRequests != 0;
    return ok && Check(expectedStats_.TryPushBack(stats).IsOk(), "the counts are kept");
}

void PagesTest::RunCase(const CaseDesc& desc) noexcept {
    // 풀을 읽어 보는 프레임의 간격이다(한 번에 64 MiB쯤 읽는다).
    constexpr uint32 FillEvery = 3;
    // 페이지를 모두 다시 그리는 프레임이다. 풀을 읽는 프레임과 읽지 않는 프레임에 번갈아 온다.
    constexpr uint32 RedrawEvery = 11;
    // HZB를 끄는 프레임이다. 다음 프레임에 새 텍스처로 다시 켠다.
    constexpr uint32 NoOcclusionEvery = 7;
    // 성긴 층을 그대로 두는 프레임이다. 표시는 남아서 다음 프레임부터 다시 본다.
    constexpr uint32 NoRefineEvery = 5;
    Reference reference(allocator_, desc.poolPages);
    contents_.Clear();
    bool ok = Check(contents_.TryResize(desc.poolPages).IsOk(), "the page contents allocate") &&
              PreparePatternHzbs(desc.poolPages);
    for (uint32 index = 0; ok && index < desc.frames; ++index) {
        ++frame_;
        // 새 page가 없어도 오래된 페이지를 다시 그리는 프레임을 한 번 지난다.
        const bool late = index == desc.frames / 2;
        frame_ += late ? VirtualShadowLodRetryFrames : 0u;
        polyteRevision_ += !late && random_.NextUInt32Below(3) == 0 ? 1u : 0u;
        refinesPages_ = late || index % NoRefineEvery != 2;
        const bool fill = index % FillEvery == 0;
        listOverflowed_ = false;
        redrawAll_ = index % RedrawEvery == RedrawEvery - 1;
        occlusion_ = index % NoOcclusionEvery != 4;
        newHzb_ = occlusion_ && hzbPoolPages_ != desc.poolPages;
        hzbPoolPages_ = occlusion_ ? desc.poolPages : 0;
        for (PageContent& page : contents_) {
            page.hasHzb = page.hasHzb && occlusion_ && !newHzb_;
        }

        pages_.Collect(device_);
        CompareStats();
        ok = BuildMaps(desc) && BuildMarks() && BuildInvalidations() &&
             Record(desc, index != 0, fill) && Compare(desc, reference, fill);
        if (ok) {
            MarkDrawnPages(reference);
        }

        RetireAll();
        ok = Check(arena_.Reset().IsOk(), "the arena resets") && ok;
    }

    if (failures_ != 0) {
        printf("    in the case: %s\n", desc.label);
    }
}

void PagesTest::SkipList() noexcept {
    (void)BuildMaps(CaseDesc{});
}

void PagesTest::Retire(render::RenderHandle& handle) noexcept {
    if (!handle.IsNull()) {
        (void)Check(retired_.TryPushBack(handle).IsOk(), "the handle is retired");
        handle = render::RenderHandle{};
    }
}

void PagesTest::RetireAll() noexcept {
    for (const render::RenderHandle handle : retired_) {
        auto begun = handles_.BeginRetire(handle);
        if (begun) {
            render::ReleaseRetiredResource(device_, handle, begun.Value());
            (void)handles_.Remove(handle);
        }
    }

    retired_.Clear();
}

void PagesTest::Close() noexcept {
    (void)Check(overflowed_, "some frames ask for more pages than the pool holds");
    (void)Check(staleSeen_ != 0 && invalidationsUsed_ > 100,
                "changed boxes and changing objects reach the pages");
    (void)Check(listOverflows_ > 3 && redrawFrames_ > 6, "full lists make pages redraw");
    (void)Check(refinedLayers_ > 20, "coarsely drawn layers are drawn again");
    (void)Check(idleSeen_ != 0 && uncachedSeen_ != 0, "some lights rest and some never stop");
    (void)Check(frozenKept_ > 5 && frozenDrawn_ > 5,
                "pages of very small lights are kept and drawn");
    (void)Check(cellMarks_ > 100 && finerCellMarks_ > 100,
                "cells are marked on given and on missing pages");
    (void)Check(hzbStaticBuilt_ > 100 && hzbBuilt_ > hzbStaticBuilt_ + 20 && hzbPreviousSeen_ > 20,
                "occlusion textures are built from both layers and get old");
    (void)Check(device_.WaitIdle().IsOk(), "the device finishes the frames");
    pages_.Release(device_, retired_);
    RetireAll();
    if (!fill_.IsNull()) {
        device_.Retire(fill_);
        fill_ = graphics::PipelineHandle{};
    }

    (void)Check(handles_.Count() == 0, "the handle table is empty at the end");
}

uint32 RunChecks(const char* name, graphics::Device& device, Allocator& allocator) noexcept {
    // 셰이더가 같은 장치에서만 컴파일된다(VirtualShadowShaderTypeDescs.h).
    if (!render::PolyteCapsOf(device).supported) {
        printf("  [NOT RUN] %s virtual shadow pages: the device has no virtual shadows\n", name);
        return 0;
    }

    render::ShaderSet* const set = ::sandbox::shaders::ActiveSet();
    if (set == nullptr) {
        printf("  [FAIL] %s virtual shadow pages: the engine shader set is not ready\n", name);
        return 1;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    PagesTest test(name, device, allocator, *set);
    if (test.Open()) {
        test.RunCase({"the smallest pool", 512, 1000, 10});
        test.RunCase({"a larger pool, short lived pages", 640, 3, 10});
        test.SkipList();
        test.RunCase({"after a list the GPU did not see", 640, 1000, 6});
        test.RunCase({"levels with coarse pages", 512, 1000, 10, 15, 19});
    }

    test.Close();
    (void)test.Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return test.Failures();
}

} // namespace rocks::virtual_shadow_pages_self_test

namespace sandbox {

rocks::uint32 RunVirtualShadowPagesChecks(const char* name, rocks::graphics::Device& device,
                                          rocks::Allocator& allocator) noexcept {
    return rocks::virtual_shadow_pages_self_test::RunChecks(name, device, allocator);
}

} // namespace sandbox
