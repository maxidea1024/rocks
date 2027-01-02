#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/PolyteShadingBinTable.h>
#include <Renderer/PolyteVirtualShadowBatch.h>
#include <Renderer/VirtualShadowCaps.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowInvalidation.h>
#include <Renderer/VirtualShadowLightStats.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowMeshDraws.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowPoolPressure.h>
#include <Renderer/VirtualShadowSceneState.h>
#include <Renderer/VirtualShadowSettings.h>

namespace rocks {
class WorkerScheduler;
}

namespace rocks::render {

class InstanceLodSelection;
class ParticleDrawTable;
class PolyteRowSource;
class RenderLightTable;
class RenderMaterialTable;
class RenderScene;
class TerrainPolyteChoice;
struct LightShadowRule;
struct RenderViewResult;
struct ShadowSettings;
struct VirtualShadowPageStats;

// 이 화면이나 광원이 가상 그림자를 쓰지 않는다는 번호다.
inline constexpr uint32 NoVirtualShadow = NumericLimits<uint32>::Max();

// 화면 하나가 이 프레임에 가상 그림자에 그릴 것이다. GPU 쪽(RendererGpu)이 읽는다.
struct VirtualShadowViewFrame {
    explicit VirtualShadowViewFrame(Allocator& allocator) noexcept
        : draws(allocator), polyteLights(allocator), polyteBins(allocator), marks(allocator),
          cells(allocator) {
    }

