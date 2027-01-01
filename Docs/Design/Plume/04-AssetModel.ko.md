# 4. 자산 모델

모든 자산은 리플렉션 클래스(`ROCKS_CLASS`)이고 AssetSystem 규약(패키지·쿠킹 처리기·에셋 너겟)을 따른다. 편집 전용 필드는 `#if ROCKS_WITH_EDITOR_DATA` 바로 안에 둔다. 새 필드는 `ids add --field`로 등록한다.

## 4.1 자산 종류

| 자산 | 확장 종류 이름 | 편집기 | 쿠킹 결과 |
|---|---|---|---|
| `PlumeSystem` | `PlumeSystem` | 시스템 편집기 | 컴파일된 시스템(4.6절) |
| `PlumeEmitter` | `PlumeEmitter` | 시스템 편집기(이미터 모드) | 단독으로 쿠킹하지 않는다. 시스템에 복사돼 들어간다(UE와 같다) |
| `PlumeScript` | `PlumeScript` | 스크립트 편집기 | 단독 쿠킹 없음(편집 데이터). 시스템 컴파일 입력 |
| `PlumeParameterCollection` | `PlumeParameterCollection` | 컬렉션 편집기 | 매개변수 layout·기본값 |
| `PlumeParameterCollectionInstance` | 같음 | 컬렉션 편집기 | override 값 |
| `PlumeParameterLibrary` | `PlumeParameterLibrary` | 라이브러리 편집기 | 쿠킹 없음(편집 데이터) |
| `PlumeScaleProfile` | `PlumeScaleProfile` | Details | 규모 설정 |
| `PlumeChannel` | `PlumeChannel` | 채널 편집기 | layout·처리기 설정 |
| `PlumeRecording` | `PlumeRecording` | 기록 보기 | 압축 프레임 |
| `AnalyticEmitterTemplate` | `AnalyticEmitterTemplate` | 템플릿 편집기 | 모듈 목록 |
| `PlumeValidationRuleSet` | 같음 | Details | 쿠킹 없음 |

## 4.2 `PlumeSystem`

| 필드 | 타입 | UE | 설명 |
|---|---|---|---|
| `emitters` | `Array<EmitterSlot>` | `EmitterHandles` | 실행 순서 = 배열 순서(의존이 있으면 컴파일러가 위상 정렬, 8.3절) |
| `systemSpawn`·`systemUpdate` | `PlumeScript` 내부 객체 | `SystemSpawnScript`·`SystemUpdateScript` | 시스템 단계 스크립트(스택) |
| `userParameters` | `ParameterStore` | `ExposedParameters` | `User.` 이름공간, 컴포넌트가 override |
| `scaleProfile` | `ObjectRef<PlumeScaleProfile>` | `EffectType` | 없으면 프로젝트 기본 프로필 |
| `platforms` | `PlatformFilter` | `Platforms` | 시스템이 켜지는 조건 |
| `scaleOverrides` | `Array<SystemScaleOverride>` | `SystemScalabilityOverrides` | 프로필 값 덮기 |
| `fixedBounds` | `Optional<Box>` | `bFixedBounds`·`FixedBounds` | 있으면 이미터 경계 계산을 끈다 |
| `initialStreamingBounds` | `Optional<Box>` | `bUseInitialStreamingBounds` | 시작 전 스트리밍 경계 |
| `warmup` | `{time, tickCount, tickDelta}` | `WarmupTime`·`WarmupTickCount`·`WarmupTickDelta` | tickDelta 기본 1/15초 |
| `determinism`·`randomSeed` | bool·int32 | `bDeterminism`·`RandomSeed` | 8.10절 |
| `fixedTick` | `Optional<float>` | `bFixedTickDelta`·`FixedTickDeltaTime` | 기본 0.01667 |
| `largeWorld` | bool + tile 갱신 모드 | `bSupportLargeWorldCoordinates`·`LargeWorldCoordinateTileUpdateMode` | 5.5절 |
| `renderOverrides` | 그림자·decal 수용·custom depth·stencil·반투명 정렬 우선순위·거리 offset의 Optional 묶음 | `bOverride*` 묶음 | Optional 하나로 표현(UE의 bool 쌍 대신), 효과 컴포넌트 필드에 쓰는 것은 PU6c2(10.18.4절 — UE의 stencil 값·mask 플래그 바뀜은 고침) |
| `requireCurrentFrameData` | bool | `bRequireCurrentFrameData` | false면 렌더가 이전 프레임 데이터를 써서 tick과 겹친다 |
| `maxEmitterImportance` | enum | `MaxEmitterImportance` | 이미터 중요도 상한 |
| `bakerSettings` | `PlumeBakerSettings` | `BakerSettings` | 13.4절 |
| `inlineScripts`(편집) | `Array<PlumeScript>` | `ScratchPadScripts` | 인라인 모듈 |
| `editorData`(편집) | `PlumeSystemEditorData` | `EditorData` | 개요 그래프 배치·스택 접힘·타임라인 범위·메모 |
| `parameterLibraries`(편집) | 구독 목록 | `ParameterDefinitionsSubscriptions` | 4.8절 |
| `messages`(편집) | 메시지 저장소 | `MessageStore` | 사용자가 닫은 경고 기억 |
| `cookOptions`(편집) | `{bakeLiveConstants, trimAttributes, compressAttributes, disableDebugSwitches}` + 각각 "쿠킹 때만" | `bBakeOutRapidIteration*`·`bTrimAttributes*`·`bCompressAttributes`·`bDisableDebugSwitches*` | 6.7절 |
| `compiled`(쿠킹) | `CompiledSystem` | `SystemCompiledData`·`ScriptRuntimeCookedDataMap` | 4.6절 |

