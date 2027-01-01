# 2. UE 5.8 Niagara 조사

이 장은 UE 5.8.4 로컬 클론에서 확인한 사실만 적는다. 줄 수는 `.h`·`.cpp` 합계다.

## 2.1 구성과 규모

`Engine/Plugins/FX/Niagara/Niagara.uplugin`은 기본 활성 플러그인이고 모듈 8개를 가진다.

| 모듈 | 종류·로딩 | 파일 | 줄 | 역할 |
|---|---|---|---|---|
| `NiagaraCore` | Runtime, PreDefault | 12 | 720 | 공용 enum(`ENiagaraIterationSource`), 변수 참조, DI 기반 일부 |
| `Niagara` | Runtime, PreDefault | 670 | 245,037 | 자산·시뮬레이션·DI·렌더러·규모·데이터 채널·기록 |
| `NiagaraAnimNotifies` | Runtime | 6 | 647 | 애니메이션 알림에서 효과 재생 |
| `NiagaraShader` | Runtime, PostConfigInit | 45 | 8,388 | 셰이더 타입·셰이더 맵·매개변수 builder·컴파일 관리 |
| `NiagaraVertexFactories` | Runtime, PostConfigInit | 22 | 2,098 | sprite·ribbon·mesh 정점 팩터리, GPU 정렬, 간접 인자 |
| `NiagaraBlueprintNodes` | UncookedOnly | 13 | 2,154 | Blueprint 노드 |
| `NiagaraEditor` | Editor | 725 | 247,599 | 그래프·컴파일러·스택·도구·편집기 |
| `NiagaraEditorWidgets` | Editor | 126 | 27,043 | 스택·개요 그래프·커브 위젯 |

추가로 엔진 모듈 `VVM/`(VectorVM, 15파일 7,006줄)이 CPU 실행기다. 셰이더는 `NISH/` 141개(`Private` + `Shared`)다. 플러그인 전체 C++ 약 53만 줄이다.

같은 `PL/FX/` 아래 관련 플러그인: `NiagaraFluids`(베타), `NiagaraSimCaching`(기록 Sequencer 트랙), `NiagaraUIRenderer`·`NiagaraNanite`(실험), `NiagaraMRQ`(베타), `NiagaraInsights`, `NiagaraPreviewContent`, `ExampleCustomDataInterface`, `Cascade`, `CascadeToNiagaraConverter`. FX 밖에서 DI를 정의하는 플러그인은 `Experimental/ChaosNiagara`(3)·`Experimental/Water`(1)·`Runtime/HairStrands`(3)다.

## 2.2 자산 모델

