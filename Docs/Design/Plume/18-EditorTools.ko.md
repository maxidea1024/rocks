# 18. 편집기 도구

## 18.1 개요 그래프(System Overview)

UE `SNiagaraOverviewGraph`·`SNiagaraOverviewStackNode`(`NIW/Private/`)와 같은 화면이다.
- GraphView 위 별도 schema(`PlumeOverviewSchema`, UE `EdGraphSchema_NiagaraSystemOverview`): 노드 = 시스템 노드 하나 + 이미터 노드(slot마다). 연결선은 없다(이벤트·포트 의존은 점선 표시로 보임 — 개선 PUD25).
- 이미터 노드 안에 **축약 스택**: 묶음 머리, 모듈 이름 줄(사용 여부 체크·문제 표지), 렌더러 그림 줄, 인라인 매개변수 상자(UE `SNiagaraOverviewInlineParameterBox` — 자주 쓰는 입력 값 바로 편집).
- 노드 머리: 이미터 이름(바꾸기), 사용 여부, 격리(Isolate), CPU/GPU·해석 표지, 입자 수(미리보기 실행 중), 상속 부모 이름, 스케일 프로필 막대.
- 선택: 노드·모듈 줄을 고르면 Selection 탭에 해당 스택이 열린다. 여러 이미터를 고르면 각각 스택이 이어서 보인다(UE와 같다).
- 이미터 추가: 빈 곳 메뉴·툴바 `E` — 마법사 작은 판(템플릿·부모 이미터·빈 이미터·다른 시스템의 이미터 복사).
- 정리: GraphView 정리 명령(NG6 — 정렬·자동 배치)과 주석 상자.
- 노드 배치는 `editorData`에 저장한다.

## 18.2 매개변수 패널

UE `SNiagaraParameterPanel`(`NIE/Private/Widgets/`)과 같다.
- 분류: User·System·Emitter(이미터마다)·Particles·Engine(읽기 전용)·Module(스크립트 모드)·Transient·Local·Output·NPC(컬렉션)·Parameter Libraries.
- 줄: 이름(이름공간 색 칩), 타입 아이콘, 사용 수(읽기·쓰기), 라이브러리 구독 표지, 사용 안 함 표시(회색).
- 동작: 추가(타입 고르기 — UE `SNiagaraPinTypeSelector`), 이름 바꾸기(모든 사용처 갱신), 삭제(사용처 있으면 확인), 이름공간 수식자, 복사·붙여넣기, 사용처로 이동, 라이브러리에 구독·해지, 그래프·스택으로 끌기.
- User Parameters 탭(UE `SNiagaraSystemUserParameters`): User 매개변수 기본값을 Details식으로 편집, 계층 편집기(분류·순서·설명 — UE User Parameters Hierarchy).

## 18.3 타임라인

UE는 Sequencer 탭에 이미터 트랙을 그린다. Rocks에는 아직 Sequencer가 없으므로 `EditorPlume` 안에 **효과 타임라인**을 둔다(PUD27).
- 위: 재생 막대(ToolElements `Timeline` 재사용 — UiToolkit 15장 "부분"), 재생 버튼 묶음(처음·앞 프레임·재생/멈춤·다음 프레임·끝·loop), 현재 시간·loop 범위·재생 속도.
- 트랙: 시스템 트랙 하나 + 이미터마다 트랙. 이미터 트랙은 활성 구간(이미터 상태 모듈의 수명·반복 설정을 막대로), burst 표지(Spawn Burst 모듈의 시각·수 — 끌어서 시간 바꾸기, UE와 같다).
- 끌기: 재생 막대 scrub → `DesiredAge` seek(8.10절). 멈춤 중 값 바꾸면 "Resimulate when paused" 설정에 따라 현재 시각까지 다시 계산.
- 타임라인 모델(트랙·구간·표지·재생 시각)은 위젯과 분리하고, Strata 묶음 F에 계획된 컷씬 편집기 `EditorSequence`와 **같은 트랙 모델 interface**를 지금 정해 둔다(PUD27). `EditorSequence`가 생기면 효과 타임라인은 그 트랙 위젯 위에 Plume 트랙 종류(시스템·이미터·burst)를 등록하는 쪽으로 바뀌고, 컷신 효과 트랙(PUR9)도 같은 트랙 종류를 쓴다.