## 4.3 `EmitterSlot`

`{ id: Guid, name: Name, enabled: bool, mode: {Standard, Analytic}, emitter: 내장 PlumeEmitter 버전 데이터 | AnalyticEmitter, isolated(편집) }`. 이름은 시스템 안에서 고유하다(바꾸면 그 이름을 쓰는 매개변수 `Emitter.<이름>`·포트 참조를 컴파일러가 다시 묶는다 — UE `SetName`과 같다). 데이터셋 식별은 이름이 아니라 id로 한다(UE 주석의 "HACK" 해소, PUD10).

렌더러 참조 다시 잇기(개정 164 — 9.14.6절, PUD305): 이미터를 시스템에 넣을 때 만드는 사본과 시스템 안 slot 복제는, 복제 범위 안 객체(렌더러)를 가리키는 참조(렌더러 정보 포트 기본값)를 사본 쪽 객체로 다시 잇는다. 범위 밖 참조는 그대로 둔다. 렌더러 객체의 Outer는 그 렌더러를 가진 이미터 판이다. 이 경로를 구현하는 편집기 단계(PU16)가 규칙과 시험을 함께 둔다.

## 4.4 `PlumeEmitter`와 버전 데이터

`PlumeEmitter`는 버전 목록 `Array<EmitterVersionData>`와 노출 버전 번호를 가진다(UE `FNiagaraVersionedObject`). 버전 데이터 필드는 다음과 같다.

| 필드 | UE | 설명 |
|---|---|---|
| `version`·`deprecated`·`deprecationNote`, `changeNote`(편집) | `Version`·`bDeprecated`·`DeprecationMessage`·`VersionChangeDescription` | 버전 정보 |
| `upgradeHook`(편집) | `UpdateScriptExecution`·`PythonUpdateScript`·`UpdateUtilityClass` | C++ 등록 변환 함수 이름(16.9절, PUD31) |
| `simTarget` | `SimTarget` | `Cpu`·`Gpu` |
| `localSpace` | `bLocalSpace` | 8.9절 |
| `determinism`·`randomSeed` | 같음 | 8.10절 |
| `interpolatedSpawn` | `InterpolatedSpawnMode` | UE `ENiagaraInterpolatedSpawnMode`(`NI/Public/NiagaraCommon.h:232`) 그대로: `NoInterpolation`(새 입자는 첫 프레임 갱신 스크립트를 건너뜀)·`RunUpdateScript`(생성 뒤 갱신도 실행 — UE 주석은 값 보간 없음이지만 코드는 매개변수 보간도 한다, PUD142·8.18.1절)·`Interpolation`(생성 시점에 부분 갱신) — 8.5절 |
| `importance` | `Importance` | 규모 판정 가중(PU12 — 시스템 `maxEmitterImportance`와 함께) |
| `boundsMode`·`fixedBounds` | `CalculateBoundsMode`·`FixedBounds` | `Dynamic`(CPU만 — GPU에 고르면 컴파일 오류, 조용히 Fixed로 바꾸지 않는다)·`Fixed`·`Programmable` |
| `persistentIds` | `bRequiresPersistentIDs` | 8.6절 |
| `allocation`·`preAllocationCount` | `AllocationMode`·`PreAllocationCount` | `AutomaticEstimate`·`ManualEstimate`·`FixedCount` |
| `maxGpuSpawnPerFrame` | `MaxGPUParticlesSpawnPerFrame` | GPU 생성 상한 |
| `emitterSpawn`·`emitterUpdate`·`particleSpawn`·`particleUpdate` | 4개 script props | 단계 스크립트 |
| `eventHandlers` | `PlumeEventHandler` | `{id, mode, spawnNumber, maxEventsPerFrame, sourceEmitterId, sourceEventName, randomSpawnNumber, minSpawnNumber, updateInitialValues}` — 처리기 스크립트는 이미터 그래프의 `ParticleEvent` 출력(`stageId` = `id`, 8.21.2절) |
| `simStages`·`simStageLoops` | `SimulationStages`·`SimStageExecutionLoops` | 8.8절 |
| `renderers` | `RendererProperties` | 10장 |
| `rendererBindings` | `RendererBindings` | 렌더러가 읽는 매개변수 |
| `attributesToPreserve`(편집) | `AttributesToPreserve` | 다듬기 예외(컴파일 입력) |
| `platforms`·`scaleOverrides` | `Platforms`·`ScalabilityOverrides` | 11장 |
| `emitterDependencies` | `EmitterDependencies` | 포트가 다른 이미터를 읽을 때 순서 |
| `parent`·`parentVersion`·`parentAtLastMerge`(편집) | `VersionedParent`(에셋+버전)·`VersionedParentAtLastMerge` | 상속(16.8절) |
| `graph`·`graphLayout`(편집) | `GraphSource` | 이미터 그래프(NodeGraph 문서와 배치) |
| `inlineScripts`·`parentInlineScripts`(편집) | `ScratchPads`·`ParentScratchPads` | 인라인 모듈 |
| `editorData`(편집) | `EditorData` | 스택 접힘·요약 보기 배치 |
| `summaryView`(편집) | `AddEmitterDefaultViewState` | 시스템에 넣을 때 요약 보기 여부 |