| UE 클래스 | 파일 | 요점 |
|---|---|---|
| `UNiagaraSystem : UFXSystemAsset` | `NI/Classes/NiagaraSystem.h:238` | `EmitterHandles`, `SystemSpawnScript`·`SystemUpdateScript`, `ExposedParameters`(User), `EffectType`, `Platforms`, `SystemScalabilityOverrides`, 고정 경계, warmup(`WarmupTime`·`WarmupTickCount`·`WarmupTickDelta`), 결정성(`bDeterminism`·`RandomSeed`), 고정 틱(`bFixedTickDelta`·`FixedTickDeltaTime`), LWC 지원, 그림자·decal·custom depth override, `BakerSettings`, `ScratchPadScripts`, `ScriptRuntimeCookedDataMap`, 쿠킹 시 RI 굽기·속성 압축·속성 다듬기 표지 |
| `FNiagaraEmitterHandle` | `NiagaraEmitterHandle.h:26` | 시스템 안 이미터 자리: id, 이름, 사용 여부, 격리, `ENiagaraEmitterMode`{Standard, Stateless} |
| `UNiagaraEmitter` + `FVersionedNiagaraEmitterData` | `NiagaraEmitter.h:268·636` | 버전별 데이터: `SimTarget`{CPUSim, GPUComputeSim}, `bLocalSpace`, 결정성, `InterpolatedSpawnMode`, `CalculateBoundsMode`{Dynamic(CPU만), Fixed, Programmable}, `bRequiresPersistentIDs`, `AllocationMode`{AutomaticEstimate, ManualEstimate, FixedCount}, `EventHandlerScriptProps`, 4개 스크립트 props, `RendererProperties`, `SimulationStages`·`SimStageExecutionLoops`, `GPUComputeScript`, `VersionedParent`(상속), `ScratchPads`, `Platforms`, `ScalabilityOverrides`, `MaxGPUParticlesSpawnPerFrame` |
| `UNiagaraScript` + `FVersionedNiagaraScriptData` | `NiagaraScript.h:619·787` | `ENiagaraScriptUsage`: Function, Module, DynamicInput, ParticleSpawn, ParticleSpawnInterpolated(숨김), ParticleUpdate, ParticleEvent, ParticleSimulationStage, ParticleGPUCompute(숨김), EmitterSpawn, EmitterUpdate, SystemSpawn, SystemUpdate(`NI/Public/NiagaraCommon.h:1104`). 버전·라이브러리 공개 범위·모듈 의존(`FNiagaraModuleDependency`)·`FNiagaraVMExecutableData`(바이트코드·속성·DI 정보·통계) |
| `UNiagaraEffectType` | `NI/Classes/NiagaraEffectType.h` | 규모 설정: 갱신 빈도, 컬링 반응, 중요도 처리기, 품질별 `FNiagaraSystemScalabilitySettings`(거리·인스턴스 수·가시성·전역 예산·cull proxy), 이미터 규모(생성 수 배율) |
| `UNiagaraParameterCollection`·`…Instance` | `NiagaraParameterCollection.h` | 전역 매개변수 묶음과 인스턴스 override |
| `UNiagaraParameterDefinitions` | `NIE/Public/NiagaraParameterDefinitions.h` | 공유 매개변수 이름·타입 정의, 구독 |
| `UNiagaraDataChannel*` | `NI/Public/NiagaraDataChannel*.h` | 게임 ↔ 효과 통신 payload. 처리기 종류 Global·Islands·GameplayBurst(`MapBase` 추상 기반 위) |
| `UNiagaraSimCache` | `NI/Classes/NiagaraSimCache.h` | 프레임별 속성 기록과 재생 |
| `UNiagaraStatelessEmitter`·`…Template` | `NI/Internal/Stateless/` | 상태 없는 이미터, 모듈 C++ 27종(+ 공용 1) |
| `UNiagaraValidationRuleSet` | `NiagaraValidationRuleSet.h` | 검증 규칙 묶음 |

## 2.3 실행 모델

- **월드 관리자** `FNiagaraWorldManager`(`NI/Public/NiagaraWorldManager.h:96`): 월드마다 하나. tick 함수를 tick 그룹마다 걸고, 시스템별 `FNiagaraSystemSimulation`을 가진다. 규모 관리자·컴포넌트 풀·cull proxy·데이터 채널 관리자를 가진다. tick 단계 `ENiagaraWorldManagerTickPass`{NoneOverlapping, Overlapping}.
- **시스템 시뮬레이션** `FNiagaraSystemSimulation`(`NiagaraSystemSimulation.h:247`): "한 월드 안 한 시스템의 모든 인스턴스에 대해 시스템·이미터 스크립트를 수행". 인스턴스가 VM의 한 행이다. `Tick_GameThread` → 동시 tick → 마무리. GPU tick 제출 방식 `ENiagaraGPUTickHandlingMode` 다섯 가지.
- **시스템 인스턴스** `FNiagaraSystemInstance`: 상태 `ENiagaraSystemInstanceState`{None, PendingSpawn, PendingSpawnPaused, Spawning, Running, Paused}, 실행 상태(Active·Inactive·InactiveClear·Complete), 매개변수 저장소, DI 인스턴스 데이터.
- **이미터 인스턴스** `FNiagaraEmitterInstanceImpl`(`NI/Internal/`): 데이터셋, 생성 정보, 입자 생성·갱신·이벤트·시뮬레이션 단계 실행, 경계 계산.
- **데이터셋** `FNiagaraDataSet`·`FNiagaraDataBuffer`(`NI/Classes/NiagaraDataSet.h`): 한 프레임 데이터. float·int32·half 세 배열을 성분별 SoA로 둔다(`GetComponentPtrFloat`·`FloatStride`). GPU에선 같은 layout의 `FRWBuffer` 셋과 ID → index 표.
- **GPU** `FNiagaraGpuComputeDispatchInterface : FFXSystemInterface`(`NI/Public/NiagaraGpuComputeDispatchInterface.h:31`): 렌더러의 FX 연결점(`RE/Public/FXSystem.h` — `PreInitViews`·`PostInitViews`·`PreRender`·`PostRenderOpaque`·`GetGPUSortManager`)에 붙는다. GPU tick 단계 `ENiagaraGpuComputeTickStage`{PreInitViews, PostInitViews, PostOpaqueRender}(`NiagaraCommon.h:1920`). 인스턴스 수 관리자, readback 관리자, 빈 UAV 풀.
- **시뮬레이션 단계** `UNiagaraSimulationStageGeneric`(`NI/Public/NiagaraSimulationStageBase.h:61`): 반복 원천 `ENiagaraIterationSource`{Particles, DataInterface, DirectSet}, 반복 횟수 binding, 실행 조건 `ENiagaraSimStageExecuteBehavior`{Always, OnSimulationReset, NotOnSimulationReset}, 부분 갱신 끄기, 입자 반복 상태 범위, dispatch 차원·thread 수 override, 직접 dispatch 원소 수.
- **이벤트** 이미터가 이벤트 생성기를 쓰고 다른 이미터의 이벤트 처리기가 받는다. 실행 모드 `EScriptExecutionMode`{EveryParticle, SpawnedParticles, SingleParticle}. CPU 전용이다.
- **틱 동작** `ENiagaraTickBehavior`{UsePrereqs, UseComponentTickGroup, ForceTickFirst, ForceTickLast}.

