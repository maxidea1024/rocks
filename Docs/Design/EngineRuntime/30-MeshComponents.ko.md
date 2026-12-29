# 엔진 런타임 — 30. 메시 컴포넌트 데이터(D2b)

[목차](README.ko.md)

## 30. 메시 컴포넌트 데이터(D2b)

설계일 2026-11-25. [24장](24-ComponentData/README.ko.md) 데이터 먼저 묶음에서 StaticMesh 에셋(MA2b — [메시·애니메이션 에셋](../MeshAnimationAssets/13-Stages.ko.md))을 기다리던 D2b다(24.3.1절, ERD39). 기준은 24.1절과 같다: UE 5.8 속성·기본값·단위·Mobility 규칙을 리플렉션 영속 필드로 넣고(`ROCKS_PROPERTY(ReadOnly)`, 변경은 setter), 순수 계산만 구현하고, 시스템(렌더 proxy RS1·충돌 CR16·메시 로드)은 붙이지 않는다. UE 경로 약어: `E/` = `Engine/Source/Runtime/Engine/`(UE 5.8.4).

### 30.1 모듈과 에셋 참조

- 모듈은 새 `WorldIntegration`(`Engine/Source/Runtime/WorldIntegration`, 3절)이다. World는 에셋 모듈을 참조하지 않는다(3절 `World` 행). 메시 컴포넌트는 `StaticMesh`(Mesh 모듈)와 `MaterialBase`(Material 모듈)를 기대 타입으로 쓰므로 World 위 모듈에 둔다. 의존은 공개 World·Mesh·Material이다. Texture·RenderBase는 텍스처 렌더 캐시(SM8 — [렌더 기반](../RenderBase/18-ScreenMilestone.ko.md) 18.5절 8항)가 더했다.
- **World 객체 → 에셋 참조는 `SoftObjectRef`다**([엔진 구현 계획](../EngineImplementationPlan.ko.md) 638행 "World 객체 → 에셋은 Soft 참조, 런타임 보유는 AssetLease"). World 객체는 World Registry에, 에셋 객체는 에셋 Registry에 있어 `ObjectRef`(같은 Registry 안 강한 간선)로 가리킬 수 없다(다른 Registry handle은 WrongContext — ReflectionExtensions 쓰기 검증). 저장 wire는 `SoftObjectReference`(AssetId 16 byte + 객체 경로)다.
  - UE는 `TObjectPtr<UStaticMesh>`(하드 참조 — 레벨과 함께 로드)다. Rocks의 "함께 로드"는 로드 시스템 몫이다: 컴포넌트 시작 준비 hook(CR4 `IsReadyToStart` — 17.4절)이 메시 lease를 기다리고, 쿠킹은 레벨의 soft 참조를 의존으로 센다. 둘 다 메시 로드·렌더 연결 단계에서 붙인다(30.6절).
  - 런타임 보유(AssetLease)와 로드된 메시 객체로의 접근은 이 단계에 없다. 대신 로드 시스템이 메시를 붙일 때 부를 **로드 정보 사본**(30.3절 `ApplyLoadedMeshInfo`)을 둔다: 확장 bounds와 머티리얼 슬롯 수만 값으로 복사하고 에셋 객체 포인터는 쥐지 않는다(Registry 수명이 다르다).
- 파일 배치(24.1절 규칙): `Public/WorldIntegration/Components/`(`MeshComponent.h`·`StaticMeshComponent.h`)와 `Public/WorldIntegration/Actors/`(`StaticMeshActor.h`), `Private/`도 같은 폴더다. 리플렉션 등록은 `RegisterWorldIntegrationTypes`(생성 집계 — World·Mesh·Material 타입도 함께)다.
- World의 공용 도우미 둘을 공개 헤더로 옮긴다(동작 불변 이동 — World 밖 컴포넌트 모듈이 같은 규칙을 쓴다): `World/ComponentValueChecks.h`(`rocks::component_checks`), `World/ActorRootSetup.h`(`rocks::actor_root_setup::PrepareRoot<T>` — Prefab PF1e가 선언 subobject로 바꾸며 지웠다, 2026-11-29).

### 30.2 MeshComponent

`MeshComponent`(Abstract) : `PrimitiveComponent`(UE `UMeshComponent` — `E/Classes/Components/MeshComponent.h`). 생성자(`E/Private/Components/MeshComponent.cpp:27`)는 `castShadow`·`useAsOccluder`를 켠다(24.3.3절 표의 "메시 계열이 켠다"). `bCanEverAffectNavigation`은 내비게이션 체계 몫이다(24.3.8절).

| 필드 | 기본 | 뜻 |
|---|---|---|
| `overrideMaterials` | 빈 배열 | 슬롯별 머티리얼 override(`Array<SoftObjectRef<MaterialBase>>`, UE `OverrideMaterials`). null 원소 = 메시 슬롯 머티리얼 |
| `overlayMaterial` | null | 메시 전체에 겹쳐 그리는 머티리얼(UE `OverlayMaterial`) |
| `overlayMaterialMaxDrawDistance` | 0 (cm) | overlay 최대 거리. 0이면 primitive 최대 거리로 culling한다(UE 주석) |
| `materialSlotsOverlayMaterial` | 빈 배열 | 슬롯별 overlay override(UE 5.8 `MaterialSlotsOverlayMaterial`). 없거나 null이면 전체 overlay → 메시 슬롯 overlay 순 |

