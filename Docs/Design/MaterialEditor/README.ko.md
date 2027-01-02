# 머티리얼 에디터(MaterialEditor) 설계

기준일: 2027-01-03, 개정 116. 이 문서는 Rocks Strata의 머티리얼 에셋 편집기(`EditorMaterial` 모듈)를 정한다. 노드 그래프 기반([NodeGraph](../NodeGraph/README.ko.md))의 첫 적용이다.

기준은 UE 5.8 Material Editor(`ED/MaterialEditor`)다. 목표는 UE와 같은 수준으로 실제 머티리얼을 만들 수 있는 편집기다. 축소하지 않는다(사용자 결정 2026-12-13). 화면 모양은 UE 구성을 따르되, 노드 그래프 그림은 NodeGraphProcessor처럼 깔끔하게 정돈한다(사용자 지시 2026-12-13, 3장).

UE 근거는 UE 5.8.4 로컬 클론(`C:\github\UnrealEngine`)이다. 경로 약어는 [NodeGraph](../NodeGraph/README.ko.md)와 같다(`ED/` = `Engine/Source/Editor/`).

상태: **ME0·ME1a·ME1b 완료, ME1c1 완료(개정 11 — 5.8절), ME1c2a 완료(개정 13 — 5.10절), ME1c2b1 완료(개정 14·15 — 5.8절), ME1c2b1b 완료(개정 15·16 — 5.8절), ME1c2b2 완료(개정 17 — 5.8절 세부 6·7: 창 조각 문맥, 결과 노드는 복제 금지 능력으로 빠짐)**. 결정은 모두 권장안이다. ME1b4a·ME1b4b 구현(개정 18–20 — 쓸 수 없는 콘텐츠의 에셋 창·레벨, 사용자 지적, 빌드·push는 ST9b 묶음 끝). ME1c2c 구현(개정 21 — 5.8절). ME1d 구현(개정 22 — 5.8절 ME1d 세부: 새 머티리얼은 만든 뒤 열지 않음(UE), `/Engine` 시험 콘텐츠는 EngineContent에 넣지 않음, 임포트는 묶음 끝). ME1e 구현(개정 23 — 5.8절 ME1e 세부: 사용자 지적, 메뉴로 속성 있는 노드를 만들 수 없었다).

## 장

| 장 | 내용 |
|---|---|
| [01-UnrealReference](01-UnrealReference.ko.md) | UE 5.8 Material Editor 구성: 탭 배치 v17, 툴바, 창 메뉴, 명령, 탭별 내용, Viewport, 편집 대상과 Apply |
| [02-EditorFrame](02-EditorFrame.ko.md) | 편집기 창·host·탭·툴바·명령·저장의 결정(MED1–MED13) |
| [03-GraphLook](03-GraphLook.ko.md) | 그래프 화면 시각 정돈(GraphView 기본 모양 — MEG1–MEG8, ME0 범위, 대체되는 NodeGraph 결정) |
| [04-Stages](04-Stages.ko.md) | 단계 ME0–ME9, 선행·막힘, 완료 기준, 화면 확인, 창 상태 표시줄 |
| [05-ME1Details](05-ME1Details/README.ko.md) | ME1 세부: 하위 단계 ME1a–ME1d, 탭 줄 숨김, 저장 전 hook 테이블, 그래프 세션 닫기·셸 소유, 공개 에셋 편집기 host API(창 틀·메뉴·창마다 서랍·배치), EditorMaterial 모듈, 일반 에셋 만들기, 다른 세션 요청, 시험 |
| [06-Preview](06-Preview.ko.md) | 3D 미리보기: 도형과 고른 메시, 처음 도형, 안내 글, 툴바 묶음, 설정 |
| [07-NodeDetails](07-NodeDetails.ko.md) | 노드 속성(ME2): 대리 객체, undo, 기준값, 에셋 참조 칸, 끄는 동안 반영, 하위 단계, 머티리얼의 Usage 체크 상자(MED121) |
| [08-OutputNodePins](08-OutputNodePins.ko.md) | 결과 노드 핀: 설정과 연결에 따라 보이는 핀·흐린 핀·이름·툴팁, Make·Break Attributes 노드(MEP1–MEP11) |
| [09-Palette](09-Palette.ko.md) | ME3: Palette 탭, 키로 노드 만들기, 새 노드의 첫 값, Paste Here(MEN1–MEN9) |
| [10-Find](10-Find.ko.md) | ME4: Find Results 탭, 머티리얼 검색 글, 함수 안 찾기(MEF1–MEF7) |
| [11-Stats](11-Stats.ko.md) | ME5: 편집 중 번역, Stats 탭, 진단과 노드 표지, 통계 줄, 셰이더 컴파일 오류(MES1–MES17) |
| [12-ApplyAndLiveUpdate](12-ApplyAndLiveUpdate.ko.md) | ME6: Apply·Live Update·닫기 물음, 미리보기 에셋, Preview Scene Settings 탭, 노드 미리보기(MED27–MED52) |
| [13-GraphToolsAndTabs](13-GraphToolsAndTabs.ko.md) | ME7: Hide Unrelated·Clean Graph, 노드 변환과 메뉴 명령, Parameters·Overview·Custom Primitive Data·Named Reroutes 탭(MED59–MED86) |
| [14-PlatformStats](14-PlatformStats.ko.md) | ME8: Preview State, HLSL Code 탭, 셰이더 통계와 Platform Stats 탭(MED87–MED100) |
| [15-InstancesAndFunctions](15-InstancesAndFunctions.ko.md) | ME9: 머티리얼 인스턴스·함수·함수 인스턴스 창, Hierarchy, Layer Parameters 탭(MED101–MED117) |
| [16-UnrealParityWork](16-UnrealParityWork.ko.md) | ME10: UE와의 남은 차이, 그래프 위의 이동 줄(MED124–MED126) |

