# 렌더러(Renderer) 설계 — 32. RS9 설계(고급 shading model·광원)

[목차](../README.ko.md)

## 32. RS9 설계 — 고급 shading model, rect light·IES·광원 함수 atlas

17절 RS9 행(고급 shading model(GBufferD), rect light·IES·광원 함수 atlas — 선행 RS2·RS3, 머티리얼 MS8(SF3))의 구현 설계다. 이미 정한 규칙은 7.1절(GBuffer D·profile), 13절(결정 RN4 — GLES Deferred D 없음), 14.1·14.2절(`SurfaceAttributes`·번호표), 엔진 셰이더 4.23절(A23 파일 배치)이다. 머티리얼 몫(SF3 번역·쿠킹)은 머티리얼 시스템 12.11절에서 끝났다. 결정은 권장안으로 확정했다. UE 5.8 기준 원문은 `SH/` = `Engine/Shaders/Private/`, `R/` = `Engine/Source/Runtime/Renderer/Private/`, `RC/` = `Engine/Source/Runtime/RenderCore/Private/`, `EN/` = `Engine/Source/Runtime/Engine/`다.

절 목차:

- [32.1 UE 5.8 방식](32.01-UeApproach.ko.md)
- [32.2 나눔](32.02-Split.ko.md)
- [32.3 RS9a1 상세](32.03-Rs9a1.ko.md)
- [32.4 RS9a2 상세 — ClearCoat 아래 법선(프로젝트 셰이더 설정)](32.04-Rs9a2.ko.md)
- [32.5 리뷰 반영(설계 교차검증, 2026-12-10)](32.05-DesignReview.ko.md)
- [32.6 RS9b 상세 — SubsurfaceProfile(화면 공간 SSS)·Eye](32.06-Rs9b.ko.md)
- [32.7 RS9b2c2 상세 — point·spot 투과](32.07-Rs9b2c2.ko.md)
- [32.8 RS9b3 상세 — 화면 공간 산란 분리형](32.08-Rs9b3.ko.md)
- [32.9 RS9b4 상세 — Burley AFIS](32.09-Rs9b4.ko.md)
- [32.10 RS9b5 상세 — Eye](32.10-Rs9b5.ko.md)
- [32.11 RS9c 상세 — Hair(메시·카드)](32.11-Rs9c.ko.md)
- [32.12 RS9d 상세 — ThinTranslucent·SingleLayerWater](32.12-Rs9d.ko.md)
- [32.13 RS9d3 상세 — SingleLayerWater](32.13-Rs9d3.ko.md)
- [32.14 RS9e 상세 — 캡슐·rect light, IES profile, 광원 함수 atlas](32.14-Rs9e.ko.md)