시스템에 이미터를 넣으면 UE처럼 **복사**한다. 원본 이미터 자산은 부모가 되고 복사본은 `parent`를 기억한다. 부모가 바뀌면 편집기가 병합을 제안한다(16.8절).

## 4.5 `PlumeScript`

| 필드 | UE | 설명 |
|---|---|---|
| `role` | `Usage` | `ScriptRole` 13값 |
| 버전 목록 | `FVersionedNiagaraScriptData` | 모듈·함수·동적 입력만 버전을 가진다 |
| `graph`(편집) | `Source` | NodeGraph 문서(PlumeSchema) |
| `category`·`description`·`keywords`·`libraryVisibility` | 같음 | 라이브러리 공개 범위 `Unexposed`·`Library`·`Hidden` |
| `moduleDependencies` | `RequiredDependencies` | `{id, type: PreDependency/PostDependency, scriptConstraint, requiredVersion: String, evaluateUsageMask(Spawn·Update·Event·SimulationStage bit, 기본 전부 — UE `OnlyEvaluateInScriptUsage`), description}` — 스택이 "이 모듈 앞에 X가 필요" 경고와 고침을 낸다 |
| `providedDependencies` | `ProvidedDependencies` | 이 모듈이 제공하는 의존 id |
| `deprecated`·`deprecationRecommendation` | 같음 | 대체 모듈 안내 |
| `conversionUtility` | `ConversionUtility` | 버전 사이 입력 변환(16.9절) |
| `inlineFormat` | `InlineDynamicInputFormatTokens` | 동적 입력을 한 줄 식으로 보여 주는 서식 |
| `numericOutputTypeSelection` | 같음 | 수치 출력 타입 고르기 규칙 |
| `compiled`(쿠킹·시스템 내부) | `FNiagaraVMExecutableData` | 단계 스크립트일 때만 — 4.6절 |

## 4.6 컴파일 결과 형식

시스템 하나의 쿠킹 결과는 `CompiledSystem` 하나다(UE는 스크립트별 `ScriptRuntimeCookedDataMap`).

| 항목 | 내용 |
|---|---|
| `systemScripts` | 시스템 생성·갱신 바이트코드(이미터 생성·갱신 합본 포함, 8.3절) |
| `emitterScripts[]` | 이미터마다 입자 생성·갱신·이벤트·시뮬레이션 단계 바이트코드(CPU) 또는 GPU 셰이더 id·퍼뮤테이션 표(GPU) |
| `particleLayout[]` | 이미터마다 속성 목록(이름·타입·float/int/half 성분 offset) |
| `systemLayout` | 시스템·이미터 인스턴스 데이터셋 layout과 매개변수 → 데이터셋 결합 |
| `parameterLayouts` | 스크립트마다 상수 블록 layout, 외부 매개변수 결합 |
| `portBindings` | 데이터 포트 목록·함수 결합 표·GPU 매개변수 layout |
| `liveConstants` | 즉시 상수 값(굽기 켜면 상수로 접혀 없어짐) |
| `rendererBindings` | 쓰지 않음(PUD204 — 렌더러 binding은 실행 설정이 layout으로 푼다, 10.12.5절) |
| `stats` | 연산 수·register 수·메모리 추정(편집기 통계 탭이 같은 값을 보인다) |
| `formatVersion` | 형식 버전. 바뀌면 TestContent 재쿠킹(메모리 "Sandbox TestContent recook") |

