# 물리 모듈 — 7.1 단계별 구현 세부(PH7)

[목차](README.ko.md) · [7. 단계·시험·결정](07-StagesDecisions.ko.md) · [PH6](07d-StageDetailsPH6.ko.md)

7장 단계 표의 PH7(물리 재질) 구현 세부다. 절 번호는 7장 그대로다.

### 7.1.31 PH7 물리 재질(2026-12-02)

UE `UPhysicalMaterial`(PhysicsCore — 마찰·정지 마찰·반발·밀도·질량 거듭제곱·결합 방식·잠듦 문턱·표면 종류)에 대응하는 물리 재질 에셋과, body·삼각형·hit에 재질을 쓰는 경로를 더한다. 사용자 지시(2026-12-02): 물리 세션이 직접 한다.

**UE 근거(5.8).**

- 재질 값과 기본값(`PhysicalMaterial.cpp:41–57`): Friction 0.7, StaticFriction 0, Restitution 0.3, Density 1 g/cm³, SleepLinearVelocityThreshold 1, SleepAngularVelocityThreshold 0.05, SleepCounterThreshold 4, RaiseMassToPower 0.75, 결합 방식 Average(둘 다), SurfaceType Default. `bOverrideFrictionCombineMode`·`bOverrideRestitutionCombineMode`는 5.8에서 읽는 곳이 없다(Chaos는 재질의 결합 방식을 늘 쓴다 — `ChaosEngineInterface.cpp:244–246`).
- 접촉 결합(`PBDCollisionConstraints.cpp:455–500`): 두 재질의 결합 방식 가운데 큰 값(`ChooseCombineMode` — Average < Min < Multiply < Max, `Defines.h:160–164`)으로 마찰·반발을 합친다. 정지 마찰은 재질마다 max(Friction, StaticFriction)을 같은 방식으로 합친다. 한쪽만 재질이면 그 값이다.
- body 재질 우선순위(`FBodyInstance::GetSimplePhysicalMaterial` — `BodyInstance.cpp:3178–3247`, 높은 것부터): body `PhysMaterialOverride` → 컴포넌트 override(`GetPhysicsMaterialOverride`) → BodySetup `PhysMaterial` → 머티리얼(`GetPhysicsMaterialBase` → `GetPhysicalMaterial`) → 엔진 기본 물리 재질.
- complex 충돌 삼각형은 섹션 머티리얼의 물리 재질을 쓴다(`GetComplexPhysicalMaterials`).

**하위 단계.**

| 단계 | 내용 |
|---|---|
| PH7a1 | body 재질 값(`BodyMaterial` — World), Jolt 사상(밀도·질량 거듭제곱·접촉 결합 — 접촉 listener, 부분별 재질), `CombineMode`를 Collision으로, 장면 접점 `SetBodyMaterial`, `PrimitiveComponent`의 재질 값 전달(`SetBodyMaterial` — 해석은 PH7a2) |
| PH7a2 | 물리 재질 에셋(`PhysicalMaterial` — 새 Runtime 모듈 `PhysicsAssets`), body override(`BodySettings::physMaterialOverride`)·메시 물리 재질(`StaticMesh::physicalMaterial` — UE BodySetup `PhysMaterial`) 해석과 로드 |
| PH7b | 머티리얼의 물리 재질(`Material::physicalMaterial` — 컴포넌트 머티리얼 슬롯 0), 삼각형별 물리 재질(섹션 머티리얼 — PH6e5에서 옮김), `HitResult::physicalMaterial`·표면 종류 이름 표 |

**PH7a 구현 세부(PH7a1 — 재질 값·물리 사상·전달, PH7a2 — 에셋·해석·로드).**