## 18.4 커브와 분포 편집

- `Curves` 탭: 선택 이미터·모듈의 커브 포트(float·vec2·vec3·vec4·color)를 모아 한 커브 편집기에 보인다(UE `SNiagaraCurveOverview`·`FCurveEditor`). 커브 편집 화면 자체는 공용 `EditorCurve` 모듈(UiToolkit UT6 "없음" — PUR6)이고, Plume은 커브 원천 어댑터만 만든다.
- 스택 줄 안 작은 커브 그림(UE `SNiagaraCurveThumbnail`), 커브 템플릿(EaseIn 등 — UE `DefaultAssets/Curves/Templates`) 적용 메뉴.
- 색 커브는 그라데이션 편집기(UE `SColorGradientEditor` 대응 — UiToolkit 15장 "없음", 같은 PUR6 범위).
- 분포 편집기(해석 이미터·분포 입력 — UE `SNiagaraDistributionEditor`·`…CurveEditor`·`…ArrayEditor`·`…LookupValueWidget`): 상수·범위·커브·배열·User binding 모드 전환과 값 편집.

## 18.5 메시지·통계

- `Log` 탭: 컴파일·검증·포트 메시지(종류·심각도 거르기, 원인으로 이동). UE Message Log.
- `Script Stats` 탭: 이미터·단계 스크립트별 CPU 명령 수·register·GPU 셰이더 명령 수·속성 수·메모리 추정. 쿠킹 대상 플랫폼별 보기(PlatformFilter 적용 후).
- 미리보기 겹쳐 그리기 통계(15.6절)와 성능 측정: 이미터·단계별 게임·render·GPU 시간(평균·최대, 상대·절대 — UE `ToggleStatPerformance*`).

## 18.6 디버거

UE `SNiagaraDebugger`·`FNiagaraDebugHud`·`SNiagaraDebugCaptureView`·Attribute Spreadsheet와 같다. 대상은 편집기 미리보기와 **실행 중 게임**(Tryout·원격 실행 장치) 둘이다. 원격은 Rocks 개발 연결(TraceSystem 채널 + 명령 채널)로 붙는다(UE는 Session Frontend 메시지 — PUR10).

| 도구 | 내용 |
|---|---|
| 디버그 HUD | 화면 위 표시: 시스템 목록(거르기 — 이름 패턴·컴포넌트·소유자), 인스턴스 상태·나이·입자 수·메모리·규모 판정, 고른 시스템의 속성 값(입자 위에 글자), 포트 디버그 그리기, GPU 입자 표시(readback) |
| Plume Outliner | 월드·시스템·인스턴스·이미터 나무, 상태·성능 열, 고르면 HUD 대상·세부 정보 |
| 속성 표 | 고른 이미터 입자의 속성 값 표(프레임 캡처 — 한 프레임·여러 프레임), 열 거르기·정렬·CSV 내보내기 |
| 캡처 | 한 프레임 앞으로 진행하며 캡처, 일시 정지·한 프레임 진행·느리게 재생을 대상 월드에 걸기 |
| 생성·재생 | 디버거에서 효과를 대상 월드에 생성(UE `SNiagaraDebuggerSpawn`) |
| VM 추적 | 고른 입자 하나의 명령별 값(7.7절) — 개선 |
| 메시 캡처 | 메시 렌더러 그리기 결과 확인(UE `SNiagaraDebuggerMeshCapture`) |

디버거 창 배치는 UE `NiagaraDebugger_Layout_v1.11`을 따른다(레이아웃에 없는 탭은 새 창 1000×600 — 메모리 "UI placement follows UE").

## 18.7 굽기·기록 화면

