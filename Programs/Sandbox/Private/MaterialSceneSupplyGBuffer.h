#pragma once

#include <Core/Diagnostics/RuntimeLogSink.h>

#include "MaterialSceneSupply.h"

// 머티리얼 장면 self-test의 GBuffer scene texture 몫이다(Docs/Design/Renderer 28.7.1절 RS5f2a).
// 장면 S의 옆 view 셋(+Y — MaterialSceneSupply.h)에서 투명 Unlit probe 여섯(opacity 1)이 GBuffer
// id와 화면 AO를 emissive로 낸다.
// - M_SceneSupplyGBufferNormal: WorldNormal × 0.5 + 0.5.
// - M_SceneSupplyGBufferSurface: (Roughness, Metallic, Specular).
// - M_SceneSupplyGBufferColor: BaseColor.
// - M_SceneSupplyGBufferMisc: (ShadingModelID ÷ 16, MaterialAO, AmbientOcclusion).
// - M_SceneSupplyGBufferDerived: (DiffuseColor.g, SpecularColor.g, ShadingModelColor.g).
// - M_SceneSupplyGBufferCustom: (SubsurfaceColor.g, SubsurfaceColor.a, Opacity).
// 기대 값은 그 픽셀 texel의 GBuffer readback(Deferred — Forward+는 검정 해독)과 화면 AO
// readback으로 낸 CPU SceneTextureLookupValue다. 틀린 판(법선 정규화, diffuse가 metallic 무시, F0
// 0.08 누락, subsurface 제곱 누락, A·B 순서, y 뒤집기, ShadingModelID 배율, AO 흰색)이 결과를 허용
// 오차보다 크게 바꾸는 픽셀이 판마다 ≥ 64여야 한다.
namespace sandbox {

// probe 원본 값이다(TestContent Sources/Materials의 M_SceneSupplyGBuffer*).
inline constexpr double SceneSupplyGBufferNormalScale = 0.5;
inline constexpr double SceneSupplyGBufferNormalBias = 0.5;
inline constexpr double SceneSupplyGBufferShadingModelIdScale = 1.0 / 16.0;

// 장면 S 실행 동안 Warning 이상 기록을 받는 sink다. Forward+ GBuffer 읽기 Warning(28.7.1절 —
// 렌더러마다 한 번)을 세고, 받은 기록은 모두 출력한다(이 sink를 단 LogSystem이 설치된 동안 다른
// 경고가 묻히지 않게). 수명은 RuntimeLogSink 규칙대로 LogSystem보다 먼저 선언한다.
class SceneSupplyWarningSink final : public rocks::RuntimeLogSink {
public:
    rocks::Result<void> Write(const rocks::LogEvent& event) noexcept override;

    // Forward+ GBuffer 읽기 Warning 수다.
    rocks::uint32 ForwardGBufferWarnings() const noexcept {
        return forwardGBufferWarnings_;
    }

    // Deferred DBuffer 조회 Warning 수다(28.7.2절 RS5f2b).
    rocks::uint32 DeferredDBufferWarnings() const noexcept {
        return deferredDBufferWarnings_;
    }

private:
    rocks::uint32 forwardGBufferWarnings_ = 0;
    rocks::uint32 deferredDBufferWarnings_ = 0;
};

// 옆 view 셋(Forward+ 원점·Deferred 원점·Deferred 원점이 아닌 사각형)을 대조한다(28.7.1절 RS5f2a).
// label은 장치 이름이다. run.forwardGBufferWarnings가 정확히 1인지도 본다.
void CheckSceneSupplyGBufferViews(const char* label, const SceneSupplyReadback& run,
                                  SceneSupplyCheck check) noexcept;

} // namespace sandbox
