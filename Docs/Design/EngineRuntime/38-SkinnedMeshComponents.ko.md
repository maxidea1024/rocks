# 엔진 런타임 — 38. skinned 메시 컴포넌트(CM7)

[목차](README.ko.md)

## 38. skinned 메시 컴포넌트(CM7)

설계일 2026-12-08. 컴포넌트 카탈로그 CM7([3장](../ComponentCatalog/03-RequiredComponents.ko.md) — `SkinnedMeshComponent`·`SkeletalMeshComponent`·`PoseableMeshComponent`·`LodSyncComponent`)이다. 선행인 애니메이션 런타임 CR19(AR1–AR6 — [애니메이션 런타임](../AnimationRuntime/README.ko.md))가 끝났다. 기준은 30장과 같다: UE 5.8 속성·기본값·단위를 리플렉션 영속 필드로 넣고(`ROCKS_PROPERTY(ReadOnly)`, 변경은 setter), 메시 로드는 33장 계약을 쓴다. 렌더 proxy(GPU skinning·morph 적용)는 렌더 세션 RS12 몫이고, 이 장은 RS12가 읽을 값(skinning 행렬 현재·이전, morph 가중치, LOD)을 컴포넌트에 둔다. physics asset·ragdoll은 CR16(물리 세션) 뒤이고 `PhysicalAnimationComponent`(CM14)는 그다음이다.

### 38.1 모듈과 배치

- 모듈은 `WorldIntegration`이다(30.1절 — UE도 같은 Engine 모듈). 공개 의존에 `Animation`(Skeleton·클립)과 `AnimationRuntime`(PoseSkeleton·skinning 출력)을 더한다. AnimationRuntime은 World를 모르므로 방향이 맞다.
- 파일: `Public/WorldIntegration/Components/`(`SkinnedMeshComponent.h`·`SkinnedMeshShared.h`·`SkeletalMeshComponent.h`·…), 열거형은 한 파일씩(`SkinCacheUsage.h`·`VisibilityBasedPoseTick.h`), `Actors/SkeletalMeshActor.h`. 시험 `Tests/SkinnedMeshComponentTests.cpp`(`SkinnedMesh_` 접두) 등.
- 메시 참조는 `SoftObjectRef<SkinnedAsset>`다(UE `TObjectPtr<USkinnedAsset> SkinnedAsset` — 30.1절 ERD60과 같은 까닭). 쿠킹된 skinned 에셋은 지금 `SkeletalMesh` 하나다. 로드 통지가 다른 `SkinnedAsset` 파생을 받으면 Warning을 남기고 사본 없이 둔다(조용한 대체 금지).
- 스켈레톤은 메시의 hard 참조(`SkeletalMesh::skeleton` — `ObjectRef`)라 메시와 함께 상주한다. 따로 요청하지 않는다(33.4절의 메시 슬롯 머티리얼과 같다).

### 38.2 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| CM7a | `SkinnedMeshComponent`(Abstract) 데이터(38.3절 표)·setter·기본값, 들이지 않은 속성(38.4절). 구체 타입 `SkeletalMeshComponent`를 빈 파생으로 함께 둔다(시험·편집 생성 — 필드는 CM7d) | — |
| CM7b | 메시 로드: 공유 값 `SkinnedMeshShared`(PoseSkeleton·LOD별 본 목록·inverse bind·morph·소켓), 메시 교체 초기화, bounds·슬롯 수·렌더 머티리얼 해석, 시작 준비(38.5절) | CM7a, 33장 |
| CM7c1 | pose 상태: component 공간 본 변환(참조 pose로 시작), 본·소켓 이름 질의(소켓 없으면 같은 이름 본 — UE), 월드 변환, 본 숨기기(38.6절) | CM7b |
| CM7c2 | Tick(PrePhysics — LOD 갱신), LOD 선택(UE 우선순위 — 38.7절), CVar `r.SkeletalMeshLODBias`, skinning 출력(현재·이전 행렬), morph 가중치 자리·`disableMorphTarget`·CVar `r.MorphTarget.MaxBlendWeight`. LodSync 자리(UE `ILODSyncInterface`) | CM7c1, AnimationRuntime 이전 칸 쓰기(38.7절 — AR 쪽 작은 단계) |
| CM7c3 | leader pose(가장 위 leader로 연결, 이름 본 표, 표 밖 본, 숨김·LOD·morph·bounds 따르기)(38.8절) | CM7c2 |
| CM7d | `SkeletalMeshComponent` 필드(38.9절 표)·`SkeletalMeshActor`, morph override API(UE `SetMorphTarget` — `USkeletalMeshComponent` 것) | CM7c3 |
| CM7e | 단일 클립 재생(UE `AnimationSingleNode`). CM7e1 클립 로드·binding, CM7e2 재생 상태·API·시간 진행·pose·커브 → morph, CM7e3 이벤트·보이기 기반 Tick 선택·숨은 본 빼기·follower 커브(38.10절) | CM7d |
| CM7f | `PoseableMeshComponent`(본 변환 직접 쓰기) | CM7c3 |
| CM7g | `LodSyncComponent`(컴포넌트 묶음 LOD 맞추기) | CM7c2 |
| (뒤) | physics asset override·body 기반 bounds·capsule 그림자·ragdoll(CR16), 애니메이션 그래프 모드, mesh deformer | 각 기능 |

렌더 RS12는 CM7c2 뒤에 붙을 수 있다(렌더 세션에 CM7c2 끝을 알린다). 그 전 CM7b가 렌더 머티리얼 해석과 bounds를 낸다.

### 38.3 SkinnedMeshComponent 데이터(CM7a)

`SkinnedMeshComponent`(Abstract) : `MeshComponent`(UE `USkinnedMeshComponent` — `E/Classes/Components/SkinnedMeshComponent.h:266` `abstract`·`config=Engine`, 생성자 `E/Private/Components/SkinnedMeshComponent.cpp:463`). 생성자 차이:
- 기본 충돌 profile "NoCollision"(`:476` — `DefaultCollisionProfileName` 재정의, 상수 `SkinnedMeshCollisionProfileName`).
- `canCharacterStepUpOn` = Owner(`:480`). `bCanEverAffectNavigation = false`는 내비게이션 체계 몫이다(24.3.8절).
- UE `bCanEverTick = true`·`TG_PrePhysics`·`bAutoActivate = true`: Tick은 할 일(LOD 갱신·follower 갱신 — UE `TickComponent` `:1848–1892`)이 생기는 CM7c2가 켠다(PrePhysics). 활성(`enabled`)은 기본 참이다.

| 필드 | 타입 | 기본 | 뜻·범위 |
|---|---|---|---|
| `skinnedAsset` | `SoftObjectRef<SkinnedAsset>` | null | 메시(UE `SkinnedAsset`). 경로 없는 대표 에셋만 요청한다(33.6절) |
| `skinCacheUsage` | `Array<SkinCacheUsage>` | 빈 배열 | LOD별 GPU skin cache 사용(`Auto` 0·`Disabled` 255·`Enabled` 1, UE `ESkinCacheUsage` 값 그대로). 짧으면 `Auto` |
| `forcedLodModel` | int32 | 0 | 0 = 자동, n ≥ 1 = LOD n − 1 고정(UE 1부터 세는 값 그대로 — 30.3절과 같다) |
| `minLodModel` | int32 | 0 | `overrideMinLod`일 때의 최소 LOD 요청(≥ 0 — 메시 최소보다 낮아지지 않는다, 38.7절) |
| `overrideMinLod` | bool | 거짓 | |
| `streamingDistanceMultiplier` | float | 1 | 텍스처 스트리밍 거리 배율(≥ 0) |
| `nanitePixelProgrammableDistance` | float | 0 (cm) | 0 = 끄지 않음 |
| `worldPositionOffsetDisableDistance` | int32 | 0 (cm) | 0 = 끄지 않음 |
| `evaluateWorldPositionOffset` | bool | 참 | |
| `disallowNanite`·`forceDisableNanite` | bool | 거짓 | `forceDisableNanite`는 편집 노출 없음(UE `UPROPERTY()`) |
| `visibilityBasedPoseTick` | `VisibilityBasedPoseTick` | `AlwaysTickPoseAndRefreshBones` | 안 보일 때 Tick·본 갱신(UE `EVisibilityBasedAnimTickOption` 다섯 값과 같은 순서: `AlwaysTickPoseAndRefreshBones`·`AlwaysTickPose`·`OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying`·`OnlyTickAnimationCompositionsWhenNotRendered`·`OnlyTickPoseWhenRendered` — 셋째와 넷째 이름은 AnimationComposition 2.4절). UE는 `Config` 속성이라 ini가 클래스 기본값을 바꿀 수 있다 — Rocks는 클래스 기본값 레코드(편집 Archetype)로 바꾼다. 값마다 하는 일은 [AnimationComposition 8.4절](../AnimationComposition/08-EventsRootMotion.ko.md) |
| `skinWeightProfileOnRenderThread` | bool | 거짓 | skin weight profile 관리를 렌더 lane에서만(RS12) |
| `useBoundsFromLeaderPoseComponent` | bool | 거짓 | follower가 leader bounds를 쓴다(CM7c3) |
| `includeComponentLocationIntoBounds` | bool | 거짓 | bounds에 컴포넌트 위치를 넣는다(CM7b) |
| `forceWireframe` | bool | 거짓 | 편집 노출 없음(UE `UPROPERTY()`) |
| `displayBones` | bool | 거짓 | 본 디버그 표시. UE `WITH_EDITORONLY_DATA`(`.h:854–858`) — `#if ROCKS_WITH_EDITOR_DATA` 안 |
| `disableMorphTarget` | bool | 거짓 | morph 가중치를 모두 0으로(CM7c2) |
| `hideSkin` | bool | 거짓 | 스킨을 그리지 않는다(편집 노출 없음) |
| `perBoneMotionBlur` | bool | 참 | 이전 프레임 행렬로 본별 속도(RS12) |
| `componentUseFixedSkeletonBounds` | bool | 거짓 | 고정 bounds — UE `bComponentUseFixedSkelBounds` |
| `considerAllBodiesForBounds` | bool | 거짓 | physics asset 모든 body로 bounds(`SkeletalMeshComponent` 몫 — CR16 뒤) |
| `syncAttachParentLod` | bool | 참 | 부착 부모 skinned 메시의 LOD를 쓴다(CM7c2) |
| `castCapsuleDirectShadow`·`castCapsuleIndirectShadow` | bool | 거짓 | capsule 그림자(physics asset 형상 — 렌더·CR16 뒤) |
| `capsuleIndirectShadowMinVisibility` | float | 0.1 | [0, 1] |
| `useScreenRenderStateForUpdate`·`enableUpdateRateOptimizations`·`displayDebugUpdateRateOptimizations` | bool | 거짓 | 갱신 빈도 최적화(URO). 뒤의 둘은 화면 크기로 pose 계산의 간격을 정하고 그 간격을 표시한다(`AnimationBudget` 6장). `useScreenRenderStateForUpdate`는 아직 읽는 곳이 없다 |
| `renderStatic` | bool | 거짓 | 참조 pose로만 그린다(skinning 갱신 없음 — CM7c2) |
| `ignoreLeaderPoseComponentLod` | bool | 거짓 | follower가 leader LOD를 따르지 않는다(CM7c3) |
| `sortTriangles` | bool | 거짓 | (편집기 전용 아님 — UE `#if`는 `:953`에서 닫힘) |

bool 이름은 b 접두 없이 쓴다(UE `bComponentUseFixedSkelBounds` → `componentUseFixedSkeletonBounds`, `bSyncAttachParentLOD` → `syncAttachParentLod`).

setter(30.2절 규약 — 검증 실패면 `InvalidArgument`, 값 그대로. 바뀌면 Render 다시 보내기를 표시한다. Mobility는 보지 않는다 — UE `SetSkinnedAsset`에 `AreDynamicDataChangesAllowed`가 없다, `SkinnedMeshComponent.cpp:2759`):
- `SetSkinnedAsset(asset)`: 같은 값이면 무동작. 검증은 `SoftObjectRef::Validate`. 로드는 CM7b가 붙인다.
- `SetForcedLodModel(n)`·`SetMinLodModel(n)`: 음수 거부. UE `SetForcedLOD`·`GetValidMinLOD`는 메시 LOD 수로 자른다. Rocks는 값을 그대로 두고 LOD를 고를 때 자른다(로드 전 편집 값 보존 — ERD105).
- `SetSkinCacheUsage(lod, usage)`: lod < 0 또는 ≥ `SkeletalMeshMaxLods`(8 — Mesh `SkeletalMesh.h`. Rocks 쿠킹 LOD 상한이고 UE 배열에는 상한이 없다) 거부. 짧으면 `Auto`로 늘린다(UE 편집 배열과 같다). `SkinCacheUsageAt(lod)`는 범위 밖이면 `Auto`.
- `SetStreamingDistanceMultiplier`·`SetNanitePixelProgrammableDistance`: 음수·비유한 거부. `SetWorldPositionOffsetDisableDistance`: 음수 거부. `SetCapsuleIndirectShadowMinVisibility`: [0, 1] 밖·비유한 거부(UE는 UIMin·UIMax).
- 나머지 bool·열거형은 `Change`(같은 값이면 무동작).

### 38.4 들이지 않은 속성(CM7a)

| UE 속성 | 까닭 |
|---|---|
| `SkeletalMesh_DEPRECATED`·`WireframeColor_DEPRECATED` | 폐기 |
| `LeaderPoseComponent` | UE는 약한 참조 `UPROPERTY(BlueprintReadOnly)`라 저장되지만 세우는 길은 실행 중 `SetLeaderPoseComponent`뿐이고 편집 노출이 없다. Rocks는 CM7c3의 native 상태로 두고 저장하지 않는다(ERD108 — 저장할 길은 그 연결을 세우는 Actor 쪽 데이터·스크립트다) |
| `bSetMeshDeformer`·`MeshDeformer`·`bAlwaysUseMeshDeformer`·`MeshDeformerInstanceSettings`·`MeshDeformerInstance`·`MeshDeformerInstances` | mesh deformer(Deformer Graph 플러그인 체계)가 없다. 들일 때 함께 |
| `PhysicsAssetOverride` | physics asset 타입이 없다(CR16 — 물리 세션). 들일 때 함께 |
| `LODInfo`(transient — LOD별 숨은 머티리얼·override 정점 색·skin weight) | 런타임 override API 단계(RS12와 함께) |
| `bCanHighlightSelectedSections`·`bRecentlyRendered`·`bCPUSkinning`·`bCachedLocalBoundsUpToDate`·`bCachedWorldSpaceBoundsUpToDate`·`bForceMeshObjectUpdate`·`bFollowerShouldTickPose`·`CachedWorldOrLocalSpaceBounds`·`CachedWorldToLocalTransform` | transient 상태(필요한 것은 해당 단계의 native 상태 — `bFollowerShouldTickPose`는 CM7c3) |
| 중첩 구조체 속성(`Bones`·`Weights`·`HiddenMaterials`·`Usage`·`DeformerInstances`) | 컴포넌트 속성이 아니다(헤더 안 다른 struct 멤버) |

