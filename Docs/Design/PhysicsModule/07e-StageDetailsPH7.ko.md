# 물리 모듈 — 7.1 단계별 구현 세부(PH7)

[목차](README.ko.md) · [7. 단계·시험·결정](07-StagesDecisions.ko.md) · [PH6](07d-StageDetailsPH6.ko.md)

7장 단계 표의 PH7(물리 재질) 구현 세부다. 절 번호는 7장 그대로다.

### 7.1.31 PH7 물리 재질(2026-12-02)

UE `UPhysicalMaterial`(PhysicsCore — 마찰·정지 마찰·반발·밀도·질량 거듭제곱·결합 방식·잠듦 문턱·표면 종류)에 대응하는 물리 재질 에셋과, body·삼각형·hit에 재질을 쓰는 경로를 더한다. 사용자 지시(2026-12-02): 물리 세션이 직접 한다.

**UE 근거(5.8).**

- 재질 값과 기본값(`PhysicalMaterial.cpp:42–60`): Friction 0.7, StaticFriction 0, Restitution 0.3, Density 1 g/cm³, SleepLinearVelocityThreshold 1, SleepAngularVelocityThreshold 0.05, SleepCounterThreshold 4, RaiseMassToPower 0.75, 결합 방식 Average(둘 다), SurfaceType Default. `bOverrideFrictionCombineMode`·`bOverrideRestitutionCombineMode`는 5.8에서 읽는 곳이 없다(Chaos는 재질의 결합 방식을 늘 쓴다 — `ChaosEngineInterface.cpp:244–246`).
- 접촉 결합(`PBDCollisionConstraints.cpp:455–500`): 두 재질의 결합 방식 가운데 큰 값(`ChooseCombineMode` — Average < Min < Multiply < Max, `Defines.h:160–164`)으로 마찰·반발을 합친다. 정지 마찰은 재질마다 max(Friction, StaticFriction)을 같은 방식으로 합친다. 한쪽만 재질이면 그 값이다.
- body 재질 우선순위(`FBodyInstance::GetSimplePhysicalMaterial` — `BodyInstance.cpp:3178–3247`, 높은 것부터): body `PhysMaterialOverride` → 컴포넌트 override(`GetPhysicsMaterialOverride`) → BodySetup `PhysMaterial` → 머티리얼(`GetPhysicsMaterialBase` → `GetPhysicalMaterial`) → 엔진 기본 물리 재질.
- complex 충돌 삼각형은 섹션 머티리얼의 물리 재질을 쓴다(`GetComplexPhysicalMaterials`).

**하위 단계.**

| 단계 | 내용 |
|---|---|
| PH7a1 | body 재질 값(`BodyMaterial` — World), Jolt 사상(밀도·질량 거듭제곱·접촉 결합 — 접촉 listener, 부분별 재질), `CombineMode`를 Collision으로, 장면 접점 `SetBodyMaterial`, `PrimitiveComponent`의 재질 값 전달(`SetBodyMaterial` — 해석은 PH7a2) |
| PH7a2 | 물리 재질 에셋(`PhysicalMaterial` — 새 Runtime 모듈 `PhysicsAssets`), body override(`BodySettings::physMaterialOverride`)·메시 물리 재질(`StaticMesh::physicalMaterial` — UE BodySetup `PhysMaterial`) 해석과 로드 |
| PH7b1a | Material 모듈: 물리 재질 필드를 hard 참조로(MPQ-PhysicalMaterial을 텍셀 재질 몫으로 좁힘 — `Material::physicalMaterial`, `MaterialInstance` override 표지·참조), 선행 검사 항목 제거, stable id, 머티리얼 사슬 해석 함수, 재쿠킹(머티리얼·렌더 세션과 맞춤) |
| PH7b1b | 물리 쪽: 메시 슬롯 머티리얼의 물리 재질을 로드 사본에, 단순 형상 우선순위에 머티리얼 슬롯 0, 컴포넌트 override 머티리얼(MeshComponent 머티리얼 slot 범위 — 렌더 RS0b와 공유), slot 번호 상수 한 곳 |
| PH7b2a | 삼각형별 물리 재질 런타임(섹션 머티리얼 슬롯 — PH6e5에서 옮김): 삼각형 슬롯 번호, Jolt 메시 슬롯 재질(32개 한도 — 나눔), 부분 슬롯 재질 표·접촉 선택, 컴포넌트 표(body override면 비움) |
| PH7b2b | 쿠킹 삼각형의 슬롯 번호(쿠킹 형식 판 올림·복원 때 슬롯 재질 다시 달기, MeshTools·MeshAnimationAssets 문서) |
| PH7b3 | hit 재질(`HitResult::physicalMaterial`·`surfaceType` — `QueryParams::returnPhysicalMaterial`, 접촉 hit), 표면 종류 이름 표(UE `UPhysicsSettings::PhysicalSurfaces`) |

**PH7a 구현 세부(PH7a1 — 재질 값·물리 사상·전달, PH7a2 — 에셋·해석·로드).**

