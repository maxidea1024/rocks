# 엔진 런타임 — 43. 인스턴스 정적 메시(CM6a)

[목차](README.ko.md)

## 43. 인스턴스 정적 메시(CM6a)

설계일 2026-12-18. [컴포넌트 카탈로그](../ComponentCatalog/03-RequiredComponents.ko.md) CM6 중 `InstancedStaticMeshComponent`다(UE `UInstancedStaticMeshComponent` — HISM은 별도 클래스 없이 흡수, 카탈로그 CD2). 사용자 결정(2026-12-18, 물리 세션 전달): "ISM은 컴포넌트 세션이 맡아". CM6의 스플라인 메시(`SplineMeshComponent`)는 CM6b로 따로 둔다. UE 경로 약어: `E/` = `Engine/Source/Runtime/Engine/`(UE 5.8.4), `ISM.cpp` = `E/Private/InstancedStaticMesh.cpp`, `Bodies.cpp` = `E/Private/InstancedMeshComponentBodies.cpp`.

기준은 [30장](30-MeshComponents.ko.md)과 같다: UE 5.8 속성·기본값을 리플렉션 영속 필드로 넣고, 순수 계산(인스턴스 목록·custom data·bounds·인스턴스 겹침)은 끝까지 구현하고, 렌더·물리 연결은 그 시스템의 개정과 함께 붙인다(43.8절 단계). 설계 리뷰 반영(같은 날): 질의 오류 보고·Core 근사 역변환, 필드 직접 변경, 단계별 통지, 통지 버퍼 선확보, 해지 즉시 건너뜀, teleport, 구 허용 오차, UE와 다른 점 결정 테이블, `item` 계약. CM6a1 구현 반영(같은 날): 필드 직접 변경의 경로(생성 setter `Apply`·등록 맞추기), 파생 상태 선확보 hook `ReserveInstanceStates`, 중첩 알림, 물리 세션 정정(PhysicsModule 개정 121 13.6절 — Bodies.cpp 경로·줄 번호, body 형상, `OnInstancesRebuilt` 순서). CM6a1 구현 리뷰 반영(같은 날): 편집기 원소 편집의 번호 맞추기(`BeforeEdit` — ERD162), 번호를 모르는 길이 변경의 Warning, 동반 필드(undo가 custom data를 함께 되돌림), `numCustomDataFloats` 쓰기의 유지 조건, 맞추기의 변환 검증(ERD163), 통지 중 `supportRemoveAtSwap` 변경 Fatal, 빈 범위 쓰기 거부, 여럿 더하기의 world 변환 시점, 시험 보강.

### 43.1 모듈·클래스·파일

- `InstancedStaticMeshComponent` : `StaticMeshComponent`(WorldIntegration — 30.1절). `Public/WorldIntegration/Components/InstancedStaticMeshComponent.h`, 인스턴스 struct는 `InstancedStaticMeshInstanceData.h`, 알림 형식은 `InstanceIndexUpdate.h`·`InstanceIndexUpdateType.h`·`InstanceIndexListener.h`(클래스당 파일).
- 생성자 기본값(UE 생성자 `ISM.cpp:2354–2373`):
  - Mobility Movable(UE `Mobility = Movable`).
  - `multiBodyOverlap` 참(UE `bMultiBodyOverlap = true` — 겹침 결과가 인스턴스마다다, 43.6절).
  - 물리 시뮬레이션은 끈다(UE `BodyInstance.bSimulatePhysics = false` — Rocks 기본도 거짓, 값만 확인).
  - mesh paint 끔은 Rocks에 mesh paint 필드가 없어 해당 없음(30.5절).
- 기본 충돌 profile은 StaticMeshComponent와 같다("BlockAllDynamic").
- Core 선행(CM6a1에 포함): `Transform3::InverseDiscardShear()` — UE `FTransform::Inverse`(세 축 scale이 모두 거의 0이면 항등, 아니면 `InverseFast` — 거의 0인 축의 역수 0, 비균일 scale과 회전의 shear를 버림 — Core Transform.h 51–54행 주석의 UE 동작). 실패 없는 근사 역이며, 정확 역(`TryInverse`)과 이름으로 나눈다. Core Transform 시험에 UE 값 대조를 더한다.

### 43.2 인스턴스 데이터(영속)

`InstancedStaticMeshInstanceData`(ROCKS_STRUCT — UE `FInstancedStaticMeshInstanceData`): `Transform transform` 하나(컴포넌트 local 공간, scale 포함). UE는 `FMatrix`로 둔다. Rocks는 `Transform`으로 둔다(리플렉션 기존 형식, shear 없음 — UE도 `FTransform(Matrix)`로 꺼내 shear를 버린다, ERD150).

| 필드 | 기본 | 뜻·범위 |
|---|---|---|
| `perInstanceSmData` | 빈 배열 | 인스턴스 목록(`Array<InstancedStaticMeshInstanceData>`, UE `PerInstanceSMData` — EditAnywhere). 인스턴스 번호 = 배열 번호. `Packed` 필드라 레벨·prefab 본문에 묶어 저장한다([PackedStructArray](../PackedStructArray.ko.md), UE `BulkSerialize`) |
| `numCustomDataFloats` | 0 | 인스턴스마다의 custom float 수(UE `NumCustomDataFloats` — EditAnywhere). 음수 거부 |
| `perInstanceSmCustomData` | 빈 배열 | custom data(`Array<float>`, 길이 = 인스턴스 수 × `numCustomDataFloats`, 인스턴스 순서대로 이어 붙임 — UE `PerInstanceSMCustomData`, `EditFixedSize`: 편집기에서 길이를 바꾸지 못한다) |
| `instancingRandomSeed` | 0 | PerInstanceRandom seed(UE `InstancingRandomSeed`). 값은 저장·prefab에서 그대로 오간다(0도 값이다). 0의 해석(UE는 편집기가 채운다)은 렌더 단계 CM6a4가 정한다 |
| `instanceLodDistanceScale` | 1 | LOD 거리 배율(UE `InstanceLODDistanceScale`). 비유한 거부(UE ClampMin 없음 — 24.1절 규칙) |
| `instanceMinDrawDistance`·`instanceStartCullDistance`·`instanceEndCullDistance` | 0·0·0 (cm) | 인스턴스 그리기 시작·fade 시작·끝 거리(UE int32, 0 = 끄기). 검증 없음(UE ClampMin 없음) |
| `useGpuLodSelection` | 참 | UE `bUseGpuLodSelection` |
| `disableCollision` | 거짓 | 참이면 물리 상태를 만들지 않는다(UE `bDisableCollision` — `ShouldCreatePhysicsState`) |

불변식: `perInstanceSmCustomData.Size() == perInstanceSmData.Size() × numCustomDataFloats`. API 밖에서 필드가 바뀌는 길에서 다시 맞춘다(UE `PostEditChangeChainProperty` 대응, ERD154·ERD156):
- 경로·편집·prefab override·리플렉션 쓰기: 세 필드(`perInstanceSmData`·`numCustomDataFloats`·`perInstanceSmCustomData`)는 `ReadOnly` + 생성 setter(`ROCKS_SETTER` — [변경 통지](../ChangeNotification.ko.md) CN-D13·CN-D14)이고, 생성 setter의 `Apply`가 맞춘다.
  - 편집기 원소 편집(에디터 데이터 빌드 — 편집 항목 종류 `ElementAdded`·`ElementDuplicated`·`ElementRemoved`, 항목 경로가 `perInstanceSmData` — [변경 통지](../ChangeNotification.ko.md) CN-D16 개정 27의 원소 번호 `elementIndex`, 번호가 없는 더하기는 끝): `BeforeEdit`가 종류와 새 원소·지운 원소의 번호 i(복제는 원본 바로 뒤)를 두고, 그 쓰기의 `Apply`가 번호대로 custom data 묶음을 맞춘다 — 더하기·복제는 i·N 자리에 0 N개를 넣고(복제도 UE처럼 0이다), 지우기는 i·N부터 N개를 지운다(UE `PostEditChangeChainProperty` `ISM.cpp:5590–5611` — 지우기는 `RemoveInstanceInternal(i, true)`와 같고, 더하기는 UE가 custom data를 끝에 붙여 뒤 인스턴스의 값이 한 칸씩 밀린다, ERD162). Warning은 없다. `AfterEdit`(취소 포함)가 둔 값을 지운다.
  - 번호를 모르는 인스턴스 배열 길이 변경(편집 밖의 경로 원소 연산·prefab override·배열 통째 쓰기): 끝에서 맞춘다(짧으면 0 채움, 길면 자름). `numCustomDataFloats > 0`이면 남은 인스턴스와 custom data 묶음이 어긋났을 수 있어 Warning `InstancedStaticMeshCustomDataSize`(UE는 편집 밖 쓰기를 맞추지 않는다 — ERD162). `numCustomDataFloats`가 0이거나 인스턴스가 남지 않으면(비우기) 맞출 값이 없어 Warning이 없다.
  - 동반 필드: `perInstanceSmData`·`numCustomDataFloats` 편집은 `CollectEditCompanions`로 `perInstanceSmCustomData`를 알린다(CN-D31 — Transaction이 함께 기록해 undo가 둘을 같이 되돌린다).
  - `numCustomDataFloats` 쓰기: 새 값으로 불변식이 이미 맞으면(인스턴스 0개, 또는 undo·`AssignDetachedValues`가 custom data를 함께 되돌림 — 개수가 바뀌었는데 길이가 맞는 것은 이 두 경우뿐이다) 데이터를 유지하고, 아니면 `SetNumCustomDataFloats`와 같이 0으로 다시 만든다. 음수가 들어오면 Warning `InstancedStaticMeshCustomDataSize` 뒤 0으로 둔다(`Apply`는 실패를 돌려줄 수 없다 — 편집기는 `Min = 0`으로 막는다).
  - `perInstanceSmCustomData` 직접 쓰기의 길이 어긋남은 아래 맞추기 규칙의 Warning이다(UE `EditFixedSize`).
  - 원소 옮기기(`ElementMoved`)는 아직 내는 명령이 없다. 생기면 CN-D16에 옛·새 번호를 더하고 custom data 묶음을 함께 옮긴다(길이가 그대로라 끝 맞추기로는 어긋남을 알 수 없다). asset-set Erase(도구 편집)는 항목 경로가 원소 경로이고 번호가 없어 번호를 모르는 길이 변경으로 다룬다.
  - undo는 되돌린 필드마다 `Apply`를 부르므로 맞추기·`Reset`이 필드 수만큼 반복된다(결과는 같다). CM6a3과 CM6a4a도 미루지 않는다: 렌더로 보내는 것은 프레임마다 마지막 상태 한 번이라 반복이 겹쳐 쌓이지 않는다.