### 38.5 메시 로드(CM7b)

33장 계약 그대로다. slot은 `ComponentMeshAssetSlot`(0), 기대 타입은 `SkinnedAsset`.

**공유 값** `SkinnedMeshShared` : `ComponentAssetShared`(33.5절 — 같은 메시 객체를 읽은 컴포넌트들이 하나를 나눈다, 만든 뒤 바꾸지 않는다). 두 몫으로 나눈다:
- **pose 몫**(늘 있다): `bones`(`PoseSkeleton` — AR1 `BuildPoseSkeleton(mesh, *mesh.skeleton)`. 실패면 Warning, 공유 값 없음. 보고 경고는 Warning 로그 — AnimationRuntime 3장), 확장 bounds(`renderData.box`·`sphereRadius` + `positiveBoundsExtension`·`negativeBoundsExtension`), 메시 최소 LOD(`minLod` 기본 플랫폼 값), 머티리얼 슬롯 수와 슬롯 머티리얼 AssetId(30.3절 `StaticMeshLoadInfo`와 같은 형식 — 공용 도우미로 뽑는다), morph 커브 이름(스켈레톤 `curves`와 메시 `curves`의 `isMorphTarget`을 합친 것 — AnimationRuntime 9.3절, UE `CacheRequiredAnimCurves`), 같은 방식으로 모은 머티리얼 커브 이름(`isMaterial` — 편집기의 커브 목록이 읽는다, AnimationGraph 27.6절).
- **렌더 몫**(쿠킹 데이터가 있을 때): LOD별(`SkinnedRenderLod` 순) `requiredBones`·`boneMap` 복사, morph target 이름·driven 표(`MarkMorphDrivenTargets`), 데이터가 있는 LOD 표지(UE `GetFirstValidLODIdx`), `inverseBindMatrices` byte 복사. 쿠킹은 inverse bind와 LOD bulk를 패키지 안 bulk로 싣는다(`SkeletalMeshCook.cpp:762·777` — 기본 배치) — 33.5절 패키지 bulk 복사다. 편집기 패키지(쿠킹 전)는 LOD가 없고 inverse bind가 빈 참조다(MeshAnimationAssets 6.7.1절 7): 렌더 몫만 비우고 pose 몫은 둔다(편집기·Tryout에서도 본·소켓 질의가 된다). LOD 수가 0이면 skinning 출력이 없다.
- `generation`: 만들 때마다 늘어나는 프로세스 단위 번호(skinning 이력 키 — 38.7절, 주소 재사용에 안전하다).
- `sourceMesh`(2026-12-29 — Plume PUD382): 이 사본을 만든 대표 메시 객체(로더 통지 `ComponentAssetReady::object`, `ReadSharedSkinnedMesh`가 채운다). 같은 메시를 따로 연 쪽(Plume 공유 skinning — Plume 9.21.7절)이 같은 판인지 대조한다. 다시 로드하면 다른 객체다. 시험이 손으로 만든 사본은 null일 수 있다.
- `skeletonBones`: 메시 스켈레톤의 본 표(`SkeletonBoneTable` — AnimationRuntime 7.9.2절). 슬롯 레이어의 가지 마스크를 만든다(AnimationComposition 7.2절). 만들지 못하면(할당 실패) 공유 값이 없다.
- `linkedCurves`: 본에 연결한 스켈레톤 커브(이름과 메시 본 번호 — 커브 정보의 `linkedBones`). 메시에 없는 본은 뺀다. 슬롯 레이어(AnimationComposition 7.2절)와 애니메이션 그래프(AnimationGraph 14.2절)가 쓴다.
- `boneMasks`: 메시 스켈레톤의 블렌드 마스크(`BlendMask` 방식 프로필의 이름과 본별 값). 애니메이션 그래프의 본별 섞기가 쓴다(AnimationGraph 14.8절).
- `names`: 메시를 읽은 Registry의 이름 pool(`ObjectRegistry::Names` — 없으면 null). 본·소켓 이름 원문 질의(38.6절 hook)가 쓴다.
- 확장 bounds는 Mesh `SkeletalMeshExtendedBounds`다(UE `CalculateExtendedBounds` — 확장이 0이어도 상자로 다시 만들어 반지름이 반 대각선이다, 정적 메시와 다르다). bounds 합치기는 Core `UnionBoxSphereBounds`(UE `FBoxSphereBounds::operator+`)다.
- 읽기 전에 로드 검증을 부른다(MeshAnimationAssets 6.7.1절 7 — PostLoad가 없어 소비자 몫): 두 본 계층(`ValidateBoneHierarchy` — 실패면 공유 값 없음), 렌더 몫(`ValidateSkeletalMeshRenderData` — 실패면 Warning 뒤 렌더 몫만 비움). LOD 정점 bulk 값 검증(`ValidateSkinnedRenderLodBulk`)은 bulk를 읽는 렌더 캐시(RS12) 몫이다. outermost Package를 풀지 못해도 pose 몫은 남긴다. 슬롯 머티리얼 id는 StaticMesh와 공용 도우미(`MeshSlotRenderMaterialAsset`)다.
- 읽기 함수는 `ReadSkinnedMeshShared(mesh, skeleton, package, registry, out)`(공개 — 시험·도구도 쓴다)다. 통지 안에서는 메시의 `skeleton` hard 참조와 outermost Package를 Registry에서 푼다.

컴포넌트는 `SharedPtr<const SkinnedMeshShared>`를 쥔다(ERD106 — 메시 하나에 컴포넌트 수백(군중)이어도 PoseSkeleton·LOD 표는 하나다). 사본을 오래 들고 있어야 하는 쪽(파생 컴포넌트·천 인스턴스·Plume 공유 skinning)은 공개 `LoadedSkinnedMeshShared()`로 SharedPtr를 복사한다(2026-12-29 — Plume PUD382, 전에는 protected): 컴포넌트가 메시를 바꿔 사본을 놓아도 쥔 쪽의 값은 그대로다. 게임 스레드에서 읽는다. 넣기·지우기(`ApplyLoadedSkinnedMesh`·`ClearLoadedSkinnedMesh`)는 30.3절 `ApplyLoadedMeshInfo`와 같은 순서다: 요청 참조 대조(ERD64), 그리고 메시 교체 초기화(UE `SetSkinnedAssetAndUpdate` — `SkinnedMeshComponent.cpp:2759–2818`):
1. 예측 LOD를 0으로, component 공간 변환을 다시 잡고(참조 pose — CM7c1), 메시 본 수가 바뀌었으면 본 숨김 상태를 새 본 수의 Visible로(CM7c1 — UE `AllocateTransformData` `:3116–3136`은 본 수가 같으면 숨김을 둔다. 사본을 놓을 때도 숨김은 남는다 — 재등록·같은 메시 다시 로드에 숨김 유지), skinning 이력 비움(CM7c2), morph 가중치 0(CM7c2).
2. 이 컴포넌트를 leader로 쓰는 follower의 본 표를 다시 만들고, 자기가 follower면 자기 표도(CM7c3).
3. bounds 무효화, Render 갱신, Physics 다시 만들기(지금은 body 형상이 없다 — profile NoCollision), LOD 갱신(CM7c2).
skin weight profile 비우기는 profile API 단계(RS12와 함께)다. 각 항목은 그 상태를 들이는 단계에서 이 순서에 더한다.

**bounds**(UE `USkinnedMeshComponent::CalcBounds` — `SkinnedMeshComponent.cpp:2169`, `CalcMeshBound(…, UsePhysicsAsset = false)`: Skinned 단계에는 physics asset 경로가 없다): 확장 bounds × `boundsScale`, `includeComponentLocationIntoBounds`면 컴포넌트 위치를 더한다. 사본이 없으면 위치의 점이다. leader bounds는 CM7c3, body 기반 bounds는 `SkeletalMeshComponent`(CR16 뒤)다.

`NumMaterials`·`SlotOverlayLimit`·`RenderMaterial(slot)`은 30.3절 StaticMesh와 같은 규칙이고 `MeshComponent`에 하나만 있다(런타임 머티리얼 → override → 메시 슬롯 머티리얼 → null — 지형 14.4.2).

### 38.6 pose 상태(CM7c1)

- `componentSpace_`: `Array<Transform3f>`(PoseSkeleton 본 수 — 가상 본 포함). 사본을 넣으면 참조 pose의 component 공간 변환(`PoseSkeleton::ReferenceComponent` — AR1이 만들 때 계산해 둔 값)으로 채운다. 사본이 없으면 비운다. 채우기가 할당에 실패하면 넣기가 그 오류이고 사본 없이 둔다.
- 질의(본 번호는 PoseSkeleton 번호):
  - `BoneIndex(Name)`(없으면 −1, UE `GetBoneIndex`), `BoneName(index)`, `NumBones()`.
  - `BoneComponentTransform(index)`·`BoneWorldTransform(index)`(UE `GetBoneTransform` — 월드 = component 공간 × 컴포넌트 월드 변환, `Transform3f`→`Transform` 정밀도 변환은 World 규칙).
  - `SocketTransform(Name, space)`(space = `SocketSpace` World·Actor·Component·ParentBone — UE `ERelativeTransformSpace` 네 값, UE `GetSocketTransform` `:3525–3590`):
    - 같은 이름 소켓: ParentBone이면 소켓 local 그대로. 아니면 AR6 `SocketComponentTransform`(붙은 본이 없으면 항등 — 컴포넌트 변환, UE도 소켓 local을 곱하지 않는다).
    - 소켓이 없고 같은 이름 본: 그 본. ParentBone이면 부모 본 기준 상대(루트면 component 공간 값).
    - 둘 다 없음: 컴포넌트 변환. 이때 ParentBone은 World와 같다(UE `switch`가 Actor·Component만 다룬다 — 그대로 따른다).
    - 순서(UE 그대로): 월드 값을 먼저 만든다 — 본 = component 공간 × 컴포넌트 월드, 소켓 = local × 본 월드(성분별 합성은 회전·비균일 scale에서 결합법칙이 없어 순서가 값을 바꾼다). Component는 월드 값의 컴포넌트 월드 기준 상대, Actor는 소유 Actor root 월드 기준 상대(소유자·root가 없으면 World 값), 본의 ParentBone은 부모 본 월드(루트면 컴포넌트 월드) 기준 상대다.
    - 합성·상대는 UE `FTransform`처럼 성분별이다(Core `MultiplyDiscardShear`·`RelativeToDiscardShear` — shear를 버리고 실패하지 않는다). 컴포넌트·root 월드 변환도 UE `GetComponentTransform`처럼 월드 회전·위치·scale을 따로 읽는다(행렬 분해 아님 — Primitive body 변환과 같다).
    - `DoesSocketExist(Name)`는 소켓 또는 본.
  - SceneComponent 소켓 hook(`HasSocket`·`GetSocketTransform(StringView, TransformSpace)` — 부착이 쓴다)을 재정의한다. 이름 원문은 공유 값 `names`(메시를 읽은 Registry의 이름 pool — 38.5절)에서 `TryFind`로 찾는다(intern하지 않는다 — 없는 이름은 그 pool에 없으면 소켓·본도 없다). pool이 없으면 원문 hook은 소켓이 없다(Name API는 그대로 된다).
  - 사본이 바뀌면(넣기·지우기) 자식에게 소켓 변환이 바뀌었다고 알린다(SceneComponent `NotifyChildSocketsChanged` — 소켓에 붙은 자식이 새 참조 pose를 따른다).
- 본 숨기기(UE `HideBone`·`UnHideBone`·`IsBoneHidden`·`IsBoneHiddenByName`): `boneVisibility_`(AR6 `BoneVisibility` — 메시 본 수). UE 배열은 가상 본도 담지만 Rocks는 메시 본만이다(차이 — AR6 visibility 길이 계약이고, 가상 본은 skinning bone map에 없고 자식도 가상 본뿐이라 그리는 결과가 같다). 사본이 없으면 숨기기는 `InvalidArgument`, 질의는 숨지 않음이다(남은 상태는 다시 넣을 때 쓴다).
  - 숨기기: 그 본을 `ExplicitlyHidden`으로 두고 배열 전체를 다시 계산한다.
  - 풀기: 그 본을 `Visible`로 두고 배열 전체를 다시 계산한다(UE `RebuildVisibilityArray` — `:2124–2163`).
  - 다시 계산: 부모 순(본 번호 순)으로 `ExplicitlyHidden`은 그대로, 나머지는 부모가 Visible이 아니면 `HiddenByParent`, 아니면 `Visible`. 그래서 숨은 부모 아래에서 푼 본은 `HiddenByParent`이고 `ExplicitlyHidden` 자손은 그대로다.
  - follower(CM7c3)는 자기 숨김을 쓰지 않는다(UE `ShouldUpdateBoneVisibility` = leader 없음 — `:2119`): `HideBone`·`UnHideBone`은 무동작(UE `:4424–4447` — Rocks는 성공·Warning 한 번), `IsBoneHidden`은 leader에게 묻는다(`:4451–4466`).
  - 본 번호 밖은 `InvalidArgument`. 숨김은 skinning 행렬(CM7c2)이 읽는다. 숨김을 바꾸면 UE는 `bBoneVisibilityDirty`로 다음 갱신에 다시 보낸다(`:2163`) — CM7c2가 skinning 갱신 표시를 단다. UE `PhysBodyOption`(물리 body 끄기)은 CR16 뒤, 필요 본 다시 계산(UE `USkeletalMeshComponent::HideBone`)은 CM7e다.

### 38.7 Tick·LOD·skinning·morph(CM7c2)