## 요약

- **창 하나에 UE 배치.** 에셋을 열면 에셋마다 새 창 하나가 열린다. 창 안은 독 영역이고 기본 배치는 UE v17과 같다.
  - 왼쪽 기둥: 위 미리보기(Viewport), 아래 Details·Parameters·Overview 탭
  - 가운데: 그래프, 그 아래 Platform Stats·Stats·Find Results 탭(ME4부터)
  - 오른쪽 옆줄(sidebar): Palette
- **툴바.** UE 묶음 순서 그대로다: 에셋(Save·Browse) → 머티리얼(Apply·Search·Home·Hierarchy·Live Update) → 그래프(Clean Graph·Preview State·Hide Unrelated) → 통계(Stats·Platform Stats). 창 메뉴 막대는 UE 에셋 편집기와 같은 File·Edit·Asset·Window·Tools·Help다.
- **편집기 틀은 공개 host.** 셸의 일반 에셋 창을 공개 에셋 편집기 host(`ShellExtensions::RegisterAssetEditor`)로 일반화하고, EditorMaterial이 머티리얼 종류와 편집기를 등록한다(2장 MED1·MED1a).
- **그래프는 공용 GraphView 캔버스.** 머티리얼 에셋의 `graph`·`layout` 필드를 EditorBackend 그래프 세션(`GraphSessionModel`)으로 편집한다. undo는 에셋 편집 기록부 하나다.
- **Details.** 선택이 없으면 머티리얼 에셋 속성, 노드를 고르면 그 노드 속성, 종류가 섞이면 노드 공통 필드다(UE와 같음).
- **미리보기·통계는 MaterialSystem MS5를 쓴다.** 미리보기 viewport는 Strata ST9b(`EditorViewport`) 뒤다. 그 전에는 탭이 막힌 사유를 보인다(4장 ME6).
- **그래프 그림 정돈.** 노드 열 바탕 둘(입력·출력)·제목 줄 넉넉히·작은 고리 핀·넓은 줄 간격·얇은 테두리·하늘색 선택 테두리·hover 테두리다(3장). 그라데이션은 없다. 머티리얼 연결선은 UE처럼 흰색 하나다.

## 다른 문서와의 관계

- 노드 그래프 단계 NG6b–NG6f는 이 문서 단계 사이에 들어간다(4장 4.1절 — 주석·palette·찾기가 머티리얼 에디터 탭이다). ME0이 NodeGraph 모양 결정 일부를 대체한다(3.4절).
- MaterialSystem 14장(E1–E15)이 이 편집기가 쓰는 기능이다. 미리보기·컴파일 조정·통계는 MaterialSystem MS5다.
- Strata ST12 묶음 F의 첫 편집기다([Strata 9장](../RocksStrata/09-Milestones.ko.md)).