## 2.4 VectorVM

- 연산 목록 `VVM_OP_XM_LIST`(`VVM/Public/VectorVM.h:50`): **179개**. 기본 산술·초월 함수·비교·select·정수·비트·논리·변환, 데이터셋 입출력(float·int32·half, noadvance 판), `acquireindex`(살아남은 입자 압축 index), `external_func_call`, `exec_index`, noise 1–3D, `update_id`·`acquire_id`(영속 ID), stat scope, 그리고 최적화기가 합친 복합 연산(예: `mad_add`, `cmplt_select`, `sin_cos`, `random_2x`) 81개. 기본 연산은 `done`부터 `iasf`까지 98개이고, `exec_indexf`부터가 "Merged ops" 주석(`VectorVM.h:149`) 아래 합친 연산 81개다.
- 기본 타입 `EVectorVMBaseTypes`{Float, Int, Bool}, 피연산자 위치 {Register, Constant}. 폭 4(`VECTOR_WIDTH_FLOATS`).
- 실행은 chunk 단위(`MaxInstancesPerChunk`, `VVM/Private/VectorVMRuntime.cpp:2268`)이고 chunk가 여럿이면 병렬이다.
- 바이트코드 생성: 편집기 컴파일러가 그래프를 HLSL로 번역한 뒤(`NIE/Private/NiagaraHlslTranslator.cpp`, 11,442줄) 셰이더 컴파일 job을 형식 `VVM`으로 제출한다(`NIE/Private/NiagaraCompiler.cpp:1870–1900`). 컴파일 시(`NI/Private/NiagaraAsyncCompile.cpp:438`, `NIE/Private/NiagaraCompilationTasks.cpp:1211`) `VectorVMOptimizer`가 연산을 합치고 register를 다시 배정한다.

## 2.5 렌더러

| 렌더러 | 주요 enum·설정 |
|---|---|
| Sprite | 정렬 `ENiagaraSpriteAlignment`{Unaligned, VelocityAligned, CustomAlignment}, 방향 `ENiagaraSpriteFacingMode`{FaceCamera, FaceCameraPlane, CustomFacingVector, FaceCameraPosition, FaceCameraDistanceBlend}, SubUV, cutout, 화소 범위 모드, 정렬 정밀도 |
| Ribbon | 방향·나이 offset·그리기 방향·모양(평면·다면·tube·custom)·tessellation·UV 가장자리·UV 분배 enum 7종 |
| Mesh | 메시 목록·선택 binding, 방향(`ENiagaraMeshFacingMode`·잠금 축 공간), 머티리얼 override |
| Light | 입자마다 점광원 |
| Component | 입자마다 컴포넌트 속성 binding |
| Decal | 입자마다 decal |
| Volume | 입자마다 volume 렌더 |

