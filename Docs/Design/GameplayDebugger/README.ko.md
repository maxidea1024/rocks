# 게임플레이 디버거

실행 중인 게임 화면에 AI, 능력, 내비게이션 같은 시스템의 상태를 띄우는 개발 도구다. UE `GameplayDebugger` 모듈의 대응이다. AI 런타임의 단계 AI9([AI 런타임](../AiRuntime/README.ko.md))에서 필요해졌고, 다른 시스템도 같이 쓰므로 문서와 모듈을 따로 둔다.

현재 상태: 개정 13(2026-12-26). GD1, GD2, GD3(AI 항목)을 구현하고 리뷰를 반영했다. GD4a(EQS 항목)를 구현하고 리뷰를 반영했다. 점 도형은 선이 아니라 꽉 찬 정이십면체로 그린다. GD4b(EQS 시험용 Pawn)를 구현하고 리뷰를 반영했다. GD5(능력, StateTree, Smart Object, navmesh)를 4장에 설계했고 GD5a(StateTree), GD5b(능력), GD5c(Smart Object), GD5d(navmesh)를 구현하고 리뷰를 반영했다. GD6(자유 카메라, 게임 UI 숨기기)을 5장에 설계하고 구현하고 리뷰를 반영했다. 모두 아직 빌드하지 않았고 시험도 돌리지 않았다.

| 장 | 내용 |
|---|---|
| [1. 범위·구조·단계](01-Structure.ko.md) | 범위, 모듈, 보고서와 항목, 단계, 결정, UE와 다른 점 |
| [2. 화면 글자](02-ScreenText.ko.md) | 색이 섞인 줄, 단, 바탕(GD1) |
| [3. 디버거 본체](03-Core.ko.md) | 대상 고르기, 키, 명령, 설정(GD2) |
| [4. 다른 시스템의 항목](04-SystemCategories.ko.md) | StateTree, 능력, Smart Object, navmesh(GD5) |
| [5. 자유 카메라와 게임 UI 숨기기](05-CameraAndGameUi.ko.md) | 화면만 떼어 내는 카메라, UI 숨기기(GD6) |

AI 항목(AI, behavior tree, perception, perception system, EQS)의 내용은 [AI 런타임 15장](../AiRuntime/15-GameplayDebugger.ko.md)에 있다. 레벨에 놓는 EQS 시험용 Pawn은 [16장](../AiRuntime/16-EqsTestPawn.ko.md)이다.
