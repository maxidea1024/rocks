## 5. 엔진 필드 이관 기록

4.5절 이관(CU1f)의 근거 표다. 엔진 모듈 `ROCKS_PROPERTY`에 붙인 편집 지정자마다 UE 5.8 대응 필드와 그 `UPROPERTY` 지정자·meta의 파일·행을 남긴다. 필드 주석에는 근거를 적지 않는다(4.5절 원칙).

### 5.1 표기

- **열:** Rocks 필드(도구 이름) · 붙인 지정자(노출·범주·표시·범위 — 기존 실행 지정자는 적지 않는다) · UE 대응(`UPROPERTY` 행) · 비고.
- **UE 경로 약칭:** `E` = `Engine/Source/Runtime/Engine/Classes`, `DC` = `Engine/Source/Editor/DetailCustomizations/Private`.
- **대응 없음:** "Rocks 고유"는 UE 대응 필드가 없어 같은 모듈의 비슷한 필드 규칙을 따른 것이다. "노출 안 함"은 Inspector 행이 아닌 필드다(UE도 편집 노출이 없거나 장부 필드).
- **편집 경로:** `ReadOnly` 필드는 `ROCKS_SETTER`가 있으면 setter를 거쳐 편집하고, 없으면 Inspector가 표시 전용으로 보인다(UiToolkit 7.3 (a)). 값 필드는 setter 유무와 관계없이 UE 노출을 그대로 옮긴다(UE `EditAnywhere`면 `Edit`) — 파생 컴포넌트 setter는 [World 편집](../WorldEditing.ko.md) 3장 표의 "파생 컴포넌트" 행 몫이고, setter가 생기면 지정자를 다시 고치지 않고 편집이 열린다. 장부 필드(Registry 참조)와 구조 명령으로만 바뀌는 필드(부착·`mobility` — WE-D9)는 setter를 두지 않으므로 `DisplayOnly`이거나 노출하지 않는다.
- **표시 문구:** `Help`는 Rocks 문구다(영어 — 1.2절). UE tooltip은 C++ 주석에서 생성되고 Rocks는 주석을 가져가지 않으므로(7.3 (b)) 옮겨 적지 않고 뜻만 맞춘다. `DisplayName`은 기본 표시 이름(1.4절)이 UE 표시와 다를 때만 붙인다.
- **범주 이름:** Rocks 범주 경로는 표시 문자열 그대로이므로 UE 편집기가 보이는 범주 문자열을 쓴다. UE는 `Category` 값을 마디마다 `FName::NameToDisplayString`으로 바꿔 보인다(`Editor/UnrealEd/Private/EditorCategoryUtils.cpp:255-291` — `CascadedShadowMaps` → "Cascaded Shadow Maps", `ComponentTick` → "Component Tick"). UE 상세 커스터마이즈가 범주 표시 이름을 바꾸면(`Tick` → "Actor Tick") 그 표시 이름을 쓴다.
- **UE `Interp`:** UHT가 `Edit` 플래그를 켠다(`Programs/Shared/EpicGames.UHT/Specifiers/UhtPropertyMemberSpecifiers.cs:308-312`). `EditAnywhere` 없이 `interp`만 있는 UE 필드도 `Edit`으로 옮긴다.
- **범위:** UE `ClampMin`·`ClampMax`는 `Min`·`Max`, `UIMin`·`UIMax`는 `SliderMin`·`SliderMax`다(2.3절). Rocks 실행 중 API(`Set*`)가 거부하는 값은 UE에 강제 범위가 없어도 `Min`·`Max`로 막는다(생성 setter는 값을 거부하지 못한다 — WE-D8). 그 결과 UE 끌기 범위가 강제 범위 밖이면(2.3절 규칙 2 오류) 그 끝은 적지 않는다(규칙 1로 강제 범위가 끌기 범위가 된다). 조건부 거부(단위·클래스에 따라 다른 범위)는 강제 범위로 옮기지 않는다.
- **편집 조건:** UE meta `EditCondition`과 클래스 `CanEditChange` 재정의(그 필드를 편집할 수 없는 상태)를 `EnableIf` 하나로 옮긴다(UE는 둘 다 지켜야 편집된다 — `&&`로 잇는다). 필드 값으로 쓸 수 없는 조건(프로젝트 설정·RHI 지원·소유 Actor 상태·Rocks에 없는 기능)은 뺀 부분을 비고에 적는다. 기반 클래스 필드에 파생 클래스만의 조건을 거는 UE 재정의(예: `UPointLightComponent`가 `IntensityUnits`에)는 옮기지 못한다(필드 편집 메타는 선언 클래스에 하나다).
- **도움말:** 이름만으로 뜻이 분명한 필드에는 `Help`를 붙이지 않는다.
- **struct 펼치기:** UE `ShowOnlyInnerProperties`와 UE 상세 커스터마이즈가 struct 멤버를 범주에 바로 올리는 것(`AddProperty(GetChildHandle(...))`)은 `FlattenStruct`다. 올린 멤버는 자기 범주에 보이므로, 바깥 필드 범주에 모으려면 멤버 범주를 struct 표시 이름으로 둔다(2.2절). 고급 위치(`EPropertyLocation::Advanced`)는 멤버의 `Advanced`다. Rocks가 UE 컴포넌트 필드를 설정 struct 하나로 묶은 경우(`HeightFogSettings` 등)는 멤버에 UE 범주를 그대로 두고 바깥 필드를 펼친다.

### 5.2 단위 약어 대응

UE 엔진 소스는 `Units`·`ForceUnits`에 약어를 대소문자 무시로 쓴다(`Runtime/Core/Private/Math/UnitConversion.cpp` `ParseCandidates`, `UnitFromString` 690-706행). Rocks는 `DisplayUnit` 열거자 이름만 받는다(2.4절). `Runtime` 헤더에서 쓰는 약어와 대응이다(빈도는 `Units`·`ForceUnits` 합).

| UE 약어 | 빈도 | Rocks `Units` |
|---|---|---|
| `cm`, `Centimeters` | 34 | `Centimeters` |
| `s`, `Seconds` | 25 | `Seconds` |
| `cm/s` | 9 | `CentimetersPerSecond` |
| `Hz` | 8 | `Hertz` |
| `mm` | 8 | `Millimeters` |
| `deg`, `degrees`, `Degrees` | 10 | `Degrees` |
| `MPa` | 3 | `MegaPascals` |
| `Newtons` | 2 | `Newtons` |
| `NewtonMeters` | 2 | `NewtonMeters` |
| `kgcm` | 1 | `KilogramCentimeters` |
| `Multiplier` | 1 | `Multiplier` |
| `%` | 2 | `Percentage` |
| `us` | 1 | `Microseconds` |
| `radians` | 1 | `Radians` |
| `g/cm3` | 1 | `GramsPerCubicCentimeter` |
| `deg/s` | 1 | `DegreesPerSecond` |

`ForceUnits`는 `Units = "…", FixedUnits`다(2.4절).

### 5.3 World — 핵심(Actor·Component·SceneComponent·Level·TickSettings)

`Engine/Source/Runtime/World/Public/World/` — `Actor.h`·`Component.h`·`SceneComponent.h`·`Level.h`·`WorldTypes.h`·`SoftEntityId.h`.

**Actor** (UE `AActor` — `E/GameFramework/Actor.h`)

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `actorHit` | `Category = "Collision"` | `OnActorHit` 1414 `BlueprintAssignable, Category="Collision"` | 이벤트 범주(2.1절 — 노출 없이 받는다) |
| `actorOverlapBegan` | `Category = "Collision"` | `OnActorBeginOverlap` 1367 | 같다 |
| `actorOverlapEnded` | `Category = "Collision"` | `OnActorEndOverlap` 1374 | 같다 |
| `components` | 노출 안 함 | (`OwnedComponents` — 편집 노출 없음) | 장부 필드. 구성 요소 트리가 보인다 |
| `rootComponent` | 노출 안 함 | `RootComponent` 1023 `BlueprintGetter`만 | 장부 필드 |
| `tickSettings` | `Edit, EditScope = "Archetype", Category = "Actor Tick", FlattenStruct` | `PrimaryActorTick` 317 `EditDefaultsOnly, Category=Tick` | UE는 `DC/ActorDetails.cpp:169-180`이 범주를 "Actor Tick"으로 바꾸고 멤버를 올린다. 멤버 규칙은 아래 TickSettings |
| `enabled` | `Edit, Category = "Activation"` | Rocks 고유 | `Component.enabled`(UE `bAutoActivate`)와 같은 범주 |
| `entityGuid` | `DisplayOnly, Category = "Actor"` | `ActorGuid` 1096 — 행은 `DC/ActorDetails.cpp:600-608` "Actor Guid" | UE는 커스텀 행으로 읽기 전용 표시. setter 없음 |
| `tags` | `Edit, Advanced, Category = "Actor"` | `Tags` 1343 `EditAnywhere, AdvancedDisplay, Category=Actor` | |
| `label` | 노출 안 함 | `ActorLabel` 1233 `UPROPERTY()` | UE도 속성 행이 아니라 상세 머리 이름 칸이다. 이름 칸은 Inspector 머리가 맡는다 |