setter(24.3.5절처럼 Mobility를 보지 않는다 — UE `SetMaterial`·`SetOverlayMaterial`에 `AreDynamicDataChangesAllowed`가 없다):
- `SetMaterial(index, material)`: index < 0 또는 ≥ `StaticMeshMaxMaterialSlots`(65535 — 메시 슬롯 상한)면 `InvalidArgument`. 같은 값이면 아무것도 하지 않는다. 배열이 짧으면 null로 늘린다(UE `AddZeroed` — `MeshComponent.cpp:76`). 값 검증은 `SoftObjectRef::Validate`(실패 `InvalidArgument`), 할당 실패는 값 유지.
- `SetOverlayMaterial(material)`, `SetSlotOverlayMaterial(slot, material)`: 슬롯 판은 이미 있는 원소면 그대로 쓰고, 짧으면 배열을 slot + 1로 늘린다. UE는 늘릴 때만 `slot < GetNumMaterials()`(메시 슬롯 수)를 보고 아니면 조용히 무시한다(`:369`). Rocks는 늘릴 때의 상한을 virtual `SlotOverlayLimit()`로 둔다: 기반은 `NumMaterials()`(UE와 같다), StaticMeshComponent는 로드 정보가 있으면 슬롯 수, 없으면 메시 슬롯 상한이다(메시가 아직 로드되지 않은 편집 데이터를 거부하지 않는다 — 30.5절 한계). 상한 밖·slot < 0은 `InvalidArgument`(UE는 무시).
- `SetOverlayMaterialMaxDrawDistance(d)`: 비유한·음수는 `InvalidArgument`(UE는 검증 없음).
- 값이 바뀌면 Render 다시 보내기를 표시한다(UE `MarkRenderStateDirty`).
- 조회: `NumOverrideMaterials()`, `OverrideMaterial(index)`·`SlotOverlayMaterial(slot)`(범위 밖이면 `nullptr`, 원소가 null 참조면 그것을 가리킨다 — 메시 슬롯 값·전체 overlay를 쓴다는 뜻), `OverlayMaterial()`, `NumMaterials()`(virtual — 기반은 0(UE `UMeshComponent::GetNumMaterials`), StaticMesh는 로드 정보의 슬롯 수, 30.3절).
- 머티리얼 해석(override → 메시 슬롯 머티리얼, overlay 우선순위)은 메시 슬롯 머티리얼을 아는 렌더 proxy(RS1)가 한다. 지금은 override 쪽 데이터만 있다.

### 30.3 StaticMeshComponent

`StaticMeshComponent` : `MeshComponent`(UE `UStaticMeshComponent` — `E/Classes/Components/StaticMeshComponent.h`, 생성자 `E/Private/Components/StaticMeshComponent.cpp:200`). 기본 충돌 profile은 "BlockAllDynamic"이다(`:206` — `DefaultCollisionProfileName` 재정의, 이름 상수 `StaticMeshCollisionProfileName`). UE `bCanEverTick = false`는 Rocks Component 기본(Tick 꺼짐)과 같다.

| 필드 | 기본 | 뜻·범위 |
|---|---|---|
| `staticMesh` | null | 메시 에셋(`SoftObjectRef<StaticMesh>`) |
| `forcedLodModel` | 0 | 0 = 자동, n ≥ 1 = LOD n − 1 고정(UE `ForcedLodModel`). 음수 거부 |
| `minLod`·`overrideMinLod` | 0·거짓 | 컴포넌트 최소 LOD(켜졌을 때 메시 minLod 대신). 음수 거부 |
| `wireframeColorOverride`·`overrideWireframeColor` | (255, 255, 255, 255)·거짓 | wireframe 색 |
| `worldPositionOffsetDisableDistance` | 0 (cm) | 이 거리 밖에서 WPO를 끈다(0 = 끄지 않음). 음수 거부 |
| `evaluateWorldPositionOffset`·`worldPositionOffsetWritesVelocity`·`evaluateWorldPositionOffsetInRayTracing` | 참·참·거짓 | |
| `forceNaniteForMasked`·`disallowNanite`·`forceDisableNanite` | 모두 거짓 | 가상 기하(Nanite) 사용 조정 |
| `nanitePixelProgrammableDistance` | 0 (cm) | 이 거리 밖에서 가상 기하 pixel programmable 래스터를 끈다(0 = 끄지 않음). 음수 거부 |
| `overrideLightMapRes`·`overriddenLightMapRes` | 거짓·64 | lightmap 해상도 override. [4, 4096]의 4의 배수만 받는다(UE는 편집 뒤 `Max((v + 3) & ~3, 4)`로 올리고 ClampMax 4096 — `:1956`, 24.2.3절대로 Rocks는 거부) |
| `castDistanceFieldIndirectShadow`·`distanceFieldIndirectShadowMinVisibility` | 거짓·0.1 | [0, 1](UE는 UIMin·UIMax이고 proxy가 자른다 — StaticMeshSceneProxy.cpp:342. Rocks는 밖을 거부) |
| `overrideDistanceFieldSelfShadowBias`·`distanceFieldSelfShadowBias` | 거짓·0 | 0 이상(UE는 proxy가 `Max(…, 0)` — `:343`. Rocks는 음수를 거부) |
| `useSubDivisions`·`subDivisionStepSize` | 참·32 | 굽는 조명 세분(값 보존). step은 [1, 128](UE 편집 뒤 `Clamp(1, 128)` — `:2019`) |
| `useDefaultCollision` | 거짓 | 메시 BodySetup의 기본 충돌을 쓴다(StaticMeshActor가 켠다). `SetCollisionProfileName`이 끈다(UE `UStaticMeshComponent::SetCollisionProfileName` — `:2621`. Primitive의 profile setter가 성공 뒤 부르는 virtual hook `OnCollisionProfileNameSet`으로 한다 — 24.3.4절) |
| `sortTriangles`·`reverseCulling` | 거짓·거짓 | |
| `ignoreInstanceForTextureStreaming` | 거짓 | |
| `streamingDistanceMultiplier` | 1 | UE ClampMin 0. 음수·비유한 거부 |