- 에셋 `PhysicalMaterial`(`PhysicsAssets` 모듈 — AssetRuntime·Collision에 의존, 물리 모듈은 에셋을 모른다): `friction`, `staticFriction`, `restitution`, `density`(g/cm³), `raiseMassToPower`, `frictionCombineMode`·`restitutionCombineMode`(`CombineMode`), `sleepLinearVelocityThreshold`·`sleepAngularVelocityThreshold`·`sleepCounterThreshold`, `surfaceType`(UE `EPhysicalSurface` — 0 = Default, 1–62 = 프로젝트 표면, 이름 표는 PH7b), 기본값은 UE 생성자 값(필드는 UE처럼 float). UE의 Strength·DamageModifier(파괴 — Chaos 고유)·SoftCollision·BaseFrictionImpulse(실험)·DebugColor는 넣지 않는다(쓰는 곳이 없다). override 플래그 둘은 5.8에서 효과가 없어 넣지 않는다. 검증(`Validate` — 해석 때 `MakeBodyMaterial`이 부른다, 저장·로드는 막지 않는다): 비유한 값, 음수 마찰·밀도·문턱, 반발 [0, 1] 밖, 질량 거듭제곱 [0.1, 1] 밖, 표면 62 초과는 `InvalidArgument`. `MakeBodyMaterial`은 대표 에셋만 받는다(원천 id가 null이면 장면이 기본 재질로 보므로 `InvalidArgument`). `ReadPhysicalBodyMaterial(registry, access, object, out)`이 객체를 열어 바꾼다(다른 클래스 `TypeMismatch`).
- `CombineMode`는 Physics `PhysicsSettings.h`에서 Collision `CombineMode.h`로 옮긴다(에셋 모듈이 물리 모듈에 기대지 않게 — 값·순서 그대로, 리플렉션 stable id는 Collision으로 옮긴다).
- body 재질 값 `BodyMaterial`(Collision `BodyMaterial.h` — 물리 장면 접점이 받는 값 struct, 에셋 모듈이 만들고 World·Physics가 쓰므로 둘 다 기대는 Collision에 둔다. PH7a1에 World에 두었다가 PH7a2에서 옮겼다): 위 필드 가운데 물리가 쓰는 것(마찰·정지 마찰·반발·밀도·질량 거듭제곱·결합 방식 둘·표면 종류)과 원천 재질 asset id(hit 결과용 — PH7b). 기본값 = UE 기본 재질. `BodyCreateDesc::material`과 `PhysicsScene::SetBodyMaterial`(형상 교체 — 밀도가 바뀐다).
- Jolt 사상:
  - 밀도: 형상 밀도(kg/m³ — 하한 0.09, UE `BodyUtils.cpp:37–45`)는 body 재질 밀도다(질량에 넣지 않는 원소는 0). 공유 hull 키(7.1.30절)의 질량 기여 bool을 밀도 bit 값으로 바꾼다(재질이 다른 body는 다른 항목).
  - 질량 거듭제곱: `ComputeBodyMass`가 body 재질 값을 쓴다(UE `ApplyMassPropertiesModifiers`의 `PhysMat->RaiseMassToPower`). weld 부분은 부분마다 그 부분 컴포넌트 재질이다.
  - 부분별 재질: body 재질은 부분(루트·weld 자식 — 7.1.22절)마다다(`BodyCreateDesc::material`·`BodyWeldDesc::material`). 밀도·질량 거듭제곱은 그 부분 재질, 접촉은 맞은 하위 형상의 부분 재질이다(UE weld는 원래 body의 형상 재질을 그대로 둔다). `SetBodyMaterial(body, component, material)`은 component의 부분(루트 또는 weld 자식) 재질을 바꾼다. 밀도·질량 거듭제곱이 바뀌면 형상을 다시 만들고 질량을 다시 계산하며, 접촉 값만 바뀌면 값만 바꾼다(다음 접촉부터).
  - 장면 접점 검증: `CreateBody`·`WeldBody`·`SetBodyMaterial`은 `IsValidBodyMaterial`(마찰·정지 마찰·밀도 유한 0 이상, 반발 [0, 1], 질량 거듭제곱 [0.1, 1], 표면 62 이하)이 아니면 거부하고 Warning(`InvalidBodyMaterial`)을 남긴다(계약 위반은 크게 — 에셋 검증과 같은 범위).
  - 마찰·반발: body `mFriction`·`mRestitution`에 루트 재질 값을 넣고, 접촉 listener(`OnContactAdded`·`OnContactPersisted`)가 두 body 재질로 UE 결합을 다시 계산해 `ContactSettings::mCombinedFriction`·`mCombinedRestitution`에 넣는다(Jolt 결합 함수는 상태 없는 함수 포인터라 재질 결합 방식을 볼 수 없다). 결합 방식 = 두 재질 값 가운데 큰 것(UE `ChooseCombineMode`). Jolt는 마찰이 하나라 정지 마찰은 쓰지 않는다(한계 — UE는 정지 구간에 max(마찰, 정지 마찰) 결합 값을 쓴다). 장면 결합 설정(PhysicsSettings 결합 방식 — 6.6절)은 기본 재질(`source` null — 재질 에셋이 없는 body)의 결합 방식이 된다. 이것은 Rocks 확장이다(UE 5.8은 프로젝트 결합 설정을 쓰지 않고 기본 재질은 늘 Average — 장면 기본값이 Average면 같다). `source`가 null인 값의 두 mode 칸은 보지 않는다(값 struct 설명에 적는다).
  - manifold reduction: 부분 접촉 재질(마찰·반발·결합 방식·원천)이 서로 다르면 body의 manifold reduction을 끈다(합친 manifold는 하위 형상 ID 하나만 남겨 한 부분 재질로 결합한다 — `Body.h:88-91`, 7.1.24절의 충돌 켬 규칙과 같은 자리).
  - 잠듦 문턱: Jolt는 장면 값 하나라 재질 문턱은 쓰지 않는다(한계 — 값은 에셋에 보존).
