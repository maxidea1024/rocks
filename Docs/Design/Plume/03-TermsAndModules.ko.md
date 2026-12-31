# 3. 용어와 모듈

## 3.1 이름 규칙

- 업계 공용어는 그대로 쓴다: system, emitter, particle, module, spawn, burst, sprite, ribbon, mesh, renderer, attribute, event, warmup, bounds.
- Niagara 고유 용어(Data Interface, Data Channel, Scratch Pad, Effect Type, Sim Cache, Stateless, Rapid Iteration, VectorVM, Parameter Definitions, Platform Set)는 새 이름을 짓는다.
- Rocks `Renderer` 모듈과 겹치지 않도록 Plume 렌더러 타입은 `Plume` 접두를 붙인다(`PlumeSpriteRenderer`). 문서 본문의 "렌더러"는 문맥상 Plume 렌더러다.
- 한국어 본문은 "효과 시스템"(PlumeSystem), "이미터", "입자", "모듈", "데이터 포트", "효과 채널"로 쓴다.

## 3.2 대응표

| Rocks | UE 5.8 | 비고 |
|---|---|---|
| Plume | Niagara | 시스템 이름 |
| `PlumeSystem` | `UNiagaraSystem` | 효과 자산 |
| `PlumeEmitter` | `UNiagaraEmitter`(+`FVersionedNiagaraEmitterData`) | 이미터 자산·버전 데이터 |
| `EmitterSlot` | `FNiagaraEmitterHandle` | 시스템 안 이미터 자리 |
| `PlumeScript` | `UNiagaraScript` | 그래프 자산(모듈·함수·동적 입력)과 이미터·시스템 안 단계 스크립트 |
| `ScriptRole` | `ENiagaraScriptUsage` | 13값 그대로(숨김 2값은 내부 전용) |
| 스택(stack) | stack | 단계 스크립트에 쌓은 모듈 목록 |
| 동적 입력(dynamic input) | Dynamic Input | 모듈 입력에 꽂는 값 계산 그래프 |
| 인라인 모듈 `InlineScript` | Scratch Pad script | 시스템·이미터 자산 안에 사는 스크립트 |
| `PlumeDataPort` | `UNiagaraDataInterface` | 외부 데이터 접근 객체 |
| 포트 함수 | DI function(`FNiagaraFunctionSignature`) | VM 외부 함수 + GPU 함수 |
| `PlumeChannel` / 효과 채널 | `UNiagaraDataChannel` | 게임 ↔ 효과 payload 통로 |
| `PlumeScaleProfile` | `UNiagaraEffectType` | 규모 조절 프로필 |
| `PlatformFilter` | `FNiagaraPlatformSet` | 품질 수준·장치 조건 집합 |
| `PlumeParameterCollection` | `UNiagaraParameterCollection` | 전역 매개변수 묶음 |
| `PlumeParameterLibrary` | `UNiagaraParameterDefinitions` | 공유 매개변수 이름·타입 정의 |
| `PlumeRecording` | `UNiagaraSimCache` | 프레임 기록 |
| `PlumeBaker` | Niagara Baker | 굽기 |
| 해석 이미터 `AnalyticEmitter` | Stateless Emitter(UI 이름 Lightweight Emitter) | 상태 없이 나이로 입자 값을 계산 |
| `PlumeVm` | VectorVM | 벡터 VM |
| 즉시 상수(live constant) | Rapid Iteration Parameter(`Constants.`) | 모듈 입력의 편집 상수 |
| 매개변수 맵 | Parameter Map | 그래프를 흐르는 이름공간 변수 묶음 |
| 시뮬레이션 단계 `SimStage` | Simulation Stage | 이미터의 추가 반복 실행 |
| `PlumeWorldSubsystem` | `FNiagaraWorldManager` | 월드별 관리자(World subsystem — 8.22.3절) |
| `SystemBatch` | `FNiagaraSystemSimulation` | 같은 시스템 인스턴스 묶음 실행 |
| `SystemInstance` | `FNiagaraSystemInstance` | 효과 하나의 실행 |
| `EmitterInstance` | `FNiagaraEmitterInstance` | 이미터 하나의 실행 |
| `ParticleSet`·`ParticleBuffer` | `FNiagaraDataSet`·`FNiagaraDataBuffer` | 입자 SoA 데이터 |
| `PlumeGpuSimulator` | `FNiagaraGpuComputeDispatch` | GPU 시뮬레이션 실행기 |
| 개요 그래프(overview graph) | System Overview | 시스템 편집기 가운데 그래프 |
| 속성 표(attribute table) | Attribute Spreadsheet | 입자 값 표 |
| Plume Outliner | FX Outliner | 실행 중 효과 목록 |
| 디버그 HUD | Debug HUD | 화면 위 디버그 표시 |
| 검증 규칙 집합 | `UNiagaraValidationRuleSet` | 저장·쿠킹 전 검사 |
| `EffectComponent` | `UFXSystemComponent`·`UNiagaraComponent` | CD16 |

## 3.3 모듈 배치

