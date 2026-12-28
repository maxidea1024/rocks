# 37. Radia 설계(RD1–RD11)

[목차](../README.ko.md)

상태: 설계 개정 319(2026-12-13), RD1 세부 개정 676·RD2a 세부 개정 677·678(구현), RD2b 세부 개정 679·680(구현), RD2c 세부 개정 681·682(구현), RD3a 세부 개정 683(구현), RD3b 세부 개정 684·685(구현), RD3c 세부 개정 686(구현, 2026-12-24), RD4a 세부 개정 690(구현), RD4b 세부 개정 691·692(구현), RD4c 세부 개정 693·694(구현), RD5a 세부 개정 695·696(구현), RD5b 세부 개정 697·698(구현), RD6 세부 개정 699, RD6a 세부 개정 700(구현), RD6b 세부 개정 701(구현), RD6c 세부 개정 702(구현), RD7 세부 개정 703, RD7a·RD7b 세부 개정 704(구현), RD7c 세부 개정 705·706(구현), RD8 세부 개정 707, RD8a 세부 개정 708(구현), RD8b·RD8c 세부 개정 709(구현), RD9 세부 개정 710, RD9a·RD9b 세부 개정 711(구현), RD9 장면 시험 개정 712, RD10a 세부 개정 714(구현), RD9c 세부 개정 715, RD1–RD5 리뷰 반영 개정 717, RD6–RD10 리뷰 반영 개정 718, RD2d 세부 개정 793.

UE Lumen에 대응하는 동적 GI·반사 방식이다.

절 목차:

- [37.0 근거·결정·단계·대응표](37.00-Design.ko.md)
- [37.5a RD1 — 메시 거리장 빌드](37.05a-RD1-MeshDistanceField.ko.md)
- [37.5b RD2a — 장면 거리장](37.05b-RD2a-DistanceFieldScene.ko.md)
- [37.5c RD2b — 전역 거리장](37.05c-RD2b-GlobalDistanceField.ko.md)
- [37.5d RD2c — 거리장 추적과 시각화](37.05d-RD2c-DistanceFieldTrace.ko.md)
- [37.5e RD3a — 메시 카드 빌드](37.05e-RD3a-MeshCards.ko.md)
- [37.5f RD3b — 장면 카드와 surface cache](37.05f-RD3b-RadiaScene.ko.md)
- [37.5g RD3c — 카드 캡처](37.05g-RD3c-CardCapture.ko.md)
- [37.5h RD4 — surface cache 직접광](37.05h-RD4a-DirectLighting.ko.md)
- [37.5i RD4b — directional 광원의 메시 거리장 그림자](37.05i-RD4b-DirectionalShadows.ko.md)
- [37.5j RD4c — surface cache 표본과 시각화](37.05j-RD4c-SurfaceSampling.ko.md)
- [37.5k RD5 — surface cache 간접광](37.05k-RD5a-Radiosity.ko.md)
- [37.5l RD5b — surface cache 되먹임](37.05l-RD5b-SurfaceFeedback.ko.md)
- [37.5m RD6 — 화면 probe 간접광](37.05m-RD6-ScreenProbeGather.ko.md)
- [37.5n RD7 — world probe 캐시와 짧은 거리 AO](37.05n-RD7-WorldProbeCache.ko.md)
- [37.5o RD8 — 반사](37.05o-RD8-Reflections.ko.md)
- [37.5p RD9 — 반투명 간접광](37.05p-RD9-TranslucencyVolume.ko.md)
- [37.5q RD10 — 품질과 비용](37.05q-RD10-Quality.ko.md)
- [37.5r RD9c — 앞층 반사](37.05r-RD9c-FrontLayer.ko.md)
- [37.5s RD2d — 지형](37.05s-RD2d-Terrain.ko.md)