**Component** (UE `UActorComponent` — `E/Components/ActorComponent.h`)

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `tickSettings` | `Edit, EditScope = "Archetype", Category = "Component Tick", FlattenStruct` | `PrimaryComponentTick` 176 `EditDefaultsOnly, Category="ComponentTick"` | 멤버를 올리는 것은 `DC/ActorComponentDetails.cpp:28-36` |
| `enabled` | `Edit, Category = "Activation"` | `bAutoActivate` 316 `EditAnywhere, Category=Activation` | Rocks는 "원하는 활성 상태" 하나다(UE `bIsActive`는 Transient) |
| `componentTags` | `Edit, Category = "Tags"` | `ComponentTags` 180 `EditAnywhere, Category=Tags` | |

**SceneComponent** (UE `USceneComponent` — `E/Components/SceneComponent.h`)

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `relativeTransform` | `Edit, Category = "Transform"` | `RelativeLocation` 138·`RelativeRotation` 142·`RelativeScale3D` 149 `EditAnywhere, Category=Transform` | UE는 성분 셋이고 meta `Delta`(1.0·1.0·0.0025)·`LinearDeltaSensitivity`가 있다. Rocks는 `Transform` 한 필드라 성분별 끌기 단위는 Transform 행 부품 몫이다(2.10절 `LinearDeltaSensitivity` 미룸) |
| `attachParent`, `attachSocket` | 노출 안 함 | `AttachParent` 108·`AttachSocketName` 112 — 편집 노출 없음 | 부착은 구조 명령 |
| `absoluteLocation`, `absoluteRotation`, `absoluteScale` | `Edit, Advanced, Category = "Transform"` | `bAbsoluteLocation` 170·`bAbsoluteRotation` 174·`bAbsoluteScale` 178 `EditAnywhere, AdvancedDisplay, Category=Transform` | |
| `mobility` | `DisplayOnly, Category = "Mobility"` | `Mobility` 302 `EditAnywhere, Category=Mobility` | Rocks는 구조 명령(자식에도 쓴다 — WorldEditing 3.1절 6항)이고 setter가 없다. 구조 명령 편집 행이 생기면 `Edit`으로 바꾼다 |
| `visible` | `Edit, Category = "Rendering"` | `bVisible` 182 `EditAnywhere, Category=Rendering` | |
| `hiddenInGame` | `Edit, Category = "Rendering"` | `bHiddenInGame` 225 `EditAnywhere, Category=Rendering` | |

UE 클래스 지정자 `hideCategories=(Trigger, PhysicsVolume)`(`SceneComponent.h:87`)는 Rocks에 그 범주가 없어 옮기지 않는다.

**Level** (UE `ULevel` — `E/Engine/Level.h:70`)

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `actors` | 노출 안 함 | `Actors`(편집 노출 없음) | 장부 필드 |
| `name` | `Edit, Category = "Level"` | Rocks 고유 | UE 레벨 이름은 패키지 이름이다. Rocks는 setter 있는 표시 이름 |

**TickSettings** (UE `FTickFunction` — `E/Engine/EngineBaseTypes.h`). 범주는 멤버 모두 "Tick Settings"(struct 표시 이름)라 펼치면 바깥 필드 범주("Actor Tick"·"Component Tick")에 보인다(2.2절 `FlattenStruct`). `Advanced`는 UE 상세 커스터마이즈의 위치를 따른다.

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `tick` | `Edit, DisplayName = "Tick"` | `bStartWithTickEnabled` 216 `EditDefaultsOnly, Category="Tick"` | Rocks는 OnTick을 받는지다(UE `bCanEverTick`·`bStartWithTickEnabled` 둘을 하나로) |
| `phase` | `Edit, Advanced, DisplayName = "Tick Phase"` | `TickGroup` 195 `EditDefaultsOnly, Category="Tick", AdvancedDisplay` | OnTick에 못 쓰는 단계(Physics·LateUpdate)를 고르면 `Validate`가 거부한다. 열거자 거름(UE `ValidEnumValues`)은 2.10절 미룸 |
| `fixedTick` | `Edit` | Rocks 고유 | 고정 스텝 hook |
| `lateTick` | `Edit` | Rocks 고유 | LateUpdate hook |
| `priority` | `Edit, Advanced` | Rocks 고유(가까운 것: `bHighPriority` 226 — UPROPERTY 아님) | |
| `intervalSeconds` | `Edit, DisplayName = "Tick Interval", Min = 0, Units = "Seconds"` | `TickInterval` 257 `EditDefaultsOnly, Category="Tick", meta=(DisplayName="Tick Interval (secs)")` | UE는 단위를 이름에 넣었다. Rocks는 `Units`. 음수는 `Validate`도 거부한다 |
| `tickWhenPaused` | `Edit, Advanced, DisplayName = "Tick Even When Paused"` | `bTickEvenWhenPaused` 208 `EditDefaultsOnly, Category="Tick", AdvancedDisplay` | |

UE `bAllowTickOnDedicatedServer`(220)·`EndTickGroup`(203)은 Rocks에 대응 필드가 없다.

**SoftEntityId** (`entity`·`subPath`) — 노출 안 함. UE `FSoftObjectPath` 멤버(`AssetPath`·`SubPathString`)처럼 struct 행 전체를 선택 부품이 맡는다(필드 이관 때 그 부품 몫).

### 5.4 World — 프리미티브(PrimitiveComponent·Shape·LightingChannels)

`World/Primitives/`·`World/Lights/LightingChannels.h`. 이 필드들은 아직 setter가 없다(실행 중 API `Set*`만 — Inspector는 setter가 생길 때까지 표시 전용, 5.1절).

**PrimitiveComponent** (UE `UPrimitiveComponent` — `E/Components/PrimitiveComponent.h`). UE 행이 `EditAnywhere`이면 지정자 열의 `Edit`을 줄였다. "고급"은 `Advanced`(UE `AdvancedDisplay`).