- 저장 데이터 읽기(staged 쓰기 — setter를 거치지 않는다): 등록(`OnRegister` — 편입·Spawn 모두 지난다) 때 불변식이 어긋났거나 잘못된 변환(ERD163)이 있을 때만 맞춘다(그렇지 않으면 `Reset`을 보내지 않는다).
맞추기 규칙:
- `numCustomDataFloats`만 바뀌었으면 `SetNumCustomDataFloats`와 같이 0으로 다시 만든다.
- custom data 길이가 어긋나면 Warning `InstancedStaticMeshCustomDataSize`(컴포넌트·기대·실제 길이) 뒤 짧으면 0으로 채우고 길면 뒤를 자른다.
- 인스턴스 변환이 API 검증(43.3절 — 유한·정규화된 회전)을 통과하지 못하면 Warning `InstancedStaticMeshInstanceTransform`(컴포넌트·번호·어긋난 수) 뒤 그 인스턴스를 항등 변환으로 둔다(저장·경로 쓰기는 API 검증을 거치지 않는다 — 렌더·질의·물리에 NaN을 넣지 않는다, ERD163).
- 그 뒤 내부 hook을 부른다: custom data 개수가 바뀌었으면 `OnInstanceCustomDataLayoutChanged`, 이어서 전체 재구성 `OnInstancesRebuilt`(43.5절 — 둘 다 구독자 `Reset`보다 먼저). 구독자에 `Reset` 하나를 보낸다(UE는 직렬화·undo에서 delegate를 부르지 않는다 — Rocks는 구독자가 어긋나지 않게 알린다).
- 맞추기에 필요한 할당이 실패하면 Error 뒤 인스턴스·custom data를 비우고 `Reset`을 보낸다(불변식이 깨진 채 두지 않는다).

native 런타임 상태(저장하지 않음):
- `supportRemoveAtSwap`(UE 비 UPROPERTY `bSupportRemoveAtSwap`, 기본 거짓) — setter `SetSupportRemoveAtSwap`. UE의 CVar `r.ISM.ForceRemoveAtSwap`은 들이지 않는다(43.7절).
- 통지 버퍼(43.5절)와 구독 목록.
- 이전 프레임 인스턴스 변환(UE Transient `PerInstancePrevTransform`)은 CM6a2.

### 43.3 인스턴스 API(UE 대응)

모든 번호는 0부터, 범위 밖·잘못된 인자는 `InvalidArgument`이고 무변경이다(UE는 거짓·무시 — ERD151). 할당 실패는 `OutOfMemory`이고 무변경이다: 모든 변경 API는 배열 용량과 통지 버퍼(43.5절)를 먼저 확보한 뒤 데이터를 바꾼다(`AddInstance`도 인스턴스·custom data 두 배열을 먼저 확보한다).

공간 인자 `worldSpace`(UE `bWorldSpace`): 참이면 인자를 월드 변환으로 받아 `world.RelativeToDiscardShear(componentToWorld)`(UE `GetRelativeTransform`)로 바꿔 저장한다. 꺼낼 때 월드는 `Transform3d::MultiplyDiscardShear(local, componentToWorld)`(UE `FTransform(Matrix) * GetComponentTransform()` — SceneComponent 자식 합성과 같은 성분별 곱)다.

| Rocks | UE | 동작 |
|---|---|---|
| `Result<int32> AddInstance(transform, worldSpace = false)` | `AddInstance` (`ISM.cpp:3627`) | 끝에 더한다. custom data는 0으로 `numCustomDataFloats`개 붙인다. 번호를 돌려준다 |
| `Result<void> AddInstances(Span<const Transform>, worldSpace, Array<int32>* indices = nullptr)` | `AddInstances` (`:3697`) | 순서대로 더한다. 용량·통지 버퍼를 먼저 다 확보한다. 통지는 인스턴스마다다(43.5절). world 변환은 인스턴스마다 그때의 컴포넌트 변환으로 바꾼다(UE `:3750` 반복과 같다 — `Added` 알림 안에서 컴포넌트를 옮기면 뒤 인스턴스는 새 변환 기준이다. 검증은 호출 때의 컴포넌트 변환으로 한 번 한다) |
| `Result<void> ReserveInstances(n)` | `PreAllocateInstancesMemory` | 인스턴스·custom data·통지 버퍼 용량 |
| `Result<void> RemoveInstance(index)` | `RemoveInstance` → `RemoveInstanceInternal` (`:4006`) | `supportRemoveAtSwap`이면 끝 인스턴스를 그 자리로 옮기고(RemoveAtSwap), 아니면 뒤를 당긴다(RemoveAt). custom data도 같은 방식으로 `numCustomDataFloats`개 묶음을 옮긴다(TArray `RemoveAtSwap(i·N, N)` — 끝의 N개를 순서대로) |
| `Result<void> RemoveInstances(Span<const int32>)` | `RemoveInstances` (`:4172`) | 내림차순으로 정렬한 사본을 하나씩 지운다. 비면 `InvalidArgument`(UE false). 중복이 있거나 범위 밖이 하나라도 있으면 `InvalidArgument`로 아무것도 지우지 않는다(UE는 정렬된 첫·끝만 보고 중복을 그대로 지워 다른 인스턴스를 더 지운다 — ERD157) |
| `Result<void> ClearInstances()` | `ClearInstances` (`:4800`) | 인스턴스·custom data를 비운다. 빈 상태에서도 `Cleared(−1)`을 보낸다(UE 그대로) |
| `int32 GetInstanceCount()`·`bool IsValidInstance(i)` | 같음 | |
| `Result<Transform> GetInstanceTransform(i, worldSpace = false)` | `GetInstanceTransform` (`:4209`) | |
| `Result<void> UpdateInstanceTransform(i, transform, worldSpace = false, teleport = TeleportMode::None)` | `UpdateInstanceTransform` (`:4317`) | 바꾼다. UE의 `bMarkRenderStateDirty` 인자는 두지 않는다(렌더 갱신은 늘 내부 hook으로 — 43.5절) |
| `Result<void> BatchUpdateInstancesTransforms(start, Span<const Transform>, worldSpace, teleport)` | `BatchUpdateInstancesTransforms` (`:4469`) | `[start, start + n)`이 모두 범위 안이어야 한다(UE도 범위 밖이면 false) |
| `Result<void> BatchUpdateInstancesTransform(start, count, transform, worldSpace, teleport)` | 같음 | 같은 변환을 count개에 |
| `Result<void> SetNumCustomDataFloats(n)` | `SetNumCustomDataFloats` (`:3987`) | n < 0은 `InvalidArgument`(UE는 0으로 자름 — ERD158). 같은 값이면 데이터 유지(UE `:3989` 조건). 바뀌면 custom data를 인스턴스 수 × n개의 0으로 다시 만든다(UE 그대로 — 옛 값은 버린다) |
| `Result<void> SetCustomDataValue(i, dataIndex, value)` | `SetCustomDataValue` (`:3902`) | 비유한 값은 `InvalidArgument`(ERD159 — 렌더·저장에 NaN을 넣지 않는다) |
| `Result<void> SetCustomData(i, Span<const float>)` | `SetCustomData` (`:3922`) | 비면 `InvalidArgument`. 앞 min(n, numCustomDataFloats)개만 쓴다(UE 그대로). 비유한 값 거부 |
| `Result<void> SetCustomDataRange(firstInstance, lastInstance, Span<const float>)` | `SetCustomData(start, end, floats)` (`:3947`) | 양 끝 포함 범위. 입력이 비면 `InvalidArgument`(UE `:3951–3954` false — `numCustomDataFloats` 0이면 늘 거부). 길이 = (last − first + 1) × numCustomDataFloats가 아니면 `InvalidArgument`(UE ensure) |
| `Result<float> CustomDataValue(i, dataIndex)`·`Result<Span<const float>> CustomData(i)` | (UE는 배열 직접) | 읽기 |
| `void SetCullDistances(start, end)` | `SetCullDistances` (`:4869`) | 검증 없음(UE int32) |
| `Result<void> SetLodDistanceScale(scale)` | `SetLODDistanceScale` (`:5562`) | 비유한 거부 |
| `Result<void> GetInstancesOverlappingSphere(center, radius, Array<int32>& out, sphereInWorldSpace = true)` | `:4683` | 43.6절 |
| `Result<void> GetInstancesOverlappingBox(box, Array<int32>& out, boxInWorldSpace = true)` | `:4709` | 43.6절 |

값 검증: 변환은 유한해야 한다(`Transform` 성분에 비유한 값 → `InvalidArgument`). Mobility는 보지 않는다(UE 인스턴스 API에 `AreDynamicDataChangesAllowed`가 없다 — 30.3절 `SetStaticMesh`만 본다).

### 43.4 bounds

