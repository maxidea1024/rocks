## 19. 물리 재질(개정 40–41)

UE `UPhysicalMaterial`(RT/PhysicsCore/Public/PhysicalMaterials/PhysicalMaterial.h)을 Rocks `PhysicalMaterial`(PhysicsAssets — [물리 모듈](../PhysicsModule/README.ko.md) 7.1.32절, 필드·기본값은 UE와 같다)로 옮긴다. 물리 세션(rocks-06)이 요청했다(2026-12-02). 단계는 UX9a(추출)·UX9b(임포트)·UX9c(머티리얼 참조)다(14장).

### 19.1 추출(UX9a)

1. **범위.** 교환 클래스 `PhysicalMaterial`을 2장 범위에 더한다. 파생 클래스(블루프린트 등)도 상위 사슬로 `PhysicalMaterial`이 된다(11.7절 닫힘 규칙과 같다). `UPhysicalMaterialMask`는 `UObject` 직계라 다른 교환 클래스다(19.4절 — 개정 97).
2. **본문.** `settings`는 UPROPERTY 덤프(11.5절)다. 이름이 그대로 남는다: `Friction`·`StaticFriction`·`FrictionCombineMode`·`bOverrideFrictionCombineMode`·`Restitution`·`RestitutionCombineMode`·`bOverrideRestitutionCombineMode`·`Density`·`SleepLinearVelocityThreshold`·`SleepAngularVelocityThreshold`·`SleepCounterThreshold`·`RaiseMassToPower`·`SurfaceType`(`EPhysicalSurface` 이름 — `SurfaceType_Default`, `SurfaceType1`…`SurfaceType62`)·`Strength`·`DamageModifier`·`DebugColor`·`SoftCollisionMode`·`SoftCollisionThickness`·`BaseFrictionImpulse` 등. `data`는 빈 객체다(blob 없음).
3. **combine mode.** UE 5.8 Chaos는 재질 자신의 `FrictionCombineMode`·`RestitutionCombineMode`를 그대로 쓰고 `bOverride…` 표지를 읽지 않는다(RT/PhysicsCore/Private/ChaosEngineInterface.cpp:244-246 `UpdateMaterial`, `bOverride…` 표지는 헤더 EditCondition과 생성자(`bOverrideFrictionCombineMode = false`) 외에 쓰는 곳이 없다). 그래서 추출은 덤프 값만 두고 프로젝트 기본값(`UPhysicsSettings::FrictionCombineMode`)을 따로 적지 않는다.
4. **의존.** 머티리얼 `PhysMaterial`, 인스턴스 `PhysMaterial`(+`bOverridePhysMaterial`)은 덤프 참조로 Hard 의존이 된다(지금도 그렇다). 물리 재질이 범위 안이 되어 닫힘(`-Closure`)이 따라 내보낸다.
5. **Rocks 리더.** `ExchangeClass::PhysicalMaterial`을 더한다. 누락 대상 규칙(9.3절)에서 물리 재질은 비워 둘 수 있는 대상(경고)이다 — UE도 물리 재질이 없으면 기본 물리 재질을 쓴다(`UMaterial::GetPhysicalMaterial` — 엔진 `DefaultPhysMaterial`). 종류별 임포터는 UX9b 전이라 없음(`no-importer` 건너뜀)이다.
6. **golden.** 생성 스크립트 content 단계가 `/Game/RxGolden/PM_Golden`(기본값이 아닌 값 — 1:1 칸 전부와 버리는 칸 `BaseFrictionImpulse`, `SurfaceType1`)을 만들고 `M_Golden.PhysMaterial`·`MI_Golden.PhysMaterial`(+`bOverridePhysMaterial`)이 가리킨다. `Golden.rxbundle`을 다시 만든다(12.3절 — 에셋 12개). `GoldenBaked`·`GoldenSubstrate`는 다시 만들지 않는다(굽기 fixture는 고정, Substrate 단계는 따로 만든 콘텐츠).
7. **자기 시험.** `RocksExport.PhysicalMaterialExtraction`: 엔진 `/Engine/EngineMaterials/DefaultPhysicalMaterial`을 내보내 클래스·1:1 설정 키 열 개와 `SurfaceType` 이름·빈 data를 보고, 추출 전후 덤프가 같은지, `UPhysicalMaterial`이 범위 안으로 분류되는지 본다. 파생 클래스 분류는 상위 사슬 규칙(다른 종류와 공용)이 맡는다 — `UPhysicalMaterial`이 MinimalAPI라 플러그인 안 C++ 파생 시험 클래스를 두지 않는다.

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
2. **출력마다의 재질(개정 113).** `RenderTracePhysicalMaterialOutputs`는 `Ignore` 행이다. UE가 노드의 입력에서 만든 사본이고, Rocks는 옮긴 노드(8.7절 15번)에서 참조 표를 다시 만든다. 머티리얼을 구운 결과로 대신하면 노드가 없어 목록도 사라진다. 그 손실은 `MaterialBakedFallback` 경고에 든다. `PhysMaterialMask`와 `PhysicalMaterialMap`은 19.6절이 옮긴다(개정 97).
3. **인스턴스.** `bOverridePhysMaterial`·`PhysMaterial` → `overridePhysicalMaterial`·`physicalMaterial`은 인스턴스 임포터 단계(UX4b2)가 같은 함수로 옮긴다(지금은 인스턴스 임포터가 없다).
4. **시험.** golden `M_Golden` 임포트의 `physicalMaterial`이 같은 실행의 `PM_Golden`을 가리킴(경로까지 대조), 설정 번역은 `PhysMaterial` 경고 없음(UX9a의 시험 기준 null 사본을 거둔다). 대상이 없을 때의 진단은 계획 시험(`UnrealExchange_PlanMissingDependencies`)이 본다.