| Rocks 필드 | 범주 | 그 밖의 지정자 | UE 대응(행) | 비고 |
|---|---|---|---|---|
| 이벤트 `componentHit`·`componentOverlapBegan`·`componentOverlapEnded`·`componentWake`·`componentSleep` | Collision | — | `OnComponentHit` 1456·`OnComponentBeginOverlap` 1467·`OnComponentEndOverlap` 1474·`OnComponentWake` 1480·`OnComponentSleep` 1486 | 이벤트 범주 |
| 이벤트 `componentPhysicsStateChanged` | Physics | — | `OnComponentPhysicsStateChanged` 1497 | |
| `minDrawDistance` | LOD | 고급, `Min = 0`, `Units = "Centimeters"` | `MinDrawDistance` 327 | `Min`은 Rocks 고유(실행 중 API `SetMinDrawDistance`가 음수를 거부), 단위는 2.4절 거리 기본 표기 |
| `desiredMaxDrawDistance` | LOD | 고급, `Min = 0`, `Units = "Centimeters"` | `LDMaxDrawDistance` 336 `DisplayName="Desired Max Draw Distance"` | 기본 표시 이름이 같아 `DisplayName` 없음 |
| `neverDistanceCull`, `allowCullDistanceVolume` | LOD | 고급 | `bNeverDistanceCull` 387·`bAllowCullDistanceVolume` 460 | |
| `castShadow` | Lighting | — | `CastShadow` 547 | |
| `castDynamicShadow`, `castStaticShadow`, `castVolumetricTranslucentShadow`, `castFarShadow` | Lighting | 고급, `EnableIf = "castShadow"`, `DisplayName` UE 그대로 | 567·571·579·599 `EditCondition="CastShadow && (FirstPersonPrimitiveType != …)"` | Rocks에 1인칭 프리미티브 종류가 없어 조건은 `castShadow`만 |
| `castContactShadow`, `castShadowAsTwoSided`, `selfShadowOnly` | Lighting | 고급, `EnableIf = "castShadow"`, `DisplayName` UE 그대로(있는 것만) | 586·625·593 `EditCondition="CastShadow"` | |
| `castInsetShadow` | Lighting | 고급, `EnableIf = "castShadow && !selfShadowOnly"`, `DisplayName = "Dynamic Inset Shadow"` | 606 + `CanEditChange`(`Private/Components/PrimitiveComponent.cpp:1689-1692` `!bSelfShadowOnly`) | |
| `castCinematicShadow` | Lighting | 고급, `EnableIf = "castShadow && mobility == ComponentMobility::Movable"` | 613 + `CanEditChange`(같은 파일 1668-1671) | |
| `castHiddenShadow` | Lighting | 고급, `EnableIf = "castShadow"`, `DisplayName = "Hidden Shadow"` | `bCastHiddenShadow` 621 | 1인칭 조건 같음 |
| `receiveMobileCsmShadows` | Mobile | 고급, `DisplayName = "Receive CSM Shadows"` | `bReceiveMobileCSMShadows` 650 | |
| `singleSampleShadowFromStationaryLights` | Lighting | 고급, `EnableIf = "mobility != ComponentMobility::Static"` | 658 + `CanEditChange`(같은 파일 1663-1666) | |
| `affectDynamicIndirectLighting`, `affectDistanceFieldLighting` | Lighting | 고급 | 555·563 | |
| `receivesDecals`, `renderInMainPass`, `visibleInReflectionCaptures`, `visibleInRealTimeSkyCaptures` | Rendering | 고급 | 488·480·464·468 | |
| `renderInDepthPass` | Rendering | 고급, `EnableIf = "!renderInMainPass"` | `bRenderInDepthPass` 484 | |
| `visibleInSceneCaptureOnly`, `hiddenInSceneCapture` | Rendering | 고급 | 714·717 meta `ToolTip` | UE meta tooltip 뜻을 `Help`로 |
| `ownerNoSee` | Rendering | 고급 | `bOwnerNoSee` 496 `EditCondition` 1인칭 | 조건 없음(1인칭 종류 없음) |
| `onlyOwnerSee`, `holdout`, `treatAsBackgroundForOcclusion`, `useAsOccluder` | Rendering | 고급 | 500·492·504·512 | |
| `renderCustomDepth` | Rendering | 고급, `DisplayName = "Render CustomDepth Pass"` | `bRenderCustomDepth` 711 | |
| `customDepthStencilValue` | Rendering | 고급, `EnableIf = "renderCustomDepth"`, `Min = 0, Max = 255`, `DisplayName = "CustomDepth Stencil Value"` | `CustomDepthStencilValue` 861 `UIMin=0, UIMax=255` | UE는 끌기 범위만, Rocks는 실행 중 API가 0–255 밖을 거부하므로 강제 범위(끌기 범위는 규칙 1로 같다) |
| `customDepthStencilWriteMask` | Rendering | 고급, `EnableIf = "renderCustomDepth"` | 839 `DisplayAfter="CustomDepthStencilValue"` | Rocks는 선언 순서가 이미 뒤라 `DisplayAfter` 없음 |
| `translucencySortPriority` | Rendering | 고급 | 891 | |
| `translucencySortDistanceOffset` | Rendering | 고급, `Units = "Centimeters"` | 901 | |
| `lightingChannels` | Lighting | 고급 | `LightingChannels` 829 | |
| `boundsScale` | Rendering | 고급, `Min = 0, ExclusiveMin`, `SliderMin = 1, SliderMax = 10` | `BoundsScale` 969 `UIMin="1", UIMax="10.0"` | 강제 범위는 Rocks 고유(실행 중 API가 0 이하를 거부) |
| `generateOverlapEvents`, `canCharacterStepUpOn` | Collision | — | `bGenerateOverlapEvents` 428·`CanCharacterStepUpOn` 821 | |
| `collisionProfileName` | Collision | `DisplayName = "Collision Presets"` | `FBodyInstance::CollisionProfileName`(`E/PhysicsEngine/BodyInstance.h:567`) — 행은 BodyInstance 커스터마이즈의 "Collision Presets" | 후보 목록(`Options`)은 충돌 프로필 목록을 돌려줄 함수가 생길 때(선택 부품 몫) |
| `bodySettings` | Collision | `FlattenStruct` | `BodyInstance` 1444 `ShowOnlyInnerProperties` | 멤버(`Collision` 모듈 `BodySettings`)는 Physics 순서에서 옮긴다 |
| `ignoreRadialImpulse`, `ignoreRadialForce` | Physics | — | 664·668 | |
| `returnMaterialOnMove`, `traceComplexOnMove` | Collision | 고급 | 452·445 | |

UE enum 표시 이름(`UMETA(DisplayName)` — `PrimitiveComponent.h:87-98, 121-133`)은 `ROCKS_ENUMERATOR(DisplayName)`으로 옮겼다: `CanBeCharacterBase::Owner` "(Owner)", `RendererStencilMask::Mask255`… "All bits (255), ignore depth" 등(`Default`·`No`·`Yes`는 기본 표시 이름과 같다).

**LightingChannels** (UE `FLightingChannels` — `E/Engine/EngineTypes.h:575-583`): `channel0`–`channel2`는 `Edit, Category = "Channels"`(UE `bChannel0`–`bChannel2` `EditAnywhere, Category=Channels`).

**Shape 계열** (UE `E/Components/ShapeComponent.h`·`CapsuleComponent.h`·`SphereComponent.h`·`BoxComponent.h`)

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `shapeColor` | `Edit, Advanced, Category = "Shape"` | `ShapeColor` 43 | |
| `lineThickness` | `Edit, Category = "Shape", Min = 0` | `LineThickness` 73 | `Min`은 Rocks 고유(실행 중 API가 음수 거부) |
| `dynamicObstacle` | `Edit, Category = "Navigation"` | `bDynamicObstacle` 55 | |
| `capsuleRadius`, `capsuleHalfHeight` | `Edit, Category = "Shape", Min = 0, Units = "Centimeters"` | `CapsuleRadius` 32·`CapsuleHalfHeight` 25 `ClampMin="0", UIMin="0"` | `UIMin`은 규칙 1로 같은 값이라 적지 않는다 |
| `sphereRadius` | `Edit, Category = "Shape", Min = 0, Units = "Centimeters"` | `SphereRadius` 23 | `Min`은 Rocks 고유 |
| `boxExtent` | `Edit, Category = "Shape", Min = 0, Units = "Centimeters"` | `BoxExtent` 24 | 숫자 struct — 성분마다 |

선언 subobject 필드(`TriggerBox`·`TriggerCapsule`·`TriggerSphere`의 `collisionComponent` — UE `ATriggerBase::CollisionComponent` `VisibleAnywhere, Category=TriggerBase`, `E/Engine/TriggerBase.h:21`)는 노출하지 않는다. Rocks는 구성 요소 트리가 subobject를 보인다.

### 5.5 World — 광원(LightComponentBase·LightComponent·Local·Point·Spot·Rect·Directional·SkyLight)

`World/Lights/`. setter 없음(5.4절과 같다). UE 행은 `E/Components/<클래스>.h`, `CanEditChange`는 `Engine/Source/Runtime/Engine/Private/Components/` 아래다(약칭 `PC`). 범주는 모두 UE 그대로("Light" 등). 광원 Actor(`DirectionalLight` 등)의 선언 subobject 필드는 노출하지 않는다(5.4절 끝과 같다).

**LightComponentBase** (UE `ULightComponentBase`)

| Rocks 필드 | 지정자(범주 Light) | UE 대응 | 비고 |
|---|---|---|---|
| `intensity` | `SliderMin = 0, SliderMax = 20` | `Intensity` 36 `interp, UIMin=0, UIMax=20` | 음수 거부는 단위가 EV가 아닐 때만이라 강제 범위 없음(조건부) |
| `lightColor` | `NoAlpha` | `LightColor` 43 `interp, HideAlphaChannel` | |
| `affectsWorld`, `castShadows` | — | 51·57 | |
| `castStaticShadows`, `castDynamicShadows`, `affectTranslucentLighting`, `castVolumetricShadow` | 고급 | 63·69·73·81 | |
| `transmission` | 고급, `EnableIf = "mobility == ComponentMobility::Movable"` | `bTransmission` 77 `EditCondition` | |
| `indirectLightingIntensity` | `SliderMin = 0, SliderMax = 6` | 115 `interp` | |
| `volumetricScatteringIntensity` | `SliderMin = 0.25, SliderMax = 4`, `EnableIf = "mobility != ComponentMobility::Static"` | 119 `interp` + `PC/LightComponent.cpp:349-361` | |