UE `CalcBounds`(`ISM.cpp:3057`)·`CalcBoundsImpl`(`:3133`)과 같다:
- 로드 정보(30.3절)가 있고 인스턴스가 하나 이상이면: 메시 확장 bounds의 상자를 인스턴스마다 `instanceLocal.ToMatrix() × boundTransform.ToMatrix()`(행렬 곱 — 회전 인스턴스와 비균일 부모의 shear가 남는다, UE `PerInstanceSMData[i].Transform * BoundTransformMatrix`)로 `TransformBoxSphereBounds(…, BoundsSphereRule::BoxExtent)`(UE `FBox::TransformBy` 뒤 Builder가 상자에서 구를 만든다)로 옮기고 `UnionBoxSphereBounds`로 합친다. 그 뒤 extent와 반지름에 `boundsScale`을 곱한다(합친 중심 기준 — UE 순서).
- 아니면 boundTransform 위치의 점(extent·반지름 0)이다.
- StaticMeshComponent의 `TryLocalBounds` 경로(지역 bounds 하나를 옮김)는 쓰지 않고 `CalcBounds(Transform)`을 재정의한다. 인스턴스 변경은 bounds 캐시를 무효화한다(UE `InvalidateCachedBounds`). UE의 캐시 종류별 해시(`GetOrCalcBounds`)는 들이지 않는다 — 컴포넌트 bounds 캐시(24.3.6절)가 같은 일을 한다.

### 43.5 인스턴스 번호 알림(물리·천·렌더·내비 공용)

UE `FInstancedStaticMeshDelegates::OnInstanceIndexUpdated`(전역 static delegate — `ISM.cpp:3685`, `:3783`, `:4115–4140`, `:4835`, `:5555`)에 대응한다. Rocks는 전역 대신 컴포넌트별 native 구독이다(전역 상태 금지, ERD152).

종류 `InstanceIndexUpdateType`:
- UE 종류: `Added`(index), `Removed`(index), `Relocated`(index ← oldIndex — RemoveAtSwap의 끝 인스턴스, RemoveAt의 당겨진 인스턴스마다 오름차순), `Cleared`(index = 지우기 전 수 − 1), `Destroyed`(43.5절 끝).
- Rocks 추가:
  - `TransformChanged`(index — 인스턴스 변환이 바뀜, teleport 칸이 그 호출의 방식).
  - `AllTransformsChanged`(index −1 — 컴포넌트 월드 변환이 바뀌어 모든 인스턴스 월드 변환이 바뀜). `OnTransformUpdated` 재정의에서 보낸다(부모 전파 포함 — `IsTransformUpdateFromParent`). teleport는 `PrimitiveComponent::CurrentMoveTeleport()`(이동 중이면 그 방식, 밖이면 None — UE `OnUpdateTransform(…, Teleport)`).
  - `Reset`(index = 새 수 − 1 — API 밖 필드 변경과 편집기 원소 편집, 43.2절. 편집기 원소 편집도 `Reset`이다: UE는 더하기에 `Added(i)`만 보내 뒤로 밀린 인스턴스를 알리지 않고, swap 모드 지우기에 실제 이동(당김)과 다른 swap 항목을 보낸다 — ERD162).
- UE는 변환 변경을 delegate가 아니라 `PrimitiveInstanceDataManager`(렌더)와 `UpdateInstanceBodyTransform`(물리 — 컴포넌트 안)으로 따로 보낸다. Rocks는 물리 세션 요구(인스턴스 "옮기기 알림" — 천 환경 수집)로 같은 통로에 둔다.

항목 `InstanceIndexUpdate { InstanceIndexUpdateType type; int32 index; int32 oldIndex; TeleportMode teleport; }`(oldIndex는 Relocated만, 나머지 −1. teleport는 `TransformChanged`·`AllTransformsChanged`만, 나머지 None). CM6a2가 안정 id 칸 `instanceId`를 더한다(종류는 그대로 — 통지 형식을 두 번 바꾸지 않도록 지금 정해 둔다).

구독:
- `Result<InstanceIndexListenerHandle> AddInstanceIndexListener(InstanceIndexListener& listener)`·`RemoveInstanceIndexListener(handle)`. `InstanceIndexListener`는 `virtual void OnInstanceIndicesUpdated(const InstancedStaticMeshComponent&, Span<const InstanceIndexUpdate>) noexcept = 0` 하나다. 할당 실패는 `OutOfMemory`.
- 통지 중 해지는 즉시 건너뛴다(같은 통지의 남은 차례에서 부르지 않는다 — 콜백·소멸자 안 해지 뒤 해제가 안전하다. UE multicast와 같다). 통지 중 추가는 다음 통지부터 받는다. 목록 정리는 통지가 끝난 뒤 한다.
- 파괴(`Destroyed` 통지 뒤)에 목록을 비운다.

통지 시점(UE와 같은 단계별 — ERD160):
- 한 변경 단계가 끝난 직후 그 단계의 항목만 보낸다: `AddInstance` 하나 = `Added` 하나. `AddInstances`는 인스턴스마다 `Added` 하나씩(UE `:3781–3785`). `RemoveInstance`는 `Removed` + `Relocated`들 한 묶음. `RemoveInstances`는 지우는 인스턴스마다 한 묶음(UE `RemoveInstanceInternal` 호출마다). batch 변환은 인스턴스마다 `TransformChanged` 항목을 모아 한 묶음.
- 콜백 안에서 컴포넌트를 읽으면 그 단계까지 적용한 상태다(UE 구독자와 같다).
- 통지 안에서 같은 컴포넌트의 인스턴스를 바꾸거나 `SetSupportRemoveAtSwap`을 부르면 Fatal `InstancedStaticMeshComponent instances changed during an index update notification`(재진입으로 번호가 어긋나는 것을 막는다 — 지우기 방식이 바뀌면 진행 중인 여럿 지우기의 통지 칸·뜻이 바뀐다. UE는 막지 않는다, ERD153).
- 통지 버퍼는 컴포넌트가 가진 native 배열이다. 가장 큰 묶음(RemoveAt — 1 + 남은 인스턴스 수)을 담을 용량을 변경 API가 데이터를 바꾸기 전에 확보한다(실패하면 `OutOfMemory`·무변경). `OnTransformUpdated`의 `AllTransformsChanged`는 항목 하나라 컴포넌트에 고정 칸으로 둔다(실패 없음).

내부 hook(구독자보다 먼저 같은 단계 안에서 부른다 — UE도 body 갱신 뒤 delegate):
- `OnInstancesChanged(Span<const InstanceIndexUpdate>)`(protected virtual): 파생 상태(렌더 CM6a4·파생 클래스)가 번호·변환 변경을 받는다. 물리 body(CM6a3)는 ISM 자신이 이 hook보다 먼저 맞춘다(43.10절 — 재정의가 기반을 부르지 않아도 body가 어긋나지 않는다).
- `OnInstanceCustomDataChanged(firstInstance, count)`·`OnInstanceCustomDataLayoutChanged()`(protected virtual — UE `CustomDataChanged`·`NumCustomDataChanged`): 렌더 상태(CM6a4)만 쓴다. custom data 변경은 공개 통지에 넣지 않는다(물리·천·내비는 쓰지 않는다).
- `OnInstancesRebuilt()`(protected virtual): API 밖 필드 변경 뒤 전체 재구성(43.2절). 같은 맞추기의 구독자 `Reset` 통지보다 먼저 부른다.
- `Result<void> ReserveInstanceStates(int32 newCount)`(protected virtual, 기본 성공 — PhysicsModule 개정 121 13.6절 요청 1): 인스턴스 수를 늘리는 API(`AddInstance`·`AddInstances`·`ReserveInstances`)가 배열·통지 버퍼를 확보한 뒤, 데이터를 바꾸기 전에 늘어난 수로 부른다. 파생 상태(물리 body 칸 등)가 여기서 용량을 잡아 `OnInstancesChanged` 안에서 실패하지 않게 한다. 실패하면 그 오류를 돌려주고 아무것도 바꾸지 않는다.
- 중첩: 알림 안에서 컴포넌트를 옮기면(인스턴스 변경이 아니다) `AllTransformsChanged`가 중첩 알림으로 간다. 구독 목록 정리는 가장 바깥 알림이 끝난 뒤다. `AllTransformsChanged`는 인스턴스가 없으면 보내지 않는다.

`Destroyed`(UE `BeginDestroy` — `:5553–5557`, index = 마지막 번호, 0개면 −1, 인스턴스는 지우지 않음): Rocks는 Component 파괴 hook(`OnDestroy`)에서 보낸다. 그때 물리·렌더 상태는 이미 등록 해제로 없어졌다(구독자는 컴포넌트의 인스턴스 데이터를 읽을 수 있지만 body·렌더 상태는 없다).

### 43.6 겹침 — 인스턴스 질의와 물리 결과의 번호

인스턴스 질의(UE `:4683`, `:4709`): 로드 정보가 없으면 `out`을 비우고 성공이다(UE 빈 결과 — 메시가 없으면 겹칠 것이 없다). 반지름 < 0, 뒤집힌 상자(min > max), 비유한 값은 `InvalidArgument`. 결과는 오름차순 번호를 `out`에 넣는다(할당 실패 `OutOfMemory`).
- `GetInstancesOverlappingSphere`: `sphereInWorldSpace`면 구를 `componentToWorld.InverseDiscardShear()`(43.1절 — UE `GetComponentTransform().Inverse()`)로 옮긴다: 중심은 점 변환, 반지름은 UE `FSphere::TransformBy(FTransform)`(× `GetMaximumAxisScale` — Sphere.h 314–321). 메시 확장 bounds의 구를 인스턴스 행렬로 옮긴 구(UE `FSphere::TransformBy(FMatrix)` — 중심 행렬 변환, 반지름 × 행렬 축 길이 최댓값, Sphere.h 296–310)와 UE `FSphere::Intersects` 식(중심 거리² ≤ (max(0, r1 + r2 + 1e-4))² — `UE_KINDA_SMALL_NUMBER`, Sphere.h 186–189)으로 판정한다. Core `Overlap(Sphere, Sphere)`는 이 허용 오차가 없어 쓰지 않는다.
- `GetInstancesOverlappingBox`: 상자를 같은 역변환의 `ToMatrix()`로 옮긴 상자(UE `FBox::TransformBy(FTransform)` = `ToMatrixWithScale` 판 — 모서리 변환의 감싸는 상자)와, 메시 확장 bounds 상자를 인스턴스 행렬로 옮긴 상자가 교차(경계 포함 — UE `FBox::Intersect`)하는 번호.