setter:
- 필드마다 getter·setter(24.2.3절 규칙 — 거부는 `InvalidArgument`, 값 유지, 바뀌면 Render 다시 보내기).
- **Mobility**: `SetStaticMesh`만 UE `SetStaticMesh`(`:2370`)처럼 게임 초기화 뒤 Static이면 거부한다(`CheckDynamicDataChange("staticMesh", false)` — Warning `StaticComponentDataChanged`, 24.2.3절). UE의 다른 setter(`SetForcedLodModel`·`SetReverseCulling`·`SetEvaluateWorldPositionOffset` 등)는 Mobility를 보지 않는다. 24.3.5절과 같다.
- `SetStaticMesh(mesh)`: 같은 값이면 아무것도 하지 않는다(UE는 false를 돌려준다 — Rocks는 성공·무변경). 바뀌면 로드 정보를 버리고(30.3절 아래) bounds를 무효화한다.

로드 정보(native 런타임 상태 — 저장하지 않는다):
- 로드 사본은 `StaticMeshLoadInfo`다(33.5절 — 할당기 생성. 확장 bounds·슬롯 수, 물리 충돌 몫 — PhysicsModule 7.1.26절, RS0b가 렌더 필드를 더한다). `ReadStaticMeshLoadInfo(mesh, info)`가 에셋 범위 안에서 `StaticMeshExtendedBounds(mesh)`(Mesh — UE `GetBounds` = ExtendedBounds)와 슬롯 수(`materialSlots.Size()`)를 채운다.
- `ApplyLoadedMeshInfo(requested, info)`: 로드 시스템(33장)의 통지가 요청에 쓴 참조와 함께 부른다. requested가 null이거나 지금 `staticMesh`와 다르면 `InvalidArgument`(늦게 끝난 옛 요청이 새 메시에 옛 bounds를 붙이지 않게 — 값 유지). 맞으면 사본을 옮겨 넣고 bounds를 무효화한다. 에셋 객체를 쥐지 않는다. `ClearLoadedMeshInfo()`는 지운다. 둘 다 렌더 상태를 갱신하고(있으면 표시, 없고 원하면 다시 만들기) 물리 상태를 다시 만든다(없던 상태도 원하면 만든다 — 33.4절, UE `SetStaticMesh`).
- 로드 요청(33.3절, slot `StaticMeshAssetSlot` = 0): 등록에서 `staticMesh`가 null이 아니면 요청하고, 등록된 동안 `SetStaticMesh`(리플렉션 쓰기·undo는 setter `AssignStaticMesh`·Apply — 33.3절 1 ERD168)가 값을 바꾸면 옛 항목을 놓고 사본을 지운 뒤 새로 요청한다(null이면 놓기만). 해제에서 놓는다. 요청이 대기 중이면 `IsReadyToStart`가 거짓이다(ERD78).
- `HasLoadedMeshInfo()`, `LoadedMeshMaterialSlotCount()`. `NumMaterials()`는 로드 정보가 있으면 슬롯 수, 없으면 0이다(UE `GetNumMaterials` — 메시가 없으면 0).

bounds(UE `CalcBounds` — `:662`):
- 로드 정보가 있으면 지역 bounds = 메시 확장 bounds에 `boundsScale`을 곱한 것(상자 extent·구 반지름 — UE는 TransformBy 뒤 곱하지만 extent·반지름 변환이 extent에 선형이라 같다)을 `TryLocalBounds`로 준다. `Bounds()`가 월드 행렬로 옮기고, `CalcBounds(Transform)`은 같은 지역 bounds를 그 Transform 행렬로 옮긴다(24.3.6절 `TransformComponentBounds`, Shape와 같다).
- 없으면 `TryLocalBounds`가 거짓 → 기본 `CalcBounds`(위치의 점, extent·반지름 0)다. UE의 메시 없음 결과와 같다.

### 30.4 StaticMeshActor

`StaticMeshActor` : `Actor`(UE `AStaticMeshActor` — `E/Private/StaticMeshActor.cpp:27`). `StaticMeshComponent` root를 선언 subobject `Root`(SpawnActor부터 있다 — [Prefab](../Prefab/07-Pf1ClassSubobjects.ko.md) 10.7절, PF1e 2026-11-29)로 갖는다(24.2.5절 규칙, 필드 `staticMeshComponent`). 기본값(`InitSubobjectDefaults` — UE 생성자):
- 충돌 profile "BlockAll"(`StaticMeshActor::StaticMeshActorCollisionProfileName`)
- Mobility Static
- `generateOverlapEvents` 거짓
- `useDefaultCollision` 참