### 19.4 마스크 추출(UX15a — 개정 97)

UE `UPhysicalMaterialMask`(그림의 색으로 물리 재질을 나누는 에셋)를 Rocks `PhysicalMaterialMask`([물리 모듈 14장](../PhysicsModule/14-MaterialMasks.ko.md))로 옮긴다.

1. **범위.** 교환 클래스 `PhysicalMaterialMask`를 2장 범위에 더한다. 머티리얼과 인스턴스의 `PhysMaterialMask`가 Hard 참조라 닫힘이 마스크를 따라 내보낸다. 물리 재질과 마스크를 우클릭 메뉴에 더한다.
2. **`settings`.** UPROPERTY 덤프에서 `MaskTexture`를 뺀다. UE는 그림을 마스크와 같은 패키지 안의 텍스처로 둔다. 그 텍스처는 따로 쓰는 에셋이 아니므로 의존으로 적지 않는다.
3. **`data.mask`.** `MaskTexture`의 원본이고 모양은 텍스처의 `data.source`(4.5절 1번)와 같다. 그림이 없는 마스크는 null이다.
   - UE가 만든 색 번호(`GenerateMaskData`)가 아니라 픽셀을 싣는다. UE의 함수는 폭이 8의 배수가 아니거나 회색 그림이면 에디터를 멈추고, 16 bit 그림은 낮은 byte만 읽는다. 픽셀을 실으면 Rocks의 규칙(물리 모듈 14.5절) 하나로 바꾼다.
   - 그림은 있는데 원본이 없거나 모르는 형식이면 텍스처와 같은 error 진단(`NoSourceData`, `UnsupportedSourceFormat`)이다.
4. **자기 시험.** `RocksExport.PhysicalMaterialMaskExtraction`: 임시 마스크에 여덟 색 그림을 넣어 추출한다. 설정 값, 그림의 크기와 형식과 픽셀, `MaskTexture`가 덤프와 참조에 없음, 두 번 추출한 bytes가 같음, 추출 앞뒤의 덤프가 같음, 그림이 없는 마스크의 null, 범위 안 분류를 본다.

### 19.5 마스크 임포트(UX15b)

1. **임포터.** A2f 임포터 `unreal_physical_material_mask`(id `3f8e52c1-7a94-4d06-b1c7-95e0d24a6b38`, 버전 1, 출력 `PhysicalMaterialMask`, 옵션 `UnrealExchangeImportOptions`)다. 문서와 blob 검사, 그림 변환, 출력 초기화, 설정 표, 그림 쓰기, 검증, 태그 순서다. 그림이 틀리면 출력을 만들지 않는다.
2. **설정 표.** `UVChannelIndex` → `uvChannel`, `AddressX`·`AddressY`(`TA_Wrap`, `TA_Clamp`, `TA_Mirror`) → `addressX`·`addressY`. `AssetImportData`는 버린다.
3. **그림.** 텍스처 원본 변환(4.6절 2번 — `Texture2D`)을 거친 mip 0을 `BuildMaterialMask`가 색 번호로 바꾼다.
   - 8·16 bit 정수가 아닌 형식은 `UnsupportedSourceFormat`, 한 변이 8192를 넘으면 `InvalidSource` / `CapacityExceeded`다.
   - 여덟 색이 아닌 텍셀이 있으면 Warning `UnknownMaskColors`(값 = 텍셀 수)다.
   - `data.mask`가 null이면 그림이 없는 마스크다. 재임포트도 옛 그림을 지운다.