물리 겹침 결과(물리 세션 요구 4): 인스턴스 body는 인스턴스 번호를 body 번호로 갖는다. `multiBodyOverlap`이 참이므로 `OverlapResult::item`이 인스턴스 번호다(UE `FOverlapResult::ItemIndex` = `InstanceBodyIndex` — `CollisionConversions.cpp:728`). UE는 trace hit의 `Item`도 인스턴스 번호다. 지금 `OverlapResult`·`HitResult`의 `item`은 "articulated body일 때만"으로 정의되어 있어 PhysicsModule 4.5·9.4절 개정이 계약을 넓힌다(43.8절 CM6a3 선행).

### 43.7 들이지 않은 UE 속성(사유)

| UE | 사유 |
|---|---|
| `AdditionalRandomSeeds` | foliage(CR35) 분할 seed — CM18 때 |
| `InstanceReorderTable`·HISM cluster tree(`FClusterNode`)·`bUseConservativeBounds` | CD2 — 인스턴스 culling은 렌더러(RS4) 몫 |
| `bInheritPerInstanceData` | Blueprint 상속 편집 — Rocks prefab override가 대신한다 |
| `FPrimitiveInstanceId` API(`AddInstanceById`·`RemoveInstancesById`·`UpdateInstanceTransformById`·`SetCustomDataValueById`·`SetCustomDataById`·`IsValidId`) | 안정 id — CM6a2 |
| `PerInstancePrevTransform`·`SetPreviousTransformById`·`GetInstancePrevTransform`·`SetHasPerInstancePrevTransforms`·prev 인자 batch | 렌더 속도 — CM6a2 |
| `BatchUpdateInstancesData`(`FInstancedStaticMeshInstanceData*` 직접) | 날 포인터 묶음 — batch 변환 API로 대신한다 |
| 선택(`SelectedInstances`·`IsInstanceTouchingSelection*`)·`ComponentIsTouchingSelection*` | 편집기 — Strata 인스턴스 편집 때 |
| 내비게이션 갱신(`PartialNavigationUpdate`·`IsNavigationRelevant`의 인스턴스 수) | [내비게이션 13장](../Navigation/13-InstancedMeshes.ko.md)(NV13, 설계) — 컴포넌트가 바뀐 인스턴스의 앞·뒤 변환을 바로 알린다 |
| `r.ISM.ForceRemoveAtSwap` CVar | 디버그 강제 — 필요해지면 CVar 체계로 |
| HLOD(`ComputeHLODHash`·`IsHLODRelevant`)·라이트맵(`GetStaticLightingInfo`) | CR36·Ignis 단계 |

### 43.8 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| CM6a1 | 43.1–43.7절: Core `InverseDiscardShear`, 클래스·인스턴스 데이터·API·bounds·알림·인스턴스 겹침 질의·필드 직접 변경 맞추기·리플렉션·저장. 렌더·물리 상태는 만들지 않는다(`WantsSystemState(Render·Physics)` 거짓 — StaticMeshComponent의 한 body·한 프리미티브로 잘못 그리거나 막지 않게, ERD155). 이 단계의 ISM은 보이지도 막지도 않는다 — push 때 Strata·Sandbox 쪽에 알린다 | 없음 |
| CM6a2 | 안정 인스턴스 id(43.11절). 이전 변환은 렌더 장면이 자동으로 남긴다(ERD232) | CM6a1 |
| CM6a3 | 물리 상태(컴포넌트 쪽 구현 결정은 43.10절): 인스턴스마다 body(메시 body 형상 전체 — 단순 + complex, UE BodySetup·`FInstancedMeshComponentBodies`). body 값은 UE `Bodies.cpp` 그대로: 시뮬레이션 끔·auto weld 끔(`:101–108`), scale이 거의 0인 인스턴스는 body 없이 빈 자리(`:95–98`), BodySetup이 없으면 모든 자리가 빈 자리이고 상태는 그래도 만든다(`:63–67` — body 번호 = 빈 자리를 포함한 인스턴스 번호). 세부 규칙은 [PhysicsModule](../PhysicsModule/README.ko.md) 13장 PH14(개정 121 — 13.3절). 더하기·지우기(빈 자리 포함 옮기기)·옮기기(teleport)·컴포넌트 이동(`AllTransformsChanged`)·`disableCollision`·`ShouldCreatePhysicsState`(UE `:4733`). 물리 세션이 PhysicsModule 개정(인스턴스 body API, 4.5·9.4절 `item` 계약을 인스턴스 번호로 — overlap·hit 둘 다)을 정하고, 컴포넌트 쪽 연결(43.5절 내부 hook)을 이 세션이 붙인다 | PhysicsModule 개정 |
| CM6a4 | 렌더: GPU Scene의 인스턴스 여럿(Renderer 21.6절 "단일 인스턴스 가정" — primitive 값과 인스턴스 표를 나눔), custom data·PerInstanceRandom(`instancingRandomSeed` 0의 해석)·cull 거리·LOD 배율, 변경 기록(UE `PrimitiveInstanceDataManager` — 43.5절 내부 hook을 렌더 상태가 받음). 인스턴스 행렬은 인스턴스 지역 `transform.ToMatrix()` × 컴포넌트 `WorldMatrix()`(행 벡터)의 3 × 3 행을 수정 Gram-Schmidt로 직교화한다(shear 제거 — X는 두고 Y −= (Y·X/X·X)X, Z −= (Z·X/X·X)X, Z −= (Z·Y/Y·Y)Y, X나 Y가 0 벡터면 셋 다 그대로. UE `ISMInstanceDataSceneProxy.cpp:544–547`, `FRenderTransform::Orthogonalize` `RenderTransform.h:223–242`). 라이트맵퍼 Ignis가 같은 규칙으로 ISM 가림 인스턴스를 만들어(IG3e1, RQ-IG10) 굽기 기하와 렌더 기하가 같다. 렌더 세션과 Renderer 개정으로 맞춘다 | Renderer 개정(RS4 끝) |

### 43.9 결정·시험

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ERD150 | 인스턴스 변환 저장 | `Transform`(shear 없음) | UE도 `FTransform(Matrix)`로 꺼내 shear를 버린다. 리플렉션 기존 형식 |
| ERD151 | 번호·인자 오류 | `InvalidArgument`, 무변경. 할당 실패는 `OutOfMemory`, 무변경(용량·통지 버퍼 선확보) | UE는 false·무시(RemoveInstance는 범위 밖도 true) — 조용한 실패 금지 |
| ERD152 | 알림 | 컴포넌트별 native 구독, UE 종류 + `TransformChanged`·`AllTransformsChanged`(teleport 칸)·`Reset` | 전역 delegate 대신. 물리 세션 요구(옮기기 알림) |
| ERD153 | 통지 중 인스턴스 변경 | Fatal | 번호 어긋남(재진입) 방지 |
| ERD154 | custom data 길이 어긋남 | 맞추기 때 Warning 뒤 0 채움·자름 | 렌더·질의가 늘 불변식을 믿게 |
| ERD155 | 렌더·물리 상태 | 각 단계(물리 CM6a3 — 43.10절, 렌더 CM6a4) 전에는 만들지 않음 | StaticMeshComponent 상속 경로가 컴포넌트 위치에 메시 하나로 그리거나 body 하나를 만드는 잘못을 막음 |
| ERD156 | API 밖 필드 변경 | CU5·편입 hook에서 맞추고 전체 재구성 + `Reset` | 인스펙터·prefab·리플렉션 setter가 API를 거치지 않는다(UE PostEditChange 대응) |
| ERD157 | `RemoveInstances` 중복 | `InvalidArgument` | UE는 중복을 그대로 지워 다른 인스턴스를 더 지운다 |
| ERD158 | `SetNumCustomDataFloats` 음수 | `InvalidArgument` | UE는 0으로 자른다 — 24.2.3절 거부 규칙 |
| ERD159 | custom data 비유한 값 | `InvalidArgument` | 렌더·저장에 NaN을 넣지 않는다(UE는 검사 없음) |
| ERD160 | 통지 단위 | UE처럼 변경 단계마다(여럿 더하기는 인스턴스마다, 여럿 지우기는 지우기마다) | 구독자가 콜백에서 읽는 상태와 항목 번호가 맞는다 |
| ERD161 | 질의 역변환 | Core `InverseDiscardShear`(UE `Inverse`) | `TryInverse`는 비균일 scale + 회전에서 일반적으로(축만 바꾸는 90° 배수 회전 외) 실패한다 — UE 결과와 같게, 실패 없음 |
| ERD162 | 인스턴스 배열 원소 편집 | 편집기 원소 편집은 `BeforeEdit`의 번호로 custom data를 제자리에 넣고 지운 뒤 `Reset`. 번호를 모르는 길이 변경은 끝에서 맞추고 custom data가 있으면 Warning | UE는 더하기의 custom data를 끝에 붙여 값이 밀리고, 편집 밖 쓰기는 맞추지 않는다 — 조용한 데이터 어긋남 금지 |
| ERD163 | 맞추기의 변환 검증 | 잘못된 변환은 Warning 뒤 항등 | 저장·경로 쓰기는 API 검증을 거치지 않는다(UE는 검사 없음) |

