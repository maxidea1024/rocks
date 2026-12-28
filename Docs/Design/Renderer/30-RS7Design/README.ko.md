# 렌더러(Renderer) 설계 — 30. RS7 설계(G0 기준 조명)

[목차](../README.ko.md)

## 30. RS7 설계 — G0 기준 조명

17절 RS7 행(반사 capture·sky light, SSAO·GTAO, decal, `StaticLighting::Baked` 표본·GBufferE)의 구현 설계다. 결정은 권장안으로 확정했다(개정 100). UE 5.8 기준 원문은 `R/` = `Engine/Source/Runtime/Renderer/Private/`, `SH/` = `Engine/Shaders/Private/`다.

절 목차:

- [30.1 나눔](30.01-Split.ko.md)
- [30.2 RS7a — sky light(개정 100–105)](30.02-SkyLight.ko.md)
- [30.3 RS7b — 반사 capture(개정 106–118)](30.03-ReflectionCapture.ko.md)
- [30.4 RS7c — 화면 AO(개정 119)](30.04-AmbientOcclusion.ko.md)
- [30.5 RS7d — decal(개정 128)](30.05-Decal.ko.md)
- [30.6 RS7e — 구운 정적 조명 표본(개정 738)](30.06-BakedLighting.ko.md)
- [30.7 RS7e5 — 나머지 표면의 구운 조명(개정 746)](30.07-BakedLightingSurfaces.ko.md)
- [30.8 RS7e6 — Polyte 메시의 라이트맵(개정 812)](30.08-PolyteLightmaps.ko.md)