## 개정

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-13 | 첫 초안. 사용자 지시(툴바 없음·실사용 불가 지적, NodeGraphProcessor 수준의 정돈, UE 5.8 구성 — 왼쪽 미리보기·가운데 그래프·오른쪽 인스펙터·아래 통계)로 머티리얼 에디터를 NG7 뒤에서 앞당겼다 |
| 2 | 2026-12-16 | 교차 리뷰(2026-12-13) 반영 — 5장 대기 목록을 1–4장에 녹이고 지움. Stats·Platform Stats 탭 이름과 토글 정정, Home = `RecenterEditor`, Viewport 구성(UI 미리보기·"Shaders: N"·툴바), 섞인 선택 Details, 탭 이름 Parameters·Overview, 창 1000×600(UE), 창 메뉴 막대, `SetOpener` 철회 → STD148 등록 + 공개 에셋 편집기 host, GraphEditing 소유, Inspector struct 값 대상, 저장 전 참조 맞춤, 새 머티리얼, `/Game` 저장 왕복, ME0 범위와 대체되는 NodeGraph 결정, 연결선 흰색 고정, 단계 선행·비동기 gate, 권장 항목 단계 배정, 창 상태 표시줄 |
| 3 | 2026-12-17 | ME0 완료(NodeGraph 11.4.10절, a061552ec). 5장 ME1 세부(리뷰 반영) — ME1a 기반(DockManager `SetHideTabWell`·선택 키 `hideTabWell`·탭 문맥 메뉴 "Hide Tabs", 셸 소유 `AssetPreSaveHooks`·의존 패키지는 열어 둠, `GraphEditing::CloseSessions`, 셸 `GraphCommands`·`GraphEditing` 소유, `EditorAssetSession::CreateAsset`), ME1b 공개 host(`RegisterAssetEditor`·창 틀·주 창과 같은 상태 표시줄·창마다 서랍·명령 항목 메뉴·Find in Asset Browser Ctrl+B·배치 `AssetEditor-<name>`), ME1c `EditorMaterial`(`MaterialCookCatalog` 재사용·지연 생성, 왼쪽 기둥 1:1, self-test 대상 옮김), ME1d 시험 텍스처·머티리얼 임포트·`/Game` 왕복. Inspector 숨길 필드 철회(노출 필드만 보이는 사실), Save As는 ME1에 넣지 않음 |
| 4 | 2026-12-17 | ME1a 완료(ba2030791). 5장 ME1b를 하위 단계 ME1b1–ME1b3으로 나눔(5.7절 끝·5.10절), 공통 툴바 묶음 이름 `CommonActions`·Find in Asset Browser 명령 글(UE 이름) |
| 5 | 2026-12-17 | ME1b1 완료(9c04d0293). ME1b2를 ME1b2a(host·메뉴 막대·명령)·ME1b2b(툴바·상태 표시줄)로 나눔, ME1b2 세부(5.7절 — 대표 객체 타입으로 편집기 고르기, 등록 목록·`AssetEditorListener`, 기본 공장, 창 공장 주입, 메뉴 등록과 Window·Tools·Help 부모, 명령 항목 글 바꾸기, 창 명령 목록은 공장이 만들어 `AssetEditorContent::commands`로 돌려줌) |
| 6 | 2026-12-17 | ME1b2a 완료(5.7절 테이블). `AssetEditorDesc::name`은 `StringView`(등록부가 복사), 이름 중복은 타입이 달라도 AlreadyExists(5.7절 세부 2), release 때 공장 명령 목록을 창 Application에서 뗌 |
| 7 | 2026-12-17 | ME1b2b 세부(5.7절 — 툴바 메뉴 `AssetEditor.DefaultToolBar` CommonActions, `ShellMenuToolBar`, `BuildShellStatusBar` 옮김, `ShellProgress` 영역 여럿, host Attach 재료). ME1b2b 완료 — Browse 뒤 구분선은 묶음 구분선이 맡음, 새 창 영역은 마지막으로 당긴 요약, `Shell.StatusBar.ToolBar`는 Attach 전 등록 |
| 8 | 2026-12-17 | ME1b3을 ME1b3a(창마다 서랍 — 서랍 자리 목록, `ShellDrawers` 선택화, host `Services`)·ME1b3b(`displayName`, Window 탭 목록 동적 묶음, 배치 `EnableLayoutFiles`·release 직전 저장)로 나눔(5.7절 ME1b3 세부). ME1b3a 완료 — 서랍 재료 하나만이면 InvalidArgument, 주 창 자리는 늘 첫 자리, 서랍 층 공용 상수 |
| 9 | 2026-12-17 | ME1b3b 구현 결정(5.7절 ME1b3 세부 11): 편집기 이름 한도 52바이트(배치 이름 한도 안), LayoutFile은 편집기 메뉴 기록에 늦게 만듦, `UserLayoutsDirectory` 공용, 창 entry가 표시 이름 복제, 탭 항목은 id 복사. ME1b3b 완료(ME1b 끝) — 탭 항목·묶음은 내용을 놓지 않은 창만, 등록이 빠지면 배치 파일을 놓음, 복원 호출 실패 창은 저장 안 함 |
| 10 | 2026-12-17 | ME1c 세부(5.8절): ME1c1·ME1c2로 나눔, 코드 사실 정정(연결선 모양은 명령이 아닌 콤보, `RecenterEditor` 없음 → Home은 `SetView`, `MutableRegistry()` 추가, `HoleLayer` 종류 없음 → 셸 테이블 `TerrainLayerInfo` 줄). |
| 11 | 2026-12-18 | ME1c1 구현 결정(5.8절 ME1c 세부 6·8–12): `TerrainLayerInfo` 줄 색·분류, `ShellExtensions::AttachGraphEditing`·`Graphs()`로 Shutdown 세션 닫기, 클립보드는 ME1c2, self-test `CheckMaterialWindow`, Viewport 안내 글 줄바꿈·흐린 색·테마 여백, `M_DefaultSurface` 원본 노드 배치와 같은 id 재임포트, 공개 `MaterialEditorIds.h`, Details 분류 순서는 ME1c2. |
| 12 | 2026-12-18 | ME1c2 세부(5.8절): ME1c2a·b·c로 나눔. 명령 셋 `Strata.MaterialEditor`(Home·연결선 Curve·Line 라디오 명령 — 동작 항목은 창 문맥이 없어 명령으로), 창 명령 목록, host `AssetEditorContent::elementCommands`(부모 셋 명령을 Map하지 못하는 사실 — 캔버스 GraphEditor 목록을 메뉴·툴바 문맥에만), Home은 `JumpToNode`(UE와 같이 결과 노드 선택), 툴바 묶음 이름 `MaterialTools`(UE), 아이콘 규칙. |
| 13 | 2026-12-18 | ME1c2a 구현 결정(5.8절 ME1c2 세부 9): 편집기 self-check hook `AssetEditorDesc::selfCheck`·`ShellExtensions::RunAssetEditorSelfCheck`(셸 self-test가 GraphView를 모름 — 창 안 동작은 모듈이 검사), 창 공장 `bindings` 필수, 5.10절 ME1c2a 시험 위치(EditorTests 등록·host, self-test 창 동작). |
| 14 | 2026-12-18 | ME1c2b 세부(5.8절): ME1c2b1(색)·ME1c2b2(클립보드)로 나눔. 노드 제목색은 UE `GetNodeTitleColor` 판정 순서를 UE 클래스 이름 테이블로 옮겨 `MaterialUnrealClassEntries`로 Rocks 종류에 닮. 핀은 UE 기본 모양(예전 HLSL 생성기 — 흰색, 마스크 출력 R·G·B·A 색, Substrate 색), 연결선 Fixed 흰색·Surface Substrate 색, hover 0.4. GraphView `SetPinColor`(종류·열쇠)·`wireTypeColors`(NodeGraph 개정 37). 창 조각 문맥 클립보드, `MaterialGraphSchema::CanPasteNode` 결과 노드 거부(머티리얼 세션 알림). 결과 노드 지우기 막기는 ME1c2c. 남는 차이(중복 매개변수·Named reroute·미리보기·비활성 입력 색)는 뒤 단계 |
| 15 | 2026-12-18 | ME1c2b1 리뷰 반영(5.8절): 마스크 출력이 열쇠 R·G·B·A라는 코드 사실 정정(PixelDepth·SceneDepth·WorldPosition Z·DoubleVectorParameter X·Y·Z·W 등은 다름), 색 테이블 수명(catalog는 Initialize에서만 등록 — 스냅샷), 마스크 색 제외에 파생 클래스. ME1c2b1b 세부: UE 출력 마스크 테이블(생성), Substrate 핀 색(연결 안 됨만 보라·연산 입력 accent·BSDF 출력·함수 핀·결과 노드 흰색), 연결선 입력 쪽 판정. GraphView 연결 상태별 핀 색·노드별 핀 타입 색·4인자 `WireColor`(NodeGraph 개정 38). 5.10절 ME1c2b1b 시험 |
| 16 | 2026-12-18 | 색 테이블 키를 Rocks 노드 종류 이름으로(5.8절 ME1c2b 세부 1, ME1c2b1b 세부 2·3 — 사용자 지적, Rocks 용어 규칙): UE 클래스 이름은 대응표(`MaterialNodeCatalog.json`)에만, 생성 결과는 대응표로 Rocks 종류로 옮김, 테이블 이름이 대응표에 없거나 겹치면 시험 실패·실행 중 Error 로그. ME1c2b1b 리뷰 반영(5.8절): 마스크 줄 동적 핀 표시(정적 줄은 동적 핀 노드도 정적 출력 확인), (종류, 열쇠) 중복, 연산 입력 Surface 입력 확인, BSDF·함수 테이블 시험, LayerOutput 제외 이유, 자리 노드 연결선 차이, ME1c2b 옛 규칙 대체 표시, `UnresolvedPinType` 색 등록 거부(NodeGraph 개정 39). 화면 확인: 축소 화면에서 제목 위 띠·구분선 최소 1 장치 픽셀(3장 MEG3) |
| 17 | 2026-12-18 | ME1c2b2 세부(5.8절 세부 6·7, 5.9절, 5.10절): 결과 노드는 정의의 능력 플래그(`CanDuplicate`·`CanDelete` 없음 — UE `CanDuplicateNode`·`CanUserDeleteNode` 거짓)가 Copy·붙여넣기에서 빼므로 `MaterialGraphSchema::CanPasteNode`를 더하지 않음(옛 결정 대체, 머티리얼 세션 알림 없음, 개정 14 코드 사실 정정). 창 클립보드 재료(에셋 세션 없으면 InvalidArgument, 출처는 그래프 세션 에셋 id), release가 문맥을 먼저 뗌. 시험은 `MaterialEditor_ResultNodeIsNotDuplicable`과 self-check 복사·붙여넣기(노드 하나, 결과 노드 포함 전체) |
| 18 | 2026-12-18 | 5장을 절 파일로 나눔(내용 그대로). ME1b4(5.7절 — 사용자 지적: 엔진 에셋을 에셋 창에서 고쳐 저장할 수 있었다): 편집 가능 콘텐츠는 `/Game`(`IsEditableContentMount` — Asset Browser와 같은 규칙, UE `EditableFolderPermissionList` 대응·UE 기본과 다른 Rocks 결정), 에셋 창은 `MarkReadOnly`로 읽기 전용, 툴바 Read Only 표시(UE `GenerateReadOnlyToolbar` 모양·이유 툴팁), Inspector가 문서 읽기 전용을 따름, self-test 편집 검사는 `/Game` 사본, 레벨도 읽기 전용(ME1b4b). 단계 ME1b4a·ME1b4b를 ME1c2c 앞에 둠 |
| 19 | 2026-12-18 | ME1b4 구현 세부(5.7절 세부 1·7, 5.10절): 표시를 공용 `MarkReadOnlyContent(set, id)`로 모음(에셋 창·레벨), 표시는 패키지 readOnly가 아닌 새 쓰기 보호 `writeProtected`(저장·자동 저장만 막음 — readOnly는 복제·굽기·배치도 막아 엔진 에셋을 `/Game`으로 복사할 수 없었다, Strata 19장 한 줄), 레벨은 패키지를 먼저 열어 표시한 뒤 세션을 연다(열림 알림 때 이미 읽기 전용), 레벨 시험은 백엔드 `EditorLevelSession_EngineContentReadOnly`(셸 레벨 시험 장치 없음), Inspector 시험 이름 `InspectorWrite_ReadOnlyDocument`. |
| 20 | 2026-12-18 | ME1b4 리뷰 반영(5.7절 세부 8, 5.10절): 집합 단위 `/Engine` 보호 `EditorPackageSetConfig::protectEngineContent`(열 때 쓰기 보호·`/Engine` Create 거부, `ProtectsMount`) — 의존·자동 저장 복원·다시 열기로 열린 엔진 패키지도 보호, 셸 `ShellAssets`가 켬. 임포트·재임포트가 쓰기 보호 대상을 PermissionDenied로 거부. Save Content·나가기 물음이 저장할 수 없는 패키지를 뺌(self-test 물음 검사는 `/Game` 사본으로). 에셋 창·레벨 열기 실패는 `CloseOpened`로 의존까지 닫음. 표시는 툴바 줄 옆에 나란히(겹침 아님 — 정정), 툴팁 고르기 `ReadOnlyBadgeTip`. |
| 21 | 2026-12-18 | ME1c2c 세부(5.8절 ME1c2c, 5.10절): 결과 노드 없음 Warning·Viewport Info(창 Build), 결과 노드 지우기는 정의 능력(`CanDelete` 없음)으로 이미 막힘(hook 없음 — self-test 사본 Delete 뒤 결과 노드 하나), Home 원점 시험, 열기 실패 시험 `MaterialEditor_OpenFailures`, Details 분류 순서는 Rocks 기반 우선 규칙을 두고 `Material` `PrioritizeCategories`로 UE 순서(UE는 Material이 첫 분류 — 세부 12의 "Physical Material이 앞" 정정). |
| 22 | 2026-12-18 | ME1d 세부(5.8절 ME1d, 5.10절, 2.1절 MED13): 셸 에셋 세션 걸기(`ShellExtensions::AttachAssetSession`), 머티리얼 종류 `create`(`MaterialEditorRegistration::Create` — 실패는 Error와 셸 알림), init `FillNewMaterial`·`FillNewMaterialGraph`(결과 노드 하나 — schema `CreateDefaultNodes`를 mutator로). 만든 뒤 편집기를 열지 않음(UE `OnFinalizeCreateAsset` — 정정). `/Engine/Editor/Tests` 시험 텍스처·머티리얼은 고정 id로 임포트하고 `EngineContent.json5`에 넣지 않음(requiredAssets가 `/Engine/Editor` 거부 — 정정). self-test `CheckEngineTestMaterial`·`CheckNewMaterial`(저장 왕복). |
| 23 | 2026-12-20 | ME1e 세부(5.8절 ME1e, 5.2절, 5.10절 — 사용자 지적: 메뉴에서 Constant를 골라도 아무 일이 없고 문맥 메뉴도 안 되는 듯): 원인은 NodeGraph GD-V48의 빈 속성(mutator `PropertiesSchema` 거부). NodeGraph 개정 40 `GraphSchema::WriteNewNodeProperties`, `MaterialGraphSchema` 구현(UE `CreateMaterialExpressionEx` — textDefaults, 파라미터 Guid·이름 `_N`, 함수 입출력 id, ComponentMask·StaticComponentMaskParameter 초기값), 남는 것(TransformPosition enum·DynamicParameter·자동 에셋 넣기·E15), 캔버스 Warning에 mutator 사유 |
| 24 | 2026-12-20 | ME1e 정정(5.8절 ME1e 세부 3 — 렌더 세션이 알린 policy material-todo 실패): TransformPosition 후속을 `TODO(ME1e-…)` 대신 산문 주석으로 둔다. 머티리얼 층 `TODO(` 표기는 19.4.1절 선행 `TODO(MPQ-<이름>)` 전용(머티리얼 19.2.1절)이고, 이 후속은 머티리얼 선행이 아니라 NodeGraph `NodePropertyWriter` enum 쓰기 몫이다 |
| 25 | 2026-12-23 | 편집기 등록 하나를 여러 타입이 나눠 쓴다(5.7절 세부 2 — 텍스처 편집기): `RegisterAssetEditor(Span<const TypeId>, …)`, 등록이 빠질 때 알림은 등록마다 한 번이고 타입 목록을 받는다 |
| 26 | 2026-12-23 | 6장 미리보기(AP5 — Strata 48.8절): 쿠킹한 에셋을 그대로 그림, 도형은 사용자 설정, 처음 도형은 `preview.mesh`, 그릴 수 없으면 까닭 글, 도형 콤보 |
| 27 | 2026-12-23 | 5.4절: 저장하지 않고 쓰는 쪽이 부르는 `AssetEditing::PrepareWrite`(앞검사와 hook — Strata 50장 개정 3) |
| 28 | 2026-12-23 | 7장 노드 속성(ME2 세부) — Inspector struct 값 대상 대신 대리 객체(MED19, Strata STD129와 같은 길), 기준값은 새 노드의 값, 에셋 참조 칸, 끄는 동안 반영, 하위 단계 ME2a–ME2d. MED6·4장 ME2 줄을 맞춤 |
| 29 | 2026-12-23 | ME2a 구현(7장 개정 2): `GraphNodeEditing`이 노드마다 문서 바이트와 다시 쓴 바이트를 따로 기억함, 거절 통지 `SetOnRejected`, MED26(설명을 쓰면 말풍선이 켜짐) |
| 30 | 2026-12-23 | ME2b 구현(7장 개정 3): 새 노드 기준값과 되돌리기, `InspectorTargets::defaults`, `AssetDetailsContent::retarget`, 그래프 선택을 Details가 따라감, self-check `MaterialNodeDetails` |
| 31 | 2026-12-23 | ME2c 구현(7장 개정 4): 에셋 참조 칸(형은 노드 정의의 역할이 정함, `expectedClass`는 `Edit`). ME2a·ME2b 리뷰 반영: 파라미터 이름처럼 노드마다 따로 정하는 필드는 되돌리기 화살표가 없음(`NodeIdentityFields`), 끌기 중 되돌리기는 `Busy`, 섞인 선택은 self-check로 확인 |
| 32 | 2026-12-23 | ME2d 구현(7장 개정 5 — ME2 끝): Details에서 값을 끄는 동안 노드가 따라 바뀌고 놓으면 undo 하나. ME2c 리뷰 반영: 곡선 atlas 행의 곡선과 Layer Stack 배열도 에셋을 고를 수 있음 |
| 33 | 2026-12-24 | 결과 노드 핀(8장): 사용자 지적으로, 결과 노드와 Make·Break Attributes 노드가 UE처럼 설정과 연결에 따라 필요한 핀만 보임. 쓰이지 않는 핀은 흐림 |
| 34 | 2026-12-24 | 4.1a절 추가: UE 머티리얼 에디터의 탭마다 들어가는 단계(사용자 확정 — 순서는 그대로, 탭은 모두 구현) |
| 35 | 2026-12-24 | MED2: 에셋 편집기 창의 첫 크기를 1000×600에서 작업 영역의 65%로 바로잡음(UE 주 배치의 창 크기) |
| 36 | 2026-12-24 | 핀 세부를 UE와 대조해 맞춤(8장 MEP5·MEP10·MEP11): 다른 노드의 입력 이름을 UE처럼 짧게, 이름 없는 핀은 빈칸, 색 핀의 값 상자는 색 칸 |
| 37 | 2026-12-24 | ME3 설계(9장 — ME3a–ME3c) |
| 38 | 2026-12-24 | ME3a1 리뷰 반영: 함수 호출 입력은 이름 뒤에 타입(MEP10), 모르는 속성의 핀은 키를 보임, DynamicParameter가 여럿일 때와 이름을 덜 적었을 때의 규칙(MEN6) |
| 39 | 2026-12-24 | ME3a2 세부(9장 MEN7·MEN7a): 고른 에셋을 새 노드에 넣기, 에셋을 바꿀 때 샘플러 종류와 함수 핀 맞추기 |
| 40 | 2026-12-24 | ME3b 세부(9장 MEN2a–MEN2c): 노드 메뉴와 Palette의 머티리얼 함수 항목, 함수의 색인 태그. New Comment를 끌어 놓을 때도 선택을 감싼다 |
| 41 | 2026-12-25 | ME3c 세부(9장 MEN4·MEN9): 노드 키의 명령 셋과 단축키 범주, 여기에 붙이기 |
| 42 | 2026-12-25 | ME4 세부(10장 MEF1–MEF7): Find Results 탭, Search 명령, 머티리얼 검색 글, 함수 안 찾기. 보기 북마크는 NodeGraph GD-V120 |
| 43 | 2026-12-25 | ME4 구현에 맞춤(10장 MEF3·MEF4): 노드의 이름과 찾기만 하는 글을 나눔, 읽지 못하는 속성과 함수, 함수 안에서 보는 것 |
| 44 | 2026-12-25 | ME5 설계(11장 MES1–MES12): 쿠킹과 같은 함수로 편집 중 그래프를 번역, Stats 탭과 진단, 통계 줄. Apply는 Live Update와 함께 ME6으로 옮김 |
| 45 | 2026-12-25 | ME5a 구현에 맞춤(11장 MES1·MES2·MES4·MES8): 대상 프로필은 셸이 줌, 의존 에셋의 변경은 패키지 상태로 앎, 프레임 확장으로 갱신, 옆줄에 접힌 Stats 탭은 저절로 열지 않음, 번역 시간은 `MaterialBench`로 잼 |
| 46 | 2026-12-25 | ME5b 셰이더 컴파일 오류(11.6절 MES13–MES17): 개발 셰이더 공급자가 묶음마다 실패를 올리고, 생성 원문의 줄로 노드를 찾음. ME5a 리뷰 반영(11.2절): 노드 속성도 견줌, 함수 인스턴스의 부모, 빠진 입력의 핀 이름, 진단하지 못했을 때의 빈 글 |
| 47 | 2026-12-25 | ME6 설계(12장 MED27–MED32): 편집은 미리보기 에셋에만 보이고 Apply·Save가 레벨에 보임(Strata STD318을 뒤집음), 닫기 물음, Live Update, 단계 ME6a–ME6e. 미리보기 관리자를 따로 두지 않음 |
| 48 | 2026-12-25 | ME6a 구현(12장 개정 2): Apply 단추, 닫기·저장 물음, Live Update의 Preview Material. No의 되돌리기는 답한 자리에서 하고 실행 취소로 되살림(MED30), Save All은 묻지 않음 |
| 49 | 2026-12-25 | ME6a 리뷰 반영(12장 개정 3): undo로 저장된 상태에 돌아온 미리보기의 참조 목록, 끊긴 import의 Apply는 실패로 알림, 되돌리기 실패 안내 |
| 50 | 2026-12-25 | ME6b 세부 설계(12장 개정 4): 셰이더 수, 슬롯 고르기, ShaderBall, 스킨 메시, 미리보기 에셋의 용도. 번역·원문 쓰기 시간(11.5절) |
| 51 | 2026-12-25 | ME6b2 세부(12장 개정 5): 스킨 메시 미리보기, 메시 끌어 놓기, 미리보기 사본에만 더하는 용도 |
| 52 | 2026-12-25 | ME6c 세부(12장 개정 6): Preview Scene Settings 탭과 프로필 메뉴(공용 부분은 Strata 48.10절) |
| 53 | 2026-12-25 | ME6d 세부(12장 개정 7): 노드 미리보기는 메모리에서 번역해 노드 안에 UI 머티리얼로 그림(MED32를 바꿈). 뷰포트로 노드 보기, 값 툴팁 |
| 54 | 2026-12-25 | ME6d2 구현(12장 개정 9): 노드 안 그림, Realtime Nodes·All Node Previews·Force Refresh Previews, 노드 메뉴의 실시간 표시 |
| 55 | 2026-12-25 | ME6d3 세부(12장 개정 10): 뷰포트로 노드 보기의 단추·메뉴·띠와 쿠킹, ME6d2 리뷰 반영 |
| 56 | 2026-12-25 | ME6d3 구현(12장 개정 11): 눈 버튼·노드 메뉴·Shift+Space로 고른 노드를 뷰포트로 봄 |
| 57 | 2026-12-25 | ME6d3 리뷰 반영(12장 개정 12): 보는 노드의 오류 표지, 볼 수 없는 노드의 알림 |
| 58 | 2026-12-25 | ME6d4 세부와 구현(12장 개정 13): 노드 그림 위의 값 툴팁 |
| 59 | 2026-12-25 | ME6d4 리뷰 반영(12장 개정 14): 셰이더가 바뀐 뒤의 값, 그리지 못한 값 |
| 60 | 2026-12-25 | ME6e 세부(12장 개정 15): UI 도메인 머티리얼의 2D 미리보기 |
| 61 | 2026-12-25 | ME7 세부(13장 개정 1): 하위 단계 ME7a–ME7d, 그래프 정리와 노드 명령 |
| 62 | 2026-12-25 | ME7a 구현(13장 개정 2): Hide Unrelated와 Clean Graph |
| 63 | 2026-12-25 | ME7b 구현(13장 개정 4): 노드 변환과 재경유, 핀 명령, 즐겨 찾는 노드, 노드 두 번 누르기 |
| 64 | 2026-12-25 | ME7b 리뷰 반영(13장 개정 5): 사라진 핀에 이은 연결 옮기기 |
| 65 | 2026-12-25 | ME7c 세부(13장 개정 6): 이름이 같은 파라미터 맞추기, Parameters·Nodes Overview 탭 |
| 66 | 2026-12-25 | ME7c 구현(13장 개정 7): 두 탭, 묶음 이름 후보, 겹친 파라미터의 제목색 |
| 67 | 2026-12-25 | ME7d 세부(13장 개정 8): 노드 제목, Named Reroutes 탭 |
| 68 | 2026-12-25 | ME7d1 노드 제목 구현(13장 개정 9) |
| 69 | 2026-12-26 | ME7d2 Named Reroutes 구현(13장 개정 10): 이름과 색, 붙여 넣기, 탭과 노드 메뉴 |
| 70 | 2026-12-26 | ME7d2 리뷰 반영과 ME7d3a Custom Primitive Data 탭 구현(13장 개정 11·12, MED83–MED86) |
| 71 | 2026-12-26 | ME7d3a 리뷰 반영(13장 개정 13) |
| 72 | 2026-12-26 | 14장 추가: ME8을 넷으로 나눔(ME8a Preview State, ME8b HLSL Code 탭, ME8c 셰이더 통계, ME8d Platform Stats 탭), MED87–MED93 |
| 73 | 2026-12-26 | 14.4절 세부: HLSL Code 탭(MED90)과 셰이더 오류의 줄(MED94), 14.3절 접은 노드의 핀과 연결선 색 |
| 74 | 2026-12-26 | 14.5절 세부: 셰이더 통계의 요청과 결과(MED91·MED92·MED95), ME8b 리뷰, ME8c 하위 단계, ME8e(형식마다의 코드) 추가 |
| 75 | 2026-12-26 | 14.5절: ME8c2·ME8c3 — 통계 요청의 표, 형식과 품질마다의 번역(MED95), 자원 수 세기(MED97) |
| 76 | 2026-12-26 | 14.6절: ME8d — Platform Stats 탭의 표(MED93), 대표 셰이더(MED98), 고르기와 저장(MED99), 다시 하는 때(MED100) |
| 77 | 2026-12-26 | 14.6a절: ME8e — HLSL Code 탭의 형식과 품질 콤보(MED96). ME8d 리뷰 반영: 막대의 자리, 번역 중의 편집, 셰이더 스레드에 넘기는 것의 수명 |
| 78 | 2026-12-26 | 15장 추가: ME9를 일곱으로 나눔(ME9a–ME9g), MED101–MED117. ME8e 리뷰 반영(14장 개정 6) |
| 79 | 2026-12-26 | 15장 개정 2: 설계 리뷰 반영(MED118, ME9d를 둘로 나눔), ME9a 파라미터 목록 구현 |
| 80 | 2026-12-26 | 15장 개정 3–5: ME9b1–ME9b3 — 인스턴스 창의 줄과 세부 패널, 창과 미리보기, 새로 만들기 |
| 81 | 2026-12-26 | 15장 개정 6: ME9b4 — 끄는 동안의 실시간 반영, 묶음의 복사와 붙여 넣기, Show Only Overridden Parameters |
| 82 | 2026-12-26 | 15장 개정 7: ME9b 리뷰 반영 |
| 83 | 2026-12-26 | 15장 개정 8: ME9c1 — Hierarchy 콤보, 인스턴스의 부모 태그 |
| 84 | 2026-12-26 | 15장 개정 9: ME9c2 — 인스턴스 창의 Platform Stats, 파생 인스턴스의 통계 |
| 85 | 2026-12-26 | 15장 개정 10: ME9c3 — 인스턴스 창의 셰이더 오류 띠, 텍스처 줄의 경고, 저장된 판의 알림 |
| 86 | 2026-12-26 | 15장 개정 11: ME9c 리뷰 반영 |
| 87 | 2026-12-26 | 15장 개정 12: ME9d1 — 함수만 저장해도 부르는 머티리얼이 맞게 쿠킹된다(참조 표를 쿠킹 때 다시 만든다) |
| 88 | 2026-12-26 | 15장 개정 13: ME9d1 — 함수를 보이는 임시 머티리얼, 원본과 타입이 다른 미리보기 사본 |
| 89 | 2026-12-26 | 15장 개정 14: 부르는 함수에 호출 노드의 핀 맞추기(MED110) 구현 |
| 90 | 2026-12-26 | 15장 개정 15: 핀 맞추기의 리뷰 반영, 다른 창이 붙든 에셋은 적용한 판을 읽음(MED118) 구현 |
| 91 | 2026-12-26 | 15장 개정 16: ME9d2 — 머티리얼 함수·레이어·레이어 혼합을 만들고 여는 창 구현. 5.7절: 한 편집기의 창 종류마다 배치를 따로 저장(`layoutVariant`) |
| 92 | 2026-12-26 | 15장 개정 17: ME9d2 리뷰 반영. 에셋을 그래프에 끌어 놓기를 ME9g에 더함 |
| 93 | 2026-12-26 | 15장 개정 18: 함수 인스턴스의 미리보기를 임시 머티리얼 인스턴스로 바꿈(MED120), ME9e1 구현 |
| 94 | 2026-12-26 | 15장 개정 19: 머티리얼 함수 인스턴스의 창 구현(ME9e2·ME9e3) |
| 95 | 2026-12-26 | 15장 개정 20: ME9e 리뷰 반영, Layer Parameters 탭의 세부 확정과 레이어 스택 읽기·고치기 구현(ME9f1) |
| 96 | 2026-12-26 | 15장 개정 21: 인스턴스에 레이어 스택 쓰기(ME9f2) |
| 97 | 2026-12-26 | 15장 개정 22: 인스턴스 창의 Layer Parameters 탭(ME9f3). 9장: 레이어와 혼합의 쓰임 태그 |
| 98 | 2026-12-26 | 15장 개정 23: 머티리얼 창의 Layer Parameters 탭(ME9f4). 9장 MEN5: 새 레이어 노드의 배경 레이어 |
| 99 | 2026-12-26 | 15장 개정 24: ME9f 리뷰 반영 — Layer Stack의 Save Child는 만들기만 함, 레이어 노드를 찾는 규칙을 하나로 합침 |
| 100 | 2026-12-26 | 15장 개정 25: Asset Browser의 에셋을 그래프에 끌어 놓기(ME9g) |
| 101 | 2026-12-26 | 15장 개정 26: 파라미터 묶음의 차례를 끌어서 바꾸기(MED115) |
| 102 | 2026-12-26 | 15장 개정 27: Apply와 저장이 파생 인스턴스의 오류도 물음(MED117) |
| 103 | 2026-12-26 | 15장 개정 28: Parameters 탭의 Save Child와 함수 안의 파라미터 목록 |
| 104 | 2026-12-26 | 15장 개정 29·30: Operator와 Convert의 노드 단추, Convert의 성분 잇기 |
| 105 | 2026-12-26 | 15장 개정 31: 부르는 함수 안의 Shading Model 노드도 셈 |
| 106 | 2026-12-26 | 15장 개정 32: Stats의 함수 안 오류에서 그 함수의 노드로 감 |
| 107 | 2026-12-26 | 15장 개정 33: Layer Stack의 입력을 쓸 수 있는 레이어와 혼합에 맞춤 |
| 108 | 2026-12-26 | 15장 개정 34: 숫자 기본값을 Apply 전에도 레벨에 보임(MED116) |
| 109 | 2026-12-26 | 15장 개정 35: ME9g 리뷰 반영 |
| 110 | 2026-12-28 | 15장 개정 36: 인스턴스 창의 Specular Profile 칸과 SplineMesh 사용 대상 |
| 111 | 2026-12-30 | 7장 개정 6: 머티리얼의 Usage를 사용 대상마다 체크 상자로(MED121) |
| 112 | 2026-12-30 | 7장 개정 7: 핀을 만드는 배열 원소의 id와 이름(MED122), 물리 재질 핀의 에셋 이름(MED123) |
| 113 | 2027-01-01 | 13장 개정 14·15: ME7d3b(custom primitive data의 셰이더 공급) 설계와 미리보기 그림의 자기 검사 |
| 114 | 2027-01-01 | 15장 개정 37: 인스턴스 창의 글꼴 줄과 알림(FS3) |
| 115 | 2027-01-01 | 12.5b절, 12.5c절: 노드 그림과 평면 그림이 파라미터 컬렉션을 기본값으로 그린다(MaterialSystem 9.10절 PCV2b1). 컬렉션이 없거나 배치가 바뀐 머티리얼만 까닭을 보인다 |
| 116 | 2027-01-03 | 16장: UE와의 남은 차이(ME10a–ME10d), 그래프 위의 이동 줄, 팔레트 위쪽의 여백 |