조회 `StaticMeshComponentHandle()`(root — 뒤에 root를 바꾸면 그 handle이고 타입은 부르는 쪽이 확인한다). UE `SetCanBeDamaged(false)`(피해 체계), `bCanBeInCluster`(GC cluster), `bStaticMeshReplicateMovement`·`StaticMeshPhysicsReplicationMode`(네트워크), `NavigationGeometryGatheringMode`(내비게이션)는 그 체계 몫이다(30.5절).

### 30.5 들이지 않은 UE 속성(사유)과 한계

| UE | 사유 |
|---|---|
| `LODData`(인스턴스별 lightmap·정점 색)·`CachedStaticLighting`·`StaticMeshDerivedDataKey`·`LightmassSettings` | 굽는 조명·mesh paint 체계 |
| mesh paint(`bEnableVertexColorMeshPainting`·`MeshPaintTexture*`·`bOverride…MeshPaint…`)·material cache(`MaterialCache*`·`bWritesToMaterialCache`) | 해당 체계 |
| `StreamingTextureData`·`MaterialStreamingRelativeBoxes` | 텍스처 스트리밍 빌드 데이터(스트리밍 단계) |
| `bOverrideNavigationExport`·`bForceNavigationObstacle`·`bHasCustomNavigableGeometry` | 내비게이션 체계 |
| 편집기 전용(`SelectedEditorSection`·`SectionIndexPreview`·`bDisplayVertexColors`·`StaticMeshImportVersion` 등)·deprecated(`IrrelevantLights`·`bDisallowMeshPaintPerInstance`) | 편집기·레거시(하위 호환 금지) |
| `bEnableMaterialParameterCaching`·머티리얼 파라미터 캐시 | 머티리얼 인스턴스 런타임(MS 단계) |
| `BodyInstance.bAutoWeld`(StaticMeshComponent 기본 참) | 물리 body(CR16) |
| StaticMeshActor `SetCanBeDamaged`·`bCanBeInCluster`·`bStaticMeshReplicateMovement`·`StaticMeshPhysicsReplicationMode`·`NavigationGeometryGatheringMode` | 피해·GC cluster·네트워크·내비게이션 |

한계:
- 머티리얼 해석과 슬롯 overlay 정리(UE `CleanUpMaterialSlotsOverlayMaterial` — 메시 슬롯 수보다 긴 배열 자르기)는 메시 슬롯 정보가 있는 렌더 proxy 단계에서 한다. 로드 정보가 없을 때 받은 긴 슬롯 overlay 배열은 그때 잘린다.
- `forcedLodModel`·`minLod`는 범위를 메시 LOD 수로 자르지 않는다(UE도 쓰는 쪽이 자른다).
- 렌더 장면은 정적 메시를 `RenderLod()`로 그린다. 고정 값이 있으면 그 LOD(메시 LOD 수로 자름), 자동이면 화면 크기로 고른 LOD다(30.9절).

### 30.6 시스템 연결

- 메시 로드: [33장](33-ComponentAssetLoad.ko.md) 컴포넌트 에셋 로드가 한다(PH6c1). 쿠킹은 레벨 패키지의 soft 참조를 쿠킹 대상 의존으로 센다(AssetSystem 10절 — 이 장 밖).
- 렌더 proxy(RS1): 머티리얼 해석·LOD 선택·WPO·가상 기하 플래그를 쓴다.
- 충돌(CR16): 메시 단순 충돌·`useDefaultCollision`.

### 30.7 결정·시험

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ERD60 | World → 에셋 참조 | `SoftObjectRef` 영속 필드, 런타임 보유·로드는 로드 시스템 | 계획 638행, Registry가 달라 ObjectRef 불가 |
| ERD61 | 로드된 메시 값 | bounds·슬롯 수만 native 사본(`ApplyLoadedMeshInfo`) | 에셋 객체 수명과 분리, 데이터 먼저 |
| ERD62 | 슬롯 overlay 길이 | 있는 원소는 그대로 쓰고, 늘릴 때만 상한 — 로드 정보 있으면 UE 조건(슬롯 수 미만), 없으면 메시 슬롯 상한 | 로드 전 편집 데이터 거부 회피 |
| ERD63 | Mobility | `SetStaticMesh`만 Static 거부(Stationary는 된다), 나머지는 보지 않음 | UE setter |
| ERD64 | 늦은 로드 정보 | `ApplyLoadedMeshInfo`가 요청 참조와 지금 메시를 대조 | 메시 교체와 로드 완료의 순서 |

