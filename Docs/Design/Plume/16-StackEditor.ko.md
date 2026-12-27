# 16. 스택 편집기

스택은 Plume 편집의 중심 화면이다. 선택(Selection) 탭과 개요 그래프의 이미터 노드 안에서 같은 모델을 다른 모양으로 보인다.

## 16.1 모델 층

UE는 `UNiagaraStackEntry` 객체 나무(ViewModel 43종 — `NIE/Public/ViewModels/Stack/`)로 스택을 만든다. Plume은 같은 나무를 **비객체 모델**로 둔다(GraphView의 GraphViewModel과 같은 방식 — 객체·GC 없이 갱신이 싸다).

| Plume 항목 | UE | 내용 |
|---|---|---|
| `StackRoot` | `UNiagaraStackRoot` | 선택된 시스템 또는 이미터 하나의 스택 |
| `StackGroup` | `UNiagaraStackItemGroup` 계열 | 단계 묶음(16.2절) |
| `StackModuleItem` | `UNiagaraStackModuleItem` | 모듈 하나(Call 노드) |
| `StackInput` | `UNiagaraStackFunctionInput` | 모듈 입력 하나(값·연결·동적 입력·포트) |
| `StackInputCategory` | `UNiagaraStackInputCategory` | 입력 분류 |
| `StackOutputs` | `UNiagaraStackModuleItemOutputCollection` | 모듈 출력 목록(읽기 전용) |
| `StackLinkedInputs` | `UNiagaraStackModuleItemLinkedInputCollection` | 이 모듈이 읽는 다른 매개변수 |
| `StackRendererItem` | `UNiagaraStackRendererItem` | 렌더러 하나 |
| `StackObject` | `UNiagaraStackObject` | 리플렉션 객체를 Details식 속성 행으로(이미터 속성·렌더러·시뮬레이션 단계 설정·포트 설정) |
| `StackPropertyRow` | `UNiagaraStackPropertyRow` | 속성 한 줄 |
| `StackIssue` | `UNiagaraStackErrorItem` | 문제·고침 |
| `StackNote` | `UNiagaraStackNote` | 사용자 메모 |
| `StackComment` | `UNiagaraStackCommentCollection` | 그래프 주석 |
| `StackFooter` | `UNiagaraStackItemFooter` | 고급 입력 펼치기 |
| `StackSummary` | `UNiagaraStackSummaryViewInputCollection` | 요약 보기 입력 |

모델은 그래프 문서·자산 리플렉션 필드의 **보기**다. 그래프 변경 통지(NodeGraph 통지)와 자산 변경 알림(ChangeNotification)을 받아 필요한 부분만 다시 만든다.

## 16.2 묶음

**시스템 스택**: System Properties(시스템 자산 필드), User Parameters, System Spawn, System Update.

**이미터 스택**: Emitter Properties(이미터 필드 — 시뮬레이션 대상·로컬 공간·결정성·경계 등), Emitter Summary(요약 보기), Emitter Spawn, Emitter Update, Particle Spawn, Particle Update, Event Handlers(처리기마다 묶음 + 처리기 설정), Simulation Stages(단계마다 묶음 + 단계 설정), Render(렌더러 목록).

**해석 이미터 스택**: 생성 목록, 모듈 목록(템플릿 순서 고정, 켜기·끄기만), Render(UE `UNiagaraStackStatelessEmitter*Group`).

묶음 머리는 색 띠로 단계를 구분한다. UE 값(`NIW/Private/NiagaraEditorWidgetsStyle.cpp:103–113`)을 Rocks 테마 토큰으로 옮긴다(평면 색, 그라데이션 없음).

| 단계 | 강조 색(띠) | 아이콘 색 |
|---|---|---|
| 시스템 | 파랑 (67,105,124) | (1,202,252) |
| 이미터 | 주황 (126,87,67) | (241,99,6) |
| 해석 이미터 | 이미터와 같음 | (255,41,2) |
| 입자 | 초록 (87,107,61) | (131,218,9) |
| 렌더 | 빨강 (134,80,80) | (230,102,102) |
| 버전 갱신 표지 | — | (255,181,0) |

## 16.3 모듈 항목

- 머리: 사용 여부 체크, 이름(바꾸기 가능 — 표시 이름만), 버전 표지(최신 아님 → 갱신 버튼), 문제 수, 디버그 그리기 토글, 메뉴(삭제·복사·붙여넣기·위·아래·모듈 열기·버전 바꾸기·인라인 모듈로 복사·노트 추가·디버그·Isolate 아님).
- 몸체: 입력 목록(분류별), 고급 입력은 꼬리에서 펼침.
- drag로 순서 바꾸기·다른 단계로 옮기기(허용 단계만 — 모듈 `requiredUsage`). Ctrl drag 복사.
- 의존 검사: `moduleDependencies`가 안 맞으면 문제 항목 + 고침(필요 모듈 추가·옮기기).
- 모듈 추가 메뉴: 라이브러리·인라인 모듈·매개변수 설정(Assignment)·새 인라인 모듈. 검색은 GraphView 메뉴 점수(NG5e 규칙)를 쓰고, 분류 나무·최근·즐겨찾기(UE `NiagaraRecentAndFavoritesManager`)·라이브러리만 토글.

