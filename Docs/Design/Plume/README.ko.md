# Plume — VFX 시스템 설계

기준일: 2027-01-03 · 개정 243 · 상태: **PU11c1 채널 포트 CPU 설계(개정 243 — 12.15절·24.215절: 가변 핀 틀, 채널 변수는 실행 때 결합, 포트 생성은 이미터의 따로 된 목록, Append·Consume·생성은 행 차례, warmup에는 쓰기·생성 없음, PUD586–PUD599)** · 이전: **PU11b1 효과 채널 핵심 설계(개정 242 — 12.14절·24.214절: World 단계 시작·끝 훅으로 UE 그룹 맨 앞 소비, 쓴 차례 보존, 쓴 단계 표지로 늦은 쓰기, writer는 소비 뒤 낡음, 상주 lease, PUD567–PUD585)** · 이전: **PU11a3 머티리얼 컬렉션 연결 설계(개정 241 — 12.13절·24.213절: 연결 표는 레이아웃에, World 값만 따라감, 만든 값은 한 번, 연결 이름 Set은 Unsupported, PUD561–PUD566)** · 이전: **불 장면 불꽃·연기 값 고침(개정 240 — 10.22절 PUD560)** · 이전: **불 장면 불꽃 flipbook(개정 239 — 24.212절·10.22.4절 PUD559)** · 이전: **불 장면 불꽃 값 고침(개정 238 — 24.211절·10.22절 PUD558)** · 이전: **PU11a2 첫 시험 고침(개정 237 — 24.210절)** · 이전: **PU11a2 EnginePlume 구현(개정 236 — 24.209절: World 컬렉션 값·컴포넌트 override·Sparks·자산 새 판, 구현 리뷰 반영)** · 이전: **PU11a2 컬렉션 런타임 설계(개정 234 — 24.207절·12.12절: 값 저장소·World 값 subsystem(전용 서버 포함)·해석 순서·시스템 override 필드·컴포넌트 override(solo 없음)·묶을 때 값·반영 시점·자산 새 판·Sparks·시스템 단계 `NPC.`·half 인스턴스 매개변수·형식 16·tile 옮기기 이전 값 고침, PUD534–PUD548)** · 이전: **PU11a1 컬렉션 컴파일 설계(개정 233 — 24.206절·12.11절: 찾기 interface·결합 규칙 3a·코드 노드·보간·포트 근원 `Collection`·형식 15·컴파일 키·쿠킹 미리 열기와 색인 유도 Hard 의존(AssetSystem 개정 85)·slot 사본 Build 의존 고침, PUD525–PUD533)**

Plume은 Rocks의 VFX(입자 효과) 시스템이다. UE 5.8 Niagara에 대응한다(사용자 결정 2026-12-14: "언리얼의 나이아가라 시스템을 도입해야함. 이름은 Plume임"). 범위는 런타임만이 아니라 Rocks Strata 안의 편집기까지 완성하는 것이다. 이 문서는 UE 5.8.4 원본 조사(2장)를 바탕으로 Plume의 데이터 모델·실행 모델·렌더·게임 연결·편집기·단계를 정한다.

| 항목 | 내용 |
|---|---|
| 기준 문서 | [전체 계획](../EngineImplementationPlan.ko.md) 21절 · [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) CD16·CR38·CM21 · [노드 그래프](../NodeGraph/README.ko.md) · [머티리얼 시스템](../MaterialSystem/README.ko.md) · [렌더러](../Renderer/README.ko.md) · [Rocks Strata](../RocksStrata/README.ko.md) · [머티리얼 에디터](../MaterialEditor/README.ko.md) · [엔진 셰이더](../EngineShaders/README.ko.md) SLQ3 |
| UE 기준 | 로컬 클론 `C:\github\UnrealEngine` 5.8.4 `release`(commit `f45729c0b6f0`) |
| 코드 기준 | `origin/feature/engine-runtime` `48ef381d7`(2026-12-14) |
| 이름 | 시스템 이름 **Plume**. 모듈·타입 접두 `Plume`. 효과 컴포넌트는 CD16의 `EffectComponent` 그대로. UE 이름은 3장 대응 테이블과 근거 열에만 적는다 |
| 식별자 | 단계 PU0–PU24(20장), 결정 PUD1–PUD600(21장과 각 절), 다른 문서 개정 요청 PUR1–PUR22(23장), 열린 항목 PUO1–PUO63(23장) |