- **Tick**(UE `TickComponent` — `:1848–1892`): PrePhysics에서 LOD를 갱신하고, follower면 leader 값을 끌어온다(CM7c3). follower Tick은 leader Tick 뒤다(Tick 선행 — UE `SetLeaderPoseComponent` `:3252`). `SkeletalMeshComponent`(CM7e)는 같은 Tick에서 pose를 평가한 뒤 skinning을 갱신한다. `SetPoseUpdateStep`으로 그 Tick의 평가를 건너뛰거나 보간하게 할 수 있다([AnimationBudget](../AnimationBudget.ko.md) 2.4절).
- **LOD 수**는 렌더 몫 LOD 수다(렌더 몫이 없으면 0 — 예측 LOD는 0, UE 메시 없음과 같다). 데이터 표지는 `SkinnedMeshLodInfo::hasData`(정점 수 > 0 — UE `GetNumVertices`)다.
- **최소 LOD**(UE `ComputeMinLOD`·`GetValidMinLOD` — `Public/SkinnedMeshComponentHelper.h:83–105`, `GetFirstValidLODIdx` `SkeletalMeshRenderData.cpp:1097`): `overrideMinLod ? max(minLodModel, 메시 minLod) : 메시 minLod`(override는 메시 최소보다 낮아지지 않는다) → [0, LOD 수 − 1]로 자른 자리부터 데이터가 있는 첫 LOD(없으면 −1) → [0, LOD 수 − 1]로 자름. 최대 LOD = max(LOD 수 − 1, 최소).
- **예측 LOD**(UE `UpdateLODStatus_Internal` — `:4740–4787`), 앞에서부터 처음 맞는 것:
  1. `forcedLodModel > 0`(CVar 강제 LOD가 있으면 그것 — 강제 CVar는 디버그 단계): clamp(forced − 1, 최소, 최대). 끝(아래 최소 자르기 없음).
  2. leader가 있고 `ignoreLeaderPoseComponentLod`가 거짓: clamp(leader LOD, 0, 최대)(CM7c3).
  3. `syncAttachParentLod`이고 부착 부모가 skinned 메시: min(max(부모 LOD, 부착 트리의 첫 LOD 최대값), 최대)(UE `MaxFirstLODIdxInAttachmentTree` — 부모 LOD를 그대로 쓴다). 첫 LOD 최대값은 LOD streaming이 없어 0이다(UE `r.SkinnedMesh.SyncStreamingLODClamp` 끔과 같다 — LOD streaming 단계가 채운다). 부모 값은 부모의 지금 예측 LOD다(부착 자식 Tick은 부모 뒤라 — World 부착 Tick 간선 — 같은 프레임 값).
  4. 렌더가 넣은 화면 크기 LOD(`SetDesiredLodFromRender(lod)` — 고르는 규칙은 [30.9절](30-MeshComponents.ko.md), UE `MeshObject->MinDesiredLODLevel`): clamp(그 값 + LOD bias, 0, 최대). LOD bias는 렌더가 그 값을 넣은 때의 값이다(30.9.4절 — 바뀐 bias의 LOD도 먼저 올린다). CVar `render.skeletal_mesh.lod_bias`(UE `r.SkeletalMeshLODBias`, int 기본 0, WorldIntegration 모듈 `RegisterSettings`가 등록 — UE `:87–93`).
  5. 렌더 값이 없으면 clamp(옛 예측 LOD, 최소, 최대).
  2–5 뒤 최소 > 0이면 최소 ≤ 최대일 때 clamp(값, 최소, 최대), 아니면 최대. 결과는 `PredictedLod()`, `UpdateLodStatus()`는 바뀌었는지를 돌려준다. LodSync(CM7g)가 쓸 자리(UE `ILODSyncInterface` — `.h:267`, `:4624–4692`): `DesiredSyncLod()`(렌더 값 + 그때의 bias, 렌더 값이 없으면 −1), `NumSyncLods()`(LOD 수), `SetSyncLod(lod)`(UE `SetForceRenderedLOD` — `forcedLodModel = clamp(lod + 1, 0, LOD 수)`, 강제 streaming LOD는 LOD streaming 단계), `ForceRenderedSyncLod()`(`forcedLodModel − 1`).
- **그리는 LOD**(`RenderLod()`): 보통은 예측 LOD다. 렌더 장면이 Polyte로 그린다고 알렸고(`SetDrawsPolyteFromRender`), LOD를 고정하지 않았고, 최소 LOD가 0이면 0이다([Polyte 8.1.1절](../Polyte/08-Skinned.ko.md)). `UpdateLodStatus`가 예측 LOD와 함께 정한다. skin 행렬, morph 가중치, 천은 그리는 LOD를, 필요 본과 이벤트는 예측 LOD를 쓴다. 둘이 다르면 그리는 LOD의 `boneMap`에 있는 본의 component 변환도 채운다(AnimationRuntime 3.4절 `componentBones`). 아래에서 "LOD의 boneMap"은 그리는 LOD의 것이다.
- **skinning**: pose를 갱신한 쪽(CM7e Tick·CM7f·follower Tick)이 `RefreshSkinning(frame)`을 부른다. 렌더 몫이 있으면 LOD의 `boneMap`으로 AR6 `ComputeSkinningMatrices`(visibility = 본 숨김)를 부르고 `SkinningMatrixHistory`(layoutKey = (공유 값 `generation` << 8) | LOD — ERD109)에 쓴다. `renderStatic`이면 참조 pose이고 숨김을 보지 않는다(정적 메시처럼 그린다). 렌더 몫이 없으면 아무것도 하지 않는다.
  - 같은 frame에 두 번째 갱신(같은 layoutKey)은 `ReopenFrame`으로 그 frame을 다시 열어 현재를 다시 쓴다(AnimationRuntime 9.2.1절). 이어진 이전은 지난 프레임 값 그대로다(UE가 한 프레임 여러 번 갱신 때 `UpdatePrevious`로 지키는 값과 같다). 이번 이전이 현재 복사였으면(첫 갱신·메시 교체·LOD 바뀜·건너뛴 frame·무효 요청) 다시 쓴 현재로 다시 채운다(UE `DuplicateCurrentToPrevious` — 이전 = 현재 계약), 첫 갱신 뒤 같은 frame의 무효 요청도 그 frame에 적용된다. 이력이 컴포넌트(게임 쪽)에 있어 렌더 상태를 다시 만들어도 이전이 남으므로 CM7c2는 `RewritePrevious`를 쓰지 않는다(갱신 주기 낮춤 — CM7e가 쓴다).
  - Skinned 기반 Tick은 갱신 대기 표지가 있으면 그 frame에 `RefreshSkinning`을 부른다. 표지는 메시 교체·LOD 바뀜·본 숨김 바뀜·`renderStatic` 바뀜이 세우고(UE `bBoneVisibilityDirty`·LOD 바뀜 갱신), 두 번 갱신한다(바뀐 프레임 + 다음 프레임에 이전을 맞춘다 — 그 뒤 pose가 그대로면 갱신하지 않는다).
  - 메시 교체는 이력을 비운다(`Clear` — 다음 갱신은 이전 = 현재, 렌더 몫 없는 메시로 바뀌면 이력이 빈 채 남아 옛 메시 행렬을 읽지 않는다).
- **이전 행렬 다시 쓰기**(AnimationRuntime 9.2.1절이 남긴 UE `UpdatePrevious`): 렌더 상태를 다시 만들거나 한 프레임에 두 번 갱신하면 UE는 이전 component 변환·visibility로 이전 행렬을 다시 계산한다(`SkinnedMeshComponent.cpp:1166·1343`). 컴포넌트는 이전 프레임 component 변환·visibility를 쥔다. 이력에 이전 칸 쓰기를 더하는 일은 AnimationRuntime 몫이라 CM7c2 앞에 그 작은 단계를 둔다(9.2.1절을 함께 고친다).
- **morph 가중치**: `MorphWeights()`(LOD `morphTargets` 순)를 둔다. 채우는 쪽은 `SkeletalMeshComponent`다(CM7e — 커브 → AR6 `ComputeMorphTargetWeights` → override 덮기, CM7d override API). override는 driven 표(스켈레톤 morph 표시)를 거치지 않고 모든 target에 적용한다(UE `AppendActiveMorphTargets`는 override에 표시를 보지 않는다). `disableMorphTarget`면 모두 0. 상한은 CVar `render.morph_target.max_blend_weight`(UE `r.MorphTarget.MaxBlendWeight`, float 기본 5 — 등록 여기, 채우는 쪽이 `MaxMorphBlendWeight()`로 읽는다). 메시 교체면 새 LOD target 수의 0, LOD 바뀜이면 새 LOD target 순서로 같은 이름 값을 옮기고 나머지는 0이다(UE 가중치는 메시 단위 target 순서라 LOD가 바뀌어도 남는다 — override만 있고 pose Tick이 없는 경로도 값을 잃지 않는다). 채우는 쪽은 protected `MutableMorphWeights()`다.

### 38.8 leader pose(CM7c3)

UE `SetLeaderPoseComponent(leader, forceUpdate, followerShouldTickPose)`·`LeaderBoneMap`:
- **연결**: 주어진 leader가 follower면 그 위로 올라가 가장 위 leader에 연결한다. 고리(자기 자신에게 돌아옴)면 UE는 ensure 뒤 null로 둔다(`:3194–3215`) — Rocks는 `InvalidArgument`·연결 없음(계약 위반은 크게). leader Tick을 follower Tick 선행으로 건다. `followerShouldTickPose`(UE `bFollowerShouldTickPose`)는 follower도 자기 pose Tick을 돌리는지다(native 상태 — CM7e가 읽는다).
- **본 표**: follower 본 → leader 본(이름). 두 공유 값이 정해지거나 어느 쪽 메시가 바뀌면(38.5절 2) 다시 만든다.
- **pose**: follower는 자기 pose를 평가하지 않고 leader의 component 공간 변환을 표로 읽는다. 표에 없는 본:
  - skinning은 자기 참조 지역 pose × 부모의 결과 변환(UE `SkeletalRender.cpp` leader else 분기 — 부모에 이어 붙임).
  - 질의(`BoneComponentTransform`)는 표에 있는 가장 가까운 조상 기준 상대 변환(UE `MissingLeaderBoneMap` — `:2436–2455`).
- **숨김**: skinning은 leader의 숨김 상태를 leader 본 번호로 읽는다(UE `SkeletalRender.cpp` leader 분기). AR6 `ComputeSkinningMatrices`는 visibility를 메시 본 번호로 받으므로 follower는 표로 옮긴 visibility 배열을 만들어 넘긴다.
- **LOD**: 38.7절 2. **bounds**: `useBoundsFromLeaderPoseComponent`면 leader bounds.
- **morph**: follower 가중치 = leader 애니메이션 커브 → leader override → 자기 override 순서로 덮는다(UE `SkeletalMeshComponent.cpp:2486–2515` — 채우기는 CM7e).
- leader가 사라지면(handle 무효) 참조 pose로 돌아가고 Warning은 한 번.

**구현 세부(CM7c3)**:
- API: `SetLeaderPoseComponent(leader, forceUpdate = false, followerShouldTickPose = false)`(null이면 끊기), `LeaderPoseComponent()`, `FollowerPoseComponents()`, `FollowerShouldTickPose()`. 오류: leader가 이 World의 skinned 메시가 아님·자기 자신·고리(`InvalidArgument` — 상태 그대로). 같은 leader·`forceUpdate` 거짓이면 아무것도 하지 않는다(UE `:3181`).
- 연결 순서(UE `:3186–3295`): 가장 위 leader로 올라감 → leader의 follower 목록에 더함(사라진 항목은 정리) → Tick 간선 `AddTickPrerequisite(follower, leader, Framework)` → 옛 leader에서 빼고 간선을 뗌(출처가 Framework라 부착 간선과 섞이지 않는다 — UE의 "부모면 간선 유지" 분기가 필요 없다) → pose 상태 다시 잡기·본 표·LOD·skinning 갱신 표시·bounds 무효 → 자기 follower를 새 leader로 옮김.
- follower pose 갱신(`RefreshFollowerPose` — UE `UpdateFollowerComponent`): follower Tick(leader Tick 뒤)과 연결·본 표 다시 만들기 때 leader의 component 공간을 본 표로 `componentSpace_`에 복사한다. 표에 없는 본은 자기 참조 local × 자기 부모 결과(본 번호 순 — 부모 먼저)다. 질의도 이 배열을 읽는다: UE는 질의 때 leader를 바로 읽고 표 밖 본을 가장 가까운 표 안 조상 기준 상대 변환으로 만들지만(`:2436–2455`), 그 값은 참조 local 사슬 × 조상과 같다(성분별 합성 순서까지 같다 — 부모에 이어 붙임). 차이는 시점뿐이다: Rocks 질의는 마지막 follower 갱신(같은 프레임 leader Tick 뒤) 값이다.
- follower visibility(skinning용 — `followerVisibility_`): 표 안 본은 leader의 상태(leader 메시 본 범위 밖이면 Visible), 표 밖 본은 부모가 Visible이 아니면 HiddenByParent, 아니면 Visible. 자기 숨김 배열(`boneVisibility_`)은 그대로 둔다(연결을 끊으면 다시 쓴다 — UE `EditableBoneVisibilityStates`).
- follower의 `HideBone`·`UnHideBone`은 성공하되 아무것도 하지 않고 Warning 한 번(컴포넌트마다), `IsBoneHidden`은 표로 옮긴 leader 본으로 묻는다(표 밖이면 거짓). UE `:4451–4466`은 follower 본 번호를 그대로 넘긴다 — Rocks는 skinning이 읽는 숨김(UE `SkeletalRender.cpp:477–483` 표 대응)과 같은 대응으로 맞춘다.
- 메시 교체: follower 자기 메시가 바뀌면 본 표·보이기 상태를 다시 만들어 leader를 따른다(UE `SetSkinnedAssetAndUpdate` `:2796` `UpdateLeaderBoneMap`), leader 메시가 바뀌면 follower마다 다시 만든다. 끊기·연결 모두 물리 상태를 다시 만든다(UE `:3269`). follower 옮기기가 실패한 follower는 자기 pose로 돌아간다(Warning).
- LOD: follower `UpdateLodStatus`는 `ignoreLeaderPoseComponentLod`가 아니면 거짓만 돌려준다(UE `:4704`). leader가 자기 LOD를 고른 뒤 follower마다 leader 값으로 다시 고른다(UE `:4846–4852`, 결과를 OR).
- bounds(UE `CalcMeshBound` `:2249–2265` 순서, physics asset 갈래는 CR16): 자기 `componentUseFixedSkeletonBounds`면 자기 메시, leader가 고정 bounds면 leader 메시 bounds × 자기 변환, `useBoundsFromLeaderPoseComponent`·균일 scale(UE `IsUniform` 허용 오차 1e-4)이면 leader `CalcBounds(자기 변환)`, 아니면 자기 메시. 끝에 자기 `boundsScale`을 곱한다(UE `CalcMeshBound` 끝). follower Tick마다 bounds를 무효로 한다(leader 메시·설정 변경을 따라간다). pose 복사와 skinning은 leader의 pose나 보이기 상태가 바뀐 프레임에만 하고, 이전 행렬을 맞추려고 다음 프레임에 skinning을 한 번 더 한다([AnimationBudget](../AnimationBudget.ko.md) 2.4절).
- 해제: 등록 해제되는 leader는 follower마다 연결을 끊고(참조 pose — Warning 없음, 정상 경로), 해제되는 follower는 leader 목록에서 빠진다. 해제 통지 없이 handle이 무효가 되면 follower가 다음 갱신에서 알아채 끊는다(Warning 한 번).