- PH7a2 배치(결정):
  - 에셋 모듈 `PhysicsAssets`(Runtime — AssetRuntime·Collision): `PhysicalMaterial`(`Asset` 파생 — 필드 위 목록, 검증은 해석 때 `IsValidBodyMaterial`과 같은 범위로 하고 위반은 Warning 뒤 다음 우선순위).
  - 메시 재질: `StaticMesh::physicalMaterial`은 Hard 참조(`ObjectRef<PhysicalMaterial>` — UE BodySetup `PhysMaterial`이 hard 참조라 메시와 함께 로드)다. 메시 로드 사본(`StaticMeshLoadInfo`)이 그 재질 값(`BodyMaterial`, 원천 = 재질 패키지 id)을 읽어 담는다. 쿠킹 패키지에도 남는다.
  - override: `BodySettings::physMaterialOverride`(Collision — 타입 없는 `SoftObjectRef<Object>`, UE는 hard `TObjectPtr`이지만 World 객체의 에셋 참조는 soft 참조라(엔진 런타임 30.1절) 패키지 의존·redirect에 잡히게 한다. Collision은 `PhysicalMaterial`을 모르므로 대상 클래스는 해석 때 검사하고, 하위 객체 경로는 받지 않는다 — Warning)다. World 모듈은 에셋을 못 읽으므로 World에 해석 접점 `BodyMaterialResolver`(추상 — `Request(component, asset)`·`Release(component)`·`IsPending(component)`, 넣기는 Request 안에서 하지 않는다)를 두고 `World::SetBodyMaterialResolver`로 꽂는다(물리 장면 접점과 같은 규칙 — Initialized·TearingDown에서만, 겹치면 `AlreadyExists`, 종료가 비운다). WorldIntegration의 `BodyMaterialResolverSubsystem`(필수 의존 `ComponentAssetLoader`)이 loader slot `BodyMaterialAssetSlot`(= 1, 메시 slot 0과 다르다)으로 구현해 꽂고, 통지가 에셋 범위에서 값을 읽어(`ReadPhysicalBodyMaterial`) 범위를 나와 `PrimitiveComponent::ApplyOverrideBodyMaterial(requested, material)`로 넣는다(실패면 Warning `PhysMaterialUnresolved` 뒤 null — override 없음).
  - 컴포넌트: `PrimitiveComponent`는 등록 때 override가 있으면 접점에 요청하고(접점이 없는 World·요청 실패면 Warning `PhysMaterialUnresolved` — 조용히 무시하지 않는다), 등록 해제 때 놓고 받은 값을 지운다. `SetPhysMaterialOverride(softRef)`(UE `SetPhysMaterialOverride`)는 등록된 동안이면 옛 요청을 놓고 다시 요청한다. null이면 받은 값을 지우고 다음 우선순위로 바꾸고, 아니면 새 값이 올 때까지 지금 실효 재질을 둔다(UE는 재질이 이미 로드돼 있어 곧바로 바뀐다 — Rocks는 비동기라 다음 우선순위를 거쳐 질량이 두 번 바뀌지 않게 한다). `ApplyOverrideBodyMaterial`은 requested가 지금 override(경로 없는 대표 에셋)와 다르면(늦은 옛 요청)·범위 밖 값·원천이 requested가 아니면(null 원천은 결합 방식을 무시한다) `InvalidArgument`다. 요청이 대기 중이면 `IsReadyToStart`가 거짓이다(메시 로드와 같다 — 소유 Actor 시작을 미룬다). override 값을 처음 기다리는 동안(받은 값 없음)은 body를 만들지 않는다(`WantsSystemState` — 메시 형상처럼, 다음 우선순위 재질로 시뮬레이션하지 않는다). 값이 오면(실패 통지 포함) `ApplyOverrideBodyMaterial`이 body를 만든다. 실효 재질 = override 값이 있으면 그것, 없으면 `FallbackBodyMaterial()`(가상 — 기본 재질, `StaticMeshComponent`는 로드 사본의 메시 재질)이고 `RefreshBodyMaterial`이 바뀐 값을 body에 반영한다. 곧 물리 상태를 다시 만들거나 이미 지운 자리(메시 사본 변경, 등록 해제)는 값만 정한다(`UpdateBodyMaterialValue` — 곧 지울 body의 형상·질량을 다시 계산하지 않는다).
  - 한계(PH7b 전): body 재질은 메시 삼각형 원소에도 쓰인다. UE `GetComplexPhysicalMaterials`(BodyInstance.cpp:3301–3330)는 BodySetup `PhysMaterial`을 건너뛰고 섹션 머티리얼의 물리 재질을 쓴다 — 삼각형별 재질(PH7b)에서 맞춘다.
  - PH7a1의 값 setter `PrimitiveComponent::SetBodyMaterial`은 없앤다(UE에도 재질 값 setter는 없고 재질 에셋 override만 있다 — 실효 값이 해석과 어긋나지 않게). 메시 물리 재질을 쓸 수 없으면(다른 클래스·범위 밖 값) 메시 로드는 계속하고 메시 물리 재질이 없는 것으로 두며(다음 우선순위 — PH7b1b부터 머티리얼 슬롯 0) Warning이다(UE에는 쓸 수 없는 경우가 없다).