시험 `WorldIntegration/Tests/InstancedStaticMeshComponentTests.cpp`(`InstancedStaticMesh_` 접두)와 Core Transform 시험:
1. Core `InverseDiscardShear`: 균일·비균일 scale + 회전, 거의 0인 축(역수 0), 세 축 모두 거의 0(항등) — UE 값 대조(yaw 90·이동 (2,0,0)·scale (2,1,1)의 역 이동 (0,1,0), 근사라 점 왕복이 원래 점으로 돌아오지 않음, 90°는 `TryInverse`가 정확한 역).
2. 기본값(43.1–43.2절 표, Movable·multiBodyOverlap·profile), 리플렉션 형태(base·필드 수)와 저장 왕복(인스턴스·custom data·거리·seed 0), 길이 어긋난 저장 데이터(짧음 → 0 채움, 김 → 자름) Warning·`Reset`.
3. 필드 직접 변경(리플렉션 setter·prefab override 적용): `numCustomDataFloats` 변경 → 0으로 다시 만듦·음수 Warning, 인스턴스 배열 길이 변경 → custom data 끝 맞춤(custom data가 있으면 Warning)·bounds 무효화·`Reset` 통지, 편집기 원소 편집(가운데 지우기·넣기·복제)의 번호 맞춤과 undo가 custom data를 함께 되돌림, 잘못된 변환 Warning·항등.
4. 더하기(local·world — 회전·비균일 scale 부모에서 `GetInstanceTransform(world)`가 넣은 값), 여럿 더하기(world 포함) 번호, `ReserveInstances`, 꺼내기·바꾸기·batch(범위 밖 무변경), 비유한 변환 거부, 할당 실패 주입(무변경·통지 없음).
5. 지우기: RemoveAt(당김)·RemoveAtSwap(끝 옮김) 각각의 인스턴스·custom data 순서(`numCustomDataFloats` 0 포함), 여럿 지우기(정렬 안 된 입력·중복 거부·범위 밖 무변경), Clear(빈 상태 `Cleared(−1)` 포함).
6. custom data: 같은 값 개수 → 유지, 개수 바꾸기 → 0으로 다시 만듦, 값 쓰기·묶음 쓰기(짧은·긴 입력)·범위 쓰기(길이 불일치 거부)·읽기 범위 밖·비유한 거부.
7. bounds: 로드 정보 없음·인스턴스 없음 = 점, 인스턴스 셋(회전·scale)과 회전 인스턴스 + 비균일 부모(행렬 곱 shear 유지)의 손계산 대조(상자 합·구 규칙), `boundsScale`, 컴포넌트 이동, 인스턴스 변경 뒤 캐시 무효화.
8. 알림: 종류·순서(Added, 여럿 더하기의 인스턴스마다 통지, RemoveAt의 Removed + Relocated 여럿, RemoveAtSwap의 Removed + Relocated 하나, 끝 인스턴스 지우기는 Relocated 없음, 여럿 지우기의 지우기마다 묶음과 콜백 안 중간 상태, Cleared 번호, TransformChanged·batch의 teleport, 부모 이동 전파 → AllTransformsChanged와 teleport, 파괴의 Destroyed), 통지 중 해지된 구독자가 다시 불리지 않음·통지 중 추가는 다음부터, 콜백 안 컴포넌트 이동의 중첩 `AllTransformsChanged`, 0개 파괴의 `Destroyed(−1)`, 통지 중 인스턴스 변경과 `SetSupportRemoveAtSwap` Fatal(죽음 시험).
9. 겹침 질의: 구·상자 world/local, 회전 + 비균일 scale 컴포넌트의 world 질의, 구 경계 접함과 1e-5 밖(허용 오차 안 — 겹침)·1e-3 밖(겹치지 않음), 상자 경계 접함, 로드 정보 없음 = 빈 결과, 음수 반지름·뒤집힌 상자·비유한 거부.
10. 렌더 상태를 만들지 않음(CM6a1 — 등록된 World에서 render 프리미티브 없음). 물리 상태는 43.10절 시험.

### 43.10 물리 상태(CM6a3)

규칙은 [PhysicsModule 13.3절](../PhysicsModule/13-InstancedBodies.ko.md)이다(물리 상태 조건·만들기·hook별 처리·재구성·지우기·컴포넌트 단위 API·충돌·재질). 이 절은 컴포넌트 쪽 구현 결정과 13.3절에 더하는 것이다. 코드는 `Private/Components/InstancedStaticMeshPhysics.cpp`다.

연결 지점(ERD164): 물리 body 맞추기는 ISM의 private 처리로 43.5절 내부 virtual hook보다 먼저 부른다.
- `Deliver`가 `OnInstancesChanged` 앞에서 body를 맞춘다(중첩 `AllTransformsChanged` 포함).
- 맞추기(43.2절)가 `OnInstancesRebuilt` 앞에서 body를 다시 만든다.
- 늘리는 API가 `ReserveInstanceStates` 앞에서 body 칸 배열을 늘어난 수로 확보한다(물리 상태가 있을 때만 — 없으면 상태 만들기가 인스턴스 수만큼 잡는다). 실패하면 `OutOfMemory`·무변경(43.3절 규칙). 상태 만들기는 칸 용량을 인스턴스 배열 용량 이상으로 잡는다(늘리는 API가 상태 없이 확보를 건너뛴 뒤 통지 구독자가 상태를 만들어도 남은 `Added` 삽입이 할당하지 않는다).
- 파생 클래스가 hook을 재정의해도 기반 body 처리를 잃지 않는다(재정의가 기반을 부를 의무가 없다). virtual hook은 렌더(CM6a4)·파생 상태용으로 남는다.

공유 값(상태가 있는 동안 그대로):
- 형상(`BuildBodyGeometry`)은 상태를 만들 때 한 번 만들어 native 멤버에 두고, hook 안의 하나씩 만들기가 다시 쓴다(인스턴스마다 형상을 다시 만들지 않는다). 형상이 바뀌는 길(메시·충돌 복잡도)은 모두 물리 상태를 다시 만든다(33.4절).
- 삼각형 재질 표(`BuildTriangleMaterials`)도 상태를 만들 때 만들고, 삼각형 재질 갱신(아래) 때 새로 만든다.
- body 재질은 값 하나(`instanceSceneMaterial_` — 장면에 넣은 값)를 모든 인스턴스 body가 쓴다. 상태를 만들 때 `GetBodyMaterial()`이고, 재질 갱신 hook이 바꾼다. hook 안에서 새로 만드는 body도 이 값이다(그래서 접촉 값만 바꾼 뒤에 더한 body도 다른 body와 같다).
- 실효 충돌은 만들 때마다 `TryResolveCollision`이다(Actor 충돌 표지가 반영된 값 — 해석은 싸다).

만들기 세부:
- `WantsSystemState`는 13.3절 1 조건에 MeshComponent와 같은 재질 정착 대기(`AreMaterialsSettling`)를 더한다.
- 빈 자리 판정은 월드 transform(`Transform3d::MultiplyDiscardShear(local, componentToWorld)`) scale 세 성분이 모두 |s| ≤ 1e-4다(UE `IsNearlyZero` — `UE_KINDA_SMALL_NUMBER`). 형상이 비면 모든 칸이 빈 자리다.
- `motion`은 Movable이면 Kinematic, 아니면 Static이다. `startAwake`는 기반 `CreateOwnBody`와 같다(인스턴스 body는 Dynamic이 아니라 효과가 없다).
- `CreateBodies`에 넘길 desc·handle 임시 배열은 상태 만들기 안에서 잡는다. 할당 실패·`CreateBodies` 실패는 상태 만들기 실패다(만든 body 없음). 등록 중이면 등록 자체가 실패한다(`AddComponent` 오류 — 큰 ISM이 장면 body 용량을 넘으면 컴포넌트가 등록되지 않는다). 등록 뒤 다시 만들기면 기반 체계가 Warning을 남긴다.
- 재구성(`OnInstancesRebuilt` 앞)이 실패하면 13.3절 4의 Warning 뒤 모든 칸이 빈 자리다. 공유 형상도 비므로 다음 상태 만들기·다음 맞추기까지 더하거나 옮기는 인스턴스도 Warning 없이 빈 자리다(실패는 재구성 Warning으로 한 번 알렸다). 칸조차 못 잡으면 Error 뒤 그때까지 body를 맞추지 않는다. 상태 만들기는 어느 실패든 이전 body를 먼저 지운다(handle을 잃지 않는다).
- 기준 자세(`BodyReferencePose`)는 만들기·재구성·`AllTransformsChanged` 처리 때 지금 컴포넌트 월드 위치·회전으로 적는다. 인스턴스가 0개라 알림이 없는 컴포넌트 이동도 적는다(뒤에 더하는 body가 지금 자세에 놓인다).
- 한계: 결과 반영·`skipPhysicsMove` 이동은 기준 자세를 그대로 둔다. 그 뒤 더하거나 옮긴 인스턴스 body는 지금 자세에 놓이므로(UE와 같다) 컴포넌트 질의에서 그 이동만큼 어긋난다(기준 자세가 하나다).

hook 처리 세부(13.3절 3):
- `Removed` 묶음의 칸 지우기는 `supportRemoveAtSwap`에 따라 RemoveAtSwap·RemoveAt이고, 뒤따르는 `Relocated(index ← oldIndex)`마다 `instanceBodies_[index]`에 `SetBodyIndex(index)`다(빈 자리는 건너뛴다).
- `Reset`은 무동작이다(같은 맞추기의 재구성이 먼저 끝났다). `Destroyed`도 무동작이다.
- `TransformChanged`·`AllTransformsChanged`의 빈 자리 전이: 빈 자리가 되면 body를 지우고, 빈 자리에서 벗어나면 만든다(UE `UpdateTransform`). 같은 칸 body는 `SetBodyTransform(world, teleport)`다.