**LightComponent** (UE `ULightComponent`, `CanEditChange` `PC/LightComponent.cpp:690-772`)

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `temperature` | Light, `SliderMin = 1700, SliderMax = 12000`, `DisplayAfter = "useTemperature"`, `EnableIf = "useTemperature"` | `Temperature` 56 + `CanEditChange` | 켈빈. `Units`는 붙이지 않는다(UE도 없다 — 표시 단위 설정의 온도 기본이 섭씨라 켈빈 값이 바뀌어 보인다) |
| `useTemperature` | Light | 68 | |
| `maxDrawDistance` | Performance, `Units = "Centimeters"` | 60 | |
| `maxDistanceFadeRange` | Performance, `EnableIf = "maxDrawDistance > 0"`, `Units = "Centimeters"` | 64 `EditCondition` | |
| `specularScale`, `diffuseScale` | Light 고급, `Min = 0, Max = 1` | 89·95 `UIMin=0, UIMax=1` | 강제 범위는 Rocks 고유(실행 중 API 거부) |
| `shadowResolutionScale` | Light 고급, `Min = 0`, `SliderMin = 0.125, SliderMax = 8` | 103 | |
| `shadowBias`, `shadowSlopeBias` | Light 고급, `SliderMin = 0, SliderMax = 1` | 112·122 | 0–10 거부는 클래스에 따라 다르다(`LimitsShadowBias`) — 강제 범위 없음 |
| `shadowSharpen` | Light 고급, `SliderMin = 0, SliderMax = 1`, `DisplayName = "Shadow Filter Sharpen"` | 126 | |
| `contactShadowLength` | Light 고급, `Min = 0, SliderMax = 0.1`, `EnableIf = "castDynamicShadows"` | 130 + `CanEditChange` | |
| `contactShadowLengthInWorldSpace` | Light 고급, `DisplayName = "Contact Shadow Length In World Space Units"`, `EnableIf = "castDynamicShadows"` | `ContactShadowLengthInWS` 134 | |
| `castTranslucentShadows` | Light 고급 | 149 | |
| `lightingChannels` | Light 고급, `EnableIf = "mobility != ComponentMobility::Static"` | 192 + `CanEditChange` | |

**LocalLightComponent·PointLightComponent·SpotLightComponent·RectLightComponent**

| Rocks 필드 | 지정자(범주 Light) | UE 대응 | 비고 |
|---|---|---|---|
| `intensityUnits` | — | `IntensityUnits` 27 `EditCondition="!bUseIESBrightness"` | IES 없음. Point의 `CanEditChange`(`PC/PointLightComponent.cpp:247-250` `bUseInverseSquaredFalloff`)는 기반 필드라 못 옮긴다(5.1절) |
| `attenuationRadius` | `Min = 0`, `SliderMin = 8, SliderMax = 16384, SliderExponent = 5`, `Units = "Centimeters"` | 45 `interp` | |
| `inverseExposureBlend` | 고급, `Min = 0, Max = 1` | 35 `UIMin=0, UIMax=1` | |
| `useInverseSquaredFalloff` | 고급 | Point 29 | |
| `lightFalloffExponent` | 고급, `Min = 0.0001`, `SliderMin = 2, SliderMax = 16`, `EnableIf = "!useInverseSquaredFalloff"` | Point 37 `interp` + `PC/PointLightComponent.cpp:243-246` | UE `PostEditChange`도 `KINDA_SMALL_NUMBER`(1e-4) 아래를 올린다(264행) |
| `sourceRadius`, `softSourceRadius`, `sourceLength` | `Min = 0, Max = 10000, SliderMax = 1000`, `Units = "Centimeters"` | Point 44·51·58 `UIMax=1000, ClampMax=10000` | |
| `innerConeAngle`, `outerConeAngle` | `SliderMin = 1, SliderMax = 80`, `Units = "Degrees"` | Spot 22·26 | |
| `sourceWidth`, `sourceHeight` | `Min = 1, Max = 100000, SliderMax = 1000`, `Units = "Centimeters"` | Rect 32·39 `UIMin=0, UIMax=1000, ClampMax=100000` | Rocks는 1 미만 거부 → UE `UIMin=0`은 규칙 2 위반이라 적지 않는다 |
| `barnDoorAngle` | `Min = 0, Max = 88`, `Units = "Degrees"` | Rect 45 `UIMax=90` | 실행 중 API가 88 초과를 거부 → `UIMax=90`은 적지 않는다 |
| `barnDoorLength` | `Min = 0.1`, `Units = "Centimeters"` | Rect 51 `UIMin=0` | 같은 이유 |

**DirectionalLightComponent** (UE `UDirectionalLightComponent`, `CanEditChange` `PC/DirectionalLightComponent.cpp:1114` 이하). 캐스케이드 조건 `C` = `castShadows && castDynamicShadows && mobility != ComponentMobility::Static`(UE `bShadowCascades`에서 그림자 반경 > 0을 뺀 것 — 반경은 정적 조명 허용 여부에 따라 고르는 값이라 필드 식으로 쓸 수 없다).

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `lightSourceAngle`, `lightSourceSoftAngle` | Light, `Min = 0, SliderMax = 5`, `Units = "Degrees"`, `DisplayName = "Source Angle"`·`"Source Soft Angle"` | 137·143 | |
| `shadowAmount` | Light 고급, `Min = 0, Max = 1` | 262 `interp, ClampMin=0, ClampMax=1` | |
| `dynamicShadowDistanceMovableLight`, `dynamicShadowDistanceStationaryLight` | Cascaded Shadow Maps, `Min = 0, SliderMax = 20000`, `Units = "Centimeters"`, `DisplayName` UE 그대로, `EnableIf = "castShadows && castDynamicShadows"` | 58·65 + `CanEditChange` | UE의 mobility·정적 조명 허용 조건은 뺐다 |
| `dynamicShadowCascades` | Cascaded Shadow Maps, `Min = 0, Max = 10, SliderMax = 4`, `DisplayName = "Num Dynamic Shadow Cascades"`, `EnableIf = C` | 72 | `Max`는 실행 중 API(`MaxShadowCascades`) |
| `cascadeDistributionExponent` | 같은 범주, `Min = 0.1, Max = 10, SliderMin = 1, SliderMax = 4`, `DisplayName = "Distribution Exponent"`, `EnableIf = C` | 79 | |
| `cascadeTransitionFraction` | 같은 범주, `Min = 0.0001, Max = 0.3`, `DisplayName = "Transition Fraction"`, `EnableIf = C` | 91 `UIMin=0, UIMax=0.3` | |
| `shadowDistanceFadeoutFraction` | 같은 범주, `Min = 0, Max = 1`, `DisplayName = "Distance Fadeout Fraction"`, `EnableIf = C` | 98 | |
| `shadowCascadeBiasDistribution` | Light 고급, `Min = 0, Max = 1` | 27 | |
| `farShadowCascadeCount` | 같은 범주 고급, `Min = 0, Max = 10, SliderMax = 4`, `EnableIf = C` | 111 | |
| `farShadowDistance` | 같은 범주 고급, `Min = 0, SliderMax = 800000`, `Units = "Centimeters"`, `EnableIf = C && farShadowCascadeCount > 0` | 117 | |
| `forwardShadingPriority` | Light 고급, `Min = 0` | 130 `ClampMin=0` | |
| `atmosphereSunLight` | Atmosphere And Cloud | 163 `DisplayName="Atmosphere Sun Light"`(기본과 같다) | |
| `atmosphereSunLightIndex` | 같은 범주 고급, `Min = 0, Max = 1` | 169 | |
| `atmosphereSunDiskColorScale` | 같은 범주 고급 | 175 | |

**SkyLightComponent** (UE `USkyLightComponent`, `CanEditChange` `PC/SkyLightComponent.cpp:581` 이하)