- 해석(우선순위 높은 것부터, UE와 같다): `BodySettings::physMaterialOverride`(PhysicalMaterial 에셋 id — 대상 클래스는 해석 때 검사, UE `PhysMaterialOverride`) → 메시 `StaticMesh::physicalMaterial`(UE BodySetup `PhysMaterial` — 정적 메시 컴포넌트) → (PH7b 머티리얼) → 기본 재질. 컴포넌트 override(`GetPhysicsMaterialOverride` — `PrimitiveComponentPhysics.cpp:1634–1637`)는 body의 `PhysMaterialOverride`를 다시 돌려줄 뿐이라 따로 두지 않는다(결과가 같다).
- 로드: 재질 에셋은 `ComponentAssetLoader`의 별도 slot으로 요청한다(메시 slot과 같은 방식 — 33장). 통지가 에셋 값을 `BodyMaterial`로 읽어 컴포넌트에 넣고 body 재질을 바꾼다. 로드 전·실패면 다음 우선순위(실패는 Warning — 조용히 넘기지 않는다), 대상이 `PhysicalMaterial`이 아니면 `TypeMismatch` Warning이다. override·메시 재질이 바뀌면 다시 요청한다.

- 컴포넌트 전달(PH7a1, PH7a2에서 바꿈): 실효 재질 값(`GetBodyMaterial`)을 body를 만들 때·weld할 때 desc에 넣고, 값이 바뀌면 body가 있을 때(World 안 — 등록 전에는 값만 쥔다) 장면 `SetBodyMaterial`을 부른다. 기본은 UE 기본 재질 값이다.

**PH7a 시험.** 에셋(PH7a2): 기본값이 UE 값, 검증 거부. 물리(PH7a1): 마찰 결합(Min·Average·Max — 미끄러짐 감속 μ g t), 반발 결합(Max·Min·Multiply — 튀는 속도 비), weld 부분 재질 접촉(미끄러운 자식 + 기본 루트는 그 사이 — manifold reduction 끔), 밀도·질량 거듭제곱이 질량에(상자 질량 식, weld 자식 부분), 공유 hull이 밀도별 항목, `SetBodyMaterial`이 질량을 바꾸고 접촉 값만 바꾸면 질량 그대로, 범위 밖 재질 거부, 해석(PH7a2): World 접점 규칙, 컴포넌트 override(가짜 접점 — 등록 요청·대기 중 시작 안 함·옛 요청·범위 밖 거부·값이 질량에·실패 통지는 기본·바꾸면 놓고 다시 요청·해제가 놓음), 접점 없는 World는 기본 재질과 Warning, loader 경로(메시 재질이 메시와 함께 로드, 쓸 수 없는 메시 재질은 기본과 Warning, override > 메시 재질 > 기본, 범위 밖·타입 불일치 Warning 뒤 다음 우선순위, override를 지우면 메시 재질). 시험 위치: 장면·컴포넌트는 `PhysicsMaterialTests.cpp`·`PhysicsWorldTests.cpp`, 에셋·로드는 `StaticMeshLoadTests.cpp`(쿠킹 패키지 LoadRig — 재질 패키지와 hard 참조 메시를 더했다).

### 7.1.32 PH7b 머티리얼 물리 재질·삼각형별 재질·hit 재질(2026-12-02)

**UE 근거(5.8).**