### 38.9 SkeletalMeshComponent 데이터·morph override·SkeletalMeshActor(CM7d)

`SkeletalMeshComponent` : `SkinnedMeshComponent`(UE `USkeletalMeshComponent` — `E/Classes/Components/SkeletalMeshComponent.h`, 생성자 `E/Private/Components/SkeletalMeshComponent.cpp:435`). 생성자 차이: overlap 이벤트 꺼짐(`:449` — CM7a), PrePhysics Tick(기반과 같다). `bHasCustomNavigableGeometry = Yes`는 내비게이션 체계 몫이다(24.3.8절).

**애니메이션 필드**(적용은 CM7e — 단일 클립 재생):

| 필드 | 타입 | 기본 | 뜻·범위 |
|---|---|---|---|
| `animationMode` | `AnimationMode` | `AnimationGraph` | UE `EAnimationMode`의 세 값(`AnimationGraph` 0 — UE `AnimationBlueprint`, `AnimationSingleNode` 1, `AnimationCustomMode` 2) |
| `animationGraph` | `SoftObjectRef<AnimationGraph>` | null | `AnimationGraph` 방식이 재생하는 그래프([AnimationGraph 15장](../AnimationGraph/15-ComponentDetail.ko.md)) |
| `initialParameters` | `Array<AnimationGraphParameterValue>` | 빈 배열 | 그래프를 시작할 때 쓰는 파라미터 값. 이름이 `PostProcess/`로 시작하면 후처리 그래프의 것이다 |
| `postProcessGraph` | `SoftObjectRef<AnimationGraph>` | null | pose를 마지막에 고치는 그래프. 비어 있으면 메시의 것을 쓴다([AnimationGraph 19.9절](../AnimationGraph/19-GraphCallDetail.ko.md), UE `OverridePostProcessAnimBP`) |
| `postProcessEnabled` | bool | 참 | 후처리 그래프를 돌리는지다(UE `bDisablePostProcessBlueprint`의 반대) |
| `postProcessMaxLod` | int32 | −1 | 후처리가 도는 마지막 LOD. −1이면 모든 LOD다. −1보다 작으면 거부(UE `PostProcessAnimBPLODThreshold`) |
| `animationToPlay` | `SoftObjectRef<AnimationAsset>` | null | UE `AnimationData.AnimToPlay`(`FSingleAnimationPlayData` — 편집기는 `ShowOnlyInnerProperties`로 펼쳐 보인다. Rocks는 구조체 없이 펼친 필드로 둔다) |
| `initialLooping`·`initialPlaying` | bool | 참 | UE `bSavedLooping`·`bSavedPlaying`(시작 값 — 지금 상태가 아니다. 지금 상태는 38.10절 실행 API) |
| `initialPosition` | float | 0 | UE `SavedPosition`. 클립이면 초, 애니메이션 블렌드면 0에서 1이다. 비유한 거부(길이로 자르기는 재생 시작 — UE `ValidatePosition`) |
| `initialBlendInput` | `Vec2` | (0, 0) | 애니메이션 블렌드의 시작 입력이다(축 값, 38.10절 CM7e4). 클립이면 쓰지 않는다. 비유한 거부. UE에는 저장 필드가 없고 실행 중 `SetBlendSpacePosition`으로만 준다 |
| `initialPlayRate` | float | 1 | UE `SavedPlayRate`. 비유한 거부(음수는 거꾸로 재생 — UE 허용) |
| `globalAnimRateScale` | float | 1 | 모든 애니메이션 속도 배율. 음수·비유한 거부(Rocks 결정 — UE는 검증 없음, 배율 필드 규칙) |
| `pauseAnims` | bool | 거짓 | |
| `enableAnimation` | bool | 참 | 거짓이면 내장 애니메이션을 돌리지 않는다(외부 체계가 움직인다) |
| `useRefPoseOnInitAnim` | bool | 거짓 | 애니메이션 초기화 때 참조 pose |
| `allowAnimCurveEvaluation` | bool | 참 | |
| `propagateCurvesToFollowers` | bool | 거짓 | 커브를 follower에 전한다(CM7e) |
| `suppressNotifyEventDispatch` | bool | 거짓 | 애니메이션 이벤트를 보내지 않는다(AR5 이벤트 — CM7e) |
| `noSkeletonUpdate` | bool | 거짓 | Tick·본 갱신을 건너뛴다 |
| `forceRefPose` | bool | 거짓 | 참조 pose 강제(UE `bForceRefpose` — `UPROPERTY()`, 편집 노출 없음) |

**물리 필드**(데이터만 — 적용은 CR16 physics asset·ragdoll):

| 필드 | 타입 | 기본 | 뜻 |
|---|---|---|---|
| `kinematicBonesUpdateType` | `KinematicBonesUpdateToPhysics` | `SkipSimulatingBones` | UE `EKinematicBonesUpdateToPhysics`(`SkipSimulatingBones` 0·`SkipAllBones` 1) |
| `physicsTransformUpdateMode` | `PhysicsTransformUpdateMode` | `SimulationUpdatesComponentTransform` | UE `EPhysicsTransformUpdateMode`(0·`ComponentTransformIsKinematic` 1 — UE 철자 `Upates`는 고친다) |
| `updateOverlapsOnAnimationFinalize` | bool | 참 | |
| `enablePhysicsOnDedicatedServer` | bool | 참 | UE 기본은 `UPhysicsSettings::bSimulateSkeletalMeshOnDedicatedServer`(기본 참) — Rocks는 클래스 기본값 레코드로 바꾼다 |
| `updateMeshWhenKinematic`·`updateJointsFromAnimation`·`disableRigidBodyAnimNode`·`disableAnimDynamicsAnimNode`·`deferKinematicBoneUpdate`·`enablePerPolyCollision`·`skipKinematicUpdateWhenInterpolating`·`skipBoundsUpdateWhenInterpolating` | bool | 거짓 | UE 같은 이름 |

**들이지 않은 속성**:

| UE 속성 | 까닭 |
|---|---|
| `SkeletalMeshAsset` | `skinnedAsset`의 편집 표시용 거울(transient) |
| `AnimClass`·`AnimScriptInstance`·`SubInstances`·`LinkedInstances`·`OverridePostProcessAnimBP`·`PostProcessAnimInstance`·`bDisablePostProcessBlueprint`·`PostProcessAnimBPLODThreshold`·`AnimBlueprintGeneratedClass` | anim instance·애니메이션 그래프 체계가 없다(그 단계에서) |
| cloth(`bAllowClothActors`·`bDisableClothSimulation`·`bCollideWithEnvironment`·`bForceCollisionUpdate`·`ClothVelocityScale`·`bResetAfterTeleport`·`ClothBlendWeight`·`bWaitForParallelClothTask`·`ClothMaxDistanceScale`·`ClothGeometryScale`·`TeleportDistanceThreshold`·`TeleportRotationThreshold`·`ClothTeleportMode`·`ClothingSimulationInstances`·`ClothingSimulationFactory`) | [천 시뮬레이션](../ClothSimulation/04-Component.ko.md) 4.1절(설계 — 구현은 CX7) |
| `bOverrideDefaultAnimatingRig`·`DefaultAnimatingRigOverride` | Control Rig 플러그인 체계 |
| `LineCheckBoundsScale`·`bEnableLineCheckWithBounds` | UE 옛 선 검사(LineCheck) 경로 — Rocks 충돌 질의는 body 기준 |
| `bUpdateAnimationInEditor`·`bUpdateClothInEditor`·`bShowPrePhysBones` | 편집기 미리보기·디버그 표시(Strata) |
| `OnConstraintBroken`·`OnPlasticDeformation`·`OnAnimInitialized` | 이벤트 delegate(물리·애니메이션 단계의 이벤트 API) |
| transient 상태(`RootBoneTranslation`·`CachedBoneSpaceTransforms`·`CachedComponentSpaceTransforms`·`bHasValidBodies`·`bBlendPhysics`·`bOnlyAllowAutonomousTickPose`·`bIsAutonomousTickPose`·`bRequiredBonesUpToDate`·`bAnimTreeInitialised`·`bNeedsQueuedAnimEventsDispatched`·`CachedAnimCurveUidVersion`·`bFilteredAnimCurvesIsAllowList`·`CachedMeshCurveMetaDataVersion`·`FilteredAnimCurves`·`BodySetup`·`LastPoseTickFrame`·`bOldForceRefPose`·`MorphTargetCurves`) | 실행 상태(`MorphTargetCurves`는 아래 native override 목록) |
| `*_DEPRECATED`·`bCollideWithAttachedChildren` | 폐기 |

**morph override**(UE `SetMorphTarget`·`GetMorphTarget`·`ClearMorphTargets` — `:4011–4049`): native 목록(이름·값 — 저장하지 않는다, UE transient `MorphTargetCurves`).
- `SetMorphTarget(name, value, removeZeroWeight = true)`: `removeZeroWeight`이고 |값| ≤ `MorphOverrideZeroWeight`(1e-5 — UE `ZERO_ANIMWEIGHT_THRESH`)면 빼고, 아니면 넣거나 바꾼다. 오류: None 이름·비유한 값(`InvalidArgument` — Rocks 결정), 할당 실패. `MorphTarget(name)`은 없으면 0. `ClearMorphTargets()`. 이름은 메시를 읽은 Registry 이름 pool(38.5절 `names`)의 Name이다 — 본·소켓 Name API와 같은 계약(UE는 전역 FName이라 없는 조건). `Name` 비교는 pool을 구별하므로 다른 pool의 같은 원문은 맞지 않는다.
- 적용(UE `RefreshMorphTargets`·`ResetMorphTargetCurves` 뒤 `AppendActiveMorphTargets`): `RefreshMorphTargets()`가 가중치를 0으로 하고(커브 갈래는 CM7e가 그 사이에 넣는다) override마다 예측 LOD의 같은 이름 target에 |값| > `MorphTargetMinBlendWeight`면 clamp(값, ±`MaxMorphBlendWeight()`), 아니면 0을 쓴다. follower면 leader(`SkeletalMeshComponent`일 때) override를 먼저, 자기 override를 다음에 덮는다(UE `UpdateFollowerComponent` `:2486–2515`). `disableMorphTarget`면 모두 0. override가 없으면 상한 CVar를 읽지 않는다.
- 시점: `SkeletalMeshComponent` Tick이 기반 Tick(LOD·follower pose·skinning) 뒤에 부른다(UE `RefreshBoneTransforms` 순서). setter는 바로 적용하지 않는다(UE와 같다 — 다음 Tick).
- 렌더러로 보내기(2026-12-25 갱신, MeshEditor 17.10절): 렌더 장면은 skinning 프레임이 새것일 때만 pose와 가중치를 함께 보낸다. 그래서 자세가 그대로인 메시는 가중치만 바꾸면 화면에 나오지 않았다. `RefreshMorphTargets()`는 가중치가 달라졌는지를 답하고, `ApplyMorphTargets(frame)`이 달라졌을 때 skinning을 대기로 두고 그 프레임에 다시 쓴다. 물리 섞기가 skinning을 미루면 end physics가 쓴다. Tick은 이 함수를 부르고, 메시 편집기의 미리보기처럼 World를 멈춘 쪽은 직접 부른다. 대기는 두 번이라 다음 프레임에 이전 가중치도 같은 값이 되어 속도가 남지 않는다.

**SkeletalMeshActor**(UE `ASkeletalMeshActor` — `E/Classes/Animation/SkeletalMeshActor.h`, 생성자 `E/Private/Animation/SkeletalMeshActor.cpp`): 선언 root `skeletalMeshComponent`(Subobject·Root — 30.4절 `StaticMeshActor`와 같은 방식). `InitSubobjectDefaults`: `visibilityBasedPoseTick = AlwaysTickPose`, 충돌 profile "PhysicsActor"(UE `UCollisionProfile::PhysicsActor_ProfileName`). 필드 `shouldDoAnimNotifies`(bool, 참 — Animation·Advanced, 적용은 CM7e). 들이지 않음: `ReplicatedMesh`·`ReplicatedPhysAsset`·`ReplicatedMaterial0`·`ReplicatedMaterial1`(복제 — 네트워크 단계), `bWakeOnLevelStart_DEPRECATED`.

### 38.10 단일 클립 재생(CM7e)

UE `AnimationSingleNode` 모드(`UAnimSingleNodeInstance` — `E/Private/Animation/AnimSingleNodeInstance.cpp`, proxy `AnimSingleNodeInstanceProxy.cpp`, 시작 값 `FSingleAnimationPlayData::Initialize` — `E/Private/SingleAnimationPlayData.cpp`, 컴포넌트 API `SkeletalMeshComponent.cpp:4246–4440`). 애니메이션 그래프(`AnimationGraph`) 모드는 [AnimationGraph 9장](../AnimationGraph/09-Component.ko.md)에 있다. 이 절의 재생은 `SkeletalMeshComponent`의 것이다.

**CM7e1 — 클립 로드·binding**

