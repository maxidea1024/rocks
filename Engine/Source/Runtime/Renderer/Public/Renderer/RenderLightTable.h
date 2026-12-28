#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RenderView.h>

namespace rocks::render {

// view의 가시 광원이다(행 번호 — RenderLightTable). directional은 결정적 순서(우선순위 높은 순,
// 같으면 id 순)로 RendererMaxDirectionalLights개까지, local은 행 순이다.
struct ViewLights {
    explicit ViewLights(Allocator& allocator) noexcept
        : directional(allocator), local(allocator), localFade(allocator) {
    }

    Array<uint32> directional;
    Array<uint32> local;
    // local과 같은 순서의 거리 fade 배율(0–1, LocalLightFade — 53.4절)이다. 광원 색에 곱한다.
    Array<float> localFade;
    // 상한을 넘어 뺀 directional 수다.
    uint32 droppedDirectional = 0;
};

// local 광원을 카메라 거리로 흐리게 하고 빼는 설정이다(Docs/Design/Renderer 53.4절 FU4,
// render.light.* — UE r.MinScreenRadiusForLights·r.LightMaxDrawDistanceScale).
struct LightDistanceSettings {
    float minScreenRadius = 0.03f;
    float maxDrawDistanceScale = 1.0f;
};

// local 광원 하나의 거리 fade 결과다.
struct LocalLightFade {
    // 광원 색에 곱하는 값(0–1)이다.
    float factor = 1.0f;
    // 이 view에서 거리 때문에 그리지 않는가다(직교 view는 늘 거짓).
    bool culled = false;
};

// view에서 본 local 광원의 거리 fade다(UE GetLightFadeFactor와 SceneVisibility의 광원 판정).
// directional은 (1, 거짓)이다.
ROCKS_RENDERER_API LocalLightFade
ComputeLocalLightFade(const RenderView& view, const RenderLightDesc& light,
                      const LightDistanceSettings& settings) noexcept;

// 장면의 광원 표다(Docs/Design/Renderer 24.2절 — RS1a, UE FScene 광원 목록의 렌더 쪽). 행 =
// RenderLightId.slot.index이고 장면마다 하나다. 변경 목록의 광원 부분을 제거 → 추가 → 값 교체 →
// 변환 순으로 적용한다(인스턴스와 같은 규칙: 계약 위반은 그 명령만 무시하고 Log Error·계수).
//
// 사용 예(렌더러 — 렌더 lane):
//   lights.Reserve(packet.changes);           // 할당 실패면 packet 전체가 바뀌지 않는다
//   lights.Apply(packet.changes);
//   ViewLights visible(allocator);
//   lights.GatherViewLights(view, visible);
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RenderLightTable {
public:
    explicit RenderLightTable(Allocator& allocator) noexcept;

    RenderLightTable(const RenderLightTable&) = delete;
    RenderLightTable& operator=(const RenderLightTable&) = delete;

    // 추가할 광원 행 용량을 확보한다(RenderIdIndexLimit 이상 index는 세지 않는다). 오류: 할당 실패.
    Result<void> Reserve(const SceneChangeList& changes) noexcept;
    // 광원 변경과 sky light를 적용한다. Reserve 뒤에 부른다(할당하지 않는다).
    void Apply(const SceneChangeList& changes) noexcept;

    uint32 RowCount() const noexcept {
        return static_cast<uint32>(alive_.Size());
    }

    bool IsRowAlive(uint32 row) const noexcept {
        return row < alive_.Size() && alive_[row];
    }

    const RenderLightDesc& Desc(uint32 row) const noexcept {
        return descs_[row];
    }

    RenderLightId IdOf(uint32 row) const noexcept {
        return RenderLightId{SlotHandle{row, generations_[row]}};
    }

    // 살아 있는 광원이다(없으면 nullptr).
    const RenderLightDesc* Find(RenderLightId id) const noexcept;

    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

    const RenderSkyLightDesc& SkyLight() const noexcept {
        return skyLight_;
    }

    // 장면 height fog다(28.2절 — present 거짓이면 없다).
    const RenderHeightFogDesc& HeightFog() const noexcept {
        return fog_;
    }

    // 장면 sky atmosphere다(28.5절 — present 거짓이면 없다).
    const RenderSkyAtmosphereDesc& SkyAtmosphere() const noexcept {
        return atmosphere_;
    }

    // 장면 볼륨 구름이다(44.5a절 VC1 — present 거짓이면 없다).
    const RenderVolumetricCloudDesc& VolumetricCloud() const noexcept {
        return cloud_;
    }

    // 보기 모드 Stationary Light Overlap의 광원 목록을 받았는가다(Ignis 14.19.4절). 거짓이면
    // 목록이 없는 장면이다(게임). 빈 목록과 다르다.
    bool HasStationaryLightOverlap() const noexcept {
        return hasStationaryLightOverlap_;
    }

    Span<const RenderOverlapLight> StationaryLightOverlap() const noexcept {
        return stationaryLightOverlap_.View();
    }

    // 대기 광원 번호(0·1)의 광원이다(28.5절 — 번호마다 색 휘도가 가장 큰 directional, 같으면 행이
    // 작은 것). 없으면 nullptr다. 대기가 없어도 고른다(원반·산란은 대기가 있을 때만 쓴다).
    const RenderLightDesc* AtmosphereLight(uint32 index) const noexcept;

    // 장면의 대표 directional이다(28.8.1절 — UE FScene::SimpleDirectionalLight): 살아 있는
    // directional 중 forwardShadingPriority가 가장 높고, 같으면 행이 가장 작은 것이다(view
    // directional 목록의 첫 광원과 같다). UE는 먼저 추가된 광원이다(Rocks는 행을 다시 써서 추가
    // 순서가 없다). 없으면 nullptr다. 안개 방향성 광원의 대체로 쓴다. 직접광을 구운 광원은 고르지
    // 않는다(UE와 같다).
    const RenderLightDesc* FirstDirectionalLight() const noexcept;

    // 행의 조명 색이다(28.5절): 대기가 있고 그 행이 대기 광원이면 색 × 지면 transmittance(UE
    // GetSunIlluminanceAccountingForSkyAtmospherePerPixelTransmittance — 픽셀마다 transmittance
    // 끔), 아니면 색 그대로다(UE ResetAtmosphereLightsProperties). GPU 광원 데이터가 쓴다.
    Vec3d LightingColor(uint32 row) const noexcept;

    // 대기 광원 번호(0·1)의 지면 transmittance 뒤 조도다(28.8절 RS5g — UE
    // GetSunIlluminanceOnGroundPostTransmittance, 그 행의 LightingColor와 같다). 광원이 없으면
    // 0이다.
    Vec3d AtmosphereLightIlluminanceOnGround(uint32 index) const noexcept;

    // 대기 광원 번호(0·1)의 대기 밖 조도다(44.5f절 VC6f — UE GetOuterSpaceIlluminance, 광원 색
    // 그대로). 광원이 없으면 0이다.
    Vec3d AtmosphereLightIlluminanceOuterSpace(uint32 index) const noexcept;

    uint64 ContractViolations() const noexcept {
        return contractViolations_;
    }

    // view의 가시 광원을 모은다(directional 전부 — 결정적 순서·상한, local은 감쇠 구가 frustum과
    // 겹치는 것). out을 비우고 채운다. 오류: 할당 실패.
    // 원근 view는 화면에서 너무 작거나 최대 거리를 넘은 local 광원도 뺀다(53.4절).
    Result<void> GatherViewLights(const RenderView& view, ViewLights& out,
                                  const LightDistanceSettings& distance = {}) const noexcept;

    // 광원 기술 검사다(유한·종류·반경·원뿔·크기). 어긋나면 이유(영어 정적 문구), 맞으면 nullptr다.
    static const char* ValidateDesc(const RenderLightDesc& desc) noexcept;

    // Stationary Light Overlap 목록의 항목 검사다(종류·유한·반지름·단위 방향·채널 — 종류가 보는
    // 값만 본다). 어긋나면 이유(영어 정적 문구), 맞으면 nullptr다.
    static const char* ValidateOverlapLight(const RenderOverlapLight& light) noexcept;

    // 볼륨 구름 값 검사다(44.5a절 VC1 — 유한·양수 거리와 배율, [0, 1] 가림·문턱, 알려진 방식).
    // present 거짓이면 통과다. 어긋나면 이유(영어 정적 문구), 맞으면 nullptr다.
    static const char* ValidateVolumetricCloud(const RenderVolumetricCloudDesc& cloud) noexcept;

    // sky light 구름 sky AO 값 검사다(44.5e절 VC5 — 유한, 세기 ≥ 0, 반지름 ≥ 1 km, 해상도 배율 ≥
    // 0.25, 원뿔 크기 [0, 1]). 켬 여부와 상관없이 본다. 어긋나면 이유(영어 정적 문구), 맞으면
    // nullptr다.
    static const char* ValidateSkyLightCloudAo(const RenderSkyLightDesc& sky) noexcept;

private:
    bool IsLive(RenderLightId id) const noexcept;
    // 대기 광원과 그 지면 transmittance를 다시 고른다(Apply 끝).
    void RefreshAtmosphereLights() noexcept;
    void ApplyStationaryLightOverlap(const SceneChangeList& changes) noexcept;
    void Violation(const char* command, RenderLightId id, const char* reason) noexcept;

    Array<uint32> generations_;
    Array<bool> alive_;
    Array<RenderLightDesc> descs_;
    RenderSkyLightDesc skyLight_;
    RenderHeightFogDesc fog_;
    RenderSkyAtmosphereDesc atmosphere_;
    RenderVolumetricCloudDesc cloud_;
    Array<RenderOverlapLight> stationaryLightOverlap_;
    bool hasStationaryLightOverlap_ = false;
    // 대기 광원 행(없으면 NoAtmosphereLightRow)과 그 지면 transmittance다.
    static constexpr uint32 NoAtmosphereLightRow = NumericLimits<uint32>::Max();
    uint32 atmosphereRows_[RenderAtmosphereLightCount] = {NoAtmosphereLightRow,
                                                          NoAtmosphereLightRow};
    Vec3d atmosphereTransmittance_[RenderAtmosphereLightCount] = {Vec3d(1.0, 1.0, 1.0),
                                                                  Vec3d(1.0, 1.0, 1.0)};
    uint32 liveCount_ = 0;
    uint64 contractViolations_ = 0;
};

} // namespace rocks::render