- 머티리얼 물리 재질: `UMaterial::PhysMaterial`(hard `TObjectPtr<UPhysicalMaterial>` — `Material.h:463`, MIC `PhysMaterial`·`bOverridePhysMaterial` — `MaterialInstance.h:639`·`:705`), `GetPhysicalMaterial`은 없으면 엔진 기본 물리 재질(`Material.cpp:2380–2386`). `UMaterialInstance`는 `bOverridePhysMaterial`이면 자기 `PhysMaterial`(null이면 엔진 기본), 아니면 부모 값, 부모가 없으면 엔진 기본이다(재진입이면 기본 머티리얼의 값 — `MaterialInstance.cpp:2148–2179`). Mask·Map(`PhysMaterialMask`·`PhysicalMaterialMap`)은 Chaos 텍셀 재질(마스크 텍스처)이고 RenderTrace 출력은 플러그인이다.
- 단순 형상(`GetSimplePhysicalMaterial` — `BodyInstance.cpp:3178–3247`): body override → 컴포넌트 override(기본 null) → BodySetup `PhysMaterial` → 컴포넌트 머티리얼 슬롯 0(`GetMaterial(0)` — 컴포넌트 override 머티리얼, 없으면 메시 슬롯 머티리얼)의 `GetPhysicalMaterial` → 엔진 기본.
- 복잡 형상(`GetComplexPhysicalMaterials` — `BodyInstance.cpp:3290–3360`): body override면 그 하나(모든 삼각형), 아니면 컴포넌트 머티리얼 슬롯마다(`GetNumMaterials`) 그 머티리얼의 물리 재질(없으면 엔진 기본) — BodySetup `PhysMaterial`은 건너뛴다. 슬롯이 없거나 목록이 비면 단순 형상 재질이다(`BodyInstance.cpp:4596–4602`). 삼각형은 섹션 머티리얼 슬롯 번호를 face 재질 index로 쓴다(쿠킹 `FTriMeshCollisionData::MaterialIndices` — `uint16`, Chaos 사상은 `uint8` 256개 — `PhysInterface_Chaos.cpp:85`, 범위 밖 face index는 null — `:87–90`). `ComplexCollisionMesh`의 섹션 번호도 소유 컴포넌트 머티리얼 슬롯으로 읽는다(UE와 같다).
- 접촉 재질: Chaos는 constraint 하나에 재질 하나다 — manifold 점 0의 face 재질(`PBDCollisionConstraints.cpp:447–457` "only support one material shared by all manifold points", 접촉 이벤트도 같다 — `EventDefaults.cpp:45–53`). 런타임 `UMeshComponent::SetMaterial`은 `UpdatePhysicalMaterials`만 부르고 질량은 다시 계산하지 않는다(`MeshComponent.cpp:123–127`, `BodyInstance.cpp:551–562` — `SetPhysMaterialOverride`는 질량도 — `:3143–3153`).
- hit 재질: `FHitResult::PhysMaterial`(`TWeakObjectPtr` — `HitResult.h:123`)은 `FCollisionQueryParams::bReturnPhysicalMaterial`일 때 채운다. 삼각형이면 그 face 재질, 아니면 형상 재질이다. 접촉 `NotifyHit`의 hit 재질은 상대 body 재질이다(`Actor.cpp:5710` `PhysMaterial[1]` — `FRigidBodyContactInfo`는 둘 다 쥔다). 표면 종류 이름은 `UPhysicsSettings::PhysicalSurfaces`(`PhysicsSettings.h:361` — `FPhysicalSurfaceName` 표면 번호·이름 표, 0 = Default)다.

**PH7b1a 구현 세부(Material 모듈 — 머티리얼·렌더 세션과 맞춤).**

- 필드(MaterialSystem 4장·19.9절 개정 — 그 스펙의 "hard로 바꾸지 않는다" 결정을 뒤집는다: 메시 슬롯 머티리얼이 hard라 물리 재질도 hard면 메시와 함께 상주하고 UE와 같다): `Material::physicalMaterial`을 `ObjectRef<PhysicalMaterial>`로, `MaterialInstance::physicalMaterialOverride`(`Optional<MaterialAssetReference>`)를 `overridePhysicalMaterial`(bool — UE `bOverridePhysMaterial`)·`physicalMaterial`(`ObjectRef<PhysicalMaterial>` — UE `PhysMaterial`)로 바꾼다. stable id는 `ids add --field`. Material 모듈이 PhysicsAssets에 의존한다(PhysicsAssets는 AssetRuntime·Collision만 — 순환 없음). hard 참조라 쿠킹 의존(Hard)이 기록된다.
- `MaterialPrerequisiteCheck`에서 `physicalMaterial`·`physicalMaterialOverride` 항목을 뺀다(풀린 선행). Mask·Map·RenderTrace 출력은 TODO로 남기고 선행 이름을 텍셀 재질 몫으로 좁힌다(마스크 텍스처 재질은 Jolt에 대응이 없다).
- 물리 재질은 번역·셰이더 job 키에 들어가지 않는다(번역 키 입력 `MaterialTranslationKeyDesc`는 그래프·traits·static·대상·원천뿐이라 머티리얼 객체가 없다 — 구조적으로 밖, `MaterialTranslationKey.cpp:349–389`). Hard 의존이라 물리 재질을 바꾸면 그것을 쓰는 머티리얼·인스턴스·메시의 cookKey(Hard SCC)가 바뀌어 다시 쿠킹된다(셰이더는 캐시 재사용).
- 해석 함수(Material — 머티리얼 사슬을 안다): `ResolveMaterialPhysicalMaterial(registry, access, material) → Result<ObjectHandle>`(null = 엔진 기본 — UE `GetPhysicalMaterial`). 인스턴스 사슬은 UE 순서대로 걷고, 순환(검증 V3 오류라 로드된 데이터에는 없어야 한다)은 사슬 길이 상한(`MaxMaterialPhysicalMaterialChain`)으로 막아 null(엔진 기본)로 둔다(Warning — 처음 인스턴스 에셋 id, UE 재진입이면 기본 Surface 머티리얼의 값이고 EC4 기본 머티리얼은 물리 재질이 없어 같다).
- 옛 값은 이어받지 않는다(하위호환 없음 — 머티리얼 패키지 재쿠킹, 렌더 세션에 알림). `MaterialInstance::physicalMaterialOverride` stable id는 은퇴(retire)하고 두 필드를 새로 등록한다. 엔진 기본 머티리얼(`/Engine/Materials/M_DefaultSurface`)은 같은 id로 다시 임포트한다.
- 교환(2026-12-04): UX9a(d14206703)·UX9b(cb12aabff)·UX9c(026286664) push — 인스턴스 override는 UX4b2.
- 협의(2026-12-02): 머티리얼 소유 rocks-55 승인(MaterialSystem 스펙 필드 설명은 rocks-55가 맞춤), 렌더 rocks-23 동의(번역·셰이더 키 밖, slot 범위 — 시작 16·크기 64·넘으면 등록 거부). UE 물리 재질 임포트는 교환 rocks-43의 UX9b(`unreal_physical_material` 임포터 — 열 필드 1:1, 나머지 UnsupportedSetting)·UX9c(머티리얼 PhysMaterial 행·MIC override 두 칸을 참조 대입 — PH7b1a 뒤)다(UnrealExchange 개정 40 14장).