`disableCollision`(ERD165): `SetDisableCollision(bool)`은 `Result<void>`이고, 값이 바뀌고 등록돼 있으면 물리 상태를 다시 만든다(UE `PostEditChangeProperty` → `RecreatePhysicsState`). 오류는 다시 만들기 오류다(값은 바뀐 채 — ERD25와 같다). 경로·인스펙터 쓰기(필드 `Apply`)도 다시 만든다. 다시 만들기 실패는 기반 `RecreateSystemStateNow`가 Warning을 남기고, 다시 만드는 중이라 건너뛴 경우(`Busy`)만 Warning `Instanced static mesh component #{Slot} physics state was not recreated: {Error}`다. 둘 다 렌더 다시 보내기를 표시하고, 등록돼 있으면 겹침(`UpdateOverlaps`)과 navigation 수집(`NotifyNavigationDataChanged`)을 맞춘다(기반 `UpdateBodyCollision`과 같다).

삼각형 재질(ERD166): 기반 `RefreshBodyContactMaterial`은 슬롯 0 실효 재질이 같아도 삼각형 슬롯 표를 다시 보내고(`PushTriangleMaterials`), 그때는 `OnBodyContactMaterialRefreshed`를 부르지 않는다. 그래서 13.3절 7처럼 재질 hook에서만 삼각형 표를 보내면 슬롯 0이 아닌 슬롯만 바뀐 경우를 놓친다. `PrimitiveComponent::PushTriangleMaterials`를 protected virtual로 바꾸고(기본은 자기 body — 지금 그대로), ISM이 재정의해 표를 다시 만들어 모든 인스턴스 body에 `SetBodyTriangleMaterials`를 부른다(할당 실패는 기반과 같은 Warning 뒤 이전 표). 새 표가 지금 표와 같으면 보내지 않는다(재질 이벤트마다 불려 인스턴스 수만큼 갱신하는 비용). 재질 hook(`OnBodyMaterialRefreshed`·`OnBodyContactMaterialRefreshed`)은 body 재질 값만 넣는다(skeletal과 같은 꼴 — 접촉 갱신은 밀도·거듭제곱을 장면 값으로 둔다).

weld 거부(13.3절 6): `AllowsWeldToParent()`는 거짓이고, 컴포넌트마다 처음 한 번 Warning `Instanced static mesh component #{Slot} does not weld to its parent; its instance bodies stay separate ({Code})`(`InstancedStaticMeshWeldUnsupported`)을 남긴다(per-poly skeletal과 같은 꼴 — UE는 조용히 weld하지 않는다). ISM 쪽 자동 weld는 상태 만들기가 기반을 부르지 않으므로 시도하지 않는다. 부모 쪽 자동 weld(시뮬레이션하는 부모의 `ApplyWeldOnChildren`)는 `WeldToImplementation`을 지나지 않으므로, 기반 `CollectWeldTargets`가 weld되지 않았고 `AllowsWeldToParent()`가 거짓인 자식을 그 아래와 함께 뺀다(ERD167 — per-poly skeletal에도 적용).

그 밖의 body 값: `SetNotifyRigidBodyCollision` 같은 body 값 setter는 기반이 자기 body에만 넣으므로 기존 인스턴스 body에 닿지 않는다. 13.3절 6(값 틀 — UE와 같다)대로 두고, 그 뒤 만드는 body(hook 안 하나씩 만들기·다음 상태 만들기)는 새 값이다. 충돌·재질만 모든 body에 바로 넣는다(13.4절).

공개 API 더함: `PhysicsBodyHandle GetInstanceBodyHandle(int32 instance) const`(범위 밖·빈 자리·상태 없음은 null handle — UE `GetBodyInstance(…, Index)`).

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ERD164 | 물리 body 연결 | ISM private 처리가 virtual hook보다 먼저 | 파생 재정의가 기반 호출을 빠뜨려도 body 번호가 어긋나지 않는다 |
| ERD165 | `disableCollision` 변경 | setter·경로 쓰기 모두 물리 상태 다시 만들기 | UE PostEditChange와 같다 — 값만 바뀌고 body가 남는 어긋남 금지 |
| ERD166 | 삼각형 재질 갱신 | 기반 `PushTriangleMaterials`를 virtual로, ISM이 모든 body에 | 슬롯 0이 아닌 슬롯 변경이 재질 hook을 지나지 않는다(13.3절 7 보완 — 물리 세션에 알림) |
| ERD167 | 부모 쪽 자동 weld | 기반 `CollectWeldTargets`가 weld를 거부하는 자식을 뺀다 | `ApplyWeldOnChildren`이 `AllowsWeldToParent`를 지나지 않아 거부가 새었다(PhysicsModule 9.9.1절·13.3절 6 보완 — 물리 세션에 알림) |

시험 `WorldIntegration/Tests/InstancedStaticMeshPhysicsTests.cpp`(`InstancedStaticMeshPhysics_` 접두 — 물리 장면 World, 메모리 StaticMesh의 상자 충돌):
1. 상태·body: 인스턴스마다 body(번호 = 인스턴스 번호, `BodyIndex`·`GetInstanceBodyHandle`), 컴포넌트 자기 body 없음(`PhysicsBody` null·`IsSimulatingPhysics` 거짓), scale 0 인스턴스는 빈 자리, 형상 없는 메시와 인스턴스 0개도 상태 있음, Movable은 Kinematic·Static mobility는 Static.
2. 지우기 번호: RemoveAt·RemoveAtSwap 뒤 line trace hit `item`·overlap `item`·`BodyIndex`가 새 인스턴스 번호, 빈 자리를 포함한 지우기, Clear 뒤 body 없음.
3. 옮기기: 인스턴스 변환 바꾸기(teleport — 즉시 자리), 컴포넌트 이동(teleport)이 모든 body를 옮김, scale 0으로 바꾸기 → body 없음·다시 키우기 → body 있음, skipPhysicsMove 이동은 body를 옮기지 않고 기준 자세도 그대로.
4. 조건: `disableCollision` 켜면 상태 없음·끄면 다시 있음, NoCollision 전환, 필드 직접 변경(경로 쓰기)의 재구성.
5. 질의: 컴포넌트 sweep(`ComponentTraceAll`)과 대상 질의가 인스턴스마다, 놓는 쪽 ISM `ComponentOverlapComponent` 거짓, 받는 쪽 ISM은 body 하나인 컴포넌트를 놓아 인스턴스 body로 잼, 인스턴스 0개일 때 옮긴 뒤 더한 인스턴스의 기준 자세.
6. weld: 부착 weld 거부(Warning 한 번, body는 그대로 인스턴스마다), 시뮬레이션을 켠 부모의 자동 weld 거부(ERD167).
7. 값: 충돌 응답 변경이 모든 인스턴스 body에(trace가 바뀜), 재질 override 변경이 모든 인스턴스 body에, 값 setter 뒤 더한 인스턴스 body가 그 값.
8. 할당 실패: 물리 상태가 있을 때 `AddInstance`의 body 칸 확보 실패는 `OutOfMemory`·무변경(인스턴스 4개로 상태를 만들어 칸 용량이 4 — 다섯 번째의 둘째 할당).

### 43.11 안정 번호(CM6a2, 2026-12-25)

지형 세션이 CM6a2와 CM6a4를 맡는다(컴포넌트·렌더 세션 동의). grass(지형 TN11)와 prefab instancing(PF9c)이 기다린다.

UE 근거(`IDM.cpp` = `E/Private/InstancedStaticMesh/ISMInstanceDataManager.cpp`): 번호와 id가 같은 동안은 테이블을 만들지 않는다(`HasIdentityMapping` — `:884`). 순서가 바뀌는 첫 지우기나 끼워 넣기에서 두 방향 테이블을 만든다. 지운 id는 가장 작은 것부터 다시 준다(`FreeInstanceId` — `:889`). UE id에는 세대가 없어 지운 id를 계속 들고 있으면 그 자리를 받은 다른 인스턴스를 가리킨다.

`PrimitiveInstanceId { uint32 slot; uint32 generation; }`다(`Public/WorldIntegration/Components/PrimitiveInstanceId.h`). 기본값은 null이고 세대는 1부터다.

- **수명.** 인스턴스를 더할 때 정하고 지울 때까지 바뀌지 않는다. RemoveAt으로 당겨지거나 RemoveAtSwap으로 옮겨져도 같다. 지운 뒤에는 `StaleHandle`이다. `ClearInstances`, 전체 재구성(43.2절), `SetInstances`는 모든 id를 무효로 만든다.
- **slot.** 인스턴스가 놓이는 자리 번호이고 렌더 상태(43.12절)의 자리이기도 하다. 자리 수는 "가장 많았을 때의 인스턴스 수"와 세대가 다해 버린 자리 수의 합을 넘지 않는다. 하나씩 지워도 자리 수는 줄지 않는다(비우기와 재구성이 줄인다). 비운 자리는 나중에 비운 것부터 다시 준다(UE는 가장 작은 것부터 — 자리 번호가 조밀하기만 하면 되므로 정렬하지 않는다).
- **테이블.** 한 번도 지우지 않았으면 slot = 번호, 세대 = 지금 기준 세대이고 배열이 없다(인스턴스 65536개짜리 grass가 메모리를 쓰지 않는다). 첫 지우기가 번호 → slot, slot → 번호, slot 세대, 빈 slot 배열을 만든다. 비우기와 재구성은 배열을 버리고 기준 세대를 지금까지 쓴 가장 큰 세대 + 1로 올린다. 세대가 uint32 끝에 닿은 slot은 다시 주지 않는다. 기준 세대가 끝에 닿은 뒤의 비우기는 1부터 다시 센다. 그때는 아주 오래된 id가 다시 맞을 수 있다(비우기나 재구성을 2^32번쯤 한 뒤의 일이다).
- **undo와 필드 편집.** 따로 기다리는 때가 없다. 되돌리기도 필드를 하나씩 쓰고, 배열 필드의 `Apply`가 곧바로 맞추기를 한다(43.2절). 그때 모든 id가 무효가 된다. 인스턴스 배열과 custom data가 함께 되돌아가면 맞추기가 두 번 돈다.
- **할당.** 늘리는 API와 지우는 API가 데이터를 바꾸기 전에 테이블 용량을 확보한다. 실패하면 `OutOfMemory`이고 바뀌지 않는다(43.3절 규칙).