1. 공유 값 `AnimationClipShared`(`ComponentAssetShared` 파생 — 33.5절, 클립 객체당 하나): 푼 `ClipPlayback`, 이벤트 목록, 재생 길이(`ClipPlayback` 표본 수·비율 — UE `GetPlayLength`), `rateScale`, `interpolation`, `rootMotion`, 가산 여부(`additive.type != None`), 클립 스켈레톤 `AssetId`, 스켈레톤 참조 pose, 클립 `retargetSource` 이름의 리타깃 pose(있으면 하나 — 스켈레톤 `retargetSources`에서 골라 둔다). 읽기는 `ValidateCookedAnimationClip`(스켈레톤 대조 — MA6b)이다. 실패는 Warning 뒤 사본 없음(재생 없음).
2. `SkinnedMeshShared`에 메시 스켈레톤 `AssetId`(`skeleton`)를 더한다(대조용).
3. 요청: loader 슬롯 `ComponentAnimationAssetSlot`(2 — 33.4절 slot 표, 메시는 0). 단일 노드는 등록된 `AnimationSingleNode`에서 `enableAnimation`일 때 시작하고(지금 클립이 null이 아니면 요청), 해제·모드 바꿈이 끝낸다(요청·사본을 놓는다). `enableAnimation`을 꺼도 끝내지 않는다 — Tick만 멈추고 다시 켜면 지금 클립·시간 그대로다(UE `SetEnableAnimation :3717–3745`는 표지만 내리고, 다시 켤 때 `InitAnim(false)`가 `PopulateFrom`으로 옛 instance 상태를 옮긴다). 메시 참조가 다른 값으로 바뀌면(`SetSkinnedAsset`) morph override를 비우고, `enableAnimation`이면 단일 노드를 저장 값으로 다시 시작한다(UE `SetSkeletalMesh` `ClearMorphTargets :3568`·`InitAnim(true) :3574–3583` — 꺼져 있으면 instance 유지). sub-object 경로는 Warning(메시와 같다).
4. binding: 메시 사본과 클립 사본이 둘 다 있을 때 만든다(어느 쪽이 바뀌어도 다시). 스켈레톤 `AssetId`가 다르면 Warning 뒤 binding 없음(Rocks 결정 — UE 호환 스켈레톤 다시 잇기 `IsCompatibleForEditor`는 뒤 단계, 지금은 같은 스켈레톤만). 만들기는 AnimationRuntime `BuildClipBinding`의 스켈레톤 보기 판(스켈레톤 객체 대신 참조 pose·리타깃 pose 목록을 받는다 — 기존 판은 이것을 부른다)이다. binding 경고는 Warning 로그다.
5. 가산 클립: UE는 cooked에서 참조 pose다(`Evaluate_AnyThread` — 편집기 밖 `bCanProcessAdditiveAnimations` 거짓, `SetAnimationAsset`이 Warning). Rocks도 binding을 만들지 않고 Warning, 시간은 진행한다.

**CM7e2 — 재생 상태·API·pose**

실행 상태(native — 저장하지 않는다, UE proxy `CurrentTime`·`PlayRate`·`bPlaying`·`bLooping`·`CurrentAsset`): `currentClip`(soft 참조), `clipTime`, `clipPlayRate`, `clipPlaying`, `clipLooping`, 단일 노드 활성 여부.

- 시작(UE `InitializeAnimScriptInstance` → `AnimationData.Initialize`): 등록 때와 `SetAnimationMode`로 단일 노드가 될 때, `enableAnimation`이면 `currentClip = animationToPlay`, `clipTime = 0` 뒤 `SetPosition(initialPosition, 이벤트 없음)`, `clipPlayRate = initialPlayRate`, `clipPlaying = initialPlaying`, `clipLooping = initialLooping`. 해제는 활성을 끈다.
- 위치 자르기: [0, 길이](UE `SetPositionWithPreviousTime`). 클립 사본이 아직 없으면 값을 두고 사본이 붙을 때 자른다(비동기 로드 — Rocks).
- API(UE 이름 — `enableAnimation` 거짓이면 Warning 뒤 무동작, 단일 노드가 아니면 Warning 뒤 무동작·질의는 0/거짓):
  - `SetAnimationMode(mode)`: `enableAnimation` 거짓이면 Warning 뒤 무동작(UE `:4248`). 바뀌면 상태를 지우고 단일 노드면 시작한다. 같은 모드면 무동작(다시 시작하지 않는다 — UE `bNeedChange`).
  - `SetAnimation(clip)`: `currentClip`을 바꾸고(같으면 요청 유지) `clipTime = 0`·`clipPlayRate = 1`·`clipLooping = 거짓`·`clipPlaying = 거짓`(UE `SetAnimationAsset(asset, false)` 기본 rate 1 뒤 `SetPlaying(false)`). 저장 필드 `animationToPlay`는 바꾸지 않는다(UE와 같다).
  - `PlayAnimation(clip, looping)` = `SetAnimationMode(AnimationSingleNode)`·`SetAnimation`·`Play`.
  - `Play(looping)`, `Stop()`, `IsPlaying()`, `IsLooping()`(Rocks 질의), `SetPosition(seconds, fireEvents = true)`, `Position()`, `SetPlayRate(rate)`, `PlayRate()`. 비유한 위치·rate는 `InvalidArgument`(Rocks 결정 — 이 API들만 `Result`).
  - `OverrideAnimationData(clip, looping = true, playing = true, position = 0, rate = 1)`: 저장 필드 다섯을 쓰고 `SetAnimationMode(AnimationSingleNode)` 뒤 진행 0으로 pose를 평가한다(UE `:4433` — `TickAnimation(0)`·`RefreshBoneTransforms`). 이미 단일 노드면 실행 상태는 그대로다(UE와 같다 — 저장 값은 다음 시작에 쓰인다). 오류: 비유한 위치·rate, 잘못된 soft 참조, 할당 실패.
  - `RefreshBoneTransforms()`: 진행 없이 지금 위치의 pose를 평가한다(UE `RefreshBoneTransforms`). `OverrideAnimationData`와, Tick하지 않는 World에 메시를 세우는 에셋 썸네일([RocksStrata 52장](../RocksStrata/52-AssetThumbnails.ko.md) 52.4절 14)이 쓴다. 이어서 `RefreshSkinning`을 불러야 화면에 나온다. 단일 노드가 아니거나 follower면 무동작이다.
- Tick(기반 Tick의 LOD·follower 뒤, morph 적용 전): 조건 = 단일 노드 활성·`enableAnimation`·`!noSkeletonUpdate`(UE `ShouldUpdateTransform`)·follower 아님(follower는 leader pose — 38.8절). `pauseAnims`면 시간을 진행하지 않고 지금 시간으로 평가만 한다(UE `ShouldTickPose`는 진행만 막는다). 진행량 = `deltaSeconds × globalAnimRateScale × (clipPlaying ? clipPlayRate : 0) × rateScale`(UE `TickAnimation(DeltaTime × GlobalAnimRateScale)`·`FAnimTickRecord` — 재생 중이 아니어도 pose는 평가한다). loop면 [0, 길이)로 감고, 아니면 자른다. loop가 아니고 진행 전 시간이 끝이면(정방향 ≥ 길이, 역방향 ≤ 0) `clipPlaying = 거짓` — 끝에 닿은 다음 프레임이다(UE `UpdateAssetPlayer`는 진행 전 `CurrentTime`을 본다).
- pose: binding이 있고 `forceRefPose`·가산이 아니면 예측 LOD 필요 본(`BuildRequiredBones` — 렌더 몫이 없으면 모든 본, LOD가 바뀌면 다시 만들고 local 칸을 기준 local로 되돌린다 — AnimationRuntime 3.5절 칸 계약)으로 `EvaluateClipPose`(context = 시간·`interpolation`·`rootMotion`, `extractRootMotion` = 참 — UE `FAnimExtractContext(…, Sequence->bEnableRootMotion)`이므로 root 고정은 클립 `rootMotion.enable`·`forceRootLock`이 정한다) → `FillComponentSpace` → component 공간. 아니면 참조 pose. root motion 값은 버린다(UE AnimInstance 기본 `RootMotionFromMontagesOnly` — 클립 root motion은 Actor에 쓰지 않는다). 평가 뒤 skinning 갱신·bounds 무효·소켓 자식 통지.
- 커브 → morph(UE `RefreshMorphTargets`의 커브 갈래): `allowAnimCurveEvaluation`이고 클립 사본이 있으면 `EvaluateClipCurves` → `CurveSet` → `ComputeMorphTargetWeights`(LOD `morphDriven`)로 0 뒤 커브 값을 쓰고, override(38.9절)를 덮는다.

**CM7e3 — 이벤트·보이기 기반 Tick·숨은 본·follower 커브**

- **이벤트**(UE `UAnimInstance::TriggerAnimNotifies` — AnimationRuntime 8장 AR5): 반사 이벤트 속성 `clipEvent`(`Event<WeakObjectRef<SkeletalMeshComponent>, const SkeletalMeshClipEvent&>` — Category "Animation", PrimitiveComponent `componentHit`과 같은 방식). 값 `SkeletalMeshClipEvent`(ROCKS_STRUCT): `phase`(`ClipEventPhase` — `Triggered` 0·`Began` 1·`Ticked` 2·`Ended` 3, UE `Notify`·`NotifyBegin`·`NotifyTick`·`NotifyEnd`), `name`, `type`(클립 이벤트 값 그대로), `time`·`duration`, `instanceId`(구간 이벤트 짝 — 일반은 0), `reachedEnd`. 처리기 연결(UE notify 객체·`AnimNotify_이름` 함수)은 게임플레이 단계가 이 이벤트 위에 둔다.
  - 차례(pose Tick 안, 진행·평가 뒤): 진행 구간(진행 전 시간, 진행량 = delta × 배율 × rate × RateScale — 멈춤은 0)의 `ExtractClipEvents`(`loop`는 지금 `clipLooping`) → `QueueClipEvents`(source = 클립 사본, 거르기 문맥 = leader 참·전용 서버 거짓(네트워크 단계 전 — Rocks)·weight 1·예측 LOD, 컴포넌트 난수열) → `ClipEventStateTracker::Update` → `triggered`·`ended`·`began`·`ticked` 순서로 `clipEvent`를 낸다. 시작 프레임의 구간 이벤트는 `began` 뒤 `ticked`에도 있다(UE NotifyBegin 뒤 활성 배열 전부 NotifyTick — `AnimInstance.cpp:1946–2037`).
  - `SetPosition(seconds, fireEvents)`: 이전 → 새 위치(자른 값) 구간만 loop 없이 뽑아 그 자리에서 queue → tracker → 발행한다(UE `SetPositionWithPreviousTime` `AnimSingleNodeInstance.cpp:373–391` — NotifyQueue를 비우고 그 구간만 담아 `TriggerAnimNotifies(0)`). 그래서 그 구간에 없는 활성 구간은 그 자리에서 `Ended`다. `suppressNotifyEventDispatch`·일시정지와 상관없다(UE와 같다). 클립 사본이 없으면 뽑지 않는다.
  - pose Tick 발행: `suppressNotifyEventDispatch`면 뽑기·queue·tracker를 모두 건너뛴다(UE `bNeedsQueuedAnimEventsDispatched` 거짓 — 그 프레임 queue는 버려지고 활성 구간은 그대로). 일시정지는 발행하지 않는다(UE `ShouldTickPose` 거짓이면 TickAnimation이 없어 `TriggerAnimNotifies`도 없다 — `:1915`·`:1727`). 멈춤(재생 안 함 — 진행량 0)은 발행하고 걸친 구간 이벤트가 시작·진행한다.
  - 끝: 클립이 바뀌거나(SetAnimation 다른 클립 — 새 클립 참조를 넣기 전, 메시 참조 바뀜 재시작) 단일 노드가 끝나면(모드 바꿈) 활성 구간을 `EndAll`로 `Ended`를 낸다(UE `ClearAnimScriptInstance` → `UninitializeAnimation` → `EndNotifyStates`). 해제(`OnUnregister` — 파괴 포함)도 낸다(UE `OnUnregister` `:1112–1115` → `UninitializeAnimation`). World 철거 중(`TearingDown`·`Destroyed`)에만 내지 않고 비운다(Rocks). 파괴 대기 컴포넌트는 `Ended`만 낸다(정리 기회 — 다른 phase는 내지 않는다). 파괴 대기 확인은 이벤트마다다(처리기가 파괴할 수 있다).
  - Actor `shouldDoAnimNotifies`: UE 5.8에서 선언만 있고 읽는 곳이 없다(`SkeletalMeshActor.h:30`). Rocks도 데이터만 둔다.
  - 재진입(처리기가 같은 컴포넌트 API를 부름): 발행 중 표지를 둔다. 처리기 안의 끝 요청(SetAnimation 다른 클립·모드 바꿈·해제)은 미뤄 두고, 이번 프레임 목록(`triggered`·`ended`·`began`·`ticked`)을 다 낸 뒤 바깥이 쥔 옛 사본으로 `EndAll`을 낸다(짝이 깨지지 않게 — UE도 처리기 안 교체의 끝을 다음 `TriggerAnimNotifies`에서 낸다). 처리기 안 `SetPosition(…, fireEvents)`는 같은 사본이면 구간을 모아 바깥 차례 뒤 이어 내고(최대 `MaxClipEventRounds` = 8차례 — 넘으면 Warning 뒤 버림), 처리기가 클립을 바꾼 뒤이거나 `Ended` 처리기 안이면 Warning 뒤 버린다. 이번 프레임 pose는 그대로다.
  - 발행 밖 끝(SetAnimation 다른 클립·`ApplyLoadedClip` 새 사본·단일 노드 끝)의 `Ended` 처리기가 클립을 바꾸면 처리기 요청이 이긴다: 바깥은 바꿈 표지(`clipChangeSerial`)를 대조해 자기 참조를 넣지 않고 성공을 돌려준다(SetAnimation). `ApplyLoadedClip`은 사본이 낡았으므로 Warning 뒤 거부, 단일 노드 끝은 처리기 바꿈을 Warning 뒤 버린다(곧 멈추므로).