| Rocks 필드 | 지정자(범주 Light) | UE 대응 | 비고 |
|---|---|---|---|
| `realTimeCapture` | `EnableIf = "mobility != ComponentMobility::Static"` | 107 + `CanEditChange`(Movable·Stationary) | |
| `sourceType` | `EnableIf = "!realTimeCapture"` | 111 + `CanEditChange`(`!IsRealTimeCaptureEnabled()`) | UE는 플랫폼 지원도 본다 — 뺐다 |
| `sourceCubemapAngle` | `SliderMin = 0, SliderMax = 360`, `Units = "Degrees"`, `EnableIf = "sourceType == SkyLightSourceType::SpecifiedCubemap"` | 119 + `CanEditChange` | |
| `cubemapResolution` | `Min = 1` | 123 | 강제 범위는 실행 중 API |
| `skyDistanceThreshold` | `Min = 0`, `Units = "Centimeters"` | 130 | |
| `captureEmissiveOnly` | 고급 | 134 | |
| `lowerHemisphereIsBlack` | 고급, `DisplayName = "Lower Hemisphere Is Solid Color"` | 142 | |
| `lowerHemisphereColor` | 고급, `EnableIf = "lowerHemisphereIsBlack"` | 145 + `CanEditChange` | |

### 5.6 World — 환경(Decal·Reflection Capture·Height Fog·Sky Atmosphere)

`World/Environment/`. setter 없음(5.4절). 환경 Actor의 선언 subobject 필드는 노출하지 않는다.

**DecalComponent** (UE `UDecalComponent` — `E/Components/DecalComponent.h`): 모두 `Edit, Category = "Decal"`. `fadeStartDelay`·`fadeDuration`·`fadeInStartDelay`·`fadeInDuration`은 `Units = "Seconds"`, `decalSize`는 `Units = "Centimeters"`. UE 행 `SortOrder` 38·`FadeScreenSize` 41·`FadeStartDelay` 47·`FadeDuration` 53·`FadeInDuration` 56·`FadeInStartDelay` 59·`bDestroyOwnerAfterFade` 65·`DecalSize` 81·`DecalColor` 85. UE `DecalSize`의 `AllowPreserveRatio`(비율 고정 단추)는 Vector 행 부품 몫이라 옮기지 않는다.

**ReflectionCaptureComponent 계열** (UE `E/Components/ReflectionCaptureComponent.h`, `CanEditChange` `PC/ReflectionCaptureComponent.cpp:1093-1104`)

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `sourceType` | Reflection Capture, `DisplayName = "Reflection Source Type"` | `ReflectionSourceType` 38 | Rocks 필드 이름이 짧아 UE 표시 이름을 붙였다 |
| `sourceCubemapAngle` | Reflection Capture, `SliderMin = 0, SliderMax = 360`, `Units = "Degrees"`, `EnableIf = "sourceType == ReflectionSourceType::SpecifiedCubemap"` | 46 + `CanEditChange` | |
| `brightness` | Reflection Capture, `SliderMin = 0.5, SliderMax = 4` | 50 | |
| `captureOffset` | Reflection Capture 고급, `Units = "Centimeters"` | 54 | |
| `runtimeSkylightScale` | Reflection Capture | 58 | |
| `runtimeCapture` | Runtime Capture | `bRuntimeCapture` 69 | |
| `maxViewDistance` | Runtime Capture, `ShowIf = "runtimeCapture"`, `SliderMin = 0, SliderMax = 100000`, `Units = "Centimeters"` | 77 `EditCondition="bRuntimeCapture", EditConditionHides` | `EditCondition` + `EditConditionHides`는 `ShowIf`(3장) |
| `finiteFarPlane` | Runtime Capture, `ShowIf = "runtimeCapture && maxViewDistance > 0"` | `bFiniteFarPlane` 83 | |
| `influenceRadius` (Sphere) | Reflection Capture, `SliderMin = 8, SliderMax = 16384`, `Units = "Centimeters"` | `SphereReflectionCaptureComponent.h:18` | |
| `influenceRadiusScale` (Plane) | Reflection Capture, `SliderMin = 8, SliderMax = 16384` | `PlaneReflectionCaptureComponent.h:18` | UE 값 그대로(배율인데 끌기 범위가 반지름과 같다) |
| `boxTransitionDistance` (Box) | Reflection Capture, `SliderMin = 1, SliderMax = 1000`, `Units = "Centimeters"` | `BoxReflectionCaptureComponent.h:18` | |

**HeightFogComponent·HeightFogSettings·HeightFogData** (UE `UExponentialHeightFogComponent` — `E/Components/ExponentialHeightFogComponent.h`, `FExponentialHeightFogData` — `Engine/Source/Runtime/Engine/Public/Rendering/ExponentialHeightFogData.h:17-28`, `CanEditChange` `PC/ExponentialHeightFogComponent.cpp:180-238`). Rocks는 UE 컴포넌트 필드를 `HeightFogSettings` 하나로 묶었으므로 컴포넌트 필드 `settings`는 `Edit, FlattenStruct`이고 멤버는 UE 범주를 그대로 둔다(5.1절). 강제 범위는 `IsValidHeightFogSettings`(`World/Private/Environment/HeightFogSettings.cpp` — UE `PostEditChangeProperty` clamp와 같다)를 따른다.

| Rocks 멤버 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `fogDensity` (두 struct) | Exponential Height Fog Component, `Min = 0, Max = 10, SliderMax = 0.05` | 22 `interp, UIMin=0, UIMax=.05` | `Max`는 UE `PostEditChange` clamp |
| `fogHeightFalloff` (두 struct) | 같은 범주, `Min = 0, Max = 2, SliderMin = 0.001` | 29 | |
| `fogHeightOffset` (`HeightFogData`) | 같은 범주, `Units = "Centimeters"` | 데이터 struct 28 | |
| `secondFogData` | 같은 범주 | 33 | |
| `fogInscatteringLuminance` | 같은 범주, `DisplayName = "Fog Inscattering Color"` | 42 | UE `CanEditChange`(cubemap 없음·CVar)는 Rocks에 cubemap 참조가 없어 옮기지 않는다 |
| `skyAtmosphereAmbientContributionColorScale` | 같은 범주 | 46 | |
| `skyLightCaptureAffectsHeightFogStrength` | Inscattering Texture, `Min = 0, SliderMax = 1`, `DisplayName` UE 그대로 | 57 | UE `CanEditChange`의 플랫폼 지원 조건은 뺐다 |
| `skyLightCaptureAffectsHeightFogRoughness` | Inscattering Texture, `Min = 0, Max = 1`, `EnableIf = "skyLightCaptureAffectsHeightFogStrength > 0"`, `DisplayName` UE 그대로 | 61 + `CanEditChange` | |
| `inscatteringColorCubemapAngle` | Inscattering Texture, `Min = 0, Max = 360`, `Units = "Degrees"` | 65 `UIMin=0, UIMax=360` | 강제 범위는 Rocks 검사. UE 조건(cubemap 있음)은 cubemap 참조가 생길 때 |
| `inscatteringTextureTint` | Inscattering Texture | 69 | 같다 |
| `fullyDirectionalInscatteringColorDistance`, `nonDirectionalInscatteringColorDistance` | Inscattering Texture, `Min = 0, Max = 8796093022208, SliderMin = 1000, SliderMax = 1000000`, `Units = "Centimeters"` | 73·77 | `Max`는 UE `WORLD_MAX`. "비방향 ≤ 완전 방향"은 필드 사이 조건이라 범위로 못 쓴다 — `Help`로 알린다 |
| `directionalInscatteringExponent` | Directional Inscattering, `SliderMin = 2, SliderMax = 64` | 86 `interp` | |
| `directionalInscatteringStartDistance` | Directional Inscattering, `Units = "Centimeters"` | 95 | |
| `directionalInscatteringLuminance` | Directional Inscattering, `DisplayName = "Directional Inscattering Color"` | 107 | |
| `fogMaxOpacity` | Exponential Height Fog Component, `Min = 0, Max = 1` | 115 | |
| `startDistance` | 같은 범주, `Min = 0, Max = 8796093022208, SliderMax = 5000`, `Units = "Centimeters"` | 119 | |
| `endDistance`, `fogCutoffDistance` | 같은 범주, `Min = 0, Max = 87960930222080`, 끌기 범위 UE 그대로, `Units = "Centimeters"` | 123·127 | `Max`는 `WORLD_MAX` × 10(Rocks 검사) |
| `enableVolumetricFog` | Volumetric Fog, `DisplayName = "Volumetric Fog"` | 135 | |
| `volumetricFog*` 일곱 | Volumetric Fog, `DisplayName`·끌기 범위 UE 그대로, 거리 셋은 `Units = "Centimeters"` | 143·150·158·162·168·174·180·183 | |
| `overrideLightColorsWithFogInscatteringColors` | Volumetric Fog 고급 | 191 | |
| `holdout`, `renderInMainPass`, `visibleInReflectionCaptures`, `visibleInRealTimeSkyCaptures` | Rendering 고급 | 233·237·241·245 | |