4. **검증.** `PhysicalMaterialMask::Validate`가 실패하면(UV 채널이 7보다 큼) `InvalidSource` / `CorruptData`다. UE는 범위를 막지 않지만 그런 채널에서는 마스크가 동작하지 않는다.
5. **재임포트.** UV 채널과 주소 방식도 덤프의 값으로 바꾼다. 그림 파일 임포터(물리 모듈 14.12절)는 두 설정을 남긴다.

### 19.6 머티리얼과 메시의 참조

1. **머티리얼과 인스턴스.** `PhysMaterialMask` → `physicalMaterialMask`(Hard). `PhysicalMaterialMap`은 물리 재질 여덟 칸의 배열이고 `physicalMaterialMap`의 `red`, `green`, `blue`, `cyan`, `magenta`, `yellow`, `white`, `black`으로 간다(UE `EPhysicalMaterialMaskColor` 순서).
   - 빈 칸과 묶음·기존 에셋에 없는 재질은 null이다. 재임포트도 여덟 칸을 모두 쓴다.
   - 배열이 아니거나 칸이 여덟이 아니거나 참조 모양이 아니면 `InvalidSource` / `CorruptData`다. 키가 없으면 모두 비운다.
   - `PhysMaterialMask`와 `PhysMaterial`도 null이 아니면서 참조 모양(`objectPath` 하나인 객체)이 아니면 같은 오류다.
   - 마스크는 비워 둘 수 있는 대상이다(9.3절). 묶음과 기존 에셋에 없으면 경고 뒤 비우고, 표면의 물리 재질을 쓴다.
   - 이번 실행에서 임포트가 실패한 마스크는 비우지 않는다. 물리 재질이나 텍스처처럼 그것을 쓰는 머티리얼, 인스턴스, 메시도 `MissingDependency`로 실패한다(10.5절 8번).
2. **정적 메시.** `bSupportPhysicalMaterialMasks` → `supportPhysicalMaterialMasks`(설정 표 36번 행, 명세 `StaticMeshImportSpec::supportPhysicalMaterialMasks`).
3. 값이 늘었으므로 머티리얼과 인스턴스 임포터의 버전을 3으로, 정적 메시 임포터의 버전을 4로 올린다.

### 19.7 마스크의 시험

- 임포터(`UnrealExchangePhysicalMaterialMask_*`): BGRA8 그림의 색과 자리, mip이 여럿인 그림, 회색과 16 bit 그림, 모르는 색의 경고와 수, 설정 값, 그림이 없는 마스크로 재임포트, 형식 위반마다 실패, 층이나 UDIM 블록이 둘 이상인 그림의 거부(`UnsupportedSourceLayout`), 할당 실패.
- 명령: 마스크, 물리 재질, 머티리얼, 인스턴스를 한 묶음으로 임포트한다. 두 칸의 참조, 빈 칸, 재임포트가 옛 참조를 지움, 틀린 배열과 참조 모양의 거부, 실패한 마스크를 쓰는 에셋의 실패.
- 정적 메시: `bSupportPhysicalMaterialMasks`가 명세로 가고 경고가 없다.
- 계획: 마스크가 머티리얼보다 먼저이고, 없는 마스크는 경고다.
- golden: `make_golden_content.py mask`가 만드는 `/Game/RxGoldenMask`의 묶음 `GoldenMask.rxbundle`이다(UE 5.8.4). `UnrealExchange_GoldenPhysicalMaterialMask`가 일곱 에셋을 임포트해 마스크의 설정과 크기, 머티리얼과 인스턴스의 두 칸, 메시의 표지를 보고, 재임포트한 뒤 같은 값을 다시 본다.