공통 기반 `UNiagaraRendererProperties`: 플랫폼 집합, 정렬 정밀도 `ENiagaraRendererSortPrecision`, GPU 반투명 지연 `ENiagaraRendererGpuTranslucentLatency`, 속성 binding, 머티리얼 매개변수 binding, motion vector 설정. 정점 팩터리 3종(`NIV/Public/`), GPU 정렬·간접 인자 생성.

## 2.6 데이터 인터페이스

`UNiagaraDataInterface` 하위 클래스는 FX 플러그인에 **90개**(기반·라이브러리·설정 클래스 포함), 실제 DI는 약 80종이다. 기반 API(`NI/Classes/NiagaraDataInterface.h:405–858`)는 다음과 같다.
- CPU: `GetVMExternalFunction`(VM 외부 함수 결합), `PerInstanceDataSize`·`InitPerInstanceData`·`DestroyPerInstanceData`·`PerInstanceTick`·`PerInstanceTickPostSimulate`, 단계 전후 tick.
- GPU: `GetParameterDefinitionHLSL`·`GetFunctionHLSL`·`GetCommonHLSL`, 프록시(`ResetData`·`PreStage`·`PostStage`·`PostSimulate`), 렌더 스레드로 인스턴스 데이터 전달, dispatch 차원·thread 수, 반복 원천 HLSL.
- 요구 표지: 거리장·깊이 버퍼·early view·레이 트레이싱 장면·현재 프레임 데이터 채널.
- 틱 그룹 선행·후행 계산, 디버그 HUD, 노출 변수, 이미터 의존, 함수 시그니처 갱신.

목록은 9.4절 표에 Rocks 대응과 함께 둔다.

## 2.7 규모 조절·풀·데이터 채널·기록

- 규모: `UNiagaraEffectType`, `FNiagaraPlatformSet`(품질 수준·장치 프로필·CVar 조건), `FNiagaraScalabilityManager`, 컬링 반응 `ENiagaraCullReaction`, 갱신 빈도 `ENiagaraScalabilityUpdateFrequency`, cull proxy 모드 `ENiagaraCullProxyMode`.
- 풀: `NiagaraComponentPool.h`, 풀 방식 `ENCPoolMethod`.
- 데이터 채널(`NiagaraDataChannel.h` 머리 주석): 이름 있는 채널이 공통 payload를 정의하고, 처리기가 데이터를 관리한다. 게임 쪽은 LWC AoS, 효과 쪽은 SoA로 바꿔 준다. 쓰기마다 Game·CPU·GPU 가시성을 고른다. 현재 프레임 읽기(지연 0, tick 순서 의존)와 이전 프레임 읽기(1프레임 지연) 중 고른다.
- 기록: `UNiagaraSimCache`, 캡처·비교·JSON 출력, 사용자 저장 interface, 굽기 출력(텍스처·볼륨 텍스처·sparse volume·정적 메시·기록).

## 2.8 컴포넌트 API

`UNiagaraComponent`(`NI/Public/NiagaraComponent.h`) 공개 함수는 매개변수 설정·조회(`SetVariable{Float,Int,Bool,Vec2,Vec3,Vec4,Position,Quat,Matrix,LinearColor,Object,Actor,Material,StaticMesh,Texture,TextureRenderTarget}`), 재생 제어(`ResetSystem`·`ReinitializeSystem`·`SetPaused`·`AdvanceSimulation`·`AdvanceSimulationByTime`·`SeekToDesiredAge`·`SetDesiredAge`·`SetAgeUpdateMode`), 시간 배율, 고정 경계, 기록 연결(`SetSimCache`), 규모 허용, 강제 solo, 렌더 켜기, 매개변수 컬렉션 override, tick 동작이다. 필드는 자산, 무작위 시드 offset, override 매개변수, warmup override, 자동 파괴, 자동 부착 규칙, 가림 질의 모드, 완료 delegate, cull proxy다.

## 2.9 편집기

