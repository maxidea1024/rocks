# 가상 그림자(Virtual Shadows) 설계

기준일: 2026-12-30, 개정 2. 상태: **설계**(구현 전). 단계는 [7장](07-StagesTests.ko.md)이다.

광원마다 16384 × 16384짜리 그림자 맵이 있는 것처럼 다루고, 화면이 실제로 읽는 128 × 128 조각(페이지)에만 메모리를 주고 그린다. 가까운 곳은 화소만큼 또렷하고 먼 곳은 성기며, 움직이지 않은 곳은 지난 프레임에 그린 것을 다시 쓴다. UE의 Virtual Shadow Maps에 해당한다.

| 장 | 내용 |
|---|---|
| [1. 범위와 결정](01-ScopeDecisions.ko.md) | 이름, 쓰는 조건, 지금 그림자와의 관계, 결정 |
| [2. 맵](02-Maps.ko.md) | 방향광의 clipmap, 지역 광원의 면, 해상도 고르기 |
| [3. 페이지](03-Pages.ko.md) | 표, 풀, 요청, 할당, 초기화, 합치기 |
| [4. 캐시](04-Cache.ko.md) | 정적 층과 동적 층, 무효화, 광원의 수명 |
| [5. 그리기](05-Raster.ko.md) | Polyte, 보통 메시, 지형, 머티리얼 셰이더 |
| [6. 읽기](06-Sampling.ko.md) | 화면 마스크, 그림자 맵 안의 광선, 다른 읽는 곳 |
| [7. 단계와 시험](07-StagesTests.ko.md) | VS1–VS9, 시험, 설정, 측정 |

근거의 줄임말: `VSM/` = `Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/`, `VSS/` = `Engine/Shaders/Private/VirtualShadowMaps/`, `NS/` = `Engine/Shaders/Private/Nanite/`(UE 5.8).

## 개정

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-30 | 처음 씀 |
| 2 | 2026-12-30 | 교차 검증(사실 확인, 반례, 독립 설계)을 반영. 표를 맵마다 다른 크기의 버퍼로(VSD14), 화면마다 실행(VSD15), 창 셋으로 그리기(VSD12), 앞 pass는 지난 표(VSD16), Vulkan 요구 기능(VSD13), 캐시 규칙의 빠진 경우 열둘, 광선의 길이와 흩뜨리기와 치우침 정정, 설정 줄임 |