시험 `WorldIntegration/Tests/StaticMeshComponentTests.cpp`(`MeshComponent_` 접두):
1. MeshComponent·StaticMeshComponent 기본값(30.2·30.3절 표, 그림자·occluder 켬, profile "BlockAllDynamic").
2. 머티리얼 setter: 늘리기(null 채움)·같은 값 무변경·범위 밖 index·잘못된 soft 참조 값 유지, overlay 같은 값·null로 되돌리기, 슬롯 overlay(로드 정보 없음 = 상한까지, 있음 = 있는 원소는 쓰고 늘릴 때만 슬롯 수 미만), 거리 검증. 할당 실패 경로는 World 컴포넌트 시험에 실패 주입 할당기가 없어 시험하지 않는다(할당을 먼저 마치는 순서로 지킨다).
3. StaticMeshComponent setter 검증(음수·비유한·[0, 1]·lightmap [4, 4096] 4의 배수·step [1, 128]), profile setter가 `useDefaultCollision`을 끈다, `SetStaticMesh` Mobility(게임 World Static 거부 + 진단, Stationary·Movable 성공, 편집 World 성공), 다른 setter는 Static에서도 성공.
4. bounds: 로드 정보 없음 = 위치 점, `ApplyLoadedMeshInfo`(에셋 Registry에서 만든 StaticMesh — 확장 bounds)·회전·비균일 scale·`boundsScale` 손계산 대조, `CalcBounds(Transform)`, 요청 참조 불일치·null 거부, `SetStaticMesh`·`ClearLoadedMeshInfo`가 정보와 캐시를 지움, `NumMaterials`.
5. StaticMeshActor root·profile "BlockAll"·Static·overlap 꺼짐·useDefaultCollision, 선언 root(Spawn 전 메시 지정·root 교체 뒤 접근자·저장·편입 왕복 — PF1e).
6. 리플렉션 형태(Abstract·base·필드 수)와 저장 왕복(soft 참조 AssetId·경로, override 배열 null 원소 포함).

### 30.8 표시·보조 컴포넌트 필드 편집(CR8)

[27.9절](27-EnvironmentComponents.ko.md)과 같은 길을 WorldIntegration의 작은 컴포넌트에 연다. 정적 메시는 [24.3.10절](24-ComponentData/24.3-Primitives.ko.md)에서 이미 열었고, skinned·skeletal 메시는 다음 단계다.

| 컴포넌트 | 필드 | `Apply` |
|---|---|---|
| 화살표, 빌보드 | 자기 필드 전부 | Render 다시 보내기 표시 |
| 절두체 | `texture`를 뺀 자기 필드 | Render 다시 보내기 표시 |
| 절두체 | `texture` | 없음(그리기에 아직 쓰지 않는다) |
| LOD 맞추기 | `numLods`, `componentsToSync`, `customLodMapping` | 대상 다시 찾기를 `Rebuild` 효과로 미룬다 |
| LOD 맞추기 | `forcedLod`, `minLod` | 없음(Tick이 읽는다) |
| 물리 애니메이션 | `strengthMultiplier` | 있는 constraint의 drive 다시 넣기를 `Rebuild` 효과로 미룬다 |
| `SkeletalMeshActor` | `shouldDoAnimNotifies` | 없음(쓸 때 읽는다) |

- 두 `Rebuild` 효과는 다른 컴포넌트나 물리를 부르므로 편집 중에 바로 하지 않는다. 실행 중 API는 지금처럼 바로 한다.
- 실행 중에는 Tick이 다시 찾기보다 먼저 올 수 있다. 줄어든 `customLodMapping`의 밖을 가리키는 대상은 그동안 대응 없이 LOD를 쓴다.
- LOD 맞추기의 다시 찾기가 실패하면 오류 코드를 Warning으로 남긴다.
- LOD 맞추기와 물리 애니메이션은 Scene 컴포넌트가 아니다. 그래서 `ApplyEditEffects`를 `SceneComponent`에서 `Component`의 virtual로 올리고, `World::FlushDeferredEditEffects`가 모든 컴포넌트에 부른다. 파생은 자기 비트를 처리하고 기반을 부른다.

**범위.** 실행 중 API가 거부하는 유한한 값은 가까운 끝으로 옮긴다.

| 필드 | 범위 |
|---|---|
| 화살표의 `arrowSize`·`arrowLength`, 화살표와 빌보드의 `screenSize` | 0.001 이상, 0.0001 이상 |
| 빌보드의 `u`·`ul`·`v`·`vl`, `opacityMaskRefVal` | 0 이상, 0–1 |
| 절두체의 `frustumAngle`, `frustumAspectRatio`, 두 거리 | 179.9 이하, 0.001 이상, 0 이상 |
| LOD 맞추기의 `numLods`, `forcedLod`, `minLod` | -1(대상에서 정함) 이상, -1(자동) 이상, 0 이상 |
| `customLodMapping`의 LOD | 0 이상 |
| `strengthMultiplier` | 0 이상 |

시험(`WorldIntegration/Tests`):

| 시험 | 보는 것 |
|---|---|
| `ComponentFieldEdit_EveryEditFieldHasASetter` | 다섯 컴포넌트의 `Edit` 필드가 모두 setter와 통지를 갖는다. 쓸 때 읽는 필드를 빼면 `Apply`도 갖는다 |
| `ComponentFieldEdit_VisualizersClamp` | 범위 밖 값 |
| `ComponentFieldEdit_SkeletalMeshActorNotifies` | 액터 필드의 편집과 undo |
| `WorldIntegration_RenderSceneSendsVisualizers` | 화살표 길이의 편집과 undo가 다음 프레임에 보인다 |
| `ComponentFieldEdit_LodSyncRefreshesAfterTheFlush` | 편집과 undo의 LOD 수가 다음 편집 효과에서 바뀐다. 음수 LOD |
| `PhysicalAnimation_EditedStrengthScalesTheDrives` | 배율을 0으로 편집하면 붙들던 body가 떨어지고 undo하면 머문다. 음수 배율은 0이 된다 |