| Rocks | UE | 동작 |
|---|---|---|
| `Result<PrimitiveInstanceId> GetInstanceId(index)` | `IndexToId` | 범위 밖 `InvalidArgument` |
| `Result<int32> FindInstance(id)` | `IdToIndex`·`IsValidId` | null·지운 id `StaleHandle` |
| `RemoveInstancesById(Span<const PrimitiveInstanceId>)` | `RemoveInstancesById`(`ISM.cpp:3848`) | 하나라도 무효이거나 겹치면 아무것도 지우지 않는다(ERD157) |
| `UpdateInstanceTransformById(id, …)`·`SetCustomDataById(id, …)`·`SetCustomDataValueById(id, …)` | 같음(`:3831–3857`) | 번호를 찾아 같은 이름의 번호 API를 부른다 |

통지 `InstanceIndexUpdate`에 `instanceId`를 더한다. `Added`·`Removed`·`Relocated`·`TransformChanged`가 채우고 나머지는 null이다. 테이블은 통지보다 먼저 바뀐다: 콜백 안에서 `FindInstance`는 그 단계까지 적용한 답이고, `Removed`의 id는 이미 무효다.

**이전 프레임 변환.** UE는 인스턴스마다의 이전 변환을 쓰는 쪽이 직접 준다(`SetHasPerInstancePrevTransforms`, `SetPreviousTransformById`, prev 인자 batch). 주지 않으면 인스턴스만 움직였을 때 속도가 0이다. Rocks 렌더 장면은 이미 "그 프레임의 첫 갱신 때 지금 값을 이전 값으로 남기는" 규칙을 갖고 있으므로(렌더러 4.2절) 인스턴스에도 같은 규칙을 쓴다(렌더러 55.3절). 그래서 컴포넌트에는 이전 변환 배열도 API도 두지 않는다(ERD232).

### 43.12 렌더 상태(CM6a4, 2026-12-25)

장면 쪽 설계는 [렌더러 55장](../Renderer/55-InstancedMeshDesign.ko.md)이다. 이 절은 컴포넌트와 `RenderSceneSubsystem`의 몫이다. 렌더러 코드는 `render-fu13`이 본선에 들어온 뒤에 고친다.

**상태.** `WantsSystemState(Render)`는 기반 조건에 "인스턴스가 하나 이상"을 더한다(UE `CreateSceneProxy` — `ISM.cpp:2611–2624`). 숨었거나 메시가 없는 컴포넌트도 상태는 있고 프리미티브만 없다(정적 메시와 같다). 0개에서 늘거나 0개로 줄면 렌더 상태를 만들거나 없앤다. 만들기가 실패하면(할당) 다음에 인스턴스 수가 바뀔 때 다시 만든다. 옮기기는 다시 만들지 않는다. 프리미티브는 지금처럼 하나이고, 종류가 `RenderInstanceKind::InstancedStaticMesh`다.

**가장 큰 배율.** `LargestInstanceScale()`은 인스턴스 배율의 절댓값 가운데 가장 큰 값이다(인스턴스가 없으면 0). 텍스처 스트리밍이 쓴다([텍스처 스트리밍 5.7.4절](../TextureStreaming/05-MipTransfer.ko.md)). 인스턴스가 바뀌면 다음에 물을 때 다시 구한다.

**보내는 값.** 추가와 함께 인스턴스 전체를, 그 뒤에는 바뀐 자리만 보낸다(`RenderInstanceGroupUpdate` — 렌더러 55.2절). 자리 번호는 43.11절 slot이다. 그래서 RemoveAt으로 뒤 인스턴스가 모두 당겨져도 변환은 다시 보내지 않는다. 지운 자리 하나와, 번호를 따라 바뀌는 random만 보낸다.

- `InstancedRenderChanges`(`Public/WorldIntegration/Components/`)가 바뀐 slot을 모은다. 목록은 하나이고, 자리마다의 bit가 무엇이 바뀌었는지(변환, custom data, 비움, 표시)를 갖는다. 같은 slot은 한 번만 든다. random은 번호를 따라 바뀌므로 목록 대신 "이 번호부터 다시" 하나를 갖는다. 자리가 1024개 이상이고 바뀐 변환이 그 절반을 넘으면 모든 자리를 담아 보낸다(변환만 센다). 자리나 custom float의 배치가 바뀌었을 때도 그렇다. 담는 양만 바뀌고 뜻은 같다: 이전 변환은 그대로 이어진다.
- **보내는 것은 마지막 상태다.** 한 packet에서 어떤 자리도 "비움"과 "변환"에 함께 들지 않는다. 지운 자리를 같은 프레임에 다시 주면 변환에 넣고 `Reset` 표시를 단다.
- **자리마다의 표시.** `Reset`(새로 생겼거나 다른 인스턴스가 받은 자리)과 `Teleport`(API의 `teleport` 인자)는 이전 변환을 지금 값으로 둔다. 표시는 packet이 받아들여질 때까지 지워지지 않는다. 그 사이의 보통 이동이 표시를 덮지 않는다.
- 컴포넌트가 43.5절 내부 hook(`OnInstancesChanged` 등)보다 먼저 자기 private 처리로 채운다(body와 같은 규칙 — ERD164). hook은 파생 클래스 몫으로 남는다.
- 연결이 packet을 받아들일 때까지 목록을 지우지 않는다(다른 값과 같은 InFlight 규칙). 받아들이기 전에 더 바뀌면 다음 packet이 합쳐 보낸다.
- 다시 만들 때 목록 용량을 잡지 못했으면 다음 변경에서 모두 새 자리로 보낸다. 보낼 때마다 용량을 다시 잡아 보므로 메모리가 돌아오면 바뀐 자리만 보내는 길로 돌아온다.
- setter를 거치지 않고 인스턴스 수가 바뀐 것을 알게 되면(`MatchedIds`) id와 함께 렌더 변경도 다시 만든 것으로 적는다.
- 늘리는 API는 목록 용량도 데이터를 바꾸기 전에 확보한다. 장면 프리미티브가 없는 컴포넌트(숨음, 렌더 장면이 없는 World)는 아무것도 모으지 않는다. `SetInstances`가 받은 미리 만든 배열은 프리미티브를 다시 만들어도 남고, 보냈거나 인스턴스가 바뀌면 놓는다.
- `RenderSceneSubsystem`이 프리미티브마다 갱신을 싣는다. 추가를 싣는 packet에는 모든 자리를 함께 싣고, 거부되면 다음 추가와 함께 다시 싣는다. 메시나 머티리얼을 다시 읽어 새 인스턴스가 준비되기를 기다리는 동안에는, 아직 그려지는 앞 인스턴스에 변경을 보낸다(이동·선택과 같은 규칙 — ERD263). 그래서 기다리는 동안 지운 인스턴스가 화면에 남지 않는다.
- 컴포넌트가 움직이면 프리미티브 변환만 보낸다. 인스턴스 월드 행렬은 렌더 lane이 다시 계산한다.

**값.**

| 값 | 규칙 |
|---|---|
| 인스턴스 행렬 | 컴포넌트 지역 `transform.ToMatrix()`를 float 3×4로 보낸다. float 범위를 벗어난 값은 float의 가장 큰 값으로 자른다(Inf를 보내지 않는다). 월드 행렬과 shear 제거(43.8절 CM6a4 식)는 렌더 lane이 한다 |
| `PerInstanceRandom` | UE `FRandomStream`(seed)의 **번호** 번째 `GetFraction()`이다(UE와 같다). 가운데를 지우면 뒤 인스턴스의 값이 바뀐다. slot 순서로 하면 바뀌지 않지만, 저장하고 다시 열면 slot이 새로 조밀해져 그때 바뀐다: 편집하며 본 그림과 쿠킹한 그림이 달라진다. 하나만 필요할 때는 LCG를 건너뛰어 O(log n)으로 구한다 |
| `instancingRandomSeed` 0 | 컴포넌트마다 정해진 값을 계산한다: World가 가진 소유 Actor의 영속 id(GUID)와 컴포넌트 이름의 CRC32, 0이면 42다. UE는 객체 경로의 해시다(`InitializeInstancingRandomSeed` — `ISM.cpp:5846–5883`). 경로는 이름을 바꾸면 달라지므로 GUID를 쓴다. 필드는 0인 채 둔다(저장 값을 몰래 바꾸지 않는다). 런타임에 만든 Actor는 만들 때마다 새 GUID를 받으므로 실행마다 값이 다르다. 같은 값이 필요하면 seed를 정한다. 컴포넌트의 이름을 바꾸면 값도 바뀌는데, 렌더러에는 그 컴포넌트의 다음 변경 때 모든 random이 함께 간다 |
| custom data | 있는 그대로다. 개수가 바뀌면 전체를 다시 보낸다 |
| `instanceStartCullDistance`·`instanceEndCullDistance`·`instanceMinDrawDistance` | 렌더러 55.5절. 바뀌면 묶음 값만 다시 보낸다(인스턴스도 프리미티브도 그대로 — `instancingRandomSeed`는 random만 다시 보낸다) |
| `instanceLodDistanceScale`·`useGpuLodSelection` | 렌더러가 view마다 인스턴스마다 LOD를 고른다(렌더러 55.6절). 컴포넌트는 묶음 값 `lodScreenScale`과 `lodSelection`으로 보낸다. `useGpuLodSelection`이 거짓이면 묶음 전체의 경계로 고른다(UE와 같다). 고정 LOD와 `render.force_lod`는 모든 인스턴스에 그 LOD를 쓴다. 바뀌면 묶음 값만 다시 보낸다 |

