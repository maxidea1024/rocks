# 렌더러(Renderer) 설계 — 51. 후처리 catalog 설계(PP1–PP6)

[목차](../README.ko.md)

## 51. 후처리 catalog 설계(2026-12-21, 개정 520–541)

계획 26장 후처리 catalog의 렌더러 쪽 구현 설계다. 11장의 `PostChain` 자리와 29장 RS6(노출·bloom·tone map·FXAA·TAA·spatial upscale) 위에 UE 5.8 `FPostProcessSettings`의 나머지 항목과 그 pass를 옮긴다. 순서는 사용자 확정(2026-12-15)대로 지역 노출 → DOF → motion blur → 렌즈 플레어·렌즈/필름 효과 → bloom 확장·HDR 출력 → PostProcess Volume·후처리 머티리얼이다.

- 이번 개정은 전체 나눔(51.2절), 공통 기반(51.3절), PP1 상세(51.4절)를 정한다. PP2–PP6의 상세는 각 단계를 시작하기 전에 이 장에 더한다(스펙 먼저). 51.5–51.9절은 범위와 나눔만 정한다.
- 경로 약어: **R/** = `Engine/Source/Runtime/Renderer/Private`, **S/** = `Engine/Shaders/Private`, **EN/** = `Engine/Source/Runtime/Engine`(UE 5.8 로컬 클론).

절 목차:

- [51.0 진행 상태(다음 세션 인계 — 단계가 바뀔 때마다 이 표를 고친다)](51.00-Progress.ko.md)
- [51.1 범위와 기준](51.01-Scope.ko.md)
- [51.2 나눔](51.02-Stages.ko.md)
- [51.3 공통 기반](51.03-Foundation.ko.md)
- [51.4 PP1 상세 — 노출 확장·지역 노출](51.04-PP1.ko.md)
- [51.4.1 PP1a — 노출 readback·자동 preExposure·커브](51.04a-PP1a.ko.md)
- [51.4.2 PP1b — 장면 축소 사슬·histogram 입력·Basic 노출·metering mask·보정 커브](51.04b-PP1b.ko.md)
- [51.4.3 PP1c — bilateral 지역 노출](51.04c-PP1c.ko.md)
- [51.4.4 PP1d — exposure fusion 지역 노출](51.04d-PP1d.ko.md)
- [51.4.5 PP1e — 노출 가시화](51.04e-PP1e.ko.md)
- [51.4.6 PP1f — 노출 나머지 UE 항목](51.04f-PP1f.ko.md)
- [51.5 PP2 — DOF(상세, 개정 605·607–613)](51.05-PP2-DepthOfField.ko.md)
- [51.6 PP3 — motion blur(상세)](51.06-PP3-MotionBlur.ko.md)
- [51.7 PP4 — 렌즈·필름(범위)](51.07-PP4-LensFilm.ko.md)
- [51.8 PP5 — 색 보정·bloom 확장·HDR 출력(상세, 개정 622)](51.08-PP5-ColorBloomHdr.ko.md)
- [51.9 PP6 — PostProcess Volume·후처리 머티리얼(범위)](51.09-PP6-Volume.ko.md)
- [51.10 개정](51.10-Revisions.ko.md)