- **보이기 기반 Tick**(`visibilityBasedPoseTick` — UE `ShouldTickPose`·`ShouldUpdateTransform`): 전용 서버에서는 값마다 다르게 일한다([AnimationComposition 8.4절](../AnimationComposition/08-EventsRootMotion.ko.md)). 그 밖의 World는 최근 렌더 여부 입력이 렌더(RS12)에서 와야 하므로 그 전까지 모든 값을 `AlwaysTickPoseAndRefreshBones`처럼 둔다(RS12 때 렌더 세션과 함께).
- **숨은 본 빼기**(UE `ExcludeHiddenBones` `:2296–2322`): `visibilityBasedPoseTick`이 `AlwaysTickPoseAndRefreshBones`(기본값)가 아니면 숨은 본(보이기 상태가 Visible이 아님 — 명시·부모 숨김)을 `RequiredBonesInput.excludedBones`로 넘긴다. 기본값은 숨은 본도 평가한다(부착·본 질의가 따라간다 — UE와 같다). 필요 본 캐시 키 = (LOD, 보이기 상태 세대 — 기반이 숨김 배열을 다시 계산할 때마다 늘린다, `visibilityBasedPoseTick`, follower 번호 — [MeshAnimationAssets 6.8.6절](../MeshAnimationAssets/06-SkeletonSkinned.ko.md)). LOD에서 뺀 본이라도 physics asset body, 천 충돌체, 천이 있는 follower가 쓰면 `extraBones`로 넘겨 계산한다.
- **`useRefPoseOnInitAnim`**(UE `InitAnim` `:1199–1219`): binding이 생기는 시작(단일 노드 시작·메시나 클립 사본이 붙어 binding을 만들 때)에 바로 진행 0으로 평가한다(UE `bTickAnimationOnSkeletalMeshInit` 기본 참). `useRefPoseOnInitAnim`이면 평가하지 않고 참조 pose로 둔다(다음 Tick부터 평가).
- **follower 커브**(UE `bPropagateCurvesToFollowers` — leader `RefreshBoneTransforms`가 follower에 커브를 넘긴다): follower `RefreshMorphTargets`의 커브 갈래가 자기 커브 대신, leader가 `SkeletalMeshComponent`이고 `propagateCurvesToFollowers`면 leader의 지금 클립 커브를 자기 LOD target·`morphDriven`에 쓴다(override 갈래 앞).

**CM7e4 — 애니메이션 블렌드**

단일 재생은 클립 대신 애니메이션 블렌드(UE Blend Space)도 받는다. 규칙은 [AnimationBlend 6.6절](../AnimationBlend/06-Playback.ko.md)에 있고, 여기에는 위 절에서 달라진 것만 적는다.

- `currentClip`, `HasClipBinding`, `IsClipLoadPending`의 "클립"은 클립이나 블렌드다. 둘 가운데 하나만 로드돼 있고, `LoadedClip()`과 `LoadedAnimationBlend()` 중 하나만 null이 아니다.
- 로드: 같은 loader 슬롯을 쓴다. 대표 객체가 블렌드면 공유 값 `AnimationBlendShared`(`AnimationBlendData`)를 만들어 `ApplyLoadedAnimationBlend`로 넣는다. 클립도 블렌드도 아닌 애니메이션 에셋은 `TypeMismatch`다.
- 시간: 블렌드의 `Position()`은 0에서 1이고 `AnimationLength()`는 1이다(UE `GetLength`). 클립은 초와 재생 길이다.
- 진행 기록: 클립은 `ClipTravel` 하나, 블렌드는 표본마다 하나다(AnimationRuntime 8.1절). 클립도 이동량 대신 `ClipTravel`을 쓰므로 한 번에 두 바퀴 이상 돌아도 이벤트를 잃지 않는다(UE와 다르다).
- 이벤트의 `QueuedClipEvent::source`는 클립 데이터(`AnimationClipData`)의 주소다. 블렌드는 표본의 클립마다 다르다.
- 파일: `SkeletalMeshSingleNode`(모드와 본 연결), `SkeletalMeshAnimationLoad`(로드), `SkeletalMeshClipPlayback`(재생 API, 진행, 평가), `SkeletalMeshAnimationBlend`(입력 API), `SkeletalMeshBlendPlayback`(블렌드 재생 상태), `SkeletalMeshClipEvents`(이벤트).

### 38.11 PoseableMeshComponent(CM7f)

UE `UPoseableMeshComponent`(`PoseableMeshComponent.h`·`.cpp` — 5.8)다. 애니메이션 없이 코드가 본 변환을 직접 쓰는 skinned 메시다. `WorldIntegration/Components/PoseableMeshComponent.h`, `SkinnedMeshComponent`의 구체 타입(`ROCKS_CLASS`).

- **필드**: 영속 필드를 더하지 않는다(UE도 `UPROPERTY`가 없다 — `BoneSpaceTransforms`·`RequiredBones`는 실행 값). native: 본 local pose `boneLocal_`(`Transform3f`, 본 수 — 가상 본 포함), 모든 본 목록, pose 갱신 표지(UE `bNeedsRefreshTransform`).
- **local pose 할당**(UE `AllocateTransformData`): 로드 사본이 바뀌면(`OnSkinnedMeshChanged`) 본 수가 다를 때만 참조 local로 다시 채운다. 본 수가 같으면 지금 local을 둔다(UE와 같다). 그 자리에서 component 공간을 채운다(UE `FillComponentSpaceTransforms`·`FinalizeBoneTransform`). 사본이 없으면 비운다.
- **좌표계** `BoneSpace`(UE `EBoneSpaces` — `World` 0·`Component` 1, 리플렉션 없는 열거형, `BoneSpace.h`).
- **쓰기** `SetBoneTransformByName(name, transform, space)`(UE `:120–153`): `World`면 컴포넌트 월드 변환 기준 상대로 바꾸고(UE `SetToRelativeTransform(GetComponentToWorld())`), 부모가 있으면 지금 local로 합성한 부모 component 변환 기준 상대로 바꿔 local에 쓴다(`RelativeToDiscardShear` — UE `GetRelativeTransform`). 갱신 표지를 세운다. `SetBoneLocationByName`·`SetBoneRotationByName`(`Rotator`)·`SetBoneScaleByName`은 같은 공간의 지금 값을 읽어 그 성분만 바꿔 쓴다(UE와 같다).
  - 오류(Rocks — UE는 조용히 무시): 사본 없음·없는 이름·비유한 값은 `InvalidArgument`. leader pose 중이면 `InvalidArgument`와 Warning(UE는 `check` — 계약 위반).
- **읽기** `GetBoneTransformByName(name, space)` → `Result<Transform>`(UE `:180–233`): leader가 없으면 지금 local을 그 자리에서 합성한다(Tick 전에도 새 값 — UE `FA2CSPose`). `World`는 component × 컴포넌트 월드 변환. leader가 있으면 leader 값이다: leader가 `SkeletalMeshComponent`면 그 이름 본의 component·월드 변환(UE는 leader의 local pose·leader 변환 — Rocks는 leader component 공간이 같은 값). leader가 다른 타입이면 Warning과 `InvalidArgument`(UE는 Warning과 항등). `GetBoneLocationByName`·`GetBoneRotationByName`·`GetBoneScaleByName`은 그 성분이다. 오류: 사본 없음·없는 이름은 `InvalidArgument`(UE는 Warning과 항등 — Rocks는 결과 오류).
- **되돌리기** `ResetBoneTransformByName(name)`(UE `:235–249`): 그 본 local을 참조 local로. 갱신 표지를 세운다(UE는 세우지 않아 다음 갱신 요인까지 안 보인다 — Rocks는 바로 보이게 고친다). 오류는 쓰기와 같다.
- **복사** `CopyPoseFromSkeletalComponent(source)`(UE `:251–289`, source는 `SkeletalMeshComponent` handle): source component 공간이 비면(해제 중) 무동작 성공(UE와 같다). source local은 source component 공간에서 부모 기준 상대로 얻는다(Rocks — 단일 클립 밖 모드는 local 배열을 두지 않는다, 보이는 pose와 같은 값). 같은 공유 사본·같은 본 수면 통째로, 아니면 참조 local 위에 같은 이름 본만 덮는다(이름 pool이 다르면 Warning, 참조 local). 갱신 표지를 세운다. 오류: 사본 없음은 `InvalidArgument`, source가 `SkeletalMeshComponent`가 아니거나 죽은 handle이면 그 오류.
- **Tick**(UE `RefreshBoneTransforms`·`ShouldUpdateTransform` `:291–341`): `OnPoseTick`에서 갱신 표지가 섰으면 모든 본 `FillComponentSpace` → skinning 다시 쓰기·bounds 무효·소켓 자식 갱신 → 표지 내림. follower면 leader pose다(기반 — `OnPoseTick`을 부르지 않는다).

### 38.12 LodSyncComponent(CM7g)

UE `ULODSyncComponent`(`LODSyncComponent.h`·`.cpp` — 5.8)다. 한 Actor의 여러 skinned 메시 LOD를 하나로 맞춘다(몸·머리·옷). `WorldIntegration/Components/LodSyncComponent.h`, `Component`의 구체 타입(`ROCKS_CLASS` — UE `UActorComponent`).

- **필드**(`ROCKS_PROPERTY(Edit, ReadOnly, Category = "LOD")`, 변경은 setter — 30장 기준):
  - `numLods` `int32` −1(UE `NumLODs` — −1이면 Drive 대상의 LOD 수 최대, 아니면 LOD 개수).
  - `forcedLod` `int32` −1(UE `ForcedLOD` — −1이면 자동).
  - `minLod` `int32` 0(UE `MinLOD`).
  - `componentsToSync` `Array<LodSyncTarget>`(UE `ComponentsToSync` — 뒤가 우선순위 높음).
  - `customLodMapping` `Array<LodSyncMapping>`(UE `CustomLODMapping` `TMap<FName, FLODMappingData>` — Rocks는 배열, 같은 이름이 둘이면 앞 것과 Warning).
- **구조체**(`ROCKS_STRUCT`):
  - `LodSyncTarget`(UE `FComponentSync`): `component` `String`(소유 Actor 안 컴포넌트 이름 — UE `FName`, Rocks 객체 이름은 문자열), `option` `LodSyncOption`(UE `ESyncOption` — `Drive` 0·`Passive` 1·`Disabled` 2, 기본 `Drive`).
  - `LodSyncMapping`(UE `FLODMappingData` + 키): `component` `String`, `mapping` `Array<int32>`(동기 LOD → 그 컴포넌트 LOD). 역 대응(UE `InverseMapping` — transient)은 native다.
- **setter**: `SetNumLods`(≥ −1)·`SetForcedLod`(≥ −1)·`SetMinLod`(≥ 0), 어기면 `InvalidArgument`. `SetNumLods`(등록 때 LOD 수를 정한다)·`SetComponentsToSync(Span)`·`SetCustomLodMapping(Span)`(대응 값 음수면 `InvalidArgument`)은 등록 중이면 바로 `RefreshSyncComponents`를 부른다(Rocks — UE는 부르는 쪽이 Refresh, 낡은 대상 목록을 남기지 않는다). `RefreshSyncComponents`는 `Result<void>`이고 다시 찾기의 할당 실패를 setter가 돌려준다(값은 바뀐 채 맞추지 않는다). 등록(`OnRegister`)의 할당 실패는 Error 뒤 등록은 이어간다(UE 등록은 실패하지 않는다).
- **등록**(UE `InitializeSyncComponents` `:47–151`): 대상마다 소유 Actor 아래 같은 이름 자식을 찾는다(`ObjectRegistry::FindChild` — UE 이름 표). `SkinnedMeshComponent`(UE `ILODSyncInterface` 구현 — Rocks는 skinned 메시만)이고 `Disabled`가 아니면 sub 목록에 넣고 Tick 선행을 건다(sub가 LodSync 뒤 — UE `AddPrerequisite`, 자동 출처). `Drive`면 drive 목록에도 넣는다. 못 찾은 이름·skinned 메시가 아닌 대상, 못 찾은 대응 이름은 Warning(UE는 조용히 건너뛴다). 음수 값이 든 대응(setter를 지나지 않은 로드 값)은 Warning 뒤 쓰지 않는다. 역 대응을 못 만들면(할당 실패) 대응 없이 묶음 LOD를 그대로 준다. 역 대응: `mapping[i]` 값 → i(같은 값이면 뒤 i — 낮은 품질), 빈 칸은 앞 값으로 채운다. 끝에 `UpdateLod`를 한 번 부른다(UE — 등록 중이라 `IsRegistered` 전이어도 돈다). 해제(UE `UninitializeSyncComponents`)는 선행 간선을 떼고 목록을 비운다. `RefreshSyncComponents` = 해제 + 등록.
- **Tick**: PrePhysics(UE `TG_PrePhysics`)에서 `UpdateLod`.
- **UpdateLod**(UE `:184–301`): drive 목록이 비면 무동작. `numLods` = −1이면 지금 LOD 수를 drive의 `NumSyncLods()` 최대로 매번 센다(UE는 등록 때 한 번 — Rocks는 메시 사본이 비동기로 붙고 바뀌므로, 아니면 등록 때 0이 남아 맞추기가 꺼진다). 아니면 `numLods`다. 후보 LOD:
  1. CVar `render.force_lod`(UE `r.ForceLOD`, 기본 −1)가 0 이상이면 그 값.
  2. `forcedLod`가 [0, 지금 LOD 수)면 그 값.
  3. 아니면 drive 목록을 뒤(우선순위 높음)부터 본다: `DesiredSyncLod()` < 0이거나 `BestAvailableSyncLod()` < 0이면 건너뛴다. 값 = 역 대응(이름). 최근 렌더됐으면 확정하고 멈추고, 아니면 첫 유효 값만 후보로 둔다. 최근 렌더 여부는 렌더 입력(RS12)이라 그 전에는 모두 안 보임으로 본다(뒤에서 첫 유효 drive가 정한다).
  - 후보가 있으면 UE `FMath::Clamp(값, minLod, LOD 수 − 1)`(최소 > 최대여도 UE 식 그대로)을 시작으로 LOD 수 미만 동안 되풀이한다: sub마다 대응 LOD(`mapping[값]`, 범위 밖이면 값 그대로)를 구하고, 첫 회에 sub마다 `SetSyncStreamedLod`, 대응 LOD < `BestAvailableSyncLod()`면 이 값은 못 쓴다(첫 회는 끝까지 streaming 요청 — 그다음 회는 바로 멈춤) → 값 + 1. 모두 되면 sub마다 `SetSyncLod`(UE `SetForceRenderedLOD`).
- **SkinnedMeshComponent 추가**(LodSync 자리 38.7절에 더함): `BestAvailableSyncLod()`(UE `GetBestAvailableLOD` — LOD streaming 전이라 렌더 몫이 있으면 0, 없으면 −1), `SetSyncStreamedLod(lod)`·`SyncStreamedLod()`(UE `SetForceStreamedLOD`·`GetForceStreamedLOD` — `clamp(lod + 1, 0, LOD 수)`로 두고 읽을 때 1을 뺀다, 값만 두고 LOD streaming 단계가 읽는다).
- **CVar** `render.force_lod`(int32, 기본 −1 — UE `r.ForceLOD`)를 WorldIntegration 설정에 등록한다. 렌더 정적 메시 LOD가 같은 값을 읽게 되면 렌더 세션이 이 이름을 쓴다(중복 등록 금지).
- **진단** `LodSyncDebugText()` → `Result<String>`(UE `GetLODSyncDebugText` — 줄마다 `이름 : 렌더 LOD (원하는 LOD, streaming 요청)` 형식, 같은 갈래).
- 들이지 않음: UE `CurrentLOD`(transient — 등록 때 자르기만 하고 읽는 곳이 없다).