구역 내용은 6.12.11절 PU4e3이다. 바이트 형식은 little-endian 정규 바이트이고, 쿠킹 키는 그래프 의미 해시 + 컴파일러 버전 + 플랫폼 + 품질 판정 입력이다(6.8절). 콘텐츠 해시는 `ContentHash`(BLAKE3-256)를 쓴다.

## 4.7 `PlumeParameterCollection`

`{ namespace: Name, parameters: Array<{name, type, default}>, sourceMaterialCollection: Optional<ObjectRef<MaterialParameterCollection>> }`. 컬렉션 값은 `NPC.<namespace>.<매개변수>` 이름공간으로 스크립트가 읽는다(UE `NPC.`). 컬렉션은 태그 `PlumeCollectionNamespace`(소문자 namespace)를, 시스템·스크립트는 읽는 namespace 태그 `PlumeCollectionRead`와 표지 `PlumeCollectionReadVersion`을 낸다. 쿠킹은 이 태그로 컬렉션을 시스템의 Hard 의존으로 더한다(12.11.3절·12.11.9절). 머티리얼 컬렉션과 연결하면 같은 값을 머티리얼도 본다. 인스턴스 자산은 값 override만 가진다. 월드는 컬렉션마다 기본 인스턴스 하나를 가진다(12.5절).

## 4.8 `PlumeParameterLibrary`

`{ parameters: Array<{id: Guid, name, type, description, defaultValue}>, promoteToTopInAddMenus: bool, menuSortOrder }`. 시스템·이미터·스크립트가 구독하면 같은 이름 매개변수가 id로 묶여, 라이브러리에서 이름을 바꾸면 구독자 전부가 따라 바뀐다(UE와 같다). 편집 데이터 전용이다.

## 4.9 그 밖의 자산

- `PlumeScaleProfile`: 11.3절.
- `PlumeChannel`: 12.4절.
- `PlumeRecording`: 13.1절.
- `AnalyticEmitterTemplate`: 14.2절.
- `PlumeValidationRuleSet`: `Array<ValidationRule>`(인스턴스 struct). 규칙 종류는 18.9절.

## 4.10 UE와 다른 점

| 항목 | UE | Plume | 이유 |
|---|---|---|---|
| 이미터 데이터셋 식별 | 이름(`GetIdName` HACK 주석) | slot id | 이름 변경에 안전 |
| 렌더 override | `bOverride*` + 값 쌍 | `Optional<값>` | Rocks 리플렉션 Optional 사용 |
| 컴파일 결과 | 스크립트별 map + 시스템 compiled data | `CompiledSystem` 하나 | 로드 한 번에 쓰는 묶음, 쿠킹 키 하나 |
| 버전 갱신 hook | Python 스크립트·Blueprint 유틸 클래스 | C++ 등록 변환 함수 | Python·Blueprint 없음 |
| 레거시 필드 | `_DEPRECATED` 다수 | 없음 | 하위 호환 없음 |

## 4.11 PU3a 자산 클래스(구현 세부)

PU3은 둘로 나눈다. PU3a는 이 장의 자산 클래스와 저장 형식이고 PU3b는 `PlumeSchema`(6.9절)다. 자산은 `Plume` 모듈에 둔다(3.3절). 이 단계에서 `Plume`은 AssetRuntime(자산 기반·bulk), NodeGraph(편집 전용 그래프 문서 필드 — SoundGraph와 같다), Localization(사람이 읽는 문구 필드의 `Text`)에 의존을 더한다. CurveAssets는 커브를 쓰는 PU4에서 더한다.

### 4.11.1 이 단계의 범위와 뒤로 미루는 필드

필드의 내용 타입이 뒤 단계 로직과 함께 정해지는 것은 그 단계에서 더한다. 자산 클래스 자체는 PU3a에서 모두 만든다(편집기·쿠킹 등록이 클래스 이름을 쓰므로).

