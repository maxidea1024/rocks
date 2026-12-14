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
| `renderOverrides` | 그림자·decal 수용·custom depth·stencil·반투명 정렬 우선순위·거리 offset의 Optional 묶음 | `bOverride*` 묶음 | Optional 하나로 표현(UE의 bool 쌍 대신) |
| `requireCurrentFrameData` | bool | `bRequireCurrentFrameData` | false면 렌더가 이전 프레임 데이터를 써서 tick과 겹친다 |
| `maxEmitterImportance` | enum | `MaxEmitterImportance` | 이미터 중요도 상한 |
| `bakerSettings` | `PlumeBakerSettings` | `BakerSettings` | 13.4절 |
| `inlineScripts`(편집) | `Array<PlumeScript>` | `ScratchPadScripts` | 인라인 모듈 |
| `editorData`(편집) | `PlumeSystemEditorData` | `EditorData` | 개요 그래프 배치·스택 접힘·타임라인 범위·메모 |
| `parameterLibraries`(편집) | 구독 목록 | `ParameterDefinitionsSubscriptions` | 4.8절 |
| `messages`(편집) | 메시지 저장소 | `MessageStore` | 사용자가 닫은 경고 기억 |
| `cookOptions` | `{bakeLiveConstants, trimAttributes, compressAttributes, disableDebugSwitches}` + 각각 "쿠킹 때만" | `bBakeOutRapidIteration*`·`bTrimAttributes*`·`bCompressAttributes`·`bDisableDebugSwitches*` | 6.7절 |
| `compiled`(쿠킹) | `CompiledSystem` | `SystemCompiledData`·`ScriptRuntimeCookedDataMap` | 4.6절 |

## 4.3 `EmitterSlot`

`{ id: Guid, name: Name, enabled: bool, mode: {Standard, Analytic}, emitter: 내장 PlumeEmitter 버전 데이터 | AnalyticEmitter, isolated(편집) }`. 이름은 시스템 안에서 고유하다(바꾸면 그 이름을 쓰는 매개변수 `Emitter.<이름>`·포트 참조를 컴파일러가 다시 묶는다 — UE `SetName`과 같다). 데이터셋 식별은 이름이 아니라 id로 한다(UE 주석의 "HACK" 해소, PUD10).

## 4.4 `PlumeEmitter`와 버전 데이터

`PlumeEmitter`는 버전 목록 `Array<EmitterVersionData>`와 노출 버전 번호를 가진다(UE `FNiagaraVersionedObject`). 버전 데이터 필드는 다음과 같다.