    // Renderer::Views()의 번호다.
    uint32 viewIndex = 0;
    // 보통 메시, 지형, 입자다.
    VirtualShadowMeshDraws draws;
    // Polyte 물체와, 그 물체들이 쓰는 셰이딩 bin(번호 오름차순)이다.
    Array<PolyteVirtualShadowLight> polyteLights;
    Array<PolyteShadingBin> polyteBins;
    // 안개와 반투명이 읽을 거친 페이지다.
    Array<VirtualShadowPageMark> marks;
    // 반투명 표면이 읽을 받는 곳 mask의 칸이다(10.10절).
    Array<VirtualShadowCellMark> cells;
};

// RendererVirtualShadows::Build의 입력이다. 부르는 동안만 읽는다. 다만 views는 결과를 쓰는 동안
// 살아 있어야 한다(그리기 거리를 재는 카메라가 거기에 있다).
struct VirtualShadowBuildInputs {
    const RenderScene* scene = nullptr;
    const PolyteRowSource* polyte = nullptr;
    // BeginFrame에 준 것과 같다.
    Span<const RenderViewResult> views;
    usize screenViews = 0;
    // 그림자를 드리우는 방향광의 행이다. 없으면 null이다.
    const uint32* directionalRow = nullptr;
    // VirtualShadowCasters::Collect의 rows다.
    Span<const uint32> casterRows;
    const ShadowSettings* shadows = nullptr;
    bool terrain = false;
    const TerrainPolyteChoice* terrainPolyte = nullptr;
    // 지역 광원의 그림자가 쓰는 인스턴스 LOD다(화면들이 함께 쓴다 — Docs/Design/Renderer 55.6절).
    // null이면 첫 LOD다. 방향광은 views의 것을 쓴다.
    const InstanceLodSelection* localLods = nullptr;
    const RenderMaterialTable* materials = nullptr;
    ParticleDrawTable* particles = nullptr;
    WorkerScheduler* scheduler = nullptr;
};

// 렌더러의 가상 그림자 상태다(Docs/Design/VirtualShadows 8장). 어느 화면이 어느 광원을 가상
// 그림자로 읽는지 정하고, 장면마다 맵의 목록을 프레임 사이에 잇고, 화면마다 그릴 것을 모은다.
// Renderer가 하나를 갖는다. GPU 자원은 RendererGpu가 갖는다.
//
// 사용 예(Renderer::BuildShadows):
//   (void)virtualShadows.BeginFrame(views, screenViews);
//   for (화면과 광원마다) {
//       if (virtualShadows.Reads(viewIndex, rule)) { ... atlas에 만들지 않는다 ... }
//   }
//   (void)virtualShadows.Build(inputs);
//   const uint32 light = virtualShadows.LightOf(row, viewIndex);
//   if (light != NoVirtualShadow) {
//       cell.y = ForwardLightVirtualShadowValue(virtualShadows.Maps()->FirstReadMap(light));
//   }
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RendererVirtualShadows {
public:
    explicit RendererVirtualShadows(Allocator& allocator) noexcept;
    RendererVirtualShadows(const RendererVirtualShadows&) = delete;
    RendererVirtualShadows& operator=(const RendererVirtualShadows&) = delete;

    // 범위를 벗어난 값은 가장 가까운 값으로 맞춘다. 값이 바뀌면 실패로 꺼 둔 것도 다시 켠다.
    void SetSettings(const VirtualShadowSettings& settings) noexcept;
    // 프레임마다 불러도 된다.
    void SetCaps(const VirtualShadowCaps& caps) noexcept;

    const VirtualShadowSettings& Settings() const noexcept {
        return settings_;
    }

    // GPU 쪽이 그리지 못했다. Error를 한 번 내고, 다음 프레임부터 MarkAvailable까지 그림자 atlas를
    // 쓴다(8.6절). stage는 멈춘 단계, reason은 오류 이름이다.
    void MarkUnavailable(const char* stage, const char* reason) noexcept;
    // GPU 쪽이 셰이더를 다시 열었다.
    void MarkAvailable() noexcept {
        unavailable_ = false;
    }

    // MarkUnavailable 뒤로 MarkAvailable을 아직 부르지 않았는가다. 꺼 둔 기능이나 장치가 없는
    // 기능은 실패가 아니다.
    bool HasFailed() const noexcept {
        return unavailable_;
    }

    // 설정, 장치, 앞선 실패를 모두 본 답이다.
    bool IsUsable() const noexcept {
        return settings_.enabled && caps_.supported && !unavailable_;
    }

    // 지난 결과를 비우고, 가상 그림자를 읽을 화면(8.2절)을 정한다. views는 렌더러의 화면 전부이고
    // 앞쪽 screenViews개가 화면 묶음(반사 capture가 아닌 것)이다. 오류: 할당 실패(아무 화면도 읽지
    // 않는다).
    Result<void> BeginFrame(Span<const RenderViewResult> views, usize screenViews) noexcept;

    // 이 프레임에 가상 그림자를 읽을 화면이 있는가다.
    bool HasReaders() const noexcept {
        return !readers_.IsEmpty();
    }

    // 이 화면이 이 광원을 가상 그림자로 읽는가다. viewIndex는 BeginFrame의 views의 번호, rule은 그
    // 화면에서 이 광원의 규칙이다. 구운 mask를 쓰는 광원은 atlas에 남는다(VSD4).
    bool Reads(usize viewIndex, const LightShadowRule& rule) const noexcept;

    // 이 프레임의 맵과 그릴 것을 정한다. 읽는 화면이나 광원이 없으면 결과가 빈다. 오류: 할당
    // 실패(결과가 빈다).
    Result<void> Build(const VirtualShadowBuildInputs& inputs) noexcept;

    // 아래는 다음 Build까지의 결과다.
    // 그릴 것이 없으면 null이다.
    const VirtualShadowMapList* Maps() const noexcept {
        return maps_;
    }

    // 이 프레임에 그릴 화면의 수다. 번호는 Renderer::Views()의 차례와 같다. Maps()가 null이면
    // 0이다.
    usize ViewCount() const noexcept {
        return viewCount_;
    }

    const VirtualShadowViewFrame& View(usize number) const noexcept {
        return *views_[number];
    }

    // 바뀐 물체 때문에 버릴 페이지다(9.3절). 맵 번호는 Maps()의 것이다. Maps()가 null이면 빈다.
    Span<const VirtualShadowInvalidation> Invalidations() const noexcept {
        return invalidations_.View();
    }

    // 아래 둘은 GPU 쪽이 이번 결과를 기록하다가 그리지 못한 것을 알린다. 그 물체들은 다음 Build가
    // 다시 그리게 한다(9.6절). 다시 하면 그려질 수 있는 것만 알린다. Maps()가 null이면 무동작이다.
    // draws는 View(number).draws.Draws()의 번호다(차례와 겹침은 상관없다). 오류: 할당 실패.
    Result<void> ReportUndrawnMeshes(usize number, Span<const uint32> draws) noexcept;
    // bins는 셰이딩 bin 번호의 오름차순이다(겹쳐도 된다). polyte는 Build에 준 장면의 것이다.
    void ReportUndrawnBins(const PolyteRowSource& polyte, Span<const uint32> bins) noexcept;
    // GPU가 센 페이지 수다. 풀이 넘치면 다음 Build부터 그 장면의 그림자를 모두 조금 성기게
    // 한다(13.2절). 같은 수를 여러 번 주어도 된다. 모르는 장면이면 무동작이다.
    void ReportPages(RenderSceneId scene, const VirtualShadowPageStats& stats) noexcept;

    // 이 프레임의 맵들에 더한 풀의 치우침(0–VirtualShadowMaxPoolBias)이다. Maps()가 null이면 0이다.
    double PoolBias() const noexcept {
        return poolBias_;
    }

    // 이 프레임의 광원을 센 것이다. Maps()가 null이면 모두 0이다.
    //
    // 사용 예(Build 뒤):
    //   const VirtualShadowLightStats stats = virtualShadows.LightStats();
    //   if (stats.loweredLights != 0) { ... 광원이 너무 많아 성기게 한 것이 있다 ... }
    VirtualShadowLightStats LightStats() const noexcept;

    // Renderer::Views()의 화면이 몇 번째 가상 그림자 화면인가다. 아니면 NoVirtualShadow다.
    uint32 NumberOf(usize viewIndex) const noexcept;
    // 장면의 광원 행이 이 화면에서 쓰는 맵 목록의 광원 번호다. 가상 그림자를 쓰지 않으면
    // NoVirtualShadow다.
    uint32 LightOf(uint32 lightRow, usize viewIndex) const noexcept;
    // 장면의 광원 행을 가상 그림자로 읽는 화면이 하나라도 있는가다.
    bool IsRead(uint32 lightRow) const noexcept;
    // 작은 광원이 사라지는 몫이다(1이면 온전하다). LightOf가 준 번호를 받는다.
    float FadeOf(uint32 light) const noexcept;

    void ClearFrame() noexcept;
    void RemoveScene(RenderSceneId scene) noexcept;

private:
    struct SceneMaps {
        SceneMaps(Allocator& allocator, RenderSceneId id) noexcept
            : scene(id), maps(allocator), state(allocator) {
        }

        RenderSceneId scene;
        VirtualShadowMapList maps;
        // 풀에 그려 둔 물체의 상태다.
        VirtualShadowSceneState state;
        VirtualShadowPoolPressure pressure;
    };

    // 화면이 읽는 광원 하나다. 맵 목록의 앞쪽 번호와 차례가 같다. 그 뒤의 쉬는 광원은 여기에 없다.
    struct Light {
        uint32 row = 0;
        // 방향광의 화면 번호다. 지역 광원은 NoVirtualShadow다.
        uint32 view = NoVirtualShadow;
        // 이 광원을 읽는 화면(화면 번호의 bit)이다.
        uint32 readers = 0;
        float fade = 1.0f;
        // 방향광의 VirtualShadowStateView::worldOffsetShift다.
        int32 worldOffsetShift = VirtualShadowNoDirectionalShift;
        // 이 광원의 물체(polyteChunks_의 범위)다.
        ElementRange chunks;
    };

    struct LocalLight;

    Result<void> SelectLocalLights(const VirtualShadowBuildInputs& inputs,
                                   const VirtualShadowMapList& maps,
                                   Array<LocalLight>& out) const noexcept;
    Result<void> AddLocalLights(const VirtualShadowBuildInputs& inputs,
                                VirtualShadowMapList& maps) noexcept;
    Result<void> AddDirectionalLights(const VirtualShadowBuildInputs& inputs,
                                      VirtualShadowMapList& maps) noexcept;
    // 이번에 읽지 않는 광원의 페이지를 잠시 남긴다(9.5절).
    Result<void> KeepIdleLights(const RenderLightTable& lights, Span<const RenderViewResult> views,
                                VirtualShadowMapList& maps) const noexcept;
    Result<void> UpdateState(const VirtualShadowBuildInputs& inputs,
                             const VirtualShadowMapList& maps,
                             VirtualShadowSceneState& state) const noexcept;
    // 둘은 아주 작은 광원에 미룬 변화가 있는지도 maps에 적는다(13.4절).
    Result<void> CollectInvalidations(WorkerScheduler& scheduler,
                                      const VirtualShadowSceneState& state,
                                      VirtualShadowMapList& maps) noexcept;
    Result<void> CollectDraws(const VirtualShadowBuildInputs& inputs,
                              const VirtualShadowSceneState& state,
                              VirtualShadowMapList& maps) noexcept;
    Result<SceneMaps*> MapsFor(RenderSceneId scene) noexcept;
    Result<void> BuildFrame(const VirtualShadowBuildInputs& inputs, SceneMaps& entry) noexcept;
    // 이 화면이 그 광원을 광선 추적 마스크로 읽는가다.
    static bool TracesRays(const RenderViewResult& view, RenderLightId light) noexcept;

    Allocator* allocator_;
    VirtualShadowSettings settings_;
    VirtualShadowCaps caps_;
    Array<UniquePtr<SceneMaps>> scenes_;
    bool unavailable_ = false;
    bool unsupportedReported_ = false;

    // 이 프레임에 가상 그림자를 읽는 화면(Renderer::Views()의 번호)이다.
    Array<uint32> readers_;

    // 이 프레임의 결과다. views_는 자리를 다시 쓰므로 viewCount_개만 유효하다.
    const VirtualShadowMapList* maps_ = nullptr;
    // maps_와 같은 장면의 것이다. maps_가 null이면 null이다.
    VirtualShadowSceneState* state_ = nullptr;
    double poolBias_ = 0.0;
    Array<UniquePtr<VirtualShadowViewFrame>> views_;
    usize viewCount_ = 0;
    Array<Light> lights_;
    Array<VirtualShadowInvalidation> invalidations_;
    // polyteLights가 가리키는 물체다.
    Array<VirtualShadowPolyteChunk> polyteChunks_;
};

} // namespace rocks::render