| 필드 | 더하는 단계 | 이유 |
|---|---|---|
| `PlumeSystem.platforms`·`scaleOverrides`, `EmitterVersion.platforms`·`scaleOverrides`, `PlumeScaleProfile.systemSettings`·`emitterSettings`·`performanceBaseline` | PU12 | `PlatformFilter`(11.2절)·규모 설정 묶음(11.4절)은 판정 로직과 함께 정한다 |
| `PlumeSystem.bakerSettings`, `PlumeRecording` 프레임·포트 데이터 | PU13 | 기록 형식(13.1절) |
| `EmitterVersion.eventHandlers` | PU5 | 이벤트 실행(8.7절) |
| `EmitterVersion.simStages`·`simStageLoops` | PU10a1 | 시뮬레이션 단계 struct·묶음 반복(8.32절) |
| 렌더러 구체 클래스 | PU6·PU7·PU15 | 이 단계는 추상 기반 `PlumeRendererProperties`만(PU6a 공통 필드 — 10.12.2절) |
| `EmitterSlot` 해석 이미터 참조, `AnalyticEmitterTemplate.modules` | PU14 | 해석 모듈 27종(14장) |
| `PlumeChannel` 처리기 설정 | PU11 | 구체 처리기 셋(Global·Islands·GameplayBurst — Map은 추상 기반, 12.10.4절) |
| `PlumeValidationRuleSet.rules` 원소 struct | PU23 | 규칙 26종 + Plume 추가(18.9절) |
| 편집 데이터 `editorData`·`messages`·`parameterLibraries` | PU16–PU21 | 화면 상태는 그 화면과 함께 |
| `EmitterVersion.importance`·`PlumeSystem.maxEmitterImportance` | PU12 | 규모 판정과 함께(11장) |
| `EmitterVersion.parentInlineScripts`(편집) | PU21 | 상속 병합(16.8절)과 함께 |

### 4.11.2 공용 struct·enum

- `PlumeScriptRole`(UE `ENiagaraScriptUsage` 13값, 같은 순서): `Function`·`Module`·`DynamicInput`·`ParticleSpawn`·`ParticleSpawnInterpolated`·`ParticleUpdate`·`ParticleEvent`·`ParticleSimulationStage`·`ParticleGpuCompute`·`EmitterSpawn`·`EmitterUpdate`·`SystemSpawn`·`SystemUpdate`. 숨김 둘(`ParticleSpawnInterpolated`·`ParticleGpuCompute`)은 컴파일러 내부 전용이고 편집기 목록에 나오지 않는다.
- `PlumeAssetVersion`: `{major = 1, minor = 0, id: Guid, visibleInVersionSelector = true}`(UE `FNiagaraAssetVersion`). 버전 비교는 (major, minor) 순이고 id는 참조가 고정하는 열쇠다.
- `PlumeStoredParameter`: `{name: Name, type: Name, isStatic: bool, value: Array<uint8>}`. `isStatic`은 static 값 표지다(UE static 타입 정의 `FNiagaraTypeDefinition::ToStaticDef` — 단계 스크립트 `liveConstants`의 static 모듈 입력 값, 기본 거짓, User 매개변수는 늘 거짓). 타입은 등록표 이름(5.8.1절 — 내장은 `float`·`vec3`·`position`… 고정 이름)이다. 값 byte는 타입 layout의 `valueBytes`이고(position은 double 3개 24 byte, double은 8 byte), Object·DataPort 타입은 빈 값이며 객체는 아래 객체 표에 순서대로 있다.
- 매개변수 묶음 저장: 자산은 `Array<PlumeStoredParameter>` 하나와 `ObjectRefArray<Object>` 하나(Object·DataPort 타입 매개변수의 값을 매개변수 순서대로)를 함께 둔다(UE `FNiagaraParameterStore`의 `UObjects`·`DataInterfaces` 배열과 같은 구조). 저장소와 오가는 함수는 `SavePlumeParameters(store, names, parameters, objects)`·`LoadPlumeParameters(parameters, objects, names, store)`다. `names`는 자산을 쓴(읽은) Registry의 이름 pool이다 — 저장 형식의 이름·타입 이름은 `Name` 토큰이라 원문은 그 pool의 lease로만 읽는다. 읽기 오류: pool에서 이름을 읽지 못함(그 pool의 오류 — 다른 pool의 토큰은 `StaleHandle`), 모르는 타입 이름 `NotFound`, 값 byte 수가 layout과 다름·bool 값이 0 또는 -1이 아님·enum 값이 선언 값이 아님·객체 표 수가 맞지 않음 `CorruptData`(struct 성분 값은 보지 않는다), 저장소에 넣을 수 없는 타입(GraphOnly) `InvalidArgument`, 같은 이름(저장소에 이미 있거나 목록 안에서 겹침) `AlreadyExists`, 결합(Bind)이 있는 저장소 `InvalidArgument`(더할 때마다 값이 옮겨져 되돌릴 수 없으므로 결합 전 저장소에만 읽는다) — 모두 매개변수 이름을 담은 오류 로그를 남기고 저장소는 앞 상태 그대로다(전부 성공하거나 아무것도 안 바뀜).
- `PlumeWarmup`: `{time = 0, tickCount = 0, tickDelta = 1/15}`(UE 기본값).
- `PlumeRenderOverrides`: `castShadow`·`receivesDecals`·`renderCustomDepth`(Optional<bool>), `customDepthStencilValue`·`translucencySortPriority`(Optional<int32>), `customDepthStencilWriteMask`(Optional<`PlumeStencilWriteMask`> — UE `ERendererStencilMask` 10값: `Default`·`All`·`Bit1`…`Bit128`), `translucencySortDistanceOffset`(Optional<float>).
- `PlumeCookOptions`: `bakeLiveConstants = false`·`bakeLiveConstantsOnCook = true`·`trimAttributes = false`·`trimAttributesOnCook = true`·`ignoreParticleReadsForTrim = false`·`compressAttributes = false`·`disableDebugSwitches = false`·`disableDebugSwitchesOnCook = true`(UE `UNiagaraSystem` 생성자 기본값 — 4.2절 표의 "기본 켬"은 쿠킹 때 값이다).
- `PlumeLwcTileUpdateMode`: `ResetSimulation`·`Rebase`·`RebaseOrResetSimulation`. 시스템 필드는 Optional이고 비면 프로젝트 설정 값(11.9절)이다(UE `TOptional<ENiagaraLwcTileUpdateMode>`).
- `PlumeEmitterMode`: `Standard`·`Analytic`. `PlumeBoundsMode`: `Dynamic`·`Fixed`·`Programmable`. `PlumeInterpolatedSpawnMode`: 4.4절 셋. `PlumeSimTarget`·`ParticleAllocationMode`(PU2)는 리플렉션 enum으로 바꾼다.