## 16.4 입력

입력 한 줄의 값 종류(UE `EValueMode`):

| 종류 | 화면 | 그래프 표현 |
|---|---|---|
| 지역 값 | 타입별 편집기(숫자·벡터·색·enum·bool·위치) | 즉시 상수 |
| 연결(linked) | 매개변수 이름 칩 | override MapSet에 Get 연결 |
| 동적 입력 | 동적 입력 이름 + 그 입력들을 펼친 하위 줄(재귀) | Call 노드 |
| 포트 | 포트 종류 + 포트 설정(StackObject) | 포트 객체 |
| 식 | 한 줄 Plume 코드 | CustomCode 노드(식 모드) |
| 기본 | 회색 기본값 표시, "기본으로" 버튼 | override 없음 |
| static | 값 편집기 + static 표지 아이콘 | 컴파일 입력(6.5절) |

- 값 종류 바꾸기 메뉴: 연결 가능한 매개변수 목록(이름공간별·타입 맞는 것), 동적 입력 목록(라이브러리·인라인), 식, 새 매개변수 만들기, 초기화.
- **인라인 동적 입력 서식**: 동적 입력의 `inlineFormat`이 있으면 하위 줄 대신 한 줄 식으로 보인다(예: `Random Range (0, 10)`).
- 입력 조건(UE `EditCondition`·`VisibleCondition`): 다른 입력 값으로 보임·편집 가능을 정한다.
- 즉시 상수 편집은 재컴파일 없이 미리보기에 바로 반영(5.4절). static 편집은 재컴파일 진행 표시.
- 매개변수 끌어 놓기: 매개변수 패널에서 입력으로 끌면 연결.
- 커브 입력(커브 포트)은 줄 안에 작은 커브 그림 + 커브 탭에서 편집(18.4절).

## 16.5 렌더러 항목

렌더러마다 StackObject로 설정 전부, binding 줄은 속성 고르기 메뉴(이름공간·타입 거르기), 머티리얼 칸(사용 대상 경고 — 10.8절), 렌더러 미리보기 그림(UE `SNiagaraEmitterRendererThumbnails`). 렌더러 추가 메뉴(7종)·순서·복사.

## 16.6 문제와 고침

- 문제 원천: 컴파일 메시지(6.9절), 포트 `CollectIssues`, 검증 규칙(18.9절), 스택 자체 검사(의존·버전·사용 대상).
- 문제 항목은 원인 항목 바로 아래에 보이고, 묶음·이미터 노드 머리에 수가 뜬다. 고침 버튼은 Transaction 하나다.
- 사용자가 경고를 닫으면 `messages`에 기억(4.2절) — 같은 경고는 다시 안 뜬다(오류는 닫을 수 없다).

## 16.7 요약 보기(Summary View)

이미터 스택의 긴 입력 목록 대신, 작성자가 고른 입력만 분류·순서대로 모은 화면(UE Emitter Summary View·`SummaryViewHierarchyEditor`). 요약 보기 편집기 탭에서 입력·분류·섹션을 끌어 정한다. 템플릿 이미터를 쓰는 사람에게 중요한 값만 보여 주는 용도다.

## 16.8 상속(부모 이미터)

- 시스템에 넣은 이미터 복사본은 부모(원본 이미터 + 버전)를 기억한다.
- 부모에서 온 모듈·입력은 표지(상속 아이콘)로 구분한다. 자식이 바꾼 값은 "부모 값으로 되돌리기"가 있다. 부모 모듈은 삭제 대신 끄기만(UE와 같다).
- **병합**: 부모가 바뀌면 자식 = 새 부모 + (자식이 옛 부모에서 바꾼 차이). 차이는 모듈 추가·삭제·순서·입력 값·렌더러·이미터 속성 단위로 계산한다(UE `NiagaraScriptMergeManager` — 3,936줄의 규칙을 PU21에서 항목별로 옮김). 충돌(같은 입력을 양쪽이 바꿈)은 자식 값 우선 + 메시지.
- 상속 끊기(부모 제거)·부모 바꾸기(re-parent)를 제공한다.
- 병합 결과의 렌더러 참조(렌더러 정보 포트 기본값)는 병합한 자식 판의 렌더러로 다시 잇는다(개정 164 — 9.14.6절 규칙, PU21 시험).