**bounds.** 메시의 상자만 보낸다(`RenderInstanceDesc.localBounds`). 묶음 전체의 상자는 렌더러가 그리는 행렬로 구한다(렌더러 55.3절). 43.4절의 합친 bounds는 게임 쪽 질의의 것이다.

**한 번에 넣기.** `Result<void> SetInstances(InstancedStaticMeshInstances&& instances)`를 더한다. `InstancedStaticMeshInstances`는 워커에서 만들 수 있다. `Assign(인스턴스, custom data, custom float 수)`가 배열을 받으며 검증한다(변환, 길이, 비유한). 하나라도 어긋나면 `InvalidArgument`이고 바뀌지 않는다. `Prepare(seed, 메시 bounds)`는 렌더에 보낼 배열(float 3×4, random)과 합친 bounds를 만든다. 워커가 미리 부른다. 부르지 않았거나 seed가 다르면 보낼 때 컴포넌트가 만든다. `SetInstances`는 배열을 옮겨 담고 전체 재구성(43.2절의 `OnInstancesRebuilt`와 `Reset`)을 한 번 한다. 렌더 배열은 바뀌지 않는 공유 객체라 프레임 arena로 복사하지 않고 소유권만 렌더 lane에 넘긴다. 그래서 65536개를 넣는 게임 스레드 일은 배열 옮기기뿐이다. 조건은 셋이다: 충돌이 꺼져 있고, `Prepare`의 seed가 `EffectiveRandomSeed`와 같고, bounds가 지금 메시의 것이다. `InstancedStaticMeshInstances`의 allocator는 그 뒤로 컴포넌트와 렌더 lane이 쓰므로 여러 스레드에서 쓸 수 있고 둘보다 오래 살아야 한다. 다른 allocator의 배열은 `Assign`이 복사한다. 보이지 않는 컴포넌트는 준비한 렌더 배열을 보일 때까지 쥐고 있는다. `Prepare`의 bounds는 메시 bounds가 같을 때만 쓰고, 컴포넌트 공간의 상자를 돌리는 것이라 컴포넌트가 회전했으면 인스턴스마다 구한 것보다 조금 크다. UE `AcceptPrebuiltTree`(HISM)에 대응한다.

**인스턴스마다 준 random.** random은 보통 seed와 번호로 정해진다. 그래서 하나를 지우면 뒤 인스턴스의 색이 모두 바뀐다. 식생처럼 인스턴스가 자기 값을 가져야 하면 `InstancedStaticMeshInstances::SetRandoms(배열)`을 `Assign` 뒤에 부른다. 인스턴스마다 하나이고 0 이상 1 미만이다. 어긋나면 `InvalidArgument`이고 바뀌지 않는다. `Assign`은 앞에 준 random을 버리고, `SetRandoms`는 앞에 `Prepare`한 것을 버린다. 컴포넌트는 `SetInstances`로 받은 random을 인스턴스와 함께 옮긴다.

- 지우면 그 인스턴스의 것만 빠지고 나머지는 그대로다. 그래서 random을 다시 보내지 않는다.
- 더한 인스턴스는 seed와 번호로 구한 값을 받고, 그 뒤로는 그 값을 갖는다.
- 인스턴스를 비우거나 필드로 고치면(편집기, 저장 데이터) 준 random을 버리고 seed로 돌아간다.
- 저장하지도 복사하지도 않는다. 자료를 가진 쪽이 다시 준다.
- 주지 않은 컴포넌트는 지금과 같다. UE에는 없다(UE 식생은 묶음의 seed에서 구하므로 하나를 지우면 뒤의 값이 바뀐다).

**편집 picking.** 결과의 GPU 행이 인스턴스 자리면 slot과 그림을 그린 때의 세대가 함께 온다. `RenderSceneSubsystem::FindInstance(instance, PrimitiveInstanceId)`가 컴포넌트와 인스턴스 번호를 준다. 그 사이에 자리가 다른 인스턴스로 바뀌었으면 `StaleHandle`이고 아무것도 고르지 않는다(UE `HInstancedStaticMeshInstance`). 지금 에디터는 컴포넌트를 고른다. 인스턴스 하나 고르기는 Strata 인스턴스 편집 몫이다.

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ERD231 | 안정 id | slot + 세대. 지운 id는 `StaleHandle` | UE id는 세대가 없어 지운 id가 조용히 다른 인스턴스를 가리킨다 |
| ERD232 | 이전 변환 | 렌더 장면이 자동으로 남긴다. 쓰는 쪽이 주는 API는 두지 않는다 | UE는 주지 않으면 속도 0. 렌더 장면의 기존 규칙을 인스턴스로 넓히면 빠뜨릴 일이 없다 |
| ERD233 | 렌더 자리 | 번호가 아니라 slot | 지우기 하나가 뒤 인스턴스 전부의 다시 올리기로 번지지 않고, 이전 변환이 인스턴스를 따라간다 |
| ERD234 | seed 0 | 읽을 때 Actor GUID와 컴포넌트 이름에서 계산하고 필드는 그대로 둔다 | UE는 저장할 때 난수를 써 넣는다. 저장 값이 편집 없이 바뀌면 diff와 재쿠킹이 생긴다 |
| ERD263 | 다시 만드는 동안의 변경 | 새 인스턴스를 보낼 때까지 앞 장면 인스턴스에 보내고, 새 추가에는 모든 자리를 다시 싣는다 | UE는 프록시를 바로 갈아 끼워 이 구간이 없다. Rocks는 옛 그림을 남기므로(RocksStrata 49.5절) 그 그림도 지금 값이어야 한다 |
| ERD235 | view 위치 | `World::ViewLocations()` — 마지막으로 그린 프레임의 view 위치를 `RenderSceneConnection::BuildFrame`이 채운다(2026-12-25 구현, 지형 6.8.4절). view가 없는 프레임은 마지막 값을 남긴다. 썸네일과 반사 capture는 이 길을 지나지 않는다 | UE `ViewLocationsRenderedLastFrame`. 거리로 만들고 버리는 시스템이 게임과 에디터에서 같은 값을 쓴다 |

**단계.** CM6a2(43.11절)는 렌더러와 무관해 먼저 한다(2026-12-25 구현 — `InstanceIdTable`, `InstancedStaticMeshIds.cpp`. 시험은 다음 묶음 빌드에서 돈다). CM6a4a는 `RenderData` 형식, 변경 모으기, `SetInstances`, random이다(2026-12-25 구현 — 장치 없이 시험, 다음 묶음 빌드에서 돈다). CM6a4b는 `WantsSystemState(Render)`와 `RenderSceneSubsystem` 연결이고, 렌더러 55장 RSI1–RSI3과 함께 화면에 나온다(2026-12-26 구현 — `RenderSceneInstancedTests.cpp`, 다음 묶음 빌드에서 돈다).

**시험.**
1. id: 더한 뒤 지우기 전 테이블 없음, RemoveAt·RemoveAtSwap 뒤 남은 id 모두 같은 변환을 가리킴, 지운 id `StaleHandle`, 다시 준 slot의 옛 id가 무효, 비우기·재구성 뒤 모두 무효, 무작위 더하기·지우기 1만 번을 단순 참조 모형과 대조, 겹친 id 지우기 거부, 할당 실패 때 무변경.
2. 통지: 종류마다 `instanceId`, 콜백 안 `FindInstance`.
3. 변경 모으기: 가운데 하나 지우기가 비움 하나와 뒤 random, 같은 자리 두 번 바꾸기가 한 번, 1024개 이상에서 변환의 절반을 넘으면 모든 자리(표시는 그대로), 받아들여지지 않은 packet 뒤 합쳐 다시 보냄, 컴포넌트 이동은 인스턴스 0개. 같은 프레임의 지우기 → 더하기는 `Reset` 변환 하나(비움 없음), 받아들여지지 않은 `Teleport` 뒤의 보통 이동에도 표시가 남음, 한 packet의 teleport와 보통 이동.
4. random: UE `FRandomStream` 값 대조(seed 1·42·−7의 앞 16개), 건너뛰기와 차례 계산이 같음, seed 0이 다시 열어도 같음, 가운데를 지우고 저장해 다시 연 값이 지운 직후와 같음.
5. `SetInstances`: 워커에서 만든 65536개, 어긋난 길이·비유한 거부와 무변경, `Reset` 한 번. 준 random: 미리 만든 배열에 그대로, 가운데 지우기와 끝을 옮기는 지우기가 random을 보내지 않음, 더한 인스턴스 뒤에 앞을 지워도 값이 남음, seed를 바꿔도 그대로, 비우거나 필드로 고치면 seed로, 범위 밖 거부.
6. 장면 연결: 추가와 같은 packet에 모든 자리, 그 뒤에는 바뀐 자리만, 거부된 추가·갱신을 다시 실음, 마지막 인스턴스를 지우면 제거, 다시 더하면 추가, 숨김과 다시 보임, 머티리얼을 기다리는 동안 앞 인스턴스에 갱신, LOD를 되돌려도 갱신이 이어짐, 컴포넌트 이동은 변환만.
