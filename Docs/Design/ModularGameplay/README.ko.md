# Rocks 모듈식 게임플레이 상세 설계

기준일: 2026-12-24, 개정 15. 상태: MG1–MG5 구현(리뷰 반영), MG6 구현. MG7은 설계 끝, 구현 전.

이 문서 묶음은 [컴포넌트 도입](../ComponentCatalog/09-Plugins.ko.md) 9절 선행 CR48(모듈식 게임플레이)의 상세 설계다. CR48은 묶음 CM24(게임 프레임워크 컴포넌트)의 선행이다. 예: "낚시" 기능을 켜면 플레이어 Pawn에 낚시 컴포넌트가 붙고 낚시 입력이 더해진다. 끄면 둘 다 사라진다. Pawn 클래스는 낚시를 모른다.

근거 문서:

- [전체 구현 계획](../EngineImplementationPlan.ko.md) 24.1절 표 "Game Features / Plugins", 24.2절("GameFeature는 Installed → Registered → Loaded → Active의 상태와 역방향 전이를 갖는다. … 등록마다 해제 token을 기록한다").
- [엔진 런타임](../EngineRuntime/README.ko.md) 16장(Subsystem), 17장(Actor 수명), 18–21장(게임플레이 프레임워크), 44장(World 열기와 접속).
- [입력 액션](../InputActions/README.ko.md) 5.4절(컨텍스트 에셋), [설정](../ConfigSystem.ko.md) 층 5("기능 묶음"), [에셋](../AssetSystem/README.ko.md) 4.7절(마운트)·11.7절(PrimaryAsset bundle).
- UE 5.8 원본(로컬 클론). 경로 약어: `MG/` = `Engine/Plugins/Runtime/ModularGameplay/Source/ModularGameplay/`, `GF/` = `Engine/Plugins/Runtime/GameFeatures/Source/GameFeatures/`.

| 장 | 내용 |
|---|---|
| [1. 범위·모듈·단계·결정](01-ScopeModulesStages.ko.md) | 범위, 모듈 둘, 이름 대응, 단계 MG0–MG7, 결정 MGD1–, 개정 이력 |
| [2. 프레임워크 컴포넌트](02-FrameworkComponents.ko.md) | MG1 — `GameFrameworkComponent`와 Pawn·Controller·PlayerState·GameState용 컴포넌트, 시험 |
| [3. 컴포넌트 요청과 확장 event](03-RequestsEvents.ko.md) | MG2 — 수신 Actor, 요청 handle, 더하고 빼는 규칙, 확장 event, 시험 |
| [4. 초기화 상태](04-InitStates.ko.md) | MG3·MG4 — 상태 순서, Actor 기능, 알림, 참여 interface, 스크립트 함수, 시험 |
| [5. Game Feature](05-GameFeatures.ko.md) | MG5–MG7 — 기능 데이터, 상태 기계, 의존, action, 설정, 시험 |
| [6. Game Feature 구현 세부](06-GameFeaturesDetails.ko.md) | MG6 — 플러그인 목록, 데이터와 action 타입, 쿠킹, 상태 기계 규칙, GameInstance 연결, 시험 |
| [7. 설정 층과 나머지 action](07-OtherActions.ko.md) | MG7 — 기능의 설정 파일, World와 플레이어 hook, 입력 컨텍스트 action, 스크립트 action, 시험 |