**PH7b1b 구현 세부(물리 쪽 — 슬롯 0·override 머티리얼).**

- slot 번호: loader slot 상수는 한 헤더에 모은다(EngineAssets `ComponentAssetSlots.h` — 메시 0, body 재질 override 1, MeshComponent 머티리얼 범위 시작·크기). 엔진 런타임 33장에 slot 표를 둔다.
- 메시 슬롯 재질: `StaticMeshLoadInfo::slotMaterials`(`Array<BodyMaterial>` — 메시 슬롯마다 메시 슬롯 머티리얼 사슬의 물리 재질 값, 없으면 기본 재질)를 메시 범위에서 읽는다(머티리얼·사슬·물리 재질이 hard라 상주). 읽기 실패(다른 클래스·범위 밖 값)는 그 슬롯만 기본 재질과 Warning.
- 컴포넌트 override 머티리얼(`MeshComponent::overrideMaterials` — soft): MeshComponent가 머티리얼 slot 범위를 하나 갖고(override 슬롯 i → slot 시작 + i) 준비 통지가 시스템별 몫을 채운다 — 지금은 물리(머티리얼 사슬 물리 재질 값), RS0b에서 렌더가 같은 통지에 붙는다(같은 머티리얼을 두 범위로 이중 요청하지 않는다). 렌더 세션과 PH7b1b 전에 맞춘다. 등록 때 대기면 `IsReadyToStart`가 거짓이고 body는 override 재질 첫 대기 규칙을 따른다. 게임 중 `SetMaterial`의 다시 요청은 시작을 막지 않고 새 값까지 지금 값을 둔다.
- 머티리얼 슬롯 재질 변경은 접촉 값만 바꾸고 질량은 다시 계산하지 않는다(UE `SetMaterial` → `UpdatePhysicalMaterials` — 밀도·질량 거듭제곱이 달라도 질량 유지, 다음 물리 상태 재생성 때 반영). 장면 접점에 접촉 값만 바꾸는 경로를 둔다.
- 단순 형상 우선순위(`FallbackBodyMaterial` — `StaticMeshComponent`): 메시 물리 재질 → 슬롯 0 실효 재질(override 머티리얼 슬롯 0의 값, 없으면 메시 슬롯 0 값) → 기본 재질. 슬롯이 없으면 기본 재질이다. 사슬 끝의 "엔진 기본"은 기본 재질(source null)이다.
- 스켈레탈 메시는 범위 밖이다(UE도 `GetMaterial(0)`·BodySetup 사슬 — 스켈레탈 물리 단계에서 같은 규칙).
- 구현(PH7b1b): MeshComponent가 override 슬롯마다 상태(없음·대기·받음·옛 값 유지 대기·실패)와 물리 재질 값을 쥐고(`OverrideSlotBodyMaterial(i)` — 받은 값이 있을 때만, 실패·없음이면 메시 슬롯), 준비 통지(`ApplyOverrideMaterialPhysics`)가 넣는다. 등록 때 낸 요청이 모두 끝날 때까지 `WantsSystemState(Physics)`가 거짓이고 끝나면 body를 만든다. 접촉 값만 보내기는 `PrimitiveComponent::RefreshBodyContactMaterial`이 body에 들어간 값(`sceneMaterial_` — 생성·weld·전체 반영 때 쥔다)의 밀도·질량 거듭제곱을 두고 장면 `SetBodyMaterial`을 부른다(장면은 밀도가 같으면 형상을 다시 만들지 않는다). 메시 사본 `slotMaterials`는 메시 통지가 에셋 범위에서 읽는다(쓸 수 없는 슬롯은 기본 재질과 Warning). 상한은 null이 아닌 override 번호로 센다(뒤쪽 null은 세지 않는다). 기다림은 받은 통지·null로 지움·곧바로 실패한 요청 어느 쪽이든 대기 슬롯이 없어지면 풀리고, 늦게 만든 body는 루트로서 자손을 합친다(`CreateDeferredBody` — UE ApplyWeldOnChildren, override 물리 재질 PH7a2 경로도 같다). 전체 반영(`ApplyBodyMaterial`)은 body에 들어간 값(`sceneMaterial_`)과 대조해 접촉 값만 보낸 뒤 같은 재질로 돌아와도 질량을 다시 계산한다. 시험: 메시 슬롯 0 재질, override 슬롯 0(대기 중 body 없음·시작 미룸·게임 중 바꿈은 질량 유지·지우면 메시 슬롯), override 상한 등록 거부·등록 중 상한 밖 CapacityExceeded·뒤쪽 null 허용, 대기 중 null 지움·비동기 실패에도 body 생성, 받은 값 뒤 곧바로 실패는 메시 슬롯, 슬롯 1 override는 단순 형상 재질 불변, 로드 실패는 메시 슬롯과 Warning. 남은 시험 빈틈: weld 자식 SetMaterial(루트 부분 접촉 값·루트 질량 유지), override 물리 재질과 머티리얼 슬롯 교차.

