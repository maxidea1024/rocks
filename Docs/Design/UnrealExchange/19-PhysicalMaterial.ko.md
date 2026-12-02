## 19. 물리 재질(개정 40–41)

UE `UPhysicalMaterial`(RT/PhysicsCore/Public/PhysicalMaterials/PhysicalMaterial.h)을 Rocks `PhysicalMaterial`(PhysicsAssets — [물리 모듈](../PhysicsModule/README.ko.md) 7.1.32절, 필드·기본값은 UE와 같다)로 옮긴다. 물리 세션(rocks-06)이 요청했다(2026-12-02). 단계는 UX9a(추출)·UX9b(임포트)·UX9c(머티리얼 참조)다(14장).

### 19.1 추출(UX9a)

1. **범위.** 교환 클래스 `PhysicalMaterial`을 2장 범위에 더한다. 파생 클래스(블루프린트 등)도 상위 사슬로 `PhysicalMaterial`이 된다(11.7절 닫힘 규칙과 같다). `UPhysicalMaterialMask`는 `UObject` 직계라 범위 밖이다.
2. **본문.** `settings`는 UPROPERTY 덤프(11.5절)다. 이름이 그대로 남는다: `Friction`·`StaticFriction`·`FrictionCombineMode`·`bOverrideFrictionCombineMode`·`Restitution`·`RestitutionCombineMode`·`bOverrideRestitutionCombineMode`·`Density`·`SleepLinearVelocityThreshold`·`SleepAngularVelocityThreshold`·`SleepCounterThreshold`·`RaiseMassToPower`·`SurfaceType`(`EPhysicalSurface` 이름 — `SurfaceType_Default`, `SurfaceType1`…`SurfaceType62`)·`Strength`·`DamageModifier`·`DebugColor`·`SoftCollisionMode`·`SoftCollisionThickness`·`BaseFrictionImpulse` 등. `data`는 빈 객체다(blob 없음).
3. **combine mode.** UE 5.8 Chaos는 재질 자신의 `FrictionCombineMode`·`RestitutionCombineMode`를 그대로 쓰고 `bOverride…` 표지를 읽지 않는다(RT/PhysicsCore/Private/ChaosEngineInterface.cpp:244-246 `UpdateMaterial`, `bOverride…` 표지는 헤더 EditCondition과 생성자(`bOverrideFrictionCombineMode = false`) 외에 쓰는 곳이 없다). 그래서 추출은 덤프 값만 두고 프로젝트 기본값(`UPhysicsSettings::FrictionCombineMode`)을 따로 적지 않는다.
4. **의존.** 머티리얼 `PhysMaterial`, 인스턴스 `PhysMaterial`(+`bOverridePhysMaterial`)은 덤프 참조로 Hard 의존이 된다(지금도 그렇다). 물리 재질이 범위 안이 되어 닫힘(`-Closure`)이 따라 내보낸다.
5. **Rocks 리더.** `ExchangeClass::PhysicalMaterial`을 더한다. 누락 대상 규칙(9.3절)에서 물리 재질은 비워 둘 수 있는 대상(경고)이다 — UE도 물리 재질이 없으면 기본 물리 재질을 쓴다(`UMaterial::GetPhysicalMaterial` — 엔진 `DefaultPhysMaterial`). 종류별 임포터는 UX9b 전이라 없음(`no-importer` 건너뜀)이다.
6. **golden.** 생성 스크립트 content 단계가 `/Game/RxGolden/PM_Golden`(기본값이 아닌 값 — 1:1 칸 전부와 버리는 칸 `BaseFrictionImpulse`, `SurfaceType1`)을 만들고 `M_Golden.PhysMaterial`·`MI_Golden.PhysMaterial`(+`bOverridePhysMaterial`)이 가리킨다. `Golden.rxbundle`을 다시 만든다(12.3절 — 에셋 12개). `GoldenBaked`·`GoldenSubstrate`는 다시 만들지 않는다(굽기 fixture는 고정, Substrate 단계는 따로 만든 콘텐츠).
7. **자기 시험.** `RocksExport.PhysicalMaterialExtraction`: 엔진 `/Engine/EngineMaterials/DefaultPhysicalMaterial`을 내보내 클래스·1:1 설정 키 열 개와 `SurfaceType` 이름·빈 data를 보고, 추출 전후 덤프가 같은지, `UPhysicalMaterial`이 범위 안·`UPhysicalMaterialMask`가 범위 밖으로 분류되는지 본다. 파생 클래스 분류는 상위 사슬 규칙(다른 종류와 공용)이 맡는다 — `UPhysicalMaterial`이 MinimalAPI라 플러그인 안 C++ 파생 시험 클래스를 두지 않는다.

### 19.2 임포트(UX9b)

임포터 `unreal_physical_material`. 1:1 대응: `Friction` → `friction`, `StaticFriction` → `staticFriction`, `Restitution` → `restitution`, `Density` → `density`, `RaiseMassToPower` → `raiseMassToPower`, `FrictionCombineMode`·`RestitutionCombineMode` → `frictionCombineMode`·`restitutionCombineMode`(`Average`·`Min`·`Multiply`·`Max`), `SleepLinearVelocityThreshold`·`SleepAngularVelocityThreshold`·`SleepCounterThreshold` → 같은 이름, `SurfaceType` → `surfaceType`(`SurfaceType_Default` = 0, `SurfaceTypeN` = N). 버리는 칸(기본값이 아니면 `UnsupportedSetting` 경고): `Strength`·`DamageModifier`·`SoftCollisionMode`·`SoftCollisionThickness`·`BaseFrictionImpulse`·`bOverrideFrictionCombineMode`·`bOverrideRestitutionCombineMode`. 무시: `DebugColor`·`bShowExperimentalProperties`·폐기 칸. 세부는 착수 때 정한다.

### 19.3 머티리얼 참조(UX9c)

물리 PH7b1a 뒤: 머티리얼 설정 표 `PhysMaterial` 행 → `Material::physicalMaterial`(Hard ObjectRef), 인스턴스 `bOverridePhysMaterial`·`PhysMaterial` → `overridePhysicalMaterial`·`physicalMaterial`. `PhysMaterialMask`는 무시 행으로 남는다. 세부는 착수 때 정한다.