### 30.9 화면 크기로 고르는 LOD(ML)

쿠킹은 LOD마다 `screenSize`를 만들지만, 이 절 전에는 렌더 장면이 그 값을 읽지 않아 정적·스킨 메시가 늘 LOD 0으로 그려졌다. 이 절이 그 선택을 정한다. 렌더링 세션이 렌더러에 예정된 작업이 없음을 확인하고 이 자리를 정했다(2026-12-27).

UE 근거는 `Engine/Private/SceneManagement.cpp`(`ComputeBoundsScreenRadiusSquared`·`ComputeStaticMeshLOD`), `StaticMeshSceneProxy.cpp`(`ClampedMinLOD`·`GetLOD`·`GetLODMask`), `SkeletalRender.cpp`(`UpdateMinDesiredLODLevel`)이다.

#### 30.9.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| ML1 | 선택 함수와 설정, 로드 사본의 LOD 화면 크기, 정적 메시 컴포넌트의 최소 LOD·고정 LOD 규칙 | — |
| ML2 | 렌더 장면이 정적 메시 LOD를 고름 | ML1 |
| ML3 | 렌더 장면이 스킨 메시의 원하는 LOD를 주고, 새 LOD를 미리 올림 | ML1 |
| ML4 | 메시 편집기 미리보기의 "LOD Auto"가 이 선택을 따름 | ML2·ML3 |
| ML5 | LOD가 바뀌어도 장면의 행을 유지하는 교체(30.9.5절). 렌더러의 스펙과 구현은 렌더링 세션이, 카드용 LOD를 올려 넘기는 일은 WorldIntegration 쪽이 맡는다 | ML2, 렌더러의 교체 스펙 |

#### 30.9.2 선택식(ML1)

`WorldIntegration/Meshes/MeshLodSelection.h`의 순수 함수다. 화면 크기는 경계 구의 지름을 화면의 짧은 변에 견준 값이다.

1. **view 값**(`MeshLodView`): 카메라 위치, 투영 배율 `max(M00, M11) ÷ 2`, 원근인지, `lodDistanceFactor`, `forcedLod`. `ViewDesc`에서 만든다. 원근이면 `M00 = 1 ÷ tan(수평 화각 ÷ 2)`, 직교이면 `2 ÷ orthoWidth`이고, `M11 = M00 × 폭 ÷ 높이`다.
2. **화면 반지름의 제곱** = `(배율 × 구 반지름)² ÷ max(1, 거리²)`이다. 직교 투영은 거리를 0으로 본다.
3. **정적 메시:** 마지막 LOD부터 0까지 보며 `(screenSize × 크기 배율 ÷ 2)² > 화면 반지름²`인 첫 LOD를 고르고 최소 LOD보다 작지 않게 올린다. 맞는 것이 없으면 최소 LOD다. 크기 배율은 설정 `render.static_mesh.lod_distance_scale` × view의 `lodDistanceFactor`다.
4. **스킨 메시:** 마지막 LOD부터 1까지 본다. 지금 LOD보다 거칠지 않은 LOD(번호 ≤ 지금 LOD)는 문턱에 그 LOD의 `lodHysteresis`를 더한다. 맞는 것이 없으면 0이다. 화면 반지름에 설정 `render.skeletal_mesh.lod_radius_scale`(0.25–1로 자름)을 곱한다. UE처럼 `lodDistanceFactor`는 쓰지 않는다. 최소 LOD와 bias는 컴포넌트가 처리한다(38.7절).
5. **view가 여럿이면** view마다 고른 LOD 가운데 가장 작은 번호다. view가 하나도 없으면 앞 프레임에 고른 LOD를 그대로 둔다.

#### 30.9.3 정적 메시(ML1·ML2)