| 모듈 | 그룹 | 내용 | 의존(주요) |
|---|---|---|---|
| `PlumeVm` | Runtime | 바이트코드 형식·해석기·로드 시 검증·외부 함수 결합 | Core |
| `Plume` | Runtime | 자산 타입(쿠킹 형식 포함), 타입 등록표, 매개변수 저장소, 입자 데이터셋, 시뮬레이션(월드 관리자는 제외한 인스턴스·묶음·이미터), 데이터 포트 틀과 World 무관 포트, 규모 판정 계산, 효과 채널 데이터 | Core, ObjectRuntime, AssetRuntime, CurveAssets, PlumeVm, Material(렌더러 머티리얼 참조 — PUD199), Mesh(메시 렌더러 정적 메시 참조 — PUD216) |
| `PlumeRender` | ClientOnly | GPU 시뮬레이션 실행기, 렌더러 장면 표현(sprite·ribbon·mesh·light·decal·volume), 정점 입력, 정렬·간접 인자, readback, 렌더 쪽 포트 프록시 | PU6c: EnginePlume, Plume, WorldIntegration, RenderData, World(장면 표현·CPU 묶음 — 10.18.4절). PU9부터 Renderer, RenderGraph, RenderBase, Material, MaterialRuntime, ShaderCore를 더함 |
| `EnginePlume` | Runtime | `EffectComponent`, `PlumeWorldSubsystem`, 풀, cull proxy, World·물리·메시·애니메이션 포트, 효과 채널 처리기, Sparks 노출, 장면 연결 interface `PlumeSceneBridge` | Plume, World, WorldIntegration, Physics, Animation, EngineAudio |
| `PlumeSchema` | Runtime(편집 데이터) | 스크립트 그래프 노드 종류·핀 타입·연산 목록(NodeGraph 도메인 schema) | NodeGraph, Plume |
| `PlumeCompiler` | Developer | 스택 합성, 매개변수 맵 이력, static 해석, typed IR, VM 백엔드, HLSL 백엔드, 속성 다듬기, 컴파일 키 | PlumeSchema, Plume, PlumeVm, ShaderCompiler, NodeGraphTools |
| `PlumeCook` | Developer | 쿠킹 처리기(시스템 단위 컴파일 결과·셰이더·즉시 상수 굽기·플랫폼 거르기, 이미터·시스템 패키지 cutout 굽기 — 10.13절), commandlet(18.11절 표) | PlumeCompiler, AssetCooker, Plume, Texture, RenderBase(`LcgFractionStream`) |
| `PlumeTools` | Developer | 편집기·쿠킹이 같이 부르는 자산 편집 연산(Mesh LOD 값 채우기, 메시 flipbook 목록, 편집 범위 규칙 — 10.17절) | Core, ObjectRuntime, Plume, Mesh |
| `EditorPlume` | Editor | 자산 편집기 전부(15–18장), ViewModel, 미리보기, 디버거 화면 | EditorFramework, EditorBackend, GraphView, Inspector, ToolElements, EditorCurve, PlumeCompiler |

셰이더는 `Engine/Shaders/Private/Plume/`(`.rsf` 진입·`.rsh` 공용, EngineShaders 3장 규칙)에 둔다. 영역 이름은 EngineShaders 표에 "A36 Plume"으로 더한다(PUR3).

**왜 넷으로 나누나(PUD2).** UE는 `Niagara` 한 모듈에 자산·시뮬레이션·렌더·World 연결이 모두 있다(24.5만 줄). Rocks는 오디오처럼 층을 나눈다(Audio·AudioAssets·EngineAudio). 그래서 서버 빌드(렌더 없음)는 `Plume`·`EnginePlume`만 싣고, 도구는 World 없이 `Plume`만으로 시뮬레이션 golden을 돌릴 수 있다. Server 타깃은 그래픽 backend 계열 ClientOnly 모듈을 링크하지 않으므로(BuildTargets 03.07) `PlumeRender`는 ClientOnly이고 `EnginePlume`은 `PlumeRender`에 의존하지 않는다. 컴포넌트의 장면 표현 등록은 `EnginePlume`이 가진 interface `PlumeSceneBridge`(장면 표현 만들기·갱신·제거, GPU tick 제출)를 거치고, `PlumeRender`가 적재될 때 구현을 등록한다(오디오가 backend를 `AudioOutputBackend` interface로 분리한 것과 같은 방식 — AudioSystem 03.01). 구현이 없으면(서버·commandlet) 컴포넌트는 활성되지 않는다(12.8절). 22.2절 서버 링크 시험이 이 경계를 지킨다.

## 3.4 다른 문서와의 경계

| 주제 | 정본 | Plume 쪽 |
|---|---|---|
| 그래프 데이터·편집 명령·GraphView | NodeGraph | Plume schema·노드 종류·도메인 명령 |
| 머티리얼 입자 공급 값(ParticleColor·SubUV·DynamicParameter·SpriteRotation·ParticleRadius 등) | MaterialSystem 6장 문맥 공급 | 렌더러가 그 값을 채우는 정점 입력(10.8절) |
| 반투명 정렬·pass·간접 draw·GPU 정렬 | Renderer 28·27장, EngineShaders A21 | 렌더러가 넘기는 그리기 항목 |
| 셰이더 컴파일·형식 | ShaderSystem | Plume compute 셰이더 종류·퍼뮤테이션 |
| 커브 값 | CurveData·CurveAssets | 커브 데이터 포트가 굽는 LUT |
| 품질 수준 | CVarSystem(CVar `plume.QualityLevel`, 효과 품질 `CVarGroup`이 값을 정함) | `PlatformFilter`가 읽는 품질 값 |
| 에디터 셸·탭·창 | RocksStrata·UiToolkit | 효과 편집기 배치 |
| 커브 편집 화면 | EditorCurve(Strata 9.3절 묶음 F — 이미 계획됨) | Plume 편집기가 쓰는 쪽(PUR6) |
| 컴포넌트 목록 | ComponentCatalog | `EffectComponent` 필드·API |