## 16.9 버전

- 모듈·함수·동적 입력·이미터 자산은 버전 목록을 가진다(4.4·4.5절). 버전 패널(UE `SNiagaraVersionWidget`): 버전 추가(주·부 번호), 변경 메모, 노출 버전 정하기, 폐기 표지.
- 사용처는 고정 버전을 참조한다. 새 버전이 노출되면 스택에 "갱신 가능" 표지, 갱신 시 **변환 hook**(`conversionUtility`·`upgradeHook`)이 입력 값을 옮긴다. 변환 hook은 C++ 등록 함수다(UE는 Python 스크립트·Blueprint 유틸 클래스 — Rocks에 없음, PUD31). 단순 입력 이름 바꿈·기본값 변경은 hook 없이 버전 데이터의 "입력 이름 대응표"로 자동 처리한다(개선).
- 새 이미터 판 만들기(옛 판 복제)는 판 안 렌더러를 가리키는 참조를 새 판 렌더러로 다시 잇는다. 새 판에서 만드는 렌더러의 Outer는 그 판이다(개정 164 — 9.14.6절, PU16 시험).

## 16.10 인라인 모듈(UE Scratch Pad)

- 시스템·이미터 자산 안에 사는 모듈·동적 입력 스크립트. `Local Modules` 탭에 목록, 문서 탭에 그래프 편집기(17장과 같은 화면)가 열린다.
- 편집은 Apply 전까지 사본에서 하고, Apply하면 사용처가 재컴파일된다(UE Apply Scratch).
- "자산으로 내보내기"로 독립 `PlumeScript`를 만들고 사용처를 바꾼다. 반대로 라이브러리 모듈을 인라인으로 복사할 수 있다.
- 계층 편집기(UE Scratch Pad Hierarchy Editor): 인라인 모듈 입력의 분류·순서.

## 16.11 복사·붙여넣기

모듈·입력 값·렌더러·이미터 속성·이벤트 처리기·시뮬레이션 단계를 클립보드 텍스트(NodeGraph 텍스트 형식 + 스택 머리)로 복사한다. 다른 이미터·다른 시스템에 붙일 때 매개변수 이름을 대상에 맞춰 다시 묶고, 맞출 수 없는 것은 목록으로 알린다(UE `NiagaraStackClipboardUtilities`). 모듈과 렌더러를 함께 붙이면 붙인 모듈의 렌더러 정보 포트 참조를 붙인 렌더러로 다시 잇고, 붙이지 않은 원본 렌더러를 가리키는 참조는 목록으로 알린다(조용히 원본을 가리키게 두지 않는다 — 쿠킹이 `PlumePortRendererOutsideSystem`으로 막는다, 개정 164 — 9.14.6절).

## 16.12 검색과 탐색

- 스택 검색(Ctrl+F): 모듈 이름·입력 이름·값·매개변수 이름. 결과를 차례로 이동(UE 검색 결과 강조).
- 매개변수 사용처 찾기: 매개변수 패널에서 고르면 그 매개변수를 읽고 쓰는 스택 항목을 강조.
- 접기: Collapse to Headers, 비활성 모듈 접기.

## 16.13 편집 API(UE SystemAdapter)

UE `NIE/Public/SystemAdapter/`(`FSystemAdapter`·`FEmitterAdapter`·`FStackScriptAdapter`·`FStackFunctionAdapter`·`FStackFunctionInputAdapter`·`FUserParameterAdapter`·`RangeQuery`)는 화면 없이 시스템·스택을 읽고 고치는 코드 API다. Plume은 같은 층을 `EditorPlume`의 공개 API `PlumeSystemEdit`로 둔다.

- 대상: 시스템 → User 매개변수(값 읽기·쓰기), 이미터 slot(추가·삭제·켜기·이름), 스택 스크립트(단계별 모듈 목록), 모듈(추가·삭제·순서·켜기·버전), 모듈 입력(값 종류 — 지역 값·연결·동적 입력·표현식 — 읽기·쓰기), 렌더러.
- 모든 쓰기는 스택 모델과 같은 `GraphMutator` 명령으로 간다. 그래서 undo 하나·변경 통지·컴파일 요청이 화면 편집과 같다(16.1절).
- 범위 질의(UE `RangeQuery`): "이 시스템들에서 이 모듈을 쓰는 입력 전부" 같은 일괄 질의.
- 쓰는 곳: 변환 hook(16.9절), commandlet(18.11절), 시험, 그리고 뒤에 Sparks 도구 스크립트 바인딩(PUD31 — 이 API를 SparksBinding으로 노출하면 UE Python 변환 스크립트와 같은 일을 Sparks로 할 수 있다).