- 에셋 `PhysicalMaterial`(`PhysicsAssets` 모듈 — AssetRuntime·Collision에 의존, 물리 모듈은 에셋을 모른다): `friction`, `staticFriction`, `restitution`, `density`(g/cm³), `raiseMassToPower`, `frictionCombineMode`·`restitutionCombineMode`(`CombineMode`), `sleepLinearVelocityThreshold`·`sleepAngularVelocityThreshold`·`sleepCounterThreshold`, `surfaceType`(UE `EPhysicalSurface` — 0 = Default, 1–62 = 프로젝트 표면, 이름 표는 PH7b), 기본값은 UE 생성자 값. UE의 Strength·DamageModifier(파괴 — Chaos 고유)·SoftCollision(실험)·DebugColor는 넣지 않는다(쓰는 곳이 없다). override 플래그 둘은 5.8에서 효과가 없어 넣지 않는다. 검증(리플렉션 hook): 비유한 값, 음수 마찰·밀도·문턱, 반발 [0, 1] 밖, 질량 거듭제곱 [0.1, 1] 밖, 표면 62 초과는 `InvalidArgument`.
- `CombineMode`는 Physics `PhysicsSettings.h`에서 Collision `CombineMode.h`로 옮긴다(에셋 모듈이 물리 모듈에 기대지 않게 — 값·순서 그대로, 리플렉션 stable id는 Collision으로 옮긴다).
- body 재질 값 `BodyMaterial`(World — 물리 장면 접점이 받는 값 struct): 위 필드 가운데 물리가 쓰는 것(마찰·정지 마찰·반발·밀도·질량 거듭제곱·결합 방식 둘·표면 종류)과 원천 재질 asset id(hit 결과용 — PH7b). 기본값 = UE 기본 재질. `BodyCreateDesc::material`과 `PhysicsScene::SetBodyMaterial`(형상 교체 — 밀도가 바뀐다).
- Jolt 사상:
  - 밀도: 형상 밀도(kg/m³ — 하한 0.09, UE `BodyUtils.cpp:37–45`)는 body 재질 밀도다(질량에 넣지 않는 원소는 0). 공유 hull 키(7.1.30절)의 질량 기여 bool을 밀도 bit 값으로 바꾼다(재질이 다른 body는 다른 항목).
  - 질량 거듭제곱: `ComputeBodyMass`가 body 재질 값을 쓴다(UE `ApplyMassPropertiesModifiers`의 `PhysMat->RaiseMassToPower`). weld 부분은 부분마다 그 부분 컴포넌트 재질이다.
  - 부분별 재질: body 재질은 부분(루트·weld 자식 — 7.1.22절)마다다(`BodyCreateDesc::material`·`BodyWeldDesc::material`). 밀도·질량 거듭제곱은 그 부분 재질, 접촉은 맞은 하위 형상의 부분 재질이다(UE weld는 원래 body의 형상 재질을 그대로 둔다). `SetBodyMaterial(body, component, material)`은 component의 부분(루트 또는 weld 자식) 재질을 바꾼다. 밀도·질량 거듭제곱이 바뀌면 형상을 다시 만들고 질량을 다시 계산하며, 접촉 값만 바뀌면 값만 바꾼다(다음 접촉부터).
  - 장면 접점 검증: `CreateBody`·`WeldBody`·`SetBodyMaterial`은 `IsValidBodyMaterial`(마찰·정지 마찰·밀도 유한 0 이상, 반발 [0, 1], 질량 거듭제곱 [0.1, 1], 표면 62 이하)이 아니면 거부하고 Warning(`InvalidBodyMaterial`)을 남긴다(계약 위반은 크게 — 에셋 검증과 같은 범위).
  - 마찰·반발: body `mFriction`·`mRestitution`에 루트 재질 값을 넣고, 접촉 listener(`OnContactAdded`·`OnContactPersisted`)가 두 body 재질로 UE 결합을 다시 계산해 `ContactSettings::mCombinedFriction`·`mCombinedRestitution`에 넣는다(Jolt 결합 함수는 상태 없는 함수 포인터라 재질 결합 방식을 볼 수 없다). 결합 방식 = 두 재질 값 가운데 큰 것(UE `ChooseCombineMode`). Jolt는 마찰이 하나라 정지 마찰은 쓰지 않는다(한계 — UE는 정지 구간에 max(마찰, 정지 마찰) 결합 값을 쓴다). 장면 결합 설정(PhysicsSettings 결합 방식 — 6.6절)은 기본 재질(`source` null — 재질 에셋이 없는 body)의 결합 방식이 된다. 이것은 Rocks 확장이다(UE 5.8은 프로젝트 결합 설정을 쓰지 않고 기본 재질은 늘 Average — 장면 기본값이 Average면 같다). `source`가 null인 값의 두 mode 칸은 보지 않는다(값 struct 설명에 적는다).
  - manifold reduction: 부분 접촉 재질(마찰·반발·결합 방식·원천)이 서로 다르면 body의 manifold reduction을 끈다(합친 manifold는 하위 형상 ID 하나만 남겨 한 부분 재질로 결합한다 — `Body.h:88-91`, 7.1.24절의 충돌 켬 규칙과 같은 자리).
  - 잠듦 문턱: Jolt는 장면 값 하나라 재질 문턱은 쓰지 않는다(한계 — 값은 에셋에 보존).
- 해석(WorldIntegration — 우선순위 높은 것부터, UE와 같다): `BodySettings::physMaterialOverride`(PhysicalMaterial 에셋 id — 대상 클래스는 해석 때 검사, UE `PhysMaterialOverride`) → 메시 `StaticMesh::physicalMaterial`(UE BodySetup `PhysMaterial` — 정적 메시 컴포넌트) → (PH7b 머티리얼) → 기본 재질. 컴포넌트 override(`GetPhysicsMaterialOverride`)는 UE 기본 구현이 null이라 두지 않는다.
- 로드: 재질 에셋은 `ComponentAssetLoader`의 별도 slot으로 요청한다(메시 slot과 같은 방식 — 33장). 통지가 에셋 값을 `BodyMaterial`로 읽어 컴포넌트에 넣고 body 재질을 바꾼다. 로드 전·실패면 다음 우선순위(실패는 Warning — 조용히 넘기지 않는다), 대상이 `PhysicalMaterial`이 아니면 `TypeMismatch` Warning이다. override·메시 재질이 바뀌면 다시 요청한다.

- 컴포넌트 전달(PH7a1): `PrimitiveComponent::SetBodyMaterial(const BodyMaterial&)`가 값을 쥐고 body를 만들 때·weld할 때 desc에 넣으며, body가 있으면(World 안 — 등록 전에는 값만 쥔다) 장면 `SetBodyMaterial`을 부른다. 기본은 UE 기본 재질 값이다.

**PH7a 시험.** 에셋(PH7a2): 기본값이 UE 값, 검증 거부. 물리(PH7a1): 마찰 결합(Min·Average·Max — 미끄러짐 감속 μ g t), 반발 결합(Max·Min·Multiply — 튀는 속도 비), weld 부분 재질 접촉(미끄러운 자식 + 기본 루트는 그 사이 — manifold reduction 끔), 밀도·질량 거듭제곱이 질량에(상자 질량 식, weld 자식 부분), 공유 hull이 밀도별 항목, `SetBodyMaterial`이 질량을 바꾸고 접촉 값만 바꾸면 질량 그대로, 범위 밖 재질 거부, 컴포넌트 `SetBodyMaterial`(등록 전 값으로 body 생성, 등록 뒤 바꿈). 해석: override > 메시 재질 > 기본, 로드 실패·타입 불일치 Warning 뒤 다음 우선순위, override 변경 시 다시 해석.