- `Baker` 탭(UE `SNiagaraBakerWidget`·`…Viewport`·`…TimelineWidget`): 굽기 설정 편집, 출력 목록, 굽기 미리보기 viewport(카메라 고르기·격자 프레임 보기), 굽기 실행·진행·결과 자산 열기.
- 기록 보기 편집기(UE `FNiagaraSimCacheToolkit`): 기록 개요(이미터·속성·프레임 수·크기), 속성 나무·값 표, 재생 viewport·타임라인·재생 버튼, 디버그 데이터 보기, 두 기록 비교.

## 18.8 규모 모드

시스템 편집기 두 번째 모드(UE `NiagaraSystemToolkitMode_Scalability`).
- 배치: 시스템 자산은 `Standalone_Niagara_System_Layout_Scalability_v31`, 이미터 자산은 `Standalone_Niagara_Emitter_Layout_Scalability_v1`을 그대로 따른다(`NiagaraSystemToolkitMode_Scalability.cpp:323–464`). v31은 기본 배치(15.3절)에서 오른쪽 열 위에 **Scalability Context** 탭(0.35), 아래에 **Active Scalability** 탭(이 조건에서 실제로 정해진 규모 값 — 시스템 자산일 때만)·Details 탭을 둔다. 왼쪽은 viewport(0.4)·개요 그래프, 아래 줄은 Curves·Messages·Timeline·Script Stats(닫힘). 모드 전용 탭으로 Scalability View Mode·Effect Type(스케일 프로필) 탭이 있다.
- 미리보기 품질 수준·플랫폼(장치 프로필)·거리 고르기(UE `SNiagaraScalabilityPreviewSettings`).
- 스택이 규모 관련 항목만 보인다: 시스템·이미터 플랫폼 필터, 규모 override, 렌더러 플랫폼, 모듈 플랫폼 필터. 현재 미리보기 조건에서 꺼지는 항목은 흐리게.
- 플랫폼 필터 편집기: 품질 수준 버튼 줄, 장치 프로필 펼친 목록(프로필마다 품질 덮기), CVar 조건 목록, 충돌 표시.
- 성능 기준선: 스케일 프로필의 기준 효과와 현재 효과의 시간을 같은 조건에서 재 비교(UE Performance Baseline).

## 18.9 검증 규칙

UE `NiagaraValidationRules.h`의 규칙 종류를 둔다. 규칙은 리플렉션 struct이고 검증 규칙 집합 자산·프로젝트 설정·스케일 프로필에 붙인다. 저장 때(경고), 쿠킹 때(오류 심각도면 쿠킹 실패) 실행하고 스택 문제(16.6절)로 보인다. UE 규칙 클래스 26종(`UNiagaraValidationRule_*`, 폐기 1종 제외)을 같은 의미로 둔다: BannedDataInterfaces(금지 포트), BannedModules(금지 모듈), BannedRenderers(금지 렌더러), EmitterCount(이미터 수 상한), FixedGPUBoundsSet(GPU 고정 경계 요구), GpuUsage(GPU 사용 금지·허용 플랫폼), HasEffectType(스케일 프로필 요구), InvalidEffectType(허용되지 않은 프로필), LWC(LWC 지원 요구), Lightweight(해석 이미터 제약), MaterialUsage(머티리얼 사용 대상), ModuleSimTargetRestriction(모듈의 CPU·GPU 제한), NoEvents(이벤트 금지), NoFixedDeltaTime(고정 틱 금지), NoMapForOnCpu(CPU의 MapFor 금지), NoOpaqueRenderMaterial(불투명 머티리얼 금지), NoWarmupTime(warmup 금지), RendererCount(렌더러 수 상한), RendererSortingEnabled(정렬 금지), RequireLatestParentEmitterVersion·RequireParentEmitter(부모 이미터 요구), RibbonRenderer(리본 설정 제약), SimulationStageBudget(시뮬레이션 단계 예산), SingletonModule(한 번만 쓰는 모듈), TickDependencyCheck(tick 의존 검사), UserDataInterfaces(User 포트 제한). Plume 추가 규칙: Export 포트의 게임 판정 연결 경고(12.8절), LWC Rebase가 못 옮기는 속성 경고(5.5절).