## UE 경로 약어

| 약어 | 경로 |
|---|---|
| `NI/` | `Engine/Plugins/FX/Niagara/Source/Niagara/` |
| `NIC/` | `Engine/Plugins/FX/Niagara/Source/NiagaraCore/` |
| `NIS/` | `Engine/Plugins/FX/Niagara/Source/NiagaraShader/` |
| `NIV/` | `Engine/Plugins/FX/Niagara/Source/NiagaraVertexFactories/` |
| `NIE/` | `Engine/Plugins/FX/Niagara/Source/NiagaraEditor/` |
| `NIW/` | `Engine/Plugins/FX/Niagara/Source/NiagaraEditorWidgets/` |
| `NISH/` | `Engine/Plugins/FX/Niagara/Shaders/` |
| `NICT/` | `Engine/Plugins/FX/Niagara/Content/` |
| `VVM/` | `Engine/Source/Runtime/VectorVM/` |
| `RE/` | `Engine/Source/Runtime/Engine/` |

## 요약

1. **구조는 Niagara 그대로.** 효과 자산 `PlumeSystem`이 이미터 여럿을 담고, 이미터는 단계별 스크립트 묶음(이미터 생성·갱신, 입자 생성·갱신, 이벤트, 시뮬레이션 단계)과 렌더러 목록을 가진다. 스크립트는 모듈(그래프 자산)을 순서대로 쌓은 **스택**이고, 모듈은 이름공간이 있는 매개변수 맵(`Particles.`·`Emitter.`·`System.`·`User.`·`Engine.`)을 읽고 쓴다(4·5장).
2. **두 실행기.** CPU 이미터는 자체 SIMD 벡터 VM `PlumeVm`으로, GPU 이미터는 compute 셰이더로 돈다. 시스템·이미터 스크립트는 같은 시스템의 모든 인스턴스를 한 번에 묶어 VM으로 돌린다(UE와 같다, 8장).
3. **컴파일 경로는 UE와 다르다.** UE는 그래프 → HLSL → 셰이더 컴파일러(VectorVM 백엔드) → 바이트코드다. Plume은 그래프 → typed IR → (VM 바이트코드 | HLSL) 두 백엔드로 바로 간다. 전체 계획 21절 "typed module IR에서 CPU bytecode·GPU shader를 생성"을 따른 것이고, HLSL을 다시 파싱하지 않아 컴파일이 빠르다(6·7장, PUD5).
4. **렌더러 8종.** sprite·ribbon·mesh·light·component·decal·volume·geometry cache(마지막은 자산이 생긴 뒤 — PUO9). 머티리얼의 입자 공급 기능과 렌더러의 반투명·정렬·간접 draw를 그대로 쓴다(10장).
5. **외부 데이터는 데이터 포트.** UE Data Interface 대응 `PlumeDataPort`가 커브·메시·텍스처·충돌·격자·배열·렌더 타깃 등을 CPU 함수와 GPU 함수 두 형태로 노출한다. UE 5.8 목록 약 80종을 우선순위로 나눠 모두 들인다(9장).
6. **규모 조절.** 품질 수준·플랫폼 필터·스케일 프로필(UE Effect Type)·중요도·거리/가시성 컬링·전역 예산·풀링·cull proxy(11장).
7. **게임 연결.** `EffectComponent`(CD16), Sparks 노출, 효과 채널(UE Data Channel), 매개변수 컬렉션, 프리팹·네트워크 규칙(12장). 기록(UE Sim Cache)·굽기(Baker)(13장), 해석 이미터(UE Stateless/Lightweight Emitter)(14장).
8. **편집기 완성.** UE 시스템 편집기 배치 v30을 그대로 따르는 `EditorPlume`: 미리보기, 개요 그래프, 스택 편집기, 매개변수 패널, 타임라인, 커브, 메시지, 스크립트 통계, 모듈 그래프 편집기(GraphView 위), 인라인 모듈(UE Scratch Pad), 버전·상속, 디버거·속성 테이블·성능, 굽기·기록 보기, 규모 모드, 검증 규칙, 새 효과 마법사(15–18장). 축소하지 않는다.
9. **기본 모듈 라이브러리.** 로컬 클론에는 Niagara 콘텐츠 자산이 일부만 있다(`.uasset` 154개). GitDependencies 목록에는 1,157개 경로가 있어 전수 목록을 25장에 두었다. Plume 라이브러리는 이 목록 전부를 범위로 하고, 이름·입력·기본값은 UE와 같게 Rocks가 직접 만든다. 식 근거는 Stateless 모듈 C++ 구현(27종)과 콘텐츠를 받은 뒤 UE 편집기 기록이다(19장, PUO1).