**PH7b2 구현 세부(삼각형별 재질).**

- Jolt 한도: `MeshShape` 재질은 32개까지다(`FLAGS_MATERIAL_BITS = 5` — `MeshShape.h:212`, 넘으면 "Supporting max 32 materials per mesh" — `MeshShape.cpp:161–164`). Rocks 슬롯은 65535까지라, 충돌 켠 섹션이 쓰는 슬롯만 압축 번호(0부터)로 바꾸고 압축 번호 → 슬롯 표(`TriangleMeshData::slotRemap`)를 둔다. 32개를 넘으면 메시를 압축 번호 32개씩 나눈 `MeshShape` 여럿으로 만들어 StaticCompound에 담는다(한 슬롯으로 접지 않는다 — 조용한 대체 금지, 한도 시험).
- 삼각형 번호: `TriangleMeshData::materialIndices`(삼각형마다 압축 번호 — 섹션 `materialIndex`에서, 렌더 LOD에서 읽을 때 채운다). Jolt 삼각형 `mMaterialIndex`에 넣고 `PhysicsMaterialList`는 압축 번호 수만큼의 자리 표(Jolt 재질 객체는 쓰지 않는다 — `GetMaterialIndex`만 쓴다)다. 공유 메시 키(7.1.30절)에 재질 번호 유무를 넣는다.
- 부분 재질 표: 메시 원소가 슬롯별 재질 배열을 받는다(UE 복잡 재질 목록: body override면 하나, 아니면 컴포넌트 슬롯마다, 비면 단순 형상 재질). 접촉 결합(`ContactMaterial`)은 맞은 하위 형상이 메시면 `MeshShape::GetMaterialIndex(subShapeID)` → 슬롯 표로 재질을 고른다(단일 부분 빠른 경로에도 메시 갈래). 범위 밖 번호는 단순 형상 재질(UE null → 기본 — Rocks는 그 body 재질)과 진단 Warning 없음(데이터 손상은 쿠킹·로드 검사가 거른다).
- manifold reduction은 끄지 않는다(UE는 constraint 하나에 manifold 점 0의 face 재질 하나 — Jolt 합친 manifold가 첫 하위 형상 ID를 남기는 것과 같다. 정적 레벨 메시에서 끄면 닿는 모든 body가 꺼진다). 7.1.31절 weld 부분 규칙은 그대로다(UE weld 부분은 따로 constraint).
- 쿠킹 삼각형(7.1.30절 PH6e3b): 삼각형 재질 index는 Jolt 직렬화 `mTree` flag에 남고(`MeshShape.cpp:1214–1226`) 재질 목록은 남지 않는다 — 복원 뒤 `GetMaterialIndex`는 쓰이고 `GetMaterial`은 기본값이다. 쿠킹은 자리 표를 넘기고 압축 → 슬롯 표를 함께 굽는다(쿠킹 형식 schema 판 올림 — 재쿠킹). MeshTools 쿠킹이 섹션 `materialIndex`를 넘긴다(MeshAnimationAssets 5.6절 hook 갱신 — rocks-33 요청).