## 18.10 새 효과 마법사

UE `Widgets/Wizard`·`AssetBrowser`(`SNiagaraAssetBrowser`)와 같다.
- 시스템 만들기: (1) 템플릿 시스템에서, (2) 기존 이미터들에서(여러 개 고르기), (3) 기존 시스템 복사, (4) 빈 시스템.
- 이미터 만들기: (1) 템플릿 이미터, (2) 부모 이미터 상속, (3) 기존 이미터 복사, (4) 빈 이미터, (5) 해석 이미터(템플릿 고르기).
- 자산 고르기 화면: 분류 나무·태그(UE asset tag definitions 대응 — Rocks 태그 사전 TagDictionary 사용)·검색·미리보기 그림·설명·미리보기 영상(템플릿 자산의 `previewMovie`), 라이브러리 전용 토글.

## 18.11 그 밖의 편집기

- **컬렉션 편집기**(UE `SNiagaraParameterCollection`): 매개변수 목록(추가·이름·타입·기본값), 머티리얼 컬렉션 연결, 인스턴스면 override 표.
- **라이브러리 편집기**(UE `SNiagaraParameterDefinitionsPanel`): 정의 목록·설명·기본값, 구독 자산 목록.
- **템플릿 편집기**(UE `SNiagaraStatelessEmitterTemplateWidgets`): 허용 모듈 목록·순서, 기능 mask.
- **채널 편집기**: payload 변수 표, 처리기 설정, 실행 중 채널 내용 보기(디버거 연결).
- **thumbnail**: 시스템 자산 thumbnail = 저장된 미리보기 캡처, 없으면 실시간 thumbnail 렌더(UE `NiagaraThumbnailRenderer`).
- **Asset Browser 연동**: 자산 종류 색·아이콘, 시스템 미리보기 마우스 올림 재생, "사용처 찾기"(이미터 → 시스템, 모듈 → 이미터·시스템).
- **편집기 배치(UE 이름 그대로 따름).** 컬렉션 편집기 `Standalone_Niagara_ParameterCollection_Layout_V1`, 라이브러리 편집기 `Standalone_Niagara_ParameterDefinitionsLayout_v2`, 기록 보기 `Standalone_Niagara_SimCache_Layout_V1`, 템플릿 편집기 `Standalone_Niagara_StatelessEmitterTemplateLayout_V2_Dev`(UE에서 개발용 표지 — Plume은 정식 편집기로 둔다). 스크립트 편집기는 `Standalone_Niagara_Layout_v13`(17.1절).
- **commandlet**(PlumeCook). UE `NIE/Public/Commandlets/` 여섯과 Plume 추가:

| Plume | UE | 내용 |
|---|---|---|
| `plume-audit-systems` | `NiagaraSystemAuditCommandlet` | 모든 시스템을 훑어 조건(경고 있음·GPU 이미터·이벤트 사용·포트 사용·규모 설정 없음 등)별 목록 파일 |
| `plume-audit-analytic` | `NiagaraStatelessAuditCommandlet` | 해석 이미터로 바꿀 수 있는 이미터 찾기·해석 이미터 사용 현황 |
| `plume-dump-bytecode` | `NiagaraDumpBytecodeCommandlet` | 시스템별 VM 바이트코드·명령 수 덤프 |
| `plume-dump-module-info` | `NiagaraDumpModuleInfoCommandlet` | 모듈별 입력·사용처·버전 덤프 |
| `plume-validate-scripts` | `NiagaraScriptValidationCommandlet` | 스크립트 그래프 오류 일괄 |
| `plume-audit-traversal-cache` | `NiagaraTraversalCacheAuditCommandlet` | 컴파일 사본 탐색 캐시 일관성 검사 |
| `plume-validate` | (검증 규칙) | 검증 규칙 일괄 |
| `plume-compile-all` | — | 모든 시스템 캐시 없이 컴파일·시간 측정(22.4절) |
| `plume-upgrade` | `UpgradeNiagaraScriptResults` | 낡은 모듈 버전 일괄 갱신 |