### 4.11.3 클래스

모든 자산은 `Asset`을 상속한다(UE `UObject` 자산). 버전을 가진 데이터는 자산 안의 하위 객체다(UE의 버전 struct 배열 대신 — 버전 데이터가 스크립트·렌더러 객체를 소유하므로 Rocks에서는 객체가 맞다, PUD49).

| 클래스 | 필드(이 단계) |
|---|---|
| `PlumeSystem` | `emitters: StructRefArray<PlumeEmitterSlot>`, `systemSpawn`·`systemUpdate: ObjectRef<PlumeScript>`, `userParameters` + `userParameterObjects`, `scaleProfile: ObjectRef<PlumeScaleProfile>`, `fixedBounds: Optional<Box<double>>`, `initialStreamingBounds: Optional<Box<double>>`, `warmup`, `determinism`·`randomSeed`, `fixedTick: Optional<float>`(값을 켤 때 기본 0.01667), `supportLargeWorld = true`, `lwcTileUpdateMode: Optional`, `renderOverrides`, `requireCurrentFrameData = true`, `maxPoolSize = 32`, `compiled: BulkDataRef`(4.11.4절). 편집: `graph`·`graphLayout`(시스템 그래프 — 시스템 생성·갱신 출력 노드와 `Plume.EmitterRef`, PU4e2에서 더함, PUD81), `cookOptions`(쿠킹 입력 — 실행은 다듬은 결과만 읽는다), `inlineScripts: ObjectRefArray<PlumeScript>`, `libraryVisibility`(UE 기본 `Unexposed`) |
| `PlumeEmitterSlot`(struct) | `id: Guid`, `name: Name`, `enabled = true`, `mode`, `emitter: ObjectRef<PlumeEmitter>`(시스템 안 복사본 — 시스템 패키지의 하위 객체), `emitterVersion: Guid`, 편집 `isolated` |
| `PlumeEmitter` | `versions: ObjectRefArray<PlumeEmitterVersion>`, `exposedVersion: Guid`, `versioningEnabled = false`(UE `bVersioningEnabled`), 편집 `libraryVisibility`·`category`·`description`·`keywords` |
| `PlumeEmitterVersion` | 4.4절 표에서 4.11.1절에 미룬 것을 뺀 전부: `version`·`deprecated`·`deprecationNote`·`simTarget`·`localSpace`·`determinism`·`randomSeed`·`interpolatedSpawn`·`boundsMode`·`fixedBounds: Optional<Box<double>>`·`persistentIds`·`allocation`·`preAllocationCount`·`maxGpuSpawnPerFrame`·스크립트 넷(`ObjectRef<PlumeScript>`)·`renderers: ObjectRefArray<PlumeRendererProperties>`·`emitterDependencies: Array<Guid>`. 편집: `changeNote`·`upgradeHook: Name`·`attributesToPreserve: Array<Name>`·`parent: SoftObjectRef<PlumeEmitter>`·`parentVersion: Guid`·`parentAtLastMerge: ObjectRef<PlumeEmitter>`·`graph`·`graphLayout`(NodeGraph 문서)·`inlineScripts`·`summaryView` |
| `PlumeScript` | `role`. 편집: `liveConstants: Array<PlumeStoredParameter>`(단계 스크립트의 즉시 상수·static 값 — UE `RapidIterationParameters`, PU4e2에서 더함), `versions: ObjectRefArray<PlumeScriptVersion>`, `exposedVersion: Guid`, `versioningEnabled = false`(UE 스크립트 버전 데이터는 전부 편집 전용 — 실행은 시스템 컴파일 결과만 읽는다) |
| `PlumeScriptVersion` | 모두 편집: `version`·`changeNote`·`deprecated`·`deprecationRecommendation: SoftObjectRef<PlumeScript>`·`category`·`description`·`keywords`·`libraryVisibility`·`suggested`(노드 메뉴 검색 맨 위 분류 — UE `bSuggested`, 06.12.17절)·`moduleUsageMask: uint32`(모듈이 들어갈 수 있는 단계 — 역할 bit, 기본 입자 생성·보간 생성·갱신·이벤트·시뮬레이션 단계, UE 기본과 같다)·`moduleDependencies: Array<PlumeModuleDependency>`·`providedDependencies: Array<Name>`·`conversionUtility: Name`·`inputRenames: Array<PlumeInputRename>`(16.9절 이름 대응표)·`inlineFormat: Array<String>`·`numericOutputTypeSelection`(기본 `Largest`)·`deprecationNote`·`experimental`·`experimentalNote`·`usageNote`(UE `DeprecationMessage`·`bExperimental`·`ExperimentalMessage`·`NoteMessage` — 9.21.14절 PUD392)·`variables: Array<PlumeScriptVariable>`(스크립트 변수 기본값 모드·binding — 6.12.16절 PU4f2c1, 나머지 메타데이터는 PU17)·`graph`·`graphLayout` |
| `PlumeRendererProperties` | 추상. `enabled = true`, `platforms`는 PU12, 렌더러 공통 필드(`sortOrderHint`·`motionVectorSetting`·`allowInCullProxies`·`enabledBinding`)는 PU6a(10.12.2절) |
| `PlumeParameterCollection` | `collectionNamespace: Name`, `parameters` + `parameterObjects`, `sourceMaterialCollection: SoftObjectRef<Asset>`(머티리얼 컬렉션 타입은 연결하는 PU11에서 좁힌다), `defaultInstance: ObjectRef<PlumeParameterCollectionInstance>` |
| `PlumeParameterCollectionInstance` | `collection: ObjectRef<PlumeParameterCollection>`, `overrides` + `overrideObjects` |
| `PlumeParameterLibrary` | `parameters: Array<PlumeLibraryParameter{id: Guid, name, type: Name, description: Text, defaultValue: Array<uint8>}>`, `promoteToTopInAddMenus`, `menuSortOrder: int32`. 편집 데이터 전용 자산이지만 패키지는 에디터 형식으로만 쓴다(쿠킹 없음) |
| `PlumeScaleProfile` | `updateFrequency`(SpawnOnly·Low·Medium·High·Continuous, UE 기본 `SpawnOnly`)·`cullReaction`(`Kill`·`KillAndClear`·`Asleep`·`AsleepAndClear`·`Pause` — UE `Deactivate`·`DeactivateImmediate`·`DeactivateResume`·`DeactivateImmediateResume`·`PauseResume`, 기본 `KillAndClear`)·`significance`(None·Distance·Age, UE `SignificanceHandler` 기본 없음 = `None`)·`allowCullingForLocalPlayers = false` |
| `PlumeChannel` | `variables: Array<PlumeChannelVariable{name, type: Name}>`, `visibility`(Game·Cpu·Gpu bit, 기본 전부)·`maxElementsPerFrame: int32`·`keepPreviousFrameData = true`·`enforceTickGroupReadWriteOrder = false`(UE 기본, 마지막 쓰기 틱 그룹은 PU11) |
| `PlumeRecording` | `layoutHash: ContentHash`(13.1절 재생 검사), `startTime`·`frameInterval: float`·`frameCount: int32`, `attributeCaptureMode`(`All`·`RenderingOnly`·`ExplicitAttributes` — UE와 같이 기본 `All`), `explicitAttributes: Array<Name>`, `frames: BulkDataRef`(내용 형식은 PU13) |
| `AnalyticEmitterTemplate` | `allowedModules: Array<Name>`(모듈 종류 이름 — 종류 표는 PU14) |
| `PlumeValidationRuleSet` | `rules: Array<InstancedStruct<PlumeValidationRule>>`(빈 추상 기반 struct, 원소는 PU23) |