- `StaticMeshLoadInfo`가 LOD마다의 화면 크기, 데이터가 있는 첫 LOD, 메시 최소 LOD, Polyte가 있는지를 갖는다. 메시 최소 LOD는 스킨 메시와 같은 방법으로 대상 플랫폼의 값을 읽는다.
- **최소 LOD** = `clamp(overrideMinLod ? minLod : 메시 minLod, 데이터가 있는 첫 LOD, LOD 수 − 1)`이다.
- **`RenderLod()`의 차례:** `forcedLodModel > 0`이면 `clamp(forcedLodModel, 최소 + 1, LOD 수) − 1`이다. 아니면 렌더 장면이 고른 LOD를 최소와 마지막 사이로 자른 값이다. 아직 고르지 않았으면 최소 LOD다. 설정 `render.force_lod`가 0 이상이면 고정 LOD보다 먼저이고 `clamp(값, 최소, 마지막)`이다.
- **Polyte가 있는 메시**는 자동일 때 LOD 0에 머문다(최소 LOD가 더 크면 최소 LOD). Polyte는 LOD 0에만 있고 스스로 세밀함을 고른다. UE도 Nanite 메시에 LOD를 쓰지 않는다.
- **렌더 장면:** 그리는 정적 메시 가운데 자동이고 LOD가 둘 이상이며 Polyte가 없는 것만 표에 둔다. 항목은 경계 구, LOD 문턱, 최소 LOD, 지금 LOD다. 컴포넌트를 찾지 않고 표만 돌아 프레임마다 고른다. 메시·변환·LOD 설정이 바뀐 항목만 컴포넌트에서 다시 읽는다. 고른 LOD가 달라지면 컴포넌트에 적고 `MarkLodDirty`와 같은 길로 바꾼다. 새 LOD가 준비될 때까지 앞 LOD를 그린다([MeshEditor 13.3절](../MeshEditor/13-MX5SkeletalPreview.ko.md)).
- view는 지난 프레임의 것이다(`SetStreamingViews`와 같은 자리). LOD는 한 프레임 늦게 바뀐다. 처음 그리는 메시는 view를 알면 첫 준비 때 고른 LOD로 시작한다.
- **다시 그리지 않은 view.** 에디터의 viewport는 Realtime이 꺼지면 필요할 때만 그린다. 그 프레임의 view 목록에 없어도 앞 그림은 화면에 남아 있다. 이 view를 빼고 고르면 LOD가 바뀌고, 그 바뀜 때문에 viewport를 다시 그리면 LOD가 되돌아와 끝없이 오간다. 그래서 `SceneViewRegistry`가 이번에 채우지 않은 view를 `KeepLodView`로 알리고, 장면은 마지막에 그린 자리로 계속 고른다. 등록을 푼 view만 빠진다. view 목록을 새로 만들 메모리가 없으면 앞 목록을 그대로 쓴다.
- 고른 LOD를 올리지 못하면 그 거리에서 그리지 않는다(ERD246). 까닭은 메시 캐시가 알린다.

#### 30.9.4 스킨 메시(ML3)

- 공유 로드 사본(`SkinnedMeshShared`)이 LOD마다의 `screenSize`와 `lodHysteresis`를 `lodThresholds`에 갖는다.
- 렌더 장면이 프레임마다 원하는 LOD를 고른다. 컴포넌트가 최소 LOD와 bias를 적용해 그릴 LOD가 지금과 다르면, 먼저 그 LOD의 메시와 섹션 머티리얼을 올린다. **모두 준비된 뒤에** `SetDesiredLodFromRender`를 부른다. 컴포넌트는 다음 Tick에 LOD를 바꾸고 자세를 새 LOD로 구한다. 렌더 장면은 같은 프레임에 메시를 바꾼다. 그래서 자동 선택에서는 자세가 멈추지 않는다. UE도 올라와 있지 않은 LOD를 고르지 않는다.
- 기다리는 동안 원하는 LOD가 바뀌면 올리던 것을 놓고 새 LOD를 올린다. 지금 LOD로 돌아오면 놓기만 한다. 섹션 머티리얼이 바뀌면 새 머티리얼을 다시 기다린다. 올리기에 실패했거나 데이터가 없는 LOD는 고르지 않고 지금 LOD에 머물며 Warning을 한 번 낸다. 메모리가 모자라 요청하지 못하면 다음 프레임에 다시 한다.
- **알린 LOD를 컴포넌트가 아직 쓰지 않은 동안**(World가 멈췄거나 Tick 간격이 긴 때)에는 올린 것을 계속 쥔다. 그동안 다른 LOD는 올리지 않는다. 원하는 LOD가 지금 LOD로 돌아오면 알린 것을 거두고 놓는다. UE도 멈춘 World에서는 스킨 메시의 LOD를 바꾸지 않는다.
- **자세를 구한 적이 없는 메시**는 Tick을 기다리지 않고 렌더 장면이 바로 LOD를 바꾼다. 멈출 자세가 없기 때문이다. Tick하지 않는 레벨 에디터의 편집 World가 이 경우이고, UE도 레벨 뷰포트에서 스킨 메시의 LOD를 바꾼다(`bTickInEditor`).
- **leader를 따르는 메시:** leader가 바꾸려는 LOD에 맞춰 follower마다 새 LOD를 함께 올린다. 모두 준비된 뒤에 leader에게 알린다. 한 메시라도 준비되지 않으면 모두 기다린다. follower 하나가 실패하면 leader도 지금 LOD에 머문다.
- 아직 아무것도 그리지 않은 메시는 기다리지 않고 바로 고른다.
- 고정 LOD와 부착 부모를 따르는 LOD는 렌더 장면이 정하지 않으므로 그대로다. 새 LOD를 기다리는 동안 앞 LOD의 자세가 멈춘다.
- **Polyte로 그리는 메시**는 평가하는 LOD만 화면 크기로 고르고 LOD 0을 그린다([Polyte 8.1.1절](../Polyte/08-Skinned.ko.md)). 그리는 LOD가 바뀔 때만 자원을 올린다. leader는 자기와 follower의 그리는 LOD를 함께 본다.

#### 30.9.5 결정과 UE와 다른 점

