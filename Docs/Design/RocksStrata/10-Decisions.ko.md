## 10. 결정

모두 권장안이다. 폴더 구조와 기존 결정 번복에 걸린 STD1·STD3·STD5·STD9는 2026-12-02 사용자가 "할 수 있는 작업 진행"을 지시해 권장안으로 확정했다(ST0a).

| ID | 결정 | 버린 대안 | 상태 |
|---|---|---|---|
| STD1 | 에디터 모듈은 `Engine/Source/Editor/`에 둔다(UE와 같은 그룹 배치) | 최상위 `Strata/` 계층을 새로 만든다 — 빌드 도구·정책·VS 프로젝트가 이미 `Engine/Source/Editor`를 전제하고, 플러그인·게임의 에디터 모듈은 어차피 한 계층에 모이지 않는다 | 확정(2026-12-02, 권장안 — 사용자 "할 수 있는 작업 진행") |
| STD2 | 제품·실행 파일 이름은 Rocks Strata·`RocksStrata`(2026-12-02 사용자 결정. 그 전 이름은 Rocks Studio), 코드 층 이름은 Editor | 모듈·폴더·매크로까지 Strata로 통일 — 구현된 `TargetType.Editor`·`ROCKS_WITH_EDITOR`와 기존 문서를 모두 바꿔야 한다 | 권장안 |
| STD3 | 도구 화면용 Element와 도구 스타일 집합의 등록은 Developer 모듈 `ToolElements`로 분리한다(스타일 형식은 `StyleSet` 확장 장치가 생길 때까지 `UiCore`) | UE처럼 런타임 `UiFramework`에 둔다 — Release 배제를 링크에만 맡기고 게임용 공개 헤더가 커진다. Editor 그룹에 둔다 — 도구 프로그램(Rocks Lens)과 갤러리가 쓸 수 없다 | 확정(2026-12-02, 권장안 — 사용자 "할 수 있는 작업 진행") |
| STD4 | 부품 위치는 두 질문으로 정한다: 출시 게임 화면이 쓰는가, Object 모델에 닿는가(5.1절) | 부품마다 개별 판단 | 권장안 |
| STD5 | 독과 배치 저장은 `ToolElements`로 옮긴다. 명령 모델은 `UiFramework`에 남긴다(감사에서 확정) | UI 툴킷 6장대로 독을 `UiFramework`에 둔다 | 확정(2026-12-02, 권장안 — 사용자 "할 수 있는 작업 진행") |
| STD6 | 폴더 이름은 모듈 이름과 같다: `EditorBackend`·`EditorFramework` | 전체 계획 3.2절 표기 `Backend`·`Framework` — 모듈 폴더 계산 규칙과 맞지 않는다 | 권장안 |
| STD7 | 편집 기반 `EditorBackend`는 UI·창·그래픽 backend 모듈에 의존하지 않고 장치를 만들지 않는다(정책으로 막는다. `Graphics`·`RenderBase` 형식은 `WorldIntegration`을 거쳐 닿는다) | UE `UnrealEd`처럼 한 모듈 — 화면 없는 시험·commandlet이 UI를 끌고 온다 | 권장안 |
| STD8 | 기능마다 모듈 하나(`Inspector`·`AssetBrowser`·`LevelEditor`·`EditorViewport`). 코드 없는 모듈은 미리 만들지 않는다 | 한 번에 빈 모듈 폴더를 모두 만든다 — 자리표시 모듈을 두지 않는 기존 원칙과 어긋난다 | 권장안 |
| STD9 | 타깃 규칙은 `Engine/Source/RocksStrata.Target.cs`, 호스트 실행 파일 모듈은 `Programs/RocksStrata` | 타깃 규칙도 `Programs/RocksStrata`(Sandbox 방식) — VS에서 별도 프로젝트가 되고 엔진 프로젝트의 `<구성>_Editor` 구성을 쓰지 않게 된다 | 확정(2026-12-02, 권장안 — 사용자 "할 수 있는 작업 진행") |
| STD10 | 빌드 타깃 BS5를 BS5a(엔진만 여는 Strata)와 BS5b(SDK Editor 변형·게임 Editor 타깃)로 나눈다 | BS5를 한 번에 — 프로젝트 적재(ML5b)가 끝날 때까지 셸 작업이 막힌다 | 권장안 |
| STD11 | 에디터 모듈 시험은 `CompileWithEditor` Program 타깃 `EditorTests`(Monolithic)가 모은다 | `EngineTests`에 `CompileWithEditor`를 켠다 — 엔진 시험 전체가 에디터 매크로 조합이 되어 게임 조합을 검증하지 못한다 | 권장안 |
| STD12 | UiDemo는 Runtime·`ToolElements` 부품 갤러리로 남기고, Editor 모듈 부품은 Strata 안 "부품 갤러리" 패널에 보인다 | UiDemo를 `CompileWithEditor`로 바꾼다 | 권장안 |
| STD13 | 에디터 전용 콘텐츠는 `Engine/Content/Editor/`, 게임 쿠킹에서 제외한다 | `Engine/Content/Ui` 아래에 섞는다 | 권장안 |
| STD14 | 첫 구현 플랫폼은 Windows다. macOS는 Mac 빌드 확인 뒤 붙이고 ST11 gate에서 둘 다 요구한다 | 처음부터 두 OS 동시 — macOS가 아직 빌드되지 않았다 | 권장안 |
| STD15 | 게임·플러그인의 에디터 모듈은 `<이름>Editor`, 기술자 type `Editor` | — | 권장안 |
| STD16 | 엔진의 에셋 편집기 모듈은 `Editor<종류>`(`EditorMaterial`·`EditorCurve` 등) | `<종류>Editor` — 전체 계획 14절과 노드 그래프 11절이 이미 `EditorMaterial`로 적었다 | 권장안 |