### 38.13 시스템 연결

- 렌더(RS12 — 렌더 세션): 렌더 상태 생성·갱신 시 `SkinningHistory()`의 현재·이전, `MorphWeights()`, `PredictedLod()`, 렌더 머티리얼 해석, LOD 단위 `skinCacheUsage`. 화면 크기 LOD를 `SetDesiredLodFromRender`로 돌려준다.
- 물리(CR16): physics asset override·body bounds·capsule 그림자·`PhysBodyOption`·ragdoll(`PhysicalAnimationComponent` — CM14).
- 부착(SceneComponent 소켓): 38.6절 소켓 hook.
- 애니메이션 그래프(뒤): CM7e 단일 클립 모드(38.10절) 옆에 붙는다.

### 38.14 결정·시험

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ERD105 | LOD 값 자르기 | setter는 음수만 거부, 메시 LOD 수로 자르기는 LOD를 고를 때 | 로드 전 편집 값 보존(ERD62와 같은 까닭) |
| ERD106 | 로드 사본 | 메시 객체당 공유 값 `SkinnedMeshShared`(pose 몫 + 렌더 몫), 컴포넌트는 SharedPtr | 군중 메모리, 33.5절 공유 값, 편집기 패키지에서도 pose 몫 |
| ERD107 | Tick | UE처럼 SkinnedMeshComponent가 PrePhysics Tick(LOD·follower)을 CM7c2부터 켠다 | UE `TickComponent`, LOD 재계산 주체 |
| ERD108 | leader 연결 저장 | 저장하지 않는다(native) | UE도 실행 중 API로만 세운다, 편집 노출 없음 |
| ERD109 | skinning 이력 키 | 공유 값 세대 번호 + LOD | 주소 재사용(ABA)·XOR 충돌 회피 |
| ERD110 | 단일 클립 스켈레톤 | 메시와 같은 스켈레톤 `AssetId`만 재생, 다르면 Warning | 트랙 번호가 스켈레톤 본 번호다. 호환 스켈레톤 다시 잇기는 뒤 단계 |
| ERD112 | Poseable 오류 | 쓰기·읽기 오류는 `Result`(UE는 조용히 무시·항등) | 조용한 대체 금지 — 잘못된 본 이름을 부르는 쪽이 안다 |
| ERD113 | Poseable 복사 원본 local | source component 공간에서 부모 기준 상대 | 단일 클립 밖 모드는 local 배열이 없다. 보이는 pose와 같은 값. UE `CopyPoseFromSkeletalComponent`는 원본 `BoneSpaceTransforms`를 그대로 복사한다 — 차이: 원본이 leader를 따르면 Rocks는 보이는(leader) pose를 복사한다(UE는 따르기 전 local). 원본이 평가하지 않은 뼈(숨김·LOD 밖)는 지난 component 값에서 나온 낡은 local일 수 있다(UE도 그 뼈 local은 갱신 안 된 값) |
| ERD114 | LodSync 대상 이름 | `String` 컴포넌트 이름 + 대응은 배열 | Rocks 객체 이름은 문자열(FindChild), 리플렉션 맵 값 구조체를 피한다 |
| ERD115 | LodSync 대상 타입 | `SkinnedMeshComponent`만 | UE `ILODSyncInterface` 구현이 skinned 메시뿐(엔진 안). 다른 구현은 그 컴포넌트 때 |
| ERD111 | 시작 값 필드 이름 | `initialLooping`·`initialPlaying`·`initialPosition`·`initialPlayRate` | UE `Saved*`와 실행 API(`Play`·`SetPlayRate`)가 같은 이름을 쓰지 않게 |
| ERD220 | 미리 보기의 본 옮기기 | 재생 중인 본에 곱하는 변환을 본 이름으로 기억한다. `SkeletalMeshComponent`에 에디터 데이터 빌드에서만 둔다 | UE `UAnimPreviewInstance`의 `BoneControllers`(`BCS_BoneSpace`). 자세를 쓰는 물리와 천이 같은 컴포넌트에 있어 `PoseableMeshComponent`로는 볼 수 없다 |

시험 `WorldIntegration/Tests/SkinnedMeshComponentTests.cpp`(`SkinnedMesh_` 접두):
1. CM7a: 기본값(38.3절 표, Abstract, profile "NoCollision", stepUp Owner), setter 검증(음수·비유한·[0, 1]·skin cache lod 범위·늘리기 `Auto` 채움), 같은 값 무동작, 리플렉션 형태·저장 왕복(soft 참조·skin cache 배열·열거형) — 구체 타입은 `SkeletalMeshComponent`.
2. CM7b(구현): 공유 사본(본·소켓·bounds·최소 LOD·슬롯·morph 커브·세대 번호), 렌더 몫 없는 메시(pose 몫만), 패키지 없는 렌더 몫(Warning·pose 몫 유지), 요청 참조 불일치·null 거부, 같은 사본을 두 컴포넌트가 나눔, 슬롯 수·overlay 상한·렌더 머티리얼 해석, 메시 교체가 사본을 지움, loader 없는 World는 대기 없음, bounds(사본 없음과 위치 포함·scale·위치 상자가 메시 상자를 넓힘·회전과 비균일 scale — 반지름은 새 상자 크기로 자른다)와 합치기 식, 로드 검증(렌더 몫 손상은 렌더 몫만 버림·본 계층 손상은 공유 값 없음), `includeComponentLocationIntoBounds` 바꾸면 bounds 다시 계산. 남은 시험: 쿠킹 패키지 bulk를 읽는 렌더 몫과 loader 통지 경로(대기·교체·늦은 통지 — StaticMesh `MeshLoad_` 시험 장치를 skeletal 쿠킹 패키지로 넓히는 일, CM7c2 렌더 출력과 함께)·다른 SkinnedAsset 파생(지금 파생이 없다).
3. CM7c1(구현): 이름 질의·소켓 대체·공간 넷(없는 이름 ParentBone = World, 붙은 본 없는 소켓, 루트 본 ParentBone, Actor root 기준)·원문 hook·사본 없음, 숨기기·풀기(숨은 부모 아래 풀기 = HiddenByParent, 명시 숨은 자손 유지, 가상 본·범위 밖 거부), 메시 교체가 숨김·pose를 다시 잡음. CM7c2(구현): LOD(렌더 몫 없음 0, 메시 최소·override·데이터 없는 LOD 건너뜀, 강제·범위 밖 강제, 렌더 값 + bias CVar, 렌더 값 없음 옛 값, 부착 부모 동기화·끄기, LodSync 자리), skinning(렌더 몫 없음 무동작, 렌더 몫 없는 메시로 바꾸면 이력 빔, 첫 갱신 이전 = 현재, 첫 frame 두 번째 갱신은 이전 = 다시 쓴 현재, 이어진 frame 두 번째 갱신은 이전 유지, 이어지는 frame, 숨김 접힘, renderStatic 참조 pose, LOD 바뀜 이전 = 현재, Tick 대기 두 번), morph 가중치 크기·CVar 상한, PrePhysics Tick. LOD 바뀜 morph 이름 옮기기 시험은 값을 넣는 API(CM7d override)와 함께다. CM7c3(구현): 자기 자신·skinned 메시 아님·고리 거부(상태 그대로), 이름 본 표(표 밖 본 = 참조 local × leader 결과), follower 숨김 무동작·leader 숨김 질의·옮긴 보이기 상태(표 밖 본 HiddenByParent), 가장 위 leader 연결·follower 옮기기, 같은 공유 값 항등 표, LOD 따르기·따로 고르지 않음·무시, follower Tick skinning, follower 메시 교체(본 수 다름 — 본 표·보이기 상태 길이), bounds 갈래(leader CalcBounds·비균일 scale·leader 고정), 끊기 = 자기 참조 pose·숨김, leader 파괴 = follower 끊김. 남은 시험: 해제 통지 없는 leader 소멸(Warning 경로)·커브 morph 따르기(CM7e).
4. CM7d(구현): 기본값(UE 생성자·헤더·`FSingleAnimationPlayData`), setter 검증(비유한·음수 배율), 리플렉션 필드 수·저장 왕복(soft 애니메이션 참조·열거형·bool), morph override(넣기·바꾸기·0 빼기·`removeZeroWeight` 거짓이면 0 유지·None·비유한 거부·Clear), 적용(LOD target 이름·없는 이름 무시·상한 clamp·하한 0·`disableMorphTarget`·LOD 바뀜 이름 옮기기), follower 적용 순서(leader 뒤 자기), `SkeletalMeshActor`(root 선언·profile·pose Tick 선택·`shouldDoAnimNotifies`).
5. CM7e1(구현): 단일 노드 시작·끝(기본 그래프 모드 아님, 모드 바꿈이 끝냄, `enableAnimation` 끄기는 상태 유지, 저장 필드를 바꿔도 지금 클립 유지, 메시 참조 바뀜 = override 비움·저장 값으로 재시작), loader 없는 World 대기 없음, 사본 넣기 대조(단일 노드 아님·참조 불일치·null 거부), binding(메시 없음 → 없음, 메시·클립 어느 쪽이 바뀌어도 다시, 메시 놓기, 다른 스켈레톤·id 없음·가산 → 없음). 남은 시험: 쿠킹 패키지에서 읽어 통지하는 loader 경로(읽는 함수 `ReadAnimationClipData`는 컴포지션 재생 자료 시험이 본다)(쿠킹 메시 시험 장치와 함께 — 2번 남은 시험).
6. CM7e2(구현): 저장 값 시작(위치·rate·loop·재생), 시간 진행(rate × RateScale × 전역 배율, 끝에서 자르고 다음 프레임에 멈춤, 역재생 loop 감기), 일시정지는 진행 없이 평가, `noSkeletonUpdate`·끈 애니메이션은 진행·평가 없음(끈 동안 API 무동작), LOD 전환 뒤 평가 목록 밖 소켓 본은 기준 local, 끈 애니메이션의 메시 교체는 재시작 없음, 위치 자르기·비유한 거부, pose(평가 값·멈춤도 평가·`forceRefPose`와 binding 없음은 참조 pose), 커브 → morph 가중치(override가 덮음), 단일 노드 아님 → API 무동작·질의 0, `SetAnimation`(같은 클립 사본 유지·다른 클립 사본 놓음), `PlayAnimation`(모드 바꿈), `OverrideAnimationData`(이미 단일 노드면 저장 필드만, 아니면 시작). 남은 시험: 커브 이름 pool 대조(이벤트와 함께 CM7e3)·follower는 pose Tick 없음(CM7e3 커브 따르기와 함께).
7. CM7e3(구현): 시작 평가(binding이 생기면 진행 0 평가, `useRefPoseOnInitAnim`이면 참조 pose), 숨은 본(기본 옵션은 평가, 다른 옵션이면 기준 local, 풀면 다시 평가 — 보이기 세대·옵션 캐시 키), 이벤트(일반 Triggered·구간 시작 프레임 Began + Ticked → Ticked → Ended·instanceId 짝, `suppressNotifyEventDispatch` 프레임 버림, `SetPosition(…, fireEvents)` 구간을 그 자리에서 냄, 멈춤 진행 0에도 걸친 구간 시작, 일시정지 무발행, 다른 클립 `SetAnimation`·모드 바꿈·파괴가 활성 구간 Ended, 처리기 안 클립 교체는 이번 목록 뒤 같은 instanceId로 Ended), follower 커브(`propagateCurvesToFollowers`일 때만 leader 커브가 follower morph). 남은 시험: 확률·LOD 거르기 결합(AR5 시험이 덮음), World 철거 중 Ended 없음, 파괴 대기 중 다른 phase 무발행, 처리기 안 SetPosition 이어 내기·차례 상한, 커브 이름 pool 대조.
8. CM7f(구현): 리플렉션(영속 필드 없음), local 할당(같은 본 수 메시 교체는 pose 유지, 다른 본 수는 참조 local), 쓰기(component·world 공간, 부모 기준 상대, 성분 쓰기 셋), 읽기(Tick 전 합성 값, world = component × 컴포넌트 변환), 되돌리기, Tick 뒤 component 공간·skinning, 오류(사본 없음·없는 이름·비유한·leader 중 쓰기), leader 읽기(SkeletalMeshComponent leader 값), 복사(같은 사본 통째·다른 메시 이름 대응·빈 source 무동작).
9. CM7g(구현): 기본값·setter 검증, 리플렉션 필드 수·저장 왕복, 등록(이름 찾기·Disabled 제외·Passive는 drive 아님·못 찾은 이름 Warning·numLods −1이면 최대), Tick 선행 간선(등록·해제), 역 대응(같은 값 뒤 index·빈 칸 채움), UpdateLod(drive 없음 무동작, CVar 강제, forcedLod, 뒤 우선 drive·원하는 LOD 없음 건너뜀, minLod 자르기, custom 대응, 첫 회 streaming 요청, 렌더 몫 없는 drive 건너뜀), 설정 변경 즉시 갱신, 진단 문자열. 리뷰 반영 시험: 등록 뒤 붙는 메시 사본(LOD 수 다시 세기)·같은 대상 두 번·없는 대응 이름·파괴된 대상 다시 찾기·대상이 남은 채 World 종료·streaming 요청 자르기. 등록 직후 적용은 등록 전에 메시 사본을 넣을 길(쿠킹 로더 시험)이 생기면 시험한다. best available 미만이면 다음 LOD로 넘어가는 되풀이와 streaming 대기 진단 줄은 LOD streaming이 `BestAvailableSyncLod`를 0 밖으로 낼 때 시험한다(지금은 렌더 몫이 있으면 늘 0).

### 38.15 필드 편집(CR8)

`SkinnedMeshComponent`와 `SkeletalMeshComponent`의 저장 필드 80개를 24.3.10절과 같은 길로 연다. 필드마다 `ROCKS_SETTER(Assign…)`와 `Notify`를 두고, 실행 중 API도 검사한 뒤 같은 생성 setter를 부른다. `PoseableMeshComponent`는 저장 필드가 없다.

**`Apply`가 하는 일.** 메시·물리·단일 노드·천을 부르는 일은 `Rebuild` 효과로 미룬다.