| 필드 | UE | 설명 |
|---|---|---|
| `version`·`changeNote`·`deprecated`·`deprecationNote` | `Version`·`VersionChangeDescription`·`bDeprecated`·`DeprecationMessage` | 버전 정보 |
| `upgradeHook` | `UpdateScriptExecution`·`PythonUpdateScript`·`UpdateUtilityClass` | C++ 등록 변환 함수 이름(16.9절, PUD31) |
| `simTarget` | `SimTarget` | `Cpu`·`Gpu` |
| `localSpace` | `bLocalSpace` | 8.9절 |
| `determinism`·`randomSeed` | 같음 | 8.10절 |
| `interpolatedSpawn` | `InterpolatedSpawnMode` | UE `ENiagaraInterpolatedSpawnMode`(`NI/Public/NiagaraCommon.h:232`) 그대로: `NoInterpolation`(새 입자는 첫 프레임 갱신 스크립트를 건너뜀)·`RunUpdateScript`(생성 뒤 갱신도 실행, 값 보간 없음)·`Interpolation`(생성 시점에 부분 갱신) — 8.5절 |
| `gpuAlwaysRunUpdate` | `bGpuAlwaysRunParticleUpdateScript` | GPU에서 새 입자에도 갱신 스크립트 실행 |
| `importance` | `Importance` | 규모 판정 가중 |
| `boundsMode`·`fixedBounds` | `CalculateBoundsMode`·`FixedBounds` | `Dynamic`(CPU만 — GPU에 고르면 컴파일 오류, 조용히 Fixed로 바꾸지 않는다)·`Fixed`·`Programmable` |
| `persistentIds` | `bRequiresPersistentIDs` | 8.6절 |
| `allocation`·`preAllocationCount` | `AllocationMode`·`PreAllocationCount` | `AutomaticEstimate`·`ManualEstimate`·`FixedCount` |
| `maxGpuSpawnPerFrame` | `MaxGPUParticlesSpawnPerFrame` | GPU 생성 상한 |
| `emitterSpawn`·`emitterUpdate`·`particleSpawn`·`particleUpdate` | 4개 script props | 단계 스크립트 |
| `eventHandlers` | `EventHandlerScriptProps` | `{script, mode, spawnNumber, maxEventsPerFrame, sourceEmitterId, sourceEventName, randomSpawnNumber, minSpawnNumber, updateAttributeInitialValues}` |
| `simStages`·`simStageLoops` | `SimulationStages`·`SimStageExecutionLoops` | 8.8절 |
| `renderers` | `RendererProperties` | 10장 |
| `rendererBindings` | `RendererBindings` | 렌더러가 읽는 매개변수 |
| `attributesToPreserve` | `AttributesToPreserve` | 다듬기 예외 |
| `platforms`·`scaleOverrides` | `Platforms`·`ScalabilityOverrides` | 11장 |
| `emitterDependencies` | `EmitterDependencies` | 포트가 다른 이미터를 읽을 때 순서 |
| `parent`·`parentAtLastMerge`(편집) | `VersionedParent`·`VersionedParentAtLastMerge` | 상속(16.8절) |
| `graphSource`(편집) | `GraphSource` | 이미터 그래프(NodeGraph 문서) |
| `inlineScripts`·`parentInlineScripts`(편집) | `ScratchPads`·`ParentScratchPads` | 인라인 모듈 |
| `editorData`(편집) | `EditorData` | 스택 접힘·요약 보기 배치 |
| `summaryState`(편집) | `AddEmitterDefaultViewState` | 시스템에 넣을 때 요약 보기 여부 |

시스템에 이미터를 넣으면 UE처럼 **복사**한다. 원본 이미터 자산은 부모가 되고 복사본은 `parent`를 기억한다. 부모가 바뀌면 편집기가 병합을 제안한다(16.8절).

## 4.5 `PlumeScript`

| 필드 | UE | 설명 |
|---|---|---|
| `role` | `Usage` | `ScriptRole` 13값 |
| 버전 목록 | `FVersionedNiagaraScriptData` | 모듈·함수·동적 입력만 버전을 가진다 |
| `graph`(편집) | `Source` | NodeGraph 문서(PlumeSchema) |
| `category`·`description`·`keywords`·`libraryVisibility` | 같음 | 라이브러리 공개 범위 `Unexposed`·`Library`·`Hidden` |
| `moduleDependencies` | `RequiredDependencies` | `{id, type: PreDependency/PostDependency, scriptConstraint, requiredUsage, description}` — 스택이 "이 모듈 앞에 X가 필요" 경고와 고침을 낸다 |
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
| `rendererBindings` | 렌더러별 속성 offset |
| `stats` | 연산 수·register 수·메모리 추정(편집기 통계 탭이 같은 값을 보인다) |
| `formatVersion` | 형식 버전. 바뀌면 TestContent 재쿠킹(메모리 "Sandbox TestContent recook") |

바이트 형식은 little-endian 정규 바이트이고, 쿠킹 키는 그래프 의미 해시 + 컴파일러 버전 + 플랫폼 + 품질 판정 입력이다(6.8절). 콘텐츠 해시는 `ContentHash`(BLAKE3-256)를 쓴다.

## 4.7 `PlumeParameterCollection`

`{ namespace: Name, parameters: Array<{name, type, default}>, sourceMaterialCollection: Optional<ObjectRef<MaterialParameterCollection>> }`. 컬렉션 값은 `NPC.<컬렉션 이름>.<매개변수>` 이름공간으로 스크립트가 읽는다(UE `NPC.`). 머티리얼 컬렉션과 연결하면 같은 값을 머티리얼도 본다. 인스턴스 자산은 값 override만 가진다. 월드는 컬렉션마다 기본 인스턴스 하나를 가진다(12.5절).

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