자산 사이 참조는 강한 참조(`ObjectRef`)가 쿠킹 의존이고, 편집 전용 관계(상속 부모·폐기 대체 추천)는 `SoftObjectRef`다(부모 이미터를 쿠킹에 끌어들이지 않는다 — UE도 `VersionedParent`는 편집 전용).

사람이 읽는 문구 필드(`changeNote`·`deprecationNote`·`category`·`description`·`keywords`, 라이브러리 매개변수·모듈 의존의 `description`)는 `Text`다(현지화 3.5절, UE `FText`와 같다). 저장은 Text의 영속 형식(키·원문)이다.

### 4.11.4 컴파일 결과 형식 틀

`PlumeSystem.compiled` bulk는 `PlumeCompiledFormat`이 읽고 쓴다. 이 단계는 틀만 정하고 각 구역 내용은 PU4(CPU)·PU9(GPU)가 채운다.
- 머리: magic `PLMC`(4 byte), `formatVersion: uint32`(PU3a 1, 구역 내용을 정한 PU4e3부터 2 — 바뀌면 TestContent 재쿠킹), 구역 수 `uint32`, 그다음 구역 표(구역마다 `kind: uint32`·`offset: uint64`·`size: uint64`), 그다음 구역 본문(각 8 byte 정렬). 모두 little-endian.
- 구역 종류(4.6절 표와 같은 순서): `SystemScripts = 1`·`EmitterScripts`·`ParticleLayouts`·`SystemLayout`·`ParameterLayouts`·`PortBindings`·`LiveConstants`·`RendererBindings`·`Stats`(9), PU5g3(형식 6)의 `EventGenerators` 10·`EventHandlers` 11·`EmitterOrder` 12(08.21.4절), PU7d1(형식 7)의 `StaticVariables` 13(10.17.2절), PU8c1(형식 9)의 `PortSources` 14(9.9.4절 — `PlumeCompiledSectionCount` 14). PU8b2(형식 8)는 `PortBindings` 6의 내용을 정했다(9.8.8절).
- 머리 마지막 `uint32`는 예약 칸이고 0이다.
- 읽기 검사: 머리 크기 부족·magic 다름·예약 칸이 0 아님·구역 표가 파일 밖·구역이 파일 밖이거나 겹침·크기 0 구역(빈 구역은 표에 넣지 않는다)·같은 종류 둘 → `CorruptData`, 버전 다름 → `Unsupported`(SoundGraph 프로그램 형식과 같은 관례), 모르는 종류 → `CorruptData`. 오류는 원인 칸을 담은 Error 로그(쿠킹 결과를 읽지 못하면 시스템은 활성되지 않는다 — 조용한 대체 없음).
- 쓰기: 구역을 종류 순으로 쓰고 빈 구역은 표에 넣지 않는다. 모르는 종류·같은 종류 둘은 Error 로그와 `InvalidArgument`다. `PlumeCompiledSections::Get`은 알려진 종류만 받는다(assert). 같은 입력은 같은 byte다(쿠킹 결정성).

### 4.11.5 PU3a 시험

- 클래스마다: 새로 만들기(추상 기반은 `Unsupported`), 기본값이 UE 값인지.
- 저장 왕복: 시스템(이미터 슬롯 둘·스크립트·렌더러 없음·User 매개변수 Float·Vec3·Position·Object·DataPort 각 하나·Optional 필드 채운 것과 빈 것), 이미터(버전 둘·노출 버전), 스크립트(버전·의존 목록·이름 대응표), 나머지 여덟 자산을 에디터 패키지로 쓰고 다른 Registry에 읽어 필드가 같은지. 편집 전용 필드는 `ROCKS_WITH_EDITOR_DATA`일 때만 본다.
- 매개변수 저장·읽기: 저장소 → 배열 → 저장소 왕복(내장 타입 전부·등록 enum·struct), 모르는 타입·값 크기 다름·객체 표 부족·bool 값·enum 값·이름 겹침(저장소·목록)·결합 있는 저장소·다른 pool 토큰(이름·타입)이 각각 오류이고 저장소가 그대로인지(매개변수 수와 기존 값).
- 컴파일 결과 형식: 왕복, 같은 입력 같은 byte, 검사 실패 경우마다 한 시험.
