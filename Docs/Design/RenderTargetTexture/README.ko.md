# Render target 텍스처 설계

GPU가 그린 결과를 담고, 머티리얼과 도구가 보통 텍스처처럼 읽는 에셋이다(UE `UTextureRenderTarget`과 그 파생). 지형의 가져오기·내보내기, Plume의 RenderTarget 포트, 뒤에 올 scene capture가 함께 쓴다.

상태: 개정 29(2026-12-27, RT1–RT6 코드 작성 — 아직 빌드하지 않음. RT7은 설계만). 담당은 Terrain 세션이다. 구현은 브랜치 `terrain-rt`에서 하고, Terrain 둘째 묶음이 본선에 들어간 뒤에 합친다.

## 장 목차

장과 절의 번호는 나누기 전과 같다.

- [범위·UE 사실·결정](01-ScopeDecisions.ko.md) — 1–3장
- [에셋](02-Asset.ko.md) — 4장
- [GPU 자원과 실행 중 render target](03-GpuResource.ko.md) — 5–6장
- [머티리얼로 그리기](04-DrawMaterial.ko.md) — 7장
- [에디터와 지형](05-Editor.ko.md) — 8–9장
- [단계·리뷰·개정](06-StagesRevisions.ko.md) — 10–12장
- [Sparks](07-Sparks.ko.md) — 13장