**SkyAtmosphereComponent·SkyAtmosphereSettings·SkyAtmosphereTentDistribution** (UE `USkyAtmosphereComponent`·`FTentDistribution` — `E/Components/SkyAtmosphereComponent.h`). 컴포넌트 필드 `settings`는 `Edit, Category = "Planet", FlattenStruct`. 멤버의 범주·범위·`SliderExponent`·`DisplayName`·`HideAlphaChannel`(→ `NoAlpha`)은 UE 행 그대로다(26–175행). 다른 점:

- 거리는 km다(UE도 km — 필드 주석). `Units = "Kilometers", FixedUnits`로 둔다: 표시 단위 설정의 거리 기본이 cm라 고정하지 않으면 6360 km가 cm로 보인다.
- `transmittanceMinLightElevationAngle`에 `Units = "Degrees"`.
- 강제 범위는 UE `ClampMin`·`ClampMax`와 `IsValidSkyAtmosphereSettings`가 같다(`SkyAtmosphereSettings.cpp` 상수가 UE 값).
- UE 필드 이름 오타 `AerialPespectiveViewDistanceScale`(155)는 Rocks `aerialPerspectiveViewDistanceScale`이고 기본 표시 이름이 UE `DisplayName`과 같다.

### 5.7 World — 카메라(CameraComponent·SpringArmComponent·PostProcessComponent)

**CameraComponent** (UE `UCameraComponent` — `E/Camera/CameraComponent.h`)

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `fieldOfView` | Camera Settings, `Min = 5, Max = 170`, `Units = "Degrees"` | `FieldOfView` 43 `UIMin=5, UIMax=170, ClampMin=0.001, ClampMax=360` | 강제 범위는 Rocks `SetFieldOfView`가 거부하는 범위(`MinFieldOfView`·`MaxFieldOfView`) |
| `projection` | Camera Settings, `DisplayName = "Projection Mode"` | `ProjectionMode` 225 | |
| `orthoWidth` | Camera Settings, `Min = 0, ExclusiveMin`, `Units = "Centimeters"` | `OrthoWidth` 65 | Rocks `SetOrthoWidth`가 0 이하를 거부 |
| `aspectRatio` | Camera Settings, `Min = 0.1, Max = 100`, `EnableIf = "constrainAspectRatio"` | `AspectRatio` 107 | |
| `constrainAspectRatio`, `usePawnControlRotation` | Camera Options | 119·204 | |

**SpringArmComponent** (UE `USpringArmComponent` — `E/GameFramework/SpringArmComponent.h`)

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `targetArmLength`, `socketOffset`, `targetOffset` | Camera, `Units = "Centimeters"` | 24·28·32 | |
| `probeSize` | Camera Collision, `Min = 0`, `EnableIf = "doCollisionTest"`, `Units = "Centimeters"` | 36 `editcondition` | `Min`은 Rocks 검사 |
| `doCollisionTest`, `probeChannel` | Camera Collision(`probeChannel`은 `EnableIf = "doCollisionTest"`) | 44·40 | |
| `usePawnControlRotation`, `inheritPitch`·`Yaw`·`Roll` | Camera Settings | 56·60·65·69 | |
| `enableCameraLag`, `enableCameraRotationLag` | Lag | 75·82 | |
| `useCameraLagSubstepping` | Lag 고급 | 89 | |
| `cameraLagSpeed`, `cameraRotationLagSpeed` | Lag, `Min = 0, Max = 1000`, `EnableIf` 각 lag bool | 100·104 | |
| `cameraLagMaxTimeStep` | Lag 고급, `Min = 0.005, Max = 0.5`, `EnableIf = "useCameraLagSubstepping"`, `Units = "Seconds"` | 108 | |
| `cameraLagMaxDistance` | Lag, `Min = 0`, `EnableIf = "enableCameraLag"`, `Units = "Centimeters"` | 112 | |

**PostProcessComponent** (UE `UPostProcessComponent` — `E/Components/PostProcessComponent.h`)

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `settings` | `Edit, Category = "Post Process Volume", FlattenStruct` | `Settings` 28 `interp, meta=(ShowOnlyInnerProperties)` | 멤버 규칙은 5.10절 |
| `priority` | Post Process Volume | 35 | |
| `blendRadius` | Post Process Volume, `Min = 0, SliderMax = 6000`, `Units = "Centimeters"` | 39 | |
| `blendWeight` | Post Process Volume, `SliderMin = 0, SliderMax = 1` | 43 | |
| `postProcessEnabled` | Post Process Volume, `DisplayName = "Enabled"` | `bEnabled` 47 | |
| `unbound` | Post Process Volume | `bUnbound` 51 | |

### 5.8 World — 스플라인(SplineComponent)

UE `USplineComponent` — `E/Components/SplineComponent.h`.

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `position`, `rotation`, `scale` | Points | `SplineCurves` 231 `EditAnywhere, Category=Points` | UE는 곡선 셋을 담은 struct 하나다. `InterpCurve`는 숫자 struct가 아니므로(enum 멤버) `Units`를 붙이지 않는다(2.4절) |
| `reparamStepsPerSegment` | Spline 고급, `Min = 4, Max = 100` | 255 `ClampMin=4, ClampMax=100` | |
| `duration` | Spline, `Min = 0`, `Units = "Seconds"` | 259 | `Min`은 Rocks 검사 |
| `stationaryEndpoints` | Spline 고급, `EnableIf = "!closedLoop"` | 263 | |
| `closedLoop` | Spline | 290 | |
| `loopPositionOverride` | Spline, `InlineToggle` | 293 `InlineEditConditionToggle` | |
| `loopPosition` | Spline, `EnableIf = "loopPositionOverride"` | 296 | |
| `defaultUpVector` | Spline | 322 | |

### 5.9 World — 이동(Movement·NavMovement·Projectile·Rotating·PathMover)

`Engine/Source/Runtime/World/Public/World/Movement/`.

**MovementComponent** (UE `UMovementComponent` — `E/GameFramework/MovementComponent.h`)

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `velocity` | Velocity, `Units = "CentimetersPerSecond"` | 95 | |
| `constrainToPlane` | Planar Movement | 154 | |
| `planeConstraintNormal`, `planeConstraintOrigin`, `snapToPlaneAtStart` | Planar Movement, `EnableIf = "constrainToPlane"`(원점은 `Units = "Centimeters"`) | 106·114·158 | |
| `planeConstraintAxis` | Planar Movement, `EnableIf = "constrainToPlane"`, `DisplayName = "Plane Constraint Axis Setting"` | `PlaneConstraintAxisSetting` 194 | |
| `autoRegisterUpdatedComponent`, `autoUpdateTickRegistration`, `tickBeforeOwner` | Movement Component | 147·135·143 | |

**NavMovementComponent** (UE `UNavMovementComponent` — `E/GameFramework/NavMovementComponent.h:55`, 멤버 `FNavMovementProperties` — `E/AI/Navigation/NavigationTypes.h`)

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `navMovementProperties` | Nav Movement | 55 | struct 머리 행을 둔다(UE도 펼치지 않는다) |
| `fixedPathBrakingDistance` | Nav Movement, `EnableIf = "useFixedBrakingDistanceForPaths"`, `Units = "Centimeters"` | 423 | |
| `updateNavAgentWithOwnersCollision`, `useAccelerationForPaths`, `stopMovementAbortPaths` | Nav Movement | 427·431·439 | |
| `useFixedBrakingDistanceForPaths` | Nav Movement, `EnableIf = "useAccelerationForPaths"` | 435 | |