## 장 목록

| 장 | 내용 |
|---|---|
| [01-Scope](01-Scope.ko.md) | 목적·범위·범위 밖·연결 문서 |
| [02-UnrealSurvey](02-UnrealSurvey.ko.md) | UE 5.8 Niagara 조사: 모듈 규모, 구성 요소, 로컬 클론 한계 |
| [03-TermsAndModules](03-TermsAndModules.ko.md) | 용어 대응 테이블, 모듈 배치·의존 |
| [04-AssetModel](04-AssetModel.ko.md) | 자산 종류·필드·쿠킹 형식 |
| [05-ParametersAndData](05-ParametersAndData.ko.md) | 타입·이름공간·매개변수 저장소·데이터셋 |
| [06-ScriptGraphAndCompile](06-ScriptGraphAndCompile.ko.md) | 스크립트 그래프 schema, 스택 합성, IR, 백엔드, 컴파일 캐시 |
| [07-PlumeVm](07-PlumeVm.ko.md) | 벡터 VM 설계 |
| [08-Simulation](08-Simulation.ko.md) | 실행 모델: 틱, 묶음, 수명, 생성, 이벤트, 시뮬레이션 단계, GPU |
| [09-DataPorts](09-DataPorts.ko.md) | 데이터 포트 틀과 목록 |
| [10-Renderers](10-Renderers.ko.md) | 렌더러 8종, 정렬, 머티리얼 계약 |
| [11-Scalability](11-Scalability.ko.md) | 품질·플랫폼·스케일 프로필·컬링·예산·풀링 |
| [12-GameplayIntegration](12-GameplayIntegration.ko.md) | `EffectComponent`, Sparks, 효과 채널, 컬렉션, 네트워크 |
| [13-RecordingAndBaking](13-RecordingAndBaking.ko.md) | 기록(Sim Cache)과 굽기(Baker) |
| [14-AnalyticEmitter](14-AnalyticEmitter.ko.md) | 해석 이미터(Stateless) |
| [15-EditorFrame](15-EditorFrame.ko.md) | 편집기 모듈, 자산별 편집기, 시스템 편집기 배치·명령·미리보기 |
| [16-StackEditor](16-StackEditor.ko.md) | 스택 모델과 화면 |
| [17-ScriptEditor](17-ScriptEditor.ko.md) | 모듈·함수·동적 입력 그래프 편집기 |
| [18-EditorTools](18-EditorTools.ko.md) | 개요 그래프, 매개변수 패널, 타임라인, 커브, 디버거, 굽기·기록 화면, 규모 모드, 검증, 마법사 |
| [19-ContentLibrary](19-ContentLibrary.ko.md) | 기본 모듈·동적 입력·함수·템플릿 라이브러리 |
| [20-Stages](20-Stages.ko.md) | 단계 PU0–PU24, 선행, 완료 기준 |
| [21-Decisions](21-Decisions.ko.md) | 결정 PUD1–PUD249, 버린 대안 |
| [22-Testing](22-Testing.ko.md) | 시험·검증 방법 |
| [23-OpenItemsAndRequests](23-OpenItemsAndRequests.ko.md) | 다른 문서 개정 요청, 열린 항목, 미확인 |
| [24-Revisions](24-Revisions.ko.md) | 개정 기록 |
| [25-ContentInventory](25-ContentInventory.ko.md) | 부록: UE 5.8 Niagara 콘텐츠 전수 목록(1,157개) |
