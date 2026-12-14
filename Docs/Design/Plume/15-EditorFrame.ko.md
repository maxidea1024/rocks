# 15. 편집기 틀

## 15.1 목표

- UE 5.8 Niagara 편집기로 할 수 있는 일을 Plume 편집기에서 같은 흐름으로 할 수 있다. 기능을 줄이지 않는다(머티리얼 에디터와 같은 기준).
- 창·탭 배치·여는 자리는 UE 그대로다(메모리 "UI placement follows UE"). 그림은 평면 UI(그라데이션 없음), 아이콘은 `Engine/Content/Editor/Icons`의 SVG다.
- 화면 상태는 스냅샷으로 직접 확인한다(사람 확인 요청 없음).

## 15.2 모듈과 여는 함수

`Engine/Source/Editor/EditorPlume`. 모듈 시작에서 자산 종류 11개(4.1절·15.2절 표)에 여는 함수를 건다(MaterialEditor MED1과 같은 `AssetKindRegistry::SetOpener`). 자산마다 새 창 하나가 열린다.

| 자산 | 편집기 | UE |
|---|---|---|
| `PlumeSystem` | 시스템 편집기(Default 모드·규모 모드) | `FNiagaraSystemToolkit` |
| `PlumeEmitter` | 같은 시스템 편집기의 이미터 모드(이미터 하나를 담은 임시 시스템으로 미리보기) | 같음 |
| `PlumeScript` | 스크립트 편집기 | `FNiagaraScriptToolkit` |
| `PlumeParameterCollection`·`…Instance` | 컬렉션 편집기 | `FNiagaraParameterCollectionToolkit` |
| `PlumeParameterLibrary` | 라이브러리 편집기 | `FNiagaraParameterDefinitionsToolkit` |
| `PlumeRecording` | 기록 보기 | `FNiagaraSimCacheToolkit` |
| `AnalyticEmitterTemplate` | 템플릿 편집기 | `FNiagaraStatelessEmitterTemplateToolkit` |
| `PlumeScaleProfile`·`PlumeChannel`·`PlumeValidationRuleSet` | 일반 Details 창 + 전용 사용자화(채널 layout 표, 규칙 목록) | 자산 정의 + Details |

## 15.3 시스템 편집기 배치

UE `Standalone_Niagara_System_Layout_v30`(`NIE/Private/Toolkits/SystemToolkitModes/NiagaraSystemToolkitMode_Default.cpp:20–78`)과 같다.

```text
┌──────────────┬────────────────────────────────┬──────────────┐
│ Preview       │ System Overview  | (Document)  │ Selection    │
│ (미리보기)    │  | (Baker — 닫힘)              │ (선택 Details)│
│               │                                │ (닫힘: 선택   │
├──────────────┤                                │  이미터 그래프│
│ Parameters    ├────────────────────────────────┤  ·시스템      │
│ | User Params │ Timeline | Curves | Log |      │  스크립트·미리│
│ | Local       │ Script Stats                   │  보기 설정·  │
│   Modules     │                                │  생성 코드)   │
└──────────────┴────────────────────────────────┴──────────────┘
   0.33                  0.33                         0.33
```

- 왼쪽: 미리보기(위), 아래 탭 `Parameters`(앞)·`User Parameters`·`Local Modules`(UE Scratch Pad Scripts).
- 가운데: `System Overview`(앞)·`Document`(닫힘 — 인라인 모듈·이미터 그래프 문서 탭이 여기 열림)·`Baker`(닫힘), 아래 `Timeline`(앞, UE Sequencer)·`Curves`·`Log`(UE Message Log)·`Script Stats`.
- 오른쪽: `Selection`(UE Details — 스택 표시), 닫힌 탭 `Selected Emitter Graph`·`System Script`·`Preview Settings`·`Generated Code`.
- 창 메뉴 > 탭 목록에서 그 밖 탭을 연다: `Parameter Libraries`(UE System Parameter Definitions), `Versioning`, `Debug Spreadsheet`(속성 표), `User Parameters Hierarchy`, `Summary View Editor`, `Local Module Hierarchy Editor`(UE 탭 ID 목록 `NiagaraSystemToolkitModeBase.cpp:58–78` 전부).
- 레이아웃에 없는 탭을 열면 새 창 1000×600(메모리 규칙).
- 배치 버전 이름 `PlumeSystemLayout_v1`. 사용자가 바꾼 배치는 Strata 배치 저장(ST5a)에 남는다.

## 15.4 툴바

UE 시스템 편집기 툴바 순서를 따른다.

| 묶음 | 항목 | UE 명령 |
|---|---|---|
| 자산 | Save, Browse(Asset Browser에서 찾기) | 공통 |
| 컴파일 | Compile(드롭다운: Full Rebuild, 그래프 바뀌면 자동 컴파일) | `Compile` |
| 적용 | Apply(이미터 모드 — 원본 이미터에 적용), Apply Local Module Changes | `Apply`·`ApplyScratchPadChanges` |
| 미리보기 | Thumbnail(현재 미리보기를 자산 thumbnail로), Bounds(드롭다운: 경계 보이기, Set Fixed Bounds (System)·(Emitters)) | `SaveThumbnailImage`·`ToggleBounds*` |
| 성능 | Performance(드롭다운: 통계 켜기, Clear Stats, 편집 모드에서도 측정, GPU 측정, 평균·최대, 상대·절대) | `ToggleStatPerformance*` |
| 디버그 | Debug HUD, Plume Outliner, Attribute Table | `OpenDebugHUD`·`OpenDebugOutliner`·`OpenAttributeSpreadsheet` |
| 기타 | Baker, Versioning(이미터·모듈), 모드 전환(Default·Scalability), 스케일 프로필 표시 막대(UE `SNiagaraSystemEffectTypeBar`) | `EmitterVersioning`·모드 |