**ProjectileMovementComponent** (UE `UProjectileMovementComponent` — `E/GameFramework/ProjectileMovementComponent.h`). 범주는 UE 그대로 Projectile·Projectile Simulation·Projectile Bounces·Homing이다. 속도는 `Units = "CentimetersPerSecond"`, 유도 가속은 `"CentimetersPerSecondSquared"`, 시간 단계는 `"Seconds"`다.

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `initialSpeed`, `maxSpeed` | Projectile, `Min = 0` | 31·35 `ClampMin=0` | |
| `rotationFollowsVelocity`, `initialVelocityInLocalSpace`, `projectileGravityScale` | Projectile | 39·54·161 | |
| `rotationRemainsVertical` | Projectile, `EnableIf = "rotationFollowsVelocity"` | 43 | |
| `forceSubStepping`, `simulationEnabled`, `sweepCollision` | Projectile Simulation | 63·69·76 | |
| `maxSimulationTimeStep` | Projectile Simulation, `Min = 0.0166, Max = 0.5` | 294 | |
| `maxSimulationIterations` | Projectile Simulation, `Min = 1, Max = 25` | 304 | |
| `bounceAdditionalIterations` | Projectile Simulation, `Min = 0, Max = 4` | 310 | |
| `homing` | Homing, `DisplayName = "Is Homing Projectile"` | `bIsHomingProjectile` 83 | |
| `homingAccelerationMagnitude` | Homing | 215 | |
| `shouldBounce`, `bounceAngleAffectsFriction`, `bounceVelocityStopSimulatingThreshold` | Projectile Bounces | 47·91·190 | |
| `bounciness`, `friction` | Projectile Bounces, `Min = 0` | 172·182 | |
| `minFrictionFraction` | Projectile Bounces 고급, `Min = 0, Max = 1` | 197 | |
| `projectileStopped`, `projectileBounced` | 노출 안 함 | `OnProjectileStop` 212·`OnProjectileBounce` 208 `BlueprintAssignable`만 | UE에 범주가 없어 이벤트 `Category`를 붙이지 않는다 |

**RotatingMovementComponent** (UE `URotatingMovementComponent` — `E/GameFramework/RotatingMovementComponent.h`): `rotationRate`(21, `Units = "DegreesPerSecond"`), `pivotTranslation`(30, `Units = "Centimeters"`), `rotationInLocalSpace`(34) 모두 Rotating Component.

**PathMoverComponent** (UE `UInterpToMovementComponent` — `E/Components/InterpToMovementComponent.h`)

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `controlPoints` | Control | `ControlPoints` 194 | 원소 `PathControlPoint`의 `position`(`DisplayName = "Position Control Point"`, cm)·`positionIsRelative`는 Location(UE `FInterpControlPoint`) |
| `duration` | Control, `Min = 0.1`, `Units = "Seconds"` | 73 | |
| `behaviour` | Behaviour, `DisplayName = "Behaviour Type"` | `BehaviourType` 89 | |
| `pauseOnImpact`, `sweep`, `teleportType`, `checkIfStillInWorld` | Behaviour | 77·81·85·93 | |
| `forceSubStepping` | Simulation | 102 | |
| `maxSimulationTimeStep`, `maxSimulationIterations` | Simulation, 범위는 Projectile과 같다 | 174·190 | |
| `speedMultiplier` | 노출 안 함 | UE `TimeMultiplier` 237(`UPROPERTY` 아님) | |
| `path*` 이벤트 다섯 | 노출 안 함 | `OnInterpTo*` `BlueprintAssignable`만 | UE에 범주 없음 |

### 5.10 World — 후처리 설정(PostProcessSettings)

UE `FPostProcessSettings` — `E/Engine/Scene.h`. Rocks는 UE 필드 중 1차 묶음(EngineRuntime 27.5절)만 가진다.

- **override bool:** `Edit, Category = "Overrides", InlineToggle`. UE `bOverride_X`(`EditAnywhere, Category=Overrides, meta=(InlineEditConditionToggle)`)와 같다. 행은 숨고 짝 값의 행에 체크 상자로 나온다(3.5절).
- **값:** `Edit`, UE 범주 문자열(`Color Grading|Temperature`·`Color Grading|Global`·`Film`·`Lens|Chromatic Aberration`·`Lens|Bloom`·`Lens|Bloom|Gaussian`·`Lens|Exposure`·`Lens|Camera`·`Lens|Lens Flares`·`Lens|Image Effects`·`Film Grain`·`Rendering Features|Ambient Occlusion`·`Rendering Features|Motion Blur`·`Lens|Depth of Field`), `EnableIf = "overrideX"`, UE `DisplayName`. UE `Interp`만 있는 값도 `Edit`이다(5.1절).
- **범위:** `ClampMin`·`ClampMax`는 `Min`·`Max`로, `UIMin`·`UIMax`는 끌기 범위로 옮긴다. 강제 범위는 `IsValidPostProcessSettings`(`PostProcessSettings.cpp` 상수)와 같다. 색 보정 Vec4의 `Delta`는 `Step`이다(채도·대비·감마·이득 0.01, offset 0.001).
- **단위:** `depthOfFieldSensorWidth`는 UE `ForceUnits=mm`이므로 `Units = "Millimeters", FixedUnits`다. `depthOfFieldFocalDistance`는 거리라 `Units = "Centimeters"`(UE는 단위 없음 — 이 장의 다른 cm 필드와 같다). 노출 밝기는 EV100이라 단위 없이 `Help`로 적는다.
- **표시 이름:** UE `DisplayName "Exposure Compensation "`(1932)의 끝 공백은 뺐다. `bloomSizeScale`·`autoExposureLowPercent`·`autoExposureHighPercent`는 UE `AdvancedDisplay`라 `Advanced`다.
- **enum:** `TonemappingMethod::StandardAces`는 `DisplayName = "Standard ACES"`와 UE `ToolTip` 뜻의 `Help`, `AutoExposureMethod::Histogram`·`Basic`은 "Auto Exposure Histogram"·"Auto Exposure Basic"(UE `UMETA(DisplayName)`). 나머지는 기본 표시 이름이 UE와 같다.
- **미룸:** UE 색 보정 meta `ColorGradingMode`(색 바퀴 위젯)와 `SupportDynamicSliderMaxValue`는 대응 지정자가 없어 옮기지 않는다. 색 보정 Vec4는 숫자 struct 행으로 보인다.

### 5.11 WorldIntegration — 메시·타임라인

`Engine/Source/Runtime/WorldIntegration/Public/WorldIntegration/Components/`.

**MeshComponent** (UE `UMeshComponent` — `E/Components/MeshComponent.h`): `overrideMaterials`(30)·`overlayMaterial`(43)·`overlayMaterialMaxDrawDistance`(47)·`materialSlotsOverlayMaterial`(71) 모두 Rendering 고급. 거리는 `Min = 0`(Rocks 검사), `Units = "Centimeters"`.

**StaticMeshComponent** (UE `UStaticMeshComponent` — `E/Components/StaticMeshComponent.h`, `CanEditChange` — `Engine/Source/Runtime/Engine/Private/Components/StaticMeshComponent.cpp:2024-2061`)