- 구현(PH7b2a): `TriangleMeshData::materialSlots`(삼각형마다 `uint16` 슬롯 — `ExtractStaticMeshCollisionTriangles`의 선택 출력, 섹션 `materialIndex`가 uint16 밖이면 CorruptData). Jolt 메시는 삼각형마다 `SlotPhysicsMaterial`(슬롯 번호만 담는 `JPH::PhysicsMaterial` 파생 — Rocks 형상에서 기본이 아닌 Jolt 재질은 이것뿐)을 달고, 접촉은 `TriangleSlotAt`(루트 형상 `GetMaterial(subShapeID)` — compound·감싸기를 Jolt가 따라간다)로 슬롯을 찾는다. 압축 번호 표 대신 재질 객체가 슬롯을 들고 있어 remap을 따로 쥐지 않는다. 쓰는 슬롯이 32개를 넘으면 32개씩 나눈 메시를 StaticCompound에 담는다. 부분 표는 `ShapePart::triangleMaterials`(`SharedPtr<const TriangleMaterialTable>` — 부분 값 복사에도 나눠 쥔다), 장면 접점 `SetBodyTriangleMaterials`(접촉 값만, 같은 표면 무동작), 생성·weld가 값 범위를 검사한다(범위 밖 InvalidArgument). 컴포넌트는 `BuildTriangleMaterials`(가상 — `StaticMeshComponent`: body override면 비움, 아니면 메시 슬롯마다 override 머티리얼 값 또는 메시 슬롯 값)를 생성·weld desc에 넣고 재질 변경 때 보낸다. PH7b2b 전까지 쿠킹 삼각형에는 슬롯이 없다: 개발 구성은 원천 삼각형에 슬롯이 있으면 형식 판정(불일치 Warning 포함)은 그대로 하고 복원 대신 원천으로 만든다. 쿠킹 삼각형만 있는 원소(Release)는 모든 삼각형이 부분 재질이고 슬롯 표가 있으면 프로세스에서 한 번 Warning이다. 메시를 나누면 나뉜 경계 모서리를 Jolt가 이웃 없는 모서리로 봐 미끄러질 때 걸릴 수 있다(한계 — 나눌 때 Warning). 슬롯 재질은 자기 RTTI가 없어 Jolt 재질 직렬화(`SaveMaterialState`)를 쓰지 않는다 — PH7b2b는 복원 뒤 슬롯 재질을 직접 다시 단다. 슬롯 압축은 uint16 조회표로 O(삼각형 수)다. WeldBody는 삼각형 표를 응답 묶음보다 먼저 만든다(실패 경로 누수 없음). 슬롯 0이 아닌 슬롯만 바뀌어도 표를 보낸다(`RefreshBodyContactMaterial`이 먼저 보낸다). 시험: 슬롯 띠 마찰(슬롯 0 미끄럼·슬롯 1 감속), 표 없음은 부분 재질, 표 바꾸기·범위 밖 표는 옛 표 유지, 33슬롯(나눔) 마지막 슬롯, 생성·weld의 범위 밖 표 거부, 섹션 슬롯 번호가 삼각형에. 남은 빈틈: 컴포넌트 수준 슬롯 k>0 SetMaterial의 접촉 반영(여러 섹션 시험 메시), 나뉜 경계를 가로지르는 미끄럼.

**PH7b3 구현 세부(hit 재질·표면 이름).**

- `HitResult::physicalMaterial`(`AssetId` — World는 에셋 객체를 쥐지 않는다, 기본 재질이면 null)과 `surfaceType`(`uint8` — Rocks 추가, UE는 `GetSurfaceType(Hit)`로 재질에서 읽는다)을 `QueryParams::returnPhysicalMaterial`일 때 채운다(삼각형이면 그 슬롯 재질, 아니면 맞은 부분 재질 — 단순 형상 hit는 PH7b2에 기대지 않는다). 접촉 hit(`PhysicsContactHit`)의 `hit` 재질은 상대 body 재질이다(UE `NotifyHit` — `Actor.cpp:5710`). 자기 재질은 따로 `selfPhysicalMaterial`로 둔다.
- 표면 이름 표: Collision에 둔다(PhysicsAssets·World가 Physics에 기대지 않게 — `CombineMode`와 같은 이유): `CollisionSettings::physicalSurfaces`(`Array<PhysicalSurfaceName>` — 번호 1–62·이름, UE `PhysicalSurfaces`), `PhysicalSurfaceNameOf(settings, type) → StringView`(0은 "Default", 없는 번호는 빈 이름). 중복 번호·범위 밖은 설정 검증이 거부한다.

**PH7b 시험.** PH7b1: 머티리얼·인스턴스 사슬 해석(override·부모·없음·순환), 메시 슬롯 재질 사본, 슬롯 0 우선순위(메시 재질 > 슬롯 0 > 기본, override 머티리얼 슬롯 0), override 머티리얼 요청·실패 Warning. PH7b2: 슬롯이 다른 두 삼각형 위 미끄러짐이 슬롯 재질 마찰을 따름, body override가 모든 삼각형에, 쿠킹 삼각형 재질 index 왕복, 공유 메시 키. PH7b3: 반환 표지 끄면 null, 삼각형·형상 hit 재질, 접촉 hit 재질, 표면 이름 표 검증.