## 15.5 명령

UE `FNiagaraEditorCommands`(`NIE/Private/NiagaraEditorCommands.cpp`)의 명령을 모두 둔다. 명령 집합 이름 `Plume.Editor`, 부모는 `Strata.Generic`. 단축키는 UE와 같다.

- 편집: Apply, Apply Local Module Changes, Discard, Compile, Refresh(노드 갱신), Module Versioning, Emitter Versioning, Select Next Usage, Create Asset From Selection(선택 모듈들을 새 모듈 자산으로), Add Emitter…(Open Add Emitter Menu).
- 미리보기: Reset(시뮬레이션 처음부터), Grid, Origin Axis, Instruction Counts, Particle Counts, Emitter Execution Order, GPU Tick Information, Memory, Analytic(UE Lightweight) 정보, Background, Lock/Unlock To Changes, Orbit Mode, Motion(미리보기 효과를 원 궤도로 움직임 — 속도·반경), Auto-play, Reset on change, Resimulate when paused, Reset Dependent Systems.
- 성능: Performance, GPU Profiling, Profile In Edit Mode, Clear Stats, Display Average·Maximum, Display Relative·Absolute.
- 경계: Bounds, Set Fixed Bounds (Emitters)·(System).
- 스택: Collapse to Headers, Isolate·Enable·Disable selected emitters, Collapse disabled modules.
- **UE 미구현 명령(Plume 개선).** Select Next·Previous Emitter와 Show Low·Medium·High Level of Detail은 UE에서 `// todo` 주석 블록 안에 있어 등록되지 않는다(`NIE/Private/NiagaraEditorCommands.cpp:65–70`). Plume은 이 다섯을 실제 명령으로 둔다: 이미터 선택 이동은 개요 그래프·스택 순서를 따르고, LOD 미리보기는 미리보기 품질 수준을 Low·Medium·High로 바꾼다(규모 모드 미리보기 품질과 같은 값 — 18.8절).
- 탐색: Find(현재 보기에서), Zoom to Fit, Zoom to Fit All.
- 디버그: Debug HUD, Plume Outliner, Attribute Table.

단축키(UE 원문 `FInputChord` 그대로): Add Emitter `E`, Reset `Space`, Collapse to Headers `Ctrl+O`, Isolate selected emitters `S`, Disable selected emitters `D`, Enable selected emitters `Shift+D`, Collapse disabled modules `Ctrl+M`, Find `Ctrl+F`, Zoom to Fit `F`, Zoom to Fit All `A`.

**UE 미구현 명령의 단축키(PUD36).** UE 주석 블록의 원래 계획은 Select Next Emitter `Shift+D`(Enable selected emitters와 겹침), Select Previous Emitter `Shift+A`, LOD `Ctrl+1`–`Ctrl+3`이었다. Plume은 겹침을 피해 Select Next Emitter `Shift+S`, Select Previous Emitter `Shift+A`, LOD 미리보기 `Ctrl+1`·`Ctrl+2`·`Ctrl+3`으로 둔다. 명령 집합 등록 때 같은 문맥 안 단축키 중복을 검사해 등록 오류로 만든다(22.5절 음성 시험).

## 15.6 미리보기

- 미리보기 장면은 편집기 전용 World 하나와 `EffectComponent` 하나다. 그리기는 Renderer RS14 viewport 대상(편집기 viewport) 위에서 한다.
- 미리보기 설정 탭(UE Preview Settings): 배경 장면(바닥·하늘·안개·조명 프리셋 — UE `NiagaraPreviewContent` 장면 대응), 미리보기 메시·카메라, User 매개변수 미리보기 값, 미리보기 LOD 거리, 품질 수준.
- 재생 제어: 재생·멈춤·한 프레임 앞·reset·속도(0.01–2배)·loop 범위. 타임라인 탭(18.3절)과 같은 상태를 공유한다.
- 겹쳐 그리기: 격자·원점 축·경계 상자·입자 수·명령 수·이미터 실행 순서·GPU tick 정보·메모리·해석 이미터 정보(15.5절 토글).
- 카메라: 궤도 회전·이동·확대(Strata EditorViewport 규칙), 초점 맞추기(F), 미리보기 효과 원 궤도 이동(Motion).

## 15.7 저장·더티·컴파일

- 저장은 자산 저장(Strata 셸 Save). 저장 전 컴파일이 끝나지 않았으면 끝날 때까지 진행 창을 보이고 기다린다(UE도 저장 시 컴파일 대기).
- 이미터 모드의 Apply는 시스템 안 복사본 변경을 원본 이미터 자산에 적용하고, 그 이미터를 부모로 쓰는 다른 자산에 병합을 제안한다(16.8절).
- 편집은 모두 Transaction이다(Strata EditorBackend). 스택·그래프·Details·타임라인 편집이 한 undo 이력을 공유한다.

## 15.8 자산 만들기

- Asset Browser "새로 만들기" > Plume 묶음: Plume System, Plume Emitter, Plume Module Script, Plume Function Script, Plume Dynamic Input Script, Plume Parameter Collection(+Instance), Plume Parameter Library, Plume Scale Profile, Plume Channel, Plume Validation Rule Set, Analytic Emitter Template.
- 시스템·이미터 새로 만들기는 마법사(18.10절)를 연다.