| Rocks 필드 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `staticMesh` | Static Mesh | 132 | |
| `forcedLodModel` | LOD 고급, `Min = 0` | 112 | `Min`은 Rocks 검사 |
| `overrideMinLod`, `minLod` | LOD 고급(`minLod`는 `Min = 0`, `EnableIf = "overrideMinLod"`), `DisplayName` "Override Min LOD"·"Min LOD" | 238·119 | UE 표시는 `MinLOD` → "Min LOD"(1.4절 기본은 "Min Lod") |
| `overrideWireframeColor` | Rendering, `InlineToggle` | 234 | |
| `wireframeColorOverride` | Rendering 고급, `EnableIf = "overrideWireframeColor"` | 127 | |
| `worldPositionOffsetDisableDistance`, `nanitePixelProgrammableDistance` | Rendering 고급, `Min = 0`, `Units = "Centimeters"` | 157·411 | |
| `evaluateWorldPositionOffset`, `worldPositionOffsetWritesVelocity`, `forceNaniteForMasked`, `disallowNanite` | Rendering 고급 | 175·183·161·165 | |
| `evaluateWorldPositionOffsetInRayTracing` | Ray Tracing 고급 | 190 | |
| `overrideLightMapRes` | Lighting, `InlineToggle` | 269 | |
| `overriddenLightMapRes` | Lighting, `Min = 4, Max = 4096, Step = 4`, `EnableIf = "overrideLightMapRes"` | 358 `ClampMax=4096` | Rocks `SetOverriddenLightMapRes`가 4 미만과 4의 배수가 아닌 값을 거부한다. 배수 강제 지정자는 없으므로 `Step`으로 끌기를 맞추고 `Help`로 알린다(직접 입력의 배수 위반은 setter가 거부) |
| `castDistanceFieldIndirectShadow` | Lighting 고급, `EnableIf = "mobility != ComponentMobility::Static && castShadow && castDynamicShadow"`, `DisplayName` UE 그대로 | 277 + `CanEditChange` | UE 조건의 1인칭 primitive 항은 Rocks에 없어 뺐다 |
| `distanceFieldIndirectShadowMinVisibility` | Lighting 고급, `Min = 0, Max = 1`, 위 조건 `&& castDistanceFieldIndirectShadow` | 394 `UIMin=0, UIMax=1` + `CanEditChange` | 강제 범위는 Rocks 검사 |
| `overrideDistanceFieldSelfShadowBias` | Lighting 고급, `EnableIf = "affectDistanceFieldLighting"` | 281 + `CanEditChange` | |
| `distanceFieldSelfShadowBias` | Lighting 고급, `Min = 0`, `EnableIf = "overrideDistanceFieldSelfShadowBias && affectDistanceFieldLighting"` | 398 + `CanEditChange` | |
| `useDefaultCollision` | Collision | 289 | |
| `sortTriangles`, `reverseCulling` | Lighting 고급 | 317·323 | UE `bSortTriangles`의 `UIMin`·`UIMax`는 bool이라 뜻이 없어 옮기지 않는다 |
| `ignoreInstanceForTextureStreaming` | Texture Streaming 고급 | 265 | |
| `streamingDistanceMultiplier` | Texture Streaming 고급, `Min = 0` | 407 `ClampMin=0` | |
| `forceDisableNanite`, `useSubDivisions`, `subDivisionStepSize` | 노출 안 함 | 169·285·123 `UPROPERTY()` | |

**StaticMeshActor**: `staticMeshComponent`는 하위 객체 필드라 노출 안 함(UE `StaticMeshComponent`는 `VisibleAnywhere`이지만 Rocks Inspector는 구성 요소 트리로 하위 객체를 고른다 — 5.3절 `components`와 같다).

**TimelineComponent·Timeline 트랙·TimelineEventKey** (UE `UTimelineComponent`·`FTimeline` — `E/Components/TimelineComponent.h`): 모두 노출 안 함. UE도 `FTimeline` 필드(192–262)와 트랙 struct 필드에 편집 노출이 없다(Blueprint 타임라인 편집기가 편집한다). 이벤트 여섯도 UE에 범주가 없어 `Category`를 붙이지 않는다.

### 5.12 Collision — BodySettings·WalkableSlope

`Engine/Source/Runtime/Collision/Public/Collision/BodySettings.h`. 프리미티브 필드 `bodySettings`가 `FlattenStruct`(5.4절)이므로 멤버는 자기 범주에 보인다. UE `FBodyInstance`(`E/PhysicsEngine/BodyInstance.h`)와 기반 `FBodyInstanceCore`(`Engine/Source/Runtime/PhysicsCore/Public/BodyInstanceCore.h` — 약칭 BIC)를 따른다.

| Rocks 멤버 | 지정자 | UE 대응 | 비고 |
|---|---|---|---|
| `objectType`, `customResponses` | Collision, `DisplayName` "Object Type"·"Collision Responses" | `ObjectType` 376·`CollisionResponses` 585 `Category=Custom` | UE는 `DC/BodyInstanceCustomization.cpp`가 "Collision Presets" 행 아래에 넣고 프리셋이 Custom일 때만 편집하게 한다. 그 조건은 바깥 필드(`collisionProfileName`)라 struct 멤버의 `EnableIf`로 쓸 수 없다(3장 — 참조 범위는 선언 타입) — `Help`로 알린다 |
| `simulatePhysics`, `enableGravity` | Physics | BIC 29·38 | |
| `startAwake` | Physics 고급, `EnableIf = "simulatePhysics"` | BIC 54 | |
| `autoWeld` | Physics 고급, `EnableIf = "!simulatePhysics"` | BIC 50 | |
| `generateWakeEvents`, `updateMassWhenScaleChanges` | Physics 고급 | BIC 58·62 | |
| `gyroscopicTorque` | Physics, `DisplayName = "Gyroscopic Torque Enabled"` | BIC 46 | |
| `overrideMass` | Physics, `InlineToggle` | BIC 34 | |
| `massInKgOverride` | Physics, `Min = 0.001`, `EnableIf = "overrideMass"`, `DisplayName = "Mass (kg)"` | 601 | |
| `massScale` | Physics 고급, `Min = 0.001` | 644 | |
| `centerOfMassOffset` | Physics 고급, `Units = "Centimeters"` | `COMNudge` 640 `DisplayName="Center Of Mass Offset"` | 기본 표시 이름이 같다 |
| `inertiaTensorScale` | Physics 고급 | 652 | |
| `linearDamping`, `angularDamping` | Physics | 628·632 | |
| `overrideMaxAngularVelocity` | Physics, `InlineToggle` | 488 | UE는 토글 자신에 `editcondition = "bSimulatePhysics"`를 건다. Rocks `InlineToggle` bool은 `EnableIf`를 가질 수 없어(3.5절) 뺐다 |
| `maxAngularVelocity` | Physics 고급, `EnableIf = "overrideMaxAngularVelocity"`, `Units = "DegreesPerSecond"` | 690 | |
| `overrideSolverIterations` | Physics, `InlineToggle` | `bOverrideIterationCounts` 514 | |
| `positionIterations`, `velocityIterations` | Physics 고급, `EnableIf = "overrideSolverIterations"`, `DisplayName` UE 이름 | `PositionSolverIterationCount` 363·`VelocitySolverIterationCount` 367 | UE는 두 값 필드에도 `InlineEditConditionToggle`을 잘못 붙였다(정수 필드라 무시된다) — 옮기지 않는다 |
| `continuousCollision` | Collision 고급, `DisplayName = "Use CCD"` | `bUseCCD` 417 | |
| `smoothEdgeCollisions` | Collision 고급 | 449 | |
| `notifyRigidBodyCollision` | Collision, `DisplayName = "Simulation Generates Hit Events"` | 439 | |
| `physMaterialOverride` | Collision | 685 | |
| `dofMode` | Physics\|Constraints, `DisplayName = "Mode"` | `DOFMode` 413 | UE 커스터마이즈가 Physics 범주의 "Constraints" 묶음에 넣는다(`DC/BodyInstanceCustomization.cpp:1705`) — 하위 범주로 옮긴다 |
| `lockTranslation`, `lockRotation`, `customDofPlaneNormal` | Physics\|Constraints, `ShowIf = "dofMode == DofMode::CustomPlane"`, `DisplayName` UE 그대로 | 456·460·636 | UE 가시성 `IsDOFMode(CustomPlane)`(1837-1839) |
| `lockX`·`Y`·`ZTranslation`, `lockX`·`Y`·`ZRotation` | Physics\|Constraints, `ShowIf = "dofMode == DofMode::SixDOF"` | 464–484 | UE는 "Lock Position"·"Lock Rotation" 행에 X·Y·Z 체크 상자를 한 줄로 놓는다(1705-1835). Rocks는 행 여섯이고 기본 표시 이름("Lock X Translation")을 쓴다. UE의 `Default` 모드 해석(프로젝트 설정)은 조건에 넣지 않는다 |
| `overrideWalkableSlope` | Physics, `InlineToggle` | `bOverrideWalkableSlopeOnInstance` 509 | |
| `walkableSlope` | Physics 고급, `EnableIf = "overrideWalkableSlope"`, `DisplayName = "Walkable Slope Override"` | 681 | |
| `WalkableSlope.behavior`, `.angleDegrees` | Walkable Slope, `DisplayName` UE 이름, 각도는 `Min = 0, Max = 90`, `Units = "Degrees"` | `FWalkableSlopeOverride` — `E/Engine/EngineTypes.h:3733·3740` | enum `WalkableSlopeBehavior`의 `Default`·`Increase`·`Decrease`는 UE `UMETA(DisplayName)`("Unchanged"·"Increase Walkable Slope"·"Decrease Walkable Slope" — 3697-3704) |
