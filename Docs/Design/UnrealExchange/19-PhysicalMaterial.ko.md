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

### 19.2 임포트(UX9b — 개정 42)

1. **임포터.** A2f 임포터 `unreal_physical_material`(id `5d0b7a3e-91c8-4f62-a4e1-c07b2f9d6853`, 버전 1, 출력 `PhysicalMaterial`, 옵션 `UnrealExchangeImportOptions`, 태그 접두 `UnrealExchange`)과 종류별 임포터 표 항목이다. 10.6절 6번 검사(문서·클래스·옵션 objectPath·blob 원본 — 물리 재질 문서는 blob이 없다), `SurfaceType`(3번 — 출력을 만들기 전에 본다, 덤프 내용 오류면 출력이 없다), 출력 초기화(5번), 설정 번역(2번), 검증(4번), 태그(10.6절 7번) 순서다. 제품 Commandlet 연결은 다른 종류와 같다(`UnrealExchangeImporterSet`).
2. **설정 표.** 덤프의 최상위 키마다 행 하나(경고 detail = 행 번호):
   - 옮김(`Same`): `Friction`·`StaticFriction`·`Restitution`·`Density`·`RaiseMassToPower`·`SleepLinearVelocityThreshold`·`SleepAngularVelocityThreshold`·`SleepCounterThreshold`. `Enum`: `FrictionCombineMode`·`RestitutionCombineMode`(UE `EFrictionCombineMode::Type` 값 이름 `Average`·`Min`·`Multiply`·`Max`가 Rocks `CombineMode` 이름과 같다).
   - 코드가 봄: `SurfaceType`(3번).
   - Rocks 필드 없음(`Unsupported` — UE 기본값과 다르면 `UnsupportedSetting` 경고 뒤 버림): `Strength`(`{TensileStrength 2, CompressionStrength 20, ShearStrength 6}` — `FPhysicalMaterialStrength` 기본값), `DamageModifier`(`{DamageThresholdMultiplier 1}`), `SoftCollisionMode`(`None`), `SoftCollisionThickness`(0), `BaseFrictionImpulse`(0), `bOverrideFrictionCombineMode`·`bOverrideRestitutionCombineMode`(false — UE 런타임이 읽지 않는 표지라 값이 무엇이든 동작은 같지만, 켠 의도를 알리려고 경고한다 — 19.1절 3번).
   - 버림(`Ignore`): `DebugColor`(생성 때 무작위 편집기 색), `bShowExperimentalProperties`(편집기 표시).
   - 공용 설정 번역 틀(10.6절 8번 — 텍스처와 같은 적용 함수 `exchange_detail::ApplyExchangeSettings`, 텍스처 임포터에서 옮겨 공용으로 둔다)이 Rocks 리플렉션 JSON으로 바꿔 출력에 `ImportJson`한다.
3. **`SurfaceType`.** `SurfaceType_Default` → 0, `SurfaceType<N>`(N = 1…62, 앞 0 없는 10진) → N. 그 밖(문자열이 아님, `SurfaceType_Max`, 63 이상, 모르는 이름)은 덤프 내용 오류 `InvalidSource` / `CorruptData`(detail = 행 번호)다. 프로젝트가 붙인 표면 이름(`UPhysicsSettings::PhysicalSurfaces`)은 옮기지 않는다 — Rocks 표면 종류는 번호뿐이다.
4. **검증.** 번역 뒤 `PhysicalMaterial::Validate`(유한·음수 아님·표면 번호 범위)가 실패하면 덤프 내용 오류 `InvalidSource` / `CorruptData`다(10.3절 오류 값 — 도구가 쓴 값의 위반). UE는 편집기 ClampMin으로 음수를 막지만 덤프 값은 다시 본다.
5. **출력 초기화·재임포트.** 번역 전에 출력의 모든 필드를 UE 기본값(= Rocks 기본값)으로 되돌린다. 재임포트는 기존 객체를 여는데, 덤프에 없는 키가 옛 값으로 남지 않고 새 임포트와 같은 결과가 되게 하려는 것이다(교환이 옮기지 않는 Rocks 칸이 없다).
6. **시험.** golden `PM_Golden` 임포트(1:1 칸 값 전부·`surfaceType` 1·`UnsupportedSetting` 경고 하나 — 행 번호는 표 시험이 본다, 재임포트 뒤 같은 값), 기본값 물리 재질은 경고 없음, 버리는 칸마다 경고 detail, `SurfaceType` 경계(`SurfaceType_Default`·`SurfaceType62`·`SurfaceType63`·`SurfaceType_Max`·숫자 값), 음수 `Friction` 검증 실패, 명령 임포트·재임포트와 머티리얼 닫힘(`M_Golden` `--only`가 `PM_Golden`을 함께 만든다).

### 19.3 머티리얼 참조(UX9c — 개정 43)

물리 PH7b1a(`Material::physicalMaterial` — `ObjectRef<PhysicalMaterial>`, `MaterialInstance::overridePhysicalMaterial`·`physicalMaterial`) 뒤다.

1. **머티리얼.** 설정 표 `PhysMaterial` 행은 `Ignore`(임포터가 옮김 — `PreviewMesh`와 같은 모양)다. 머티리얼 임포터가 `settings.PhysMaterial.objectPath`를 옵션 `references`에서 찾아 `physicalMaterial`에 Hard로 건다(공용 `exchange_detail::ImportReferenceField` — 한 키 JSON을 출력에 `ImportJson`, 참조는 설정 적용과 같은 resolver). null이면 비운다(UE도 null이면 엔진 기본 물리 재질). 묶음·기존 에셋에 없는 대상은 계획이 이미 `MissingUnrealDependency` 경고를 냈으므로(물리 재질은 비워 둘 수 있는 대상 — 19.1절 5번) 임포터는 비우기만 한다. 비우기도 필드를 명시적으로 null로 쓰므로 재임포트가 옛 참조를 남기지 않는다. 대상이 물리 재질이 아니면 resolver의 `TypeMismatch`가 ImportJson 거부라 `InvalidSource` / `CorruptData`다.
2. **남는 행.** `PhysMaterialMask`·`PhysicalMaterialMap`·`RenderTracePhysicalMaterialOutputs`는 Rocks 물리 재질 마스크 에셋이 아직 없어 `Unsupported` 행으로 남는다(Material.h `TODO(MPQ-PhysicalMaterial)`).
3. **인스턴스.** `bOverridePhysMaterial`·`PhysMaterial` → `overridePhysicalMaterial`·`physicalMaterial`은 인스턴스 임포터 단계(UX4b2)가 같은 함수로 옮긴다(지금은 인스턴스 임포터가 없다).
4. **시험.** golden `M_Golden` 임포트의 `physicalMaterial`이 같은 실행의 `PM_Golden`을 가리킴(경로까지 대조), 설정 번역은 `PhysMaterial` 경고 없음(UX9a의 시험 기준 null 사본을 거둔다). 대상이 없을 때의 진단은 계획 시험(`UnrealExchange_PlanMissingDependencies`)이 본다.