| 필드 | `Apply` |
|---|---|
| `skinnedAsset` | 옛 요청을 놓고, 메시를 다시 요청한다고 적고 `Rebuild`를 미룬다 |
| `physicsAssetOverride` | 옛 요청을 놓고, physics asset을 다시 요청한다고 적고 `Rebuild`를 미룬다 |
| `forcedLodModel`, `minLodModel`, `overrideMinLod`, `syncAttachParentLod`, `ignoreLeaderPoseComponentLod` | Render 다시 보내기 표시. `Rebuild`를 미룬다(LOD를 다시 고른다) |
| `includeComponentLocationIntoBounds`, `useBoundsFromLeaderPoseComponent`, `componentUseFixedSkeletonBounds`, `considerAllBodiesForBounds` | bounds 버림, Render 다시 보내기 표시. follower가 있으면 `Rebuild`를 미뤄 follower의 bounds도 버린다 |
| `renderStatic` | skinning을 다시 계산하게 하고 Render 다시 보내기 표시 |
| `animationMode`, `enableAnimation` | `Rebuild`를 미룬다(그래프나 단일 노드를 시작하거나 끝낸다) |
| `animationToPlay`, `initialLooping`, `initialPlaying`, `initialPlayRate`, `initialPosition`, `initialBlendInput` | 시작 값을 옮긴다고 적고 `Rebuild`를 미룬다 |
| `animationGraph` | 그래프를 열어 두었으면 옛 요청을 놓고 그래프를 바꾼다고 적는다. 열지 않았으면 앞 그래프에 준 값을 바로 버린다. Render 다시 보내기 표시. `Rebuild`를 미룬다 |
| `initialParameters`, `animationRandomSeed` | 그래프의 시작 값을 옮긴다고 적고 `Rebuild`를 미룬다 |
| `postProcessGraph`, `postProcessEnabled` | Render 다시 보내기 표시. `Rebuild`를 미룬다(후처리 그래프를 다시 고른다) |
| `enablePerPolyCollision` | `Rebuild`를 미룬다 |
| `allowClothActors`, `clothGeometryScale` | 천을 다시 만든다고 적고 `Rebuild`를 미룬다 |
| `slotLayers` | 슬롯 레이어의 준비를 버린다. 다음 pose 평가가 다시 만든다 |
| `rootMotionMode` | 없음(다음 시간 진행과 pose 평가가 읽는다) |
| `displayBones` | 없음(EditorOnly라 `Notify`도 없다 — RMC2901) |
| 나머지 | Render 다시 보내기 표시 |

**`Rebuild` 효과의 순서.** 대체 재질 → 메시 다시 요청 → physics asset 다시 요청 → LOD → 24.3.10절의 body 다시 만들기 → 주 그래프, 단일 노드, 후처리 그래프의 시작·끝 → 그래프의 시작 값 → 단일 노드의 시작 에셋·위치 → 천이다. UE는 편집마다 컴포넌트를 다시 등록해 같은 결과가 된다. 적어 둔 일이 없는 단계는 건너뛰므로 다른 필드의 편집이 메시나 클립을 다시 읽지 않는다.

- 옛 요청은 `Apply`에서 바로 놓는다. 효과 전에 끝난 옛 로드가 새 참조에 들어오지 않는다. 후처리 그래프는 예외다. 어느 그래프를 쓸지 효과가 고르므로 그때까지 앞 그래프의 요청과 재생이 그대로다.
- leader를 따르는 컴포넌트의 LOD는 leader의 값으로 다시 고른다.
- 등록 전에 편집했으면 등록이 그때 값으로 요청하고 적어 둔 일을 지운다.
- 실행 중 `SetSkinnedAsset`·`SetPhysicsAsset`은 전처럼 바로 다시 요청한다. 편집이 미뤄 둔 다시 요청도 함께 끝낸다. 편집한 값과 같은 값을 주어도 그렇다. 바뀜 통지는 옛 사본을 지우기 전에 온다.
- 실행 중 `SetAnimationToPlay`·`SetInitial…`·`SetAnimationRandomSeed`·`SetAllowClothActors`·`SetClothGeometryScale`은 전처럼 저장 값만 바꾼다(38.10절, UE의 `AnimationData`와 같다).
- `SetSyncLod`는 통지하지만 Render를 다시 보내지 않는다. LodSync가 프레임마다 부른다.

**애니메이션.** UE `PostEditChangeProperty`(`SkeletalMeshComponent.cpp:1501-1605`)를 따른다.

- `animationToPlay`·`initialLooping`·`initialPlaying`·`initialPlayRate`·`initialBlendInput`을 바꾸면 단일 노드를 저장 값으로 다시 시작한다. UE는 편집마다 컴포넌트를 다시 등록하고 `InitAnim(true)`가 저장 값으로 시작한다(`:1151`). 그래서 편집한 값이 다시 열었을 때의 모습과 같다. 에셋이 그대로면 이미 읽은 클립이나 블렌드의 사본을 바로 붙인다.
- 다시 시작하며 낸 Ended의 처리기가 모드를 바꾸면 끝난 채로 둔다.
- `initialPosition`을 바꾸면 그 위치로 옮기고 pose를 평가한다. 이벤트는 내지 않는다.
- `animationGraph`를 바꾸면 `SetAnimationGraph`처럼 앞 그래프에 준 파라미터와 레이어, 전이 요청을 버리고 새 그래프를 로드한다. `animationMode`는 바꾸지 않는다. 등록할 때와 모드를 바꿀 때 그래프를 새로 열면 미룬 일도 거기에서 끝난다. 재생하던 그래프가 있으면 효과 전까지는 앞 그래프가 돈다. 그 사이에 준 값도 앞 그래프의 것이라 함께 버린다.
- `initialParameters`·`animationRandomSeed`를 바꾸면 돌고 있는 주 그래프와 후처리 그래프를 저장 값으로 다시 시작한다. 게임이 준 파라미터와 고른 레이어는 남는다. 자료를 다시 읽지 않는다. 도는 그래프가 없으면 다음 시작이 저장 값을 읽으므로 다시 시작하지 않는다.
- 편집은 `initialParameters`에 이름이 같은 항목을 둘 만들 수 있다(실행 중 함수는 거부한다). 재생도 읽는 함수도 뒤의 것을 쓴다.
- `postProcessGraph`·`postProcessEnabled`를 바꾸면 `SetPostProcessGraph`·`SetPostProcessEnabled`와 같은 결과다.
- 꺼진 동안 undo로 바뀐 시작 값은 다시 켤 때 맞춘다.
- UE와 다른 점 둘. UE는 이 분류가 아닌 필드를 편집해도 다시 등록하므로 재생이 처음으로 돌아간다. Rocks는 그대로 둔다. `enableAnimation`을 끄면 UE의 다시 등록은 참조 pose로 돌아가고, Rocks는 실행 중 `SetEnableAnimation`처럼 지금 pose를 지킨다. 꺼진 동안 undo가 `animationGraph`를 비우면 재생할 것이 없으므로 참조 pose로 돌아간다.
- 애니메이션이 꺼져 있으면 `Animation` 분류의 다른 필드는 모두 편집할 수 없다(`EnableIf = "enableAnimation"` — UE `EditCondition`).

**범위.** `initialPosition`은 [0, 길이]로 옮긴다(UE `ValidatePosition`). 길이는 클립이면 초이고 애니메이션 블렌드면 1이다. 에셋이 없으면 0이고, 아직 읽지 않았으면 음수만 0으로 옮긴다. LOD 번호·거리·배율의 음수는 0으로, `capsuleIndirectShadowMinVisibility`와 `clothVelocityScale`은 [0, 1]로, `clothGeometryScale`은 [0, 10000]으로, `postProcessMaxLod`의 −1보다 작은 값은 −1로 옮긴다. `skinCacheUsage`는 메시 LOD 상한에서 자른다.

**남은 것.** 편집 World는 컴포넌트를 Tick하지 않아 옮긴 pose가 skinning까지 가지 않는다. viewport가 skinned 메시의 pose를 그릴 때 함께 연다.

시험 `SkinnedFieldEdit_*`(`SkinnedFieldEditTests.cpp`)와 `ClothSimulation_EditRecreatesTheCloth`: 편집 필드마다 setter·`Apply`, 메시·physics asset·LOD·클립·위치·모드가 효과 뒤에 바뀌고 undo로 돌아옴, 다른 편집이 메시를 다시 읽지 않음, 실행 중 setter와의 순서, 범위 맞춤, 천 다시 만들기, follower의 LOD, 꺼진 동안의 undo, Ended 처리기의 모드 바꾸기, 그래프와 후처리 그래프와 그래프의 시작 값(`SkeletalMeshGraphEdit_*` — `SkeletalMeshGraphEditTests.cpp`). `SkeletalPhysicsLoad_EditDropsTheOldRequest`는 로드 중의 편집을 본다.

### 38.16 편집 미리 보기의 본 옮기기(MXR19)

메시 편집기가 본을 골라 돌리고 옮겨 보는 기능의 바탕이다(MeshEditor 17장 MX9d). UE의 `UAnimPreviewInstance::ModifyBone`(`Editor/AnimGraph/Private/AnimPreviewInstance.cpp`)에 해당한다. 에디터 데이터가 있는 빌드에만 있고(`ROCKS_WITH_EDITOR_DATA`), 저장하지 않으며, 스크립트에 보이지 않는다.

| `SkeletalMeshComponent`의 함수 | UE | 내용 |
|---|---|---|
| `SetPreviewBoneOffset(bone, offset)` | `ModifyBone` | 본의 값을 넣거나 바꾼다 |
| `SetPreviewBoneOffsets(offsets)` | (없음) | 목록을 통째로 바꾼다. 여러 본을 함께 끌 때와 실행 취소에 쓴다 |
| `PreviewBoneOffsets()` | `GetBoneControllers` | 지금 목록이다(넣은 순서) |
| `FindPreviewBoneOffset(bone)` | `FindModifiedBone` | 본의 값이다 |
| `FindPreviewBoneBase(bone)` | (없음) | 옮기지 않았을 때의 본 자리다(component 공간) |
| `RemovePreviewBoneOffset(bone)` | `RemoveBoneModification` | 본의 값을 뺀다 |
| `ClearPreviewBoneOffsets()` | `ResetModifiedBone` | 모두 뺀다 |

값의 타입은 `PreviewBoneOffset`(`bone`, `offset`)이고 헤더는 `WorldIntegration/Components/PreviewBoneOffset.h`다.

**뜻.** 값은 재생 중인 본의 좌표계에서 더하는 변환이다. 새 local = `offset` × 재생 중인 local이고, scale, 회전, 이동 순으로 적용한다. 부모 기준 값을 통째로 바꾸는 것이 아니므로 클립을 재생하면 애니메이션 위에서 함께 움직인다. UE의 `Replace`와 `BCS_BoneSpace`가 같은 결과다. UE는 component 공간을 거치므로 부모의 scale이 축마다 다르고 회전이 섞이면 조금 다를 수 있다. 자식은 함께 움직이고 다른 본은 애니메이션을 그대로 따른다.

gizmo와 숫자 칸은 옮기지 않았을 때의 본 자리를 기준으로 셈한다. `FindPreviewBoneBase`가 준다. 옮긴 본의 변환이 `offset` × 기준이다. UE는 `offset`의 역변환을 본의 변환에 곱해 구하는데(`GetRelativeTransformReverse`), scale이 0이거나 축마다 다른 scale에 회전이 섞이면 구할 수 없다.

**넣는 자리.** 애니메이션 그래프나 단일 클립, 컴포지션, 관성 블렌드, 후처리 그래프까지 끝난 local에 곱해 component 공간을 채우고, local은 곱하기 전 값으로 돌려놓는다. 관성 블렌드와 다음 평가가 옮긴 값을 다시 읽지 않는다. 후처리 그래프 뒤에 넣는 까닭은 보이는 본을 그대로 끌기 위해서다. 후처리가 옮긴 값을 다시 고치면 gizmo와 본이 어긋난다. 컴포넌트의 자세가 곧 옮긴 자세이므로 skinning, 소켓, kinematic body, motor 목표, 물리 섞기, 천이 따로 할 일 없이 모두 그것을 쓴다. morph와 커브는 그대로다.

**규칙.**

- 바꾸면 자세를 바로 다시 계산한다. 물리와 천은 다음 Tick에 따라온다. 클립이 없으면 참조 자세 위에 더한다. 애니메이션 이벤트의 처리기 안에서 바꾸면 그 진행이 끝난 뒤의 계산이 따른다.
- 본 이름으로 기억하므로 메시, 클립, 애니메이션 모드를 바꿔도, 다시 등록해도 남는다. UE는 클립을 바꾸면 비운다(`UAnimPreviewInstance::SetAnimationAsset`). 비우려면 부르는 쪽이 `ClearPreviewBoneOffsets`를 부른다. 메시에 없는 본의 값은 기억만 한다. 이름은 World의 이름 풀에 있는 것이다.
- 메시를 다시 읽으면 옮긴 자세에서 물리 body와 천을 만든다.
- 지금 LOD에서 계산하지 않는 본은 목록을 바꿀 때만 기준 local로 한 번 맞춘다. 뺀 값이 그 본에 남지 않는다.
- 항등 값도 목록에 남는다. 없애려면 뺀다.
- 자세를 계산하지 않는 동안(leader를 따름, `enableAnimation`이 꺼짐, `noSkeletonUpdate`)에는 자세가 바뀌지 않는다. 다시 계산하면 그때 목록을 따른다. `forceRefPose`를 켜면 옮긴 본도 보이지 않는다(UE와 같다). follower는 leader의 옮긴 자세를 쓰고 자기 목록은 쓰지 않는다.
- `EvaluateAnimationBones`는 애니메이션의 자세를 묻는 함수라 옮긴 값을 넣지 않는다.
- 이름이 비었거나 유한한 단위 회전 변환이 아니면 `InvalidArgument`다. 목록에 같은 본이 두 번 있어도 그렇다. 실패하면 그대로다.
- UE의 커브 컨트롤러(`bCurveController`)와 키 넣기(`SetKey`)는 애니메이션 편집기의 일이라 하지 않는다.

시험 `SkeletalMeshPreviewPose_*`(`SkeletalMeshPreviewPoseTests.cpp`): 참조 자세 위, 재생 중인 본의 좌표계(회전·이동·scale과 자식), 재생을 따라감과 단일 노드 끝, 목록 바꾸기, 쓸 수 없는 값, 메시 다시 읽기와 새 body의 자리, 없는 본, 계산하지 않는 동안과 leader, 계산하지 않는 LOD의 본, 이벤트 처리기 안, 옮기지 않은 자리, 관성 블렌드와 본 질의, 할당 실패, 물리 body와 소켓.
