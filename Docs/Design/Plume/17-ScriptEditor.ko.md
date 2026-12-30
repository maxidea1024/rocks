# 17. 스크립트 편집기

모듈·함수·동적 입력 스크립트를 그래프로 편집한다. 노드 그래프 화면은 GraphView(NodeGraph NG5–NG7)를 그대로 쓰고, 이 장은 Plume 도메인 부분만 정한다. 같은 화면이 시스템 편집기 문서 탭(인라인 모듈·이미터 그래프·시스템 스크립트)에도 쓰인다.

## 17.1 배치

UE `Standalone_Niagara_Layout_v13`(`NIE/Private/Toolkits/NiagaraScriptToolkit.cpp:259–312`)과 같다.

```text
┌───────────────┬──────────────────────────────┬──────────────┐
│ Script Details │ Node Graph                    │ Selected     │
│ (0.5)          │ (0.7)                         │ Details      │
├───────────────┤                               │              │
│ Parameters |   │                               │              │
│ Input Preview  ├──────────────────────────────┤              │
│ (0.4)          │ Log (0.2)                     │              │
├───────────────┤                               │              │
│ Stats (0.1)    │                               │              │
└───────────────┴──────────────────────────────┴──────────────┘
     0.15                   0.8 중 그래프 열                0.15
```

- Script Details: 스크립트 자산 필드(역할·설명·분류·키워드·라이브러리 공개·의존·폐기·변환·서식).
- Parameters: 매개변수 패널(18.2절, 스크립트 모드 — 입력·출력·지역·사용 속성).
- Input Preview(UE `SNiagaraScriptInputPreviewPanel`): 이 모듈이 스택에서 어떻게 보일지 미리보기(입력 분류·순서·조건). 여기서 분류·순서를 바꾸면 스크립트 메타데이터에 저장.
- Stats: 명령 수·register 수·CPU/GPU별(컴파일 결과 통계).
- Log: 컴파일 메시지(노드로 이동).
- Selected Details: 선택 노드·핀·매개변수 속성(입력 메타데이터 — 표시 이름·설명·분류·기본값·범위·편집 조건·고급·인라인 편집기 종류).

## 17.2 툴바

Save, Browse, Apply(인라인 모듈일 때), Compile, Refresh(참조 스크립트 바뀐 노드 다시 만들기), Versioning, 미리보기 대상(CPU·GPU 생성 코드 보기), Find.

## 17.3 그래프 화면

- 노드 그림은 GraphView 기본 모양(평면, MaterialEditor 3장과 같은 정돈 기준). Plume 노드 종류별 모양:
  - MapGet·MapSet: 핀 이름 = 매개변수 이름(이름공간 색 칩), 핀 추가 `+` 버튼(UE `SNiagaraGraphPinAdd`), 핀 이름 인라인 바꾸기.
  - Call: 제목 = 스크립트 이름, 부제 = 역할·버전, 버전 낡음 표지.
  - Op: 짧은 이름(예: `+`) 큰 글자 압축 노드(UE `CompactName`).
  - CustomCode: 코드 편집기 내장(HLSL 계열 문법 강조 — UE `NiagaraHLSLSyntaxHighlighter`), 입력·출력 핀 추가.
  - StaticSwitch: 선택 값별 입력 핀, static 표지.
  - Convert: 성분 핀 펼치기·접기, 성분끼리 연결(UE `SNiagaraGraphNodeConvert` — swizzle 연결선).
  - Input: 매개변수 칩, 노출 여부, 기본값.
- 노드 메뉴(빈 곳 오른쪽 클릭·핀 끌어 놓기): GraphActionMenu(NG5e). 항목 원천: 내장 연산 표, 라이브러리 함수·모듈·동적 입력, 포트 함수(포트 타입별), 매개변수 맵 노드, 이름공간 매개변수 읽기·쓰기, 이벤트 노드, 주석. 핀 타입으로 거르기.
- 핀 기본값 편집기: GraphView 핀 값 hook(NG5e2) — float·int·bool·enum·vec2/3/4·color·quat·matrix(펼침)·위치.
- 연결 규칙: 타입 변환은 자동 Convert 노드 삽입(UE와 같다 — 예: vec3 → color). 일반 수치 핀은 연결 타입으로 정해지고, 정해진 결과가 노드 제목 아래에 표시된다.

## 17.4 매개변수 다루기

- 매개변수 패널에서 그래프로 끌면 Get 노드(Ctrl 끌기는 Set — UE와 같다).
- 매개변수 이름 바꾸기는 그래프의 모든 Get·Set 핀과 사용 스택(이 스크립트를 쓰는 자산은 다음 열 때 갱신 메시지)에 반영한다.
- 이름공간 수식자 메뉴(Initial·Previous·사용자 수식자), 이름공간 바꾸기(쓰기 권한 검사).
- 매개변수 라이브러리 구독 매개변수는 라이브러리 아이콘과 잠금(이름·타입은 라이브러리에서만).

## 17.5 디버그

- 노드별 디버그 상태(UE `ENiagaraFunctionDebugState`): 함수 호출을 디버그 모드로 켜면 그 호출의 입력·출력 값을 기록한다(편집기 미리보기에서만, `disableDebugSwitches` 쿠킹 옵션으로 제거).
- 선택 노드의 값 미리보기: 미리보기 시스템의 고른 입자 하나에 대해 핀 값을 노드 옆에 표시(PlumeVm 명령 추적 — 7.7절. UE에 없음, 개선 PUD24).

## 17.6 생성 코드 보기

`Generated Code` 탭(UE `SNiagaraGeneratedCodeView`): 단계 스크립트마다 IR 글·VM 역어셈·HLSL을 고르고 검색한다. 그래프 노드를 고르면 해당 코드 줄을 강조(IR에 노드 출처를 남김 — 개선).

## 17.7 시험 연결

그래프 편집 명령은 NodeGraph 명령 위 도메인 명령(`PlumeGraphCommands`)이고, 모두 headless로 시험한다(EditorTests `PlumeScriptEditor_*`). 화면은 스냅샷 자가 검사(그래프 갤러리처럼 시험 시스템 하나를 열어 캡처).