| 영역 | UE 위치 | 내용 |
|---|---|---|
| 자산 정의 | `NIE/Private/AssetDefinitions/` 11종 | 데이터 채널·스케일 프로필·이미터·컬렉션·컬렉션 인스턴스·매개변수 정의·스크립트·기록·해석 템플릿·시스템·검증 규칙 |
| 편집기 창 | `NIE/Private/Toolkits/` | 시스템(이미터도 같은 창), 스크립트, 컬렉션, 매개변수 정의, 기록, 해석 템플릿. 시스템 창 모드 Default·Scalability |
| 시스템 창 배치 | `NiagaraSystemToolkitMode_Default.cpp:20` | `Standalone_Niagara_System_Layout_v30`: 왼쪽(미리보기 / 매개변수·User 매개변수·Scratch Pad), 가운데(개요 그래프·문서·Baker / Sequencer·커브·메시지·스크립트 통계), 오른쪽(선택 Details·선택 이미터 그래프·시스템 스크립트·미리보기 설정·생성 코드) — 15.3절 |
| 스크립트 창 배치 | `NiagaraScriptToolkit.cpp:259` | `Standalone_Niagara_Layout_v13`: 왼쪽(Details / 매개변수·입력 미리보기 / 통계), 가운데(그래프 / 메시지), 오른쪽(선택 Details) |
| ViewModel | `NIE/Public/ViewModels/` 23 + `Stack/` 43 | 시스템·이미터·스크립트·스택·선택·매개변수 패널·커브 선택·Scratch Pad·기록·규모 |
| 그래프 | `NiagaraGraph.h`, 노드 20여 종 | 입력·출력·함수 호출·연산·매개변수 맵 Get/Set/For·Custom HLSL·Static Switch·Select·If·Convert·Reroute·Usage/SimTarget 선택·이미터·DataSet 읽기/쓰기·Assignment·출력 태그 |
| 컴파일 | `NiagaraHlslTranslator`, `NiagaraCompiler`, `NiagaraSystemCompilingManager`, `NiagaraGraphDigest` | 번역·비동기 컴파일·digest 사본 |
| 병합 | `NiagaraScriptMergeManager.cpp`(3,936줄) | 부모 이미터 변경을 자식에 병합 |
| 도구 위젯 | `NIE/Private/Widgets/` 112 | 디버거·속성 캡처·기록 보기·Baker·버전·분포 편집기·생성 코드·사용자 매개변수·HLSL 강조 |
| 명령 | `NiagaraEditorCommands.cpp` | Apply·Compile·Refresh·Reset·Grid·Origin Axis·Instruction/Particle Counts·Emitter Execution Order·GPU Tick 정보·Memory·Lightweight·성능 통계 계열·Bounds 계열·Orbit·Motion·Thumbnail·Auto-play·Reset on change·Resimulate when paused·Isolate/Enable/Disable selected emitters·Debug HUD·FX Outliner·Attribute Spreadsheet·LOD 미리보기·Find·Zoom to Fit 등 |

## 2.10 콘텐츠

`NICT/`의 `.uasset`은 154개다(모듈 55, 동적 입력 28, 함수 12, enum 22, 기본 자산 31). 코드가 경로로 참조하는 기본 모듈(`InitializeParticle`, `SpawnRate`, `SolveForcesAndVelocity`, `AddVelocity`, `Color`, `UpdateAge`, `SystemLocation`)이 로컬 클론에 없다. 엔진 바이너리 콘텐츠가 GitDependencies로 따로 받는 대상이라서다. 다만 받을 목록 `Engine/Build/Commit.gitdeps.xml`에 Niagara 콘텐츠 경로 1,276개(`.uasset` 1,157개 — Modules 283·DynamicInputs 303·Functions 250·Enums 184·DefaultAssets 87 등)가 있어 이름·폴더는 전부 확인된다(25장 전수 목록, 내용은 23장 PUO1). Stateless 모듈 C++ 27종(`NI/Internal/Stateless/Modules/`)이 흔히 쓰는 모듈(InitializeParticle·AddVelocity·GravityForce·Drag·CurlNoiseForce·ScaleColor·ScaleSpriteSize·SubUVAnimation·ShapeLocation·SolveVelocitiesAndForces 등)의 동작을 코드로 보여 주므로 19장 라이브러리의 1차 근거로 쓴다.