| ID | 결정 | 근거 |
|---|---|---|
| ERD240 | 인스턴스마다 LOD 하나다. 여러 view 가운데 가장 자세한 LOD를 쓴다 | 렌더러의 인스턴스 행과 배치는 모든 view가 함께 쓴다. UE 정적 메시는 view마다 고른다 |
| ERD241 | 그림자, 광선 장면, 카드 캡처는 그 인스턴스의 LOD를 쓴다 | 위와 같다. 카드의 목표 화면 크기(Renderer 37.5g절 RDD43)는 ML5에서 다룬다 |
| ERD242 | 정적 메시에는 hysteresis가 없다 | UE와 같다 |
| ERD243 | dither 전환이 없다. 한 프레임에 바뀐다 | view마다 표본 둘을 그리는 배치가 필요하다 |
| ERD244 | Polyte가 있는 메시는 Polyte를 그리지 못하는 장치에서도 LOD 0(대체 메시)이다 | 그림은 맞지만 먼 메시도 대체 메시의 삼각형을 모두 그려 비용이 크다. UE는 이때 LOD를 고른다. 나중에 풀 때는 장치가 아예 그리지 못하는 경우(`PolyteCapsOf`, 시작할 때 정해짐)만 화면 크기로 고르고, view가 Polyte를 끈 경우는 LOD 0에 둔다 |
| ERD245 | 스킨 메시는 새 LOD를 올린 뒤에 바꾼다 | 자세와 천이 그리는 LOD를 따른다 |
| ERD246 | 정적 메시는 고른 LOD를 올리지 못하면 다른 LOD로 대신하지 않고 그리지 않는다 | 고정 LOD와 같은 규칙이다(MeshEditor 13.3절). 다른 LOD로 가리면 잘못 쿠킹한 LOD를 찾기 어렵다. 스킨 메시는 자세가 LOD를 따르므로 지금 LOD에 머문다 |

**LOD가 바뀌는 순간에 잃는 것.** 지금은 옛 인스턴스를 빼고 새 인스턴스를 넣는다. 그래서 바뀐 뒤 잠깐 다음이 끊긴다(렌더링 세션이 렌더러 코드로 확인, 2026-12-27).

- **거리장:** 새 LOD의 거리장이 가장 거친 mip부터 다시 올라오고, 그 상자만큼 전역 거리장을 다시 만든다.
- **Radia 카드:** 다시 만들고 다시 찍는다.
- **속도:** 이전 변환이 지금 변환과 같고 이전 skin 자세가 없다. 움직이는 메시는 바뀐 프레임에 물체의 움직임이 velocity에 없다.
- **광선 장면:** 새 LOD의 BLAS가 준비될 때까지 그 인스턴스가 TLAS에 없다. 그동안 광선 그림자, 반사, GI에서 빠진다.
- **경로 추적:** 누적을 처음부터 다시 시작한다.

ML5가 이것을 없앤다. 장면 변경 목록에 행을 유지한 채 메시와 섹션 머티리얼만 바꾸는 갱신을 더하고, 새 LOD의 BLAS가 준비된 뒤에 화면과 광선 장면을 함께 바꾼다. 거리장과 카드는 그리는 LOD와 따로 고정한다. 카드는 목표 화면 크기 0.15로 고른 LOD를 찍는다(Renderer 37.05g절 RDD43). 렌더러의 설계와 이쪽이 지킬 약속은 [Renderer 53.14절](../Renderer/53-FollowupStages/53.14-FU14-InstanceMeshSwap.ko.md)이다.

인스턴스 묶음(43장)과 레벨이 묶은 메시(PF9c)는 이 절에 없다. 같은 함수를 쓰되 인스턴스를 나누는 규칙은 그 장이 정한다.

#### 30.9.6 시험

- **ML1:** 손계산한 화면 크기(원근·직교, 가로·세로로 긴 화면, 거리 1 cm 미만), 문턱 바로 위와 아래, 크기 배율과 `lodDistanceFactor`, 여러 view의 최소, view 없음, hysteresis의 양쪽, 반지름 배율 자르기. 최소 LOD(메시 값, 컴포넌트 값, 빈 앞 LOD), 고정 LOD와 `render.force_lod`의 차례.
- **ML2:** 멀어지고 가까워질 때 LOD가 바뀜, 새 LOD가 준비될 때까지 앞 LOD를 그림, 컴포넌트가 움직이거나 메시·설정이 바뀌면 다시 고름, LOD 하나·고정·Polyte 메시는 고르지 않음, view가 없으면 그대로, 다시 그리지 않은 view가 남음, 바뀐 것이 없으면 packet에 변화가 없음.
- **ML3:** 올라오기 전에는 컴포넌트의 LOD와 자세가 그대로이고 계속 움직임, 올라온 뒤 한 프레임에 LOD와 행렬이 함께 바뀜, 기다리다 되돌아감, 다른 LOD로 바뀜, 올리기 실패, follower의 새 LOD까지 준비된 뒤 leader와 함께 바뀜, 메시를 바꾸거나(같은 LOD 번호로 이어지는 새 판 포함) 컴포넌트를 부수면 올리던 것을 놓음, 기다리는 동안 바뀐 머티리얼, Tick이 멈춘 동안 올린 것을 쥠, Tick하지 않는 World에서 바뀜, 데이터가 없는 LOD는 고르지 않음.
- **ML4:** 자동 LOD가 바뀌어도 섹션 표시가 남음. 카메라를 멀리하면 미리보기의 LOD 표시가 바뀌고, LOD를 고정하면 멈춤.
