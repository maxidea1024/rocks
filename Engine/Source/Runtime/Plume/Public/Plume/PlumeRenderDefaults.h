#pragma once

namespace rocks {

// 프로젝트 렌더 기본값이다(UE UNiagaraSettings 렌더 기본값 — Docs/Design/Plume/10-Renderers/
// 10.12-Pu6SpriteRenderer.ko.md 10.12.6절, 11.9절 PlumeSettings의 "렌더 기본값" 묶음). 렌더러
// enum의 AutoDetect·Default·ProjectDefault가 이 값을 따른다. UE 기본값 enum은 두 값씩이라 bool로
// 둔다. 기본값은 UE NiagaraSettings.h 기본값이다.
//
// 사용 예:
//   PlumeRenderDefaults defaults;
//   defaults.preciseMotionVectors = false; // AutoDetect 렌더러가 근사 motion vector를 쓴다
struct PlumeRenderDefaults {
    // 참이면 Precise, 거짓이면 Approximate다(UE DefaultRendererMotionVectorSetting).
    bool preciseMotionVectors = true;
    // 참이면 Enabled, 거짓이면 Disabled다(UE DefaultPixelCoverageMode).
    bool pixelCoverage = true;
    // 참이면 High, 거짓이면 Low다(UE DefaultSortPrecision).
    bool highSortPrecision = false;
    // 참이면 Latent, 거짓이면 Immediate다(UE DefaultGpuTranslucentLatency).
    bool latentGpuTranslucency = false;
};

} // namespace rocks
