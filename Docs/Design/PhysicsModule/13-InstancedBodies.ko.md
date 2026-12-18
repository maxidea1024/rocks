# 물리 모듈 — 13. 인스턴스 body(PH14)

[목차](README.ko.md)

인스턴스 정적 메시(ISM)의 인스턴스마다 body다. [엔진 런타임 43장](../EngineRuntime/43-InstancedStaticMesh.ko.md) CM6a(컴포넌트 세션 — 사용자 결정 2026-12-18 "ISM은 컴포넌트 세션이 맡아")가 물리 쪽에 두 가지를 요구했다: 인스턴스 body API(만들기·지우기·옮기기·teleport·빈 자리), 그리고 hit·overlap `item` 계약(4.5·9.4절). 이 장이 그 답이다. 컴포넌트 쪽 연결(43.10절 — hook보다 먼저 도는 ISM private 처리, ERD164)은 컴포넌트 세션이 CM6a3에서 붙였다(13.3절이 규칙, 13.6절이 43장에 요청하는 것). 설계 리뷰(리뷰어 1명 — 19건) 반영을 포함한다(개정 121).

UE 경로 약어: `E/` = `Engine/Source/Runtime/Engine/`(UE 5.8.4), `Bodies.cpp` = `E/Private/InstancedMeshComponentBodies.cpp`, `ISM.cpp` = `E/Private/InstancedStaticMesh.cpp`, `PC.cpp` = `E/Private/Components/PrimitiveComponent.cpp`.

## 13.1 UE 5.8

- **body 하나 = 인스턴스 하나.** `FInstancedMeshComponentBodies`가 인스턴스마다 `FBodyInstance`를 둔다. 값은 컴포넌트 `BodyInstance`(물리 actor가 없는 값 틀)에서 복사하고(`CopyBodyInstancePropertiesFrom`), `InstanceBodyIndex` = 인스턴스 번호, `bSimulatePhysics = false`, `bAutoWeld = false`다(`Bodies.cpp:33–54`, `:101–108`).
- **빈 자리.** 메시에 `BodySetup`이 없으면 모든 칸이 null이다(`:63–67`). 월드 scale이 `IsNearlyZero`(세 성분 모두 |s| ≤ 1e-4 — `UE_KINDA_SMALL_NUMBER`)인 인스턴스도 null이다(`:95–98`). body 번호는 빈 자리를 포함한 인스턴스 번호다.
- **만들기.** Movable 컴포넌트는 `InitBody`를 인스턴스마다 부른다. 아니면 `FBodyInstance::InitStaticBodies`로 한 번에 넣는다(`:106–124`).
- **옮기기**(`UpdateTransform` — `:141–174`). 빈 자리 조건(메시 충돌 없음·scale 거의 0)이면 body를 지운다. body가 있으면 `SetBodyTransform(teleport)`와 `UpdateBodyScale`을 부른다. 없으면 새로 만든다.
- **번호 고치기.** `RemoveAt`은 지운 뒤 뒤 body들의 `InstanceBodyIndex`를 새 번호로 바꾼다(`:191–197`). `RemoveAtSwap`은 옮긴 끝 body의 번호만 바꾼다(`:215–218`). `Insert`도 뒤 body 번호를 고친다(`:238–244`). body는 다시 만들지 않는다.
- **컴포넌트 이동**(`ISM.cpp:4246–4300`). 기반 `OnUpdateTransform`은 `SkipPhysicsUpdate`로 부른다. 그다음 물리 상태가 있고 호출 쪽 `SkipPhysicsUpdate`가 아니면(`:4256–4259`) 인스턴스마다 `FTransform(local) * GetComponentTransform()`으로 `UpdateInstanceBodyTransform(teleport)`를 부른다.
- **물리 상태 조건**(`ISM.cpp:4733`): `!bDisableCollision`, 메시가 있음, `bAlwaysCreatePhysicsState || IsCollisionEnabled()`. `BodySetup`이 없어도 상태는 만든다(빈 칸 목록). 만들기는 기반 `UStaticMeshComponent`를 건너뛰고 `USceneComponent::OnCreatePhysicsState`를 부른다(`:2916–2936` — 컴포넌트 자기 물리 actor가 없다).
- **질의**(`Bodies.cpp:332–444`, `ISM.cpp:5449–5497`):
  - `LineTraceComponent`·`SweepComponent`는 body마다 하고, time이 가장 작은 hit를 고른다(같으면 먼저 본 body).
  - `OverlapComponent`는 하나라도 겹치면 참이다.
  - `ComponentOverlapComponentImpl`(`ISM.cpp:5479–5489`)은 놓는 쪽이 ISM이면 Warning "ComponentOverlapComponent : (%s) Does not support InstancedStaticMesh with Physics Asset" 뒤 거짓이다. 놓는 쪽만 ISM이고 받는 쪽이 다른 종류면 기반 경로가 놓는 쪽 값 틀 body로 잰다(`PC.cpp:3836–3846`).
  - `ComponentOverlapMulti`는 body마다 `OverlapMulti`를 부르고 결과를 이어 붙인다.
- **결과 번호.** hit `Item` = `InstanceBodyIndex`(`E/Private/Collision/CollisionConversions.cpp:164`), overlap `ItemIndex`는 `IsMultiBodyOverlap`일 때만 `InstanceBodyIndex`다(`:726–738`).
- **컴포넌트 단위 body.** `GetBodyInstance(bone, welded, index)`는 `index`가 유효하면 그 인스턴스 body, 아니면 `&Owner->BodyInstance`(값 틀)다(`ISM.cpp:2583–2586`, `Bodies.cpp:276–283`). 그래서:
  - 컴포넌트 단위 값 setter는 값 틀에 값을 담고, 그 뒤에 만드는 인스턴스 body가 그 값을 복사한다(`Bodies.cpp:29`, `:105`). 값 틀에는 물리 actor가 없어 지금 있는 인스턴스 body는 바뀌지 않는다.
  - `SetSimulatePhysics(true)`는 기반 동작대로 부모에서 뗀다(`GetBodyInstance() == this` — `BodyInstance.cpp:2676–2681`).
  - weld 루트 찾기는 값 틀이 `!IsValidBodyInstance()`라 ISM을 지나친다(`PrimitiveComponentPhysics.cpp:983–987`).
  - 충돌 값 변경(`UpdatePhysicsFilterData`)도 값 틀에만 간다. ISM은 재정의하지 않으므로 이미 있는 인스턴스 body의 필터는 바뀌지 않는다(`PrimitiveComponentPhysics.cpp:1434–1459`).

## 13.2 장면: 번호 body

9.4절의 "articulated body"(`bodyIndex ≥ 0`)를 **번호 body**로 넓힌다. 번호 body는 두 종류다: 뼈 body(9장 — physics asset body 번호)와 인스턴스 body(이 장 — 인스턴스 번호). UE도 `InstanceBodyIndex` 하나로 둘을 나타낸다. 장면 규칙은 둘이 같고, 새 종류 표시는 두지 않는다(PMD35):

- hit의 `item`·`myItem` = 그 body의 `bodyIndex`다. `boneName`·`myBoneName`은 `BodyCreateDesc::boneName`이다(인스턴스 body는 None).
- overlap은 `multiBodyOverlap`이면 (컴포넌트, item) 단위이고 `item` = `bodyIndex`다. 아니면 컴포넌트마다 합치고 `item`은 −1이다(9.4절 그대로). ISM은 `multiBodyOverlap`이 기본 참이다(43.1절 — 사용자가 끌 수 있다).
- 결과 반영은 번호 body를 컴포넌트에 쓰지 않는다(9.4절). 인스턴스 body는 시뮬레이션하지 않으므로(13.3절 2) 활성 body가 되지도 않는다.
- 깨움·잠듦 이벤트는 body마다 낸다(9.4절). 인스턴스 body는 Kinematic·Static이라 이벤트가 없다.
- 코드 주석의 "articulated body" 문구(`BodyCreateDesc.h`의 `bodyIndex`·`boneName`·`multiBodyOverlap`, `HitResult`·`OverlapResult`의 `item`)를 "번호 body(뼈 body·인스턴스 body)"로 고친다.
- **overlap 합치기 비용**(PH14a에 넣는다): 지금 `FlushOverlaps`는 번호 body 결과마다 앞 결과를 모두 훑어 같은 (컴포넌트, item)을 찾는다(`JoltPhysicsSceneQueries.cpp:1091–1102` — 결과 k개에 O(k²)). (칸, 부분) 중복은 그 앞에서 이미 지웠으므로(`:1055–1068`) `multiBodyOverlap` 부분의 item은 body마다 유일하다. 그래서 `part.multiBodyOverlap`이면 이 훑기를 건너뛴다. 결과는 같다(인스턴스 수천 개가 한 질의에 걸리는 경우의 제곱 비용만 없앤다).
  - 전제: 한 컴포넌트의 `multiBodyOverlap` body 번호는 서로 다르다. 이것은 쓰는 쪽 계약이고 장면은 번호 중복을 보지 않는다(13.2.1절). 번호가 겹치면(컴포넌트 버그, 인스턴스 번호를 하나씩 바꾸는 사이의 질의) 예전에는 결과 하나로 합쳤지만 지금은 같은 item 결과가 body마다 나온다. 43장 컴포넌트는 hook 안에서 번호를 다 바꾼 뒤에만 질의를 받는다.
  - `multiBodyOverlap`이 아닌 번호 body(skeletal 뼈 body)는 지금처럼 앞 결과를 모두 훑는다. 한 질의에 인스턴스 결과 수천 개와 skeletal 결과가 함께 걸리면 그 둘의 곱만큼 든다. 측정에서 문제가 되면 (컴포넌트, item) 해시로 바꾼다.

### 13.2.1 `SetBodyIndex`·`BodyIndex`(새 API)

```cpp
// 번호 body의 번호를 바꾼다(UE RemoveAt·RemoveAtSwap·Insert 뒤 InstanceBodyIndex 고치기 —
// InstancedMeshComponentBodies.cpp:191–197, 215–218, 238–244). body는 다시 만들지 않는다(접촉·
// 잠듦·constraint 유지).
//
// 사용 예(인스턴스 3을 지운 뒤 끝 인스턴스 9가 3으로 옮겨짐):
//   if (auto set = scene.SetBodyIndex(instanceBodies_[3], 3); !set) { ... }
//
// 오류: 없는 handle·옛 세대는 StaleHandle, 번호 body가 아니거나(bodyIndex NoBodyIndex) index < 0이면
// InvalidArgument. 실패하면 바뀌지 않는다.
virtual Result<void> SetBodyIndex(PhysicsBodyHandle body, int32 index) noexcept = 0;

// body의 번호다(번호 body가 아니면 NoBodyIndex). overlap 결과의 body로 인스턴스 번호를 찾을 때 쓴다
// (multiBodyOverlap이 꺼진 컴포넌트·overlapPerBody 질의는 item이 −1이다 — 천 환경 충돌 13.3절 7).
//
// 오류: 없는 handle·옛 세대는 StaleHandle.
virtual Result<int32> BodyIndex(PhysicsBodyHandle body) const noexcept = 0;
```

- 루트 부분의 `bodyIndex`만 바꾸고 읽는다. weld 부분은 늘 `NoBodyIndex`라서(9.4절 구현) 바꿀 것이 없다(뼈 body는 weld 루트가 될 수 있다 — 9.5절 PH9d3c).
- 번호 body와 컴포넌트 body 사이 바꾸기는 하지 않는다. 결과 반영 규칙이 바뀌므로 다시 만들어야 한다.
- 접촉 hit의 `item`·`myItem`은 그 hit를 기록한 고정 스텝 당시 번호다(스텝마다 `CollectContactHits` → `FillContactHit` — `JoltPhysicsScene.cpp:2472`). 한 프레임의 고정 스텝 사이(Fixed hook)에서 인스턴스를 바꾸면 앞 스텝 hit는 PhysicsResults에서 옛 번호로 나간다. 이것을 허용한다(UE도 hit를 만들 때 값을 읽는다).
- 번호가 겹치는지는 장면이 보지 않는다(번호는 컴포넌트 몫 — 뼈 body도 같다).
- overlap 장부(`PrimitiveComponent`)는 컴포넌트 단위라 영향이 없다(9.8절).

### 13.2.2 `CreateBodies`(새 API)

```cpp
// body 여럿을 한 번에 만든다(UE FBodyInstance::InitStaticBodies — 많은 인스턴스를 broadphase에 묶어
// 넣는다). 만든 직후의 handle 차례·세대·body 값·질의 결과 집합은 descs 차례로 CreateBody를 부른 것과
// 같다.
//
// 사용 예:
//   if (auto created = scene.CreateBodies(descs.View(), handles.View()); !created) { ... }
//
// 오류: out 크기가 descs와 다르면 InvalidArgument. desc 하나의 CreateBody 오류(값 InvalidArgument·
// 용량 CapacityExceeded·할당 실패)면 그 오류다. 모든 desc의 값 검사가 용량 검사보다 먼저다(그래서
// 차례 CreateBody가 먼저 용량에 걸릴 묶음도 잘못된 desc가 있으면 InvalidArgument다). 실패하면 장면은
// 호출 전과 같고(칸·빈 칸 목록·세대·응답 묶음 빈 칸 순서 포함) out은 그대로다. descs가 비면 성공·
// 무동작.
virtual Result<void> CreateBodies(Span<const BodyCreateDesc> descs,
                                  Span<PhysicsBodyHandle> out) noexcept = 0;
```

구현은 두 단계다:

1. **준비**(칸을 건드리지 않음): desc마다 `CreateBody`와 같은 검사를 하고 형상·부분(`MakeBodyShape`·`MakeTriangleMaterials` 등 — `JoltPhysicsScene.cpp:375–401`)을 만든다. 형상 값 오류는 여기서 나온다. 장면 용량(빈 칸 + 칸 상한)과 Jolt 용량(`GetNumBodies() + n ≤ GetMaxBodies()`)도 여기서 본다. 실패하면 만든 형상·부분을 버린다. 메모리 최대치는 desc 수만큼의 형상 참조·부분 목록이다(공유 형상은 참조만 늘어난다 — 7.1.30절 PH6e1).
2. **넣기**: 칸을 `CreateBody` 차례대로 받고(빈 칸 재사용 순서 포함) Jolt body를 만든 뒤(넣지 않음), `BodyInterface::AddBodiesPrepare`·`AddBodiesFinalize`로 넣는다. `AddBodiesPrepare`는 받은 배열 순서를 섞으므로 handle 대응은 별도 사본 배열로 지킨다. `AddBodiesFinalize`는 묶음 하나에 깨움 방식 하나라(`BodyInterface.h:121–128`) 깨울 body 묶음(Dynamic이고 `startAwake`)과 깨우지 않을 묶음으로 나눠 두 번 넣는다. 활성 전이 기록 끄기(`activations_.SetRecordTransitions(false)`)는 `CreateBody`와 같이 감싼다(`:487–493`). 이 단계에서 할당이 실패하면(response set 용량 등) 새로 붙인 칸을 잘라 내고 빈 칸 목록 순서를 되돌린다 — 호출 전 상태와 같아서 다음 `CreateBody`의 handle도 호출 전과 같다.
   - 깨우기: 깨울 묶음도 `DontActivate`로 넣은 뒤 desc 차례 사본으로 `ActivateBodies`를 따로 부른다. `AddBodiesFinalize(Activate)`는 `AddBodiesPrepare`가 broadphase 층 기준으로 섞은 차례로 깨우므로 Jolt 활성 목록 순서가 차례 `CreateBody`와 달라진다.
   - 되돌리기 순서: 준비 단계에서 잡은 응답 묶음·형상은 받은 차례의 거꾸로 놓는다. 응답 묶음 표와 Jolt body ID는 빈 칸을 LIFO로 다시 쓰므로 앞에서부터 놓으면 빈 칸 순서가 뒤집힌다. 그러면 다음 body의 object layer bit와 BodyID가 실패 없는 장면과 달라진다. 넣기 단계에서 Jolt가 body를 거부하는 경로(앞 용량 검사 때문에 오지 않는다)도 만든 body를 거꾸로 지운다.
   - 준비 목록과 넣기 임시 목록(칸 번호·ID·층·깨움 사본)은 장면이 쥐고 용량을 재사용한다. 단건 `CreateBody`(뼈 body·일반 컴포넌트)가 호출마다 할당하지 않는다.

- 같은 원인의 desc별 Warning(`WarnCookedTrianglesWithoutSlots`, deformable 첫 빌드 Warning 등)은 공유 형상 때문에 desc 수만큼 반복되므로 `CreateBodies`에서는 묶음당 한 번만 남긴다. 원인은 문구별이다.
  - Dynamic 원기둥, Dynamic 삼각형 메시, 재질 값, 삼각형 재질 값, 응답 묶음은 각각 묶음당 한 번이다.
  - ComplexAsSimple의 두 문구("단순 형상이 대신 시뮬레이션"과 "시뮬레이션 충돌 없음")는 원인이 달라 따로 센다.
  - deformable 첫 빌드 Warning(거부 사유, 재질 나눔, 퇴화 삼각형 제거 — `TriangleMeshReport`)은 원인이 소스 메시다. 그래서 바로 앞 deformable desc와 같은 소스일 때만 조용히 만든다. 다른 소스이거나 deformable이 아닌 desc는 차례 `CreateBody`처럼 알린다. 거부 사유가 조용히 사라져 묶음이 로그 없이 실패하는 일은 없다(같은 소스의 거부는 그 소스의 첫 desc에서 이미 알리고 실패한다).
- "같다"의 범위: 만든 직후의 handle·body 값·정렬된 질의 결과 집합이다. broadphase 트리는 하나씩 넣을 때와 다르게 만들어지므로(`BodyInterface.h:96–97`) 그 뒤 step 결과의 bit 일치는 약속하지 않는다(PMD37).
- UE는 Movable이 아닌 컴포넌트만 묶는다. Rocks는 운동 종류와 상관없이 쓴다.

## 13.3 컴포넌트 연결(CM6a3 — 컴포넌트 세션)

`InstancedStaticMeshComponent`가 지킬 물리 규칙이다. 구현은 컴포넌트 세션이 한다.

1. **물리 상태를 원하는 조건**: `WantsSystemState(Physics)`를 통째로 재정의한다(기반은 형상이 비면 거짓이라 쓰지 않는다 — `PrimitiveComponent.cpp:600–603`). 조건: World와 장면이 있음, `IsWaitingForBodyMaterial()` 거짓(7.1.31절 — 재질이 오면 기반 `CreateDeferredBody` → `RecreateSystemStateNow`가 이 경로로 다시 만든다), `disableCollision` 거짓, 메시 로드 정보가 있음, 실효 충돌 켬이 `WantsBodyForCollision`(UE `ISM.cpp:4733`). 형상이 비어도, 인스턴스가 0개여도 상태를 만든다(빈 칸 목록 — UE와 같다).
2. **만들기.** `CreateSystemState(Physics)`를 재정의하고 기반 `PrimitiveComponent`의 자기 body 만들기와 자동 weld는 부르지 않는다(UE는 `USceneComponent::OnCreatePhysicsState`).
   - 형상은 `StaticMeshComponent::BuildBodyGeometry` 결과 하나를 모든 인스턴스가 쓴다(단순 충돌과 complex — UE `BodySetup`과 같다). hull·삼각형 메시는 로드 사본의 공유 형상이라(7.1.30절 PH6e1) 인스턴스마다 scale 감싸기만 다르다. 형상이 비면 모든 칸이 빈 자리다(UE `BodySetup` 없음).
   - 인스턴스 i의 월드 transform = `Transform3d::MultiplyDiscardShear(local_i, componentToWorld)`(43.3절). scale 세 성분이 모두 |s| ≤ 1e-4면 빈 자리다(UE `IsNearlyZero`).
   - desc 값은 컴포넌트 body와 같다(`collision`·`settings`·`material`·`triangleMaterials`·`multiBodyOverlap`). 다른 값: `bodyIndex` = i, `boneName` = None, `motion` = 컴포넌트가 Movable이면 Kinematic, 아니면 Static. `simulatePhysics`는 보지 않는다(UE `bSimulatePhysics = false`).
   - 빈 자리가 아닌 인스턴스를 모아 `CreateBodies`를 한 번 부른다. 실패하면 상태 만들기 실패다(만든 body 없음).
   - body 목록 `instanceBodies_`(native `Array<PhysicsBodyHandle>`, 빈 자리는 null handle)의 길이는 인스턴스 수다.
3. **인스턴스 변경**(43.5절 알림 묶음 — 물리 상태가 있을 때만). body 맞추기는 ISM private 처리이고 내부 virtual hook `OnInstancesChanged`보다 먼저 돈다(43.10절 ERD164 — 파생 클래스가 hook을 재정의하며 기반을 부르지 않아도 body 번호가 어긋나지 않는다). 칸 배열 용량은 늘리는 변경 API가 데이터를 바꾸기 전에 같은 private 처리로 확보한다(`ReserveInstanceStates` hook보다 먼저 — 그래서 맞추기 안에서는 칸 배열이 실패하지 않는다).
   - `Added(i)`: i 자리에 칸을 넣는다. 빈 자리 조건이 아니면 `CreateBody`로 만든다. 뒤 칸 body는 `SetBodyIndex`(새 번호)로 고친다(UE `Insert` — ISM API는 끝에만 더하므로 고칠 칸은 보통 없다).
   - `Removed(i)` 묶음: i 칸 body를 `DestroyBody`하고, 인스턴스 배열과 같은 방식으로 칸을 지운다(`supportRemoveAtSwap`이면 RemoveAtSwap, 아니면 RemoveAt). 그다음 묶음의 `Relocated(index ← oldIndex)`마다 새 자리의 body를 `SetBodyIndex(index)`로 고친다.
   - `Cleared`: 모든 body를 지우고 목록을 비운다.
   - `TransformChanged(i, teleport)`: UE `UpdateTransform` 규칙이다. 빈 자리 조건이면 body를 지운다. body가 있으면 `SetBodyTransform(world, teleport)`다(scale이 바뀌면 장면이 형상을 다시 만든다 — 7.1.5절, UE `UpdateBodyScale`). 없으면 만든다. Kinematic은 teleport 없음이면 목표 이동(3.3절 — 스텝 나눔 PMD34), Static은 즉시 옮긴다.
   - `AllTransformsChanged(teleport)`: 모든 인스턴스에 `TransformChanged` 규칙을 쓰고 기준 자세(6)를 지금 자세로 적는다(UE `UpdateComponentTransform`). 다만 `IsApplyingPhysicsResult()`(결과 반영·`skipPhysicsMove` 이동 — UE `SkipPhysicsUpdate`)이면 body를 옮기지 않고 기준 자세도 그대로 둔다(11.3.3절과 같다). 기반 `OnTransformUpdated`의 자기 body 이동은 없다(자기 body가 없다).
   - `Destroyed`: 물리 상태는 이미 없다(43.5절).
   - 이 맞추기 안의 `CreateBody` 실패(장면 용량 초과·할당 실패)는 Warning `Instanced static mesh component #{Slot} instance {Index} body was not created: {Error}` 뒤 그 칸을 빈 자리로 둔다. 인스턴스 데이터는 이미 바뀌었으므로 되돌리지 않는다.
   - 이 맞추기 안의 `SetBodyIndex` 실패(StaleHandle — 칸 장부 어긋남)는 Error 로그다(`DiagComponentQueryTargetMissing`과 같은 꼴 — 11.4절). 그 칸은 그대로 둔다.
4. **전체 재구성**(43.2절 맞추기 — private 처리가 `OnInstancesRebuilt` hook과 구독자 `Reset` 통지보다 먼저 한다, ERD164): 모든 body를 지우고 2로 다시 만든다. `CreateBodies`가 실패하면 Warning(3의 문구, instance −1) 뒤 모든 칸을 빈 자리로 둔다(맞추기는 실패를 돌려줄 수 없다). `Reset` 통지는 받아도 무동작이다.
5. **지우기**(`DestroySystemState(Physics)`): 모든 인스턴스 body를 `DestroyBody`하고 목록을 비운다.
6. **컴포넌트 단위 API.**
   - `RootPhysicsBody()`는 null이고, `RootBodySettings()`는 기반 그대로 `&bodySettings_`다. 그래서 컴포넌트 단위 값 setter는 값을 담고(UE 값 틀), 다음에 만드는 인스턴스 body가 그 값을 쓴다. 물리 동작(힘·속도·깨움 등)은 body가 없어 아무것도 하지 않고, 경고 경로도 기반 규칙 그대로다(UE와 같다).
   - `SetSimulatePhysics`는 기반 동작이다(값과 부모에서 떼기 — UE와 같다). 인스턴스 body는 시뮬레이션하지 않는다. `IsSimulatingPhysics`는 거짓이다.
   - 인스턴스 body 찾기 `PhysicsBodyHandle GetInstanceBodyHandle(int32 instance) const`를 더한다(UE `GetBodyInstance(…, Index)`). 범위 밖·빈 자리는 null handle이다.
   - `QueryBodies`는 참이고 `out` = `instanceBodies_`다(null 칸은 질의가 건너뛴다). 그래서 컴포넌트 sweep·overlap·채널 overlap(9.9.2절)과 컴포넌트 대상 질의(11.2절)가 인스턴스마다 된다. 합치기 규칙은 skeletal 갈래와 같다(time 최소, 같으면 먼저 본 body — UE `Bodies.cpp`와 같다).
   - `BodyReferencePose`는 인스턴스 body와 마지막으로 맞춘 때(만들기·재구성·`AllTransformsChanged` 처리)의 컴포넌트 월드 자세를 돌려준다(11.3.3절 — 묶은 이동 범위 안에서도 질의가 body 실제 자리로 된다).
   - `ComponentOverlapComponent`는 기반 그대로다: 놓는 쪽이 ISM(`QueryBodies` 참)이면 기반 일반 Warning(`DiagComponentOverlapUnsupported` — `PrimitiveComponentQueries.cpp:181–197`) 뒤 거짓, 받는 쪽이 ISM이면 인스턴스 body마다 잰다(11.4절). UE와 다른 점은 13.4절.
   - weld: ISM은 자동 weld하지 않고(2), 부착 weld도 막는다 — `AllowsWeldToParent()`를 거짓으로 재정의한다(아니면 `WeldToImplementation`이 컴포넌트 위치의 메시 하나를 부모 body 부분으로 합친다 — `PrimitiveComponentWeld.cpp:117–137`). 다른 컴포넌트는 ISM에 weld하지 못한다(루트 body가 없어 7.1.23절 루트 찾기가 지나친다 — UE `!IsValidBodyInstance()`와 같은 결과). 시뮬레이션하는 부모의 자동 weld(`ApplyWeldOnChildren`)는 `WeldToImplementation`을 지나지 않으므로, 기반 `CollectWeldTargets`가 weld되지 않았고 `AllowsWeldToParent()`가 거짓인 자식을 그 자손과 함께 뺀다(43.10절 ERD167 — per-poly skeletal에도 같다, 9.9.1절).
7. **충돌·재질 값이 바뀜.** `PushBodyCollision`을 재정의해 모든 인스턴스 body에 `SetBodyCollision`을 부른다(UE는 값 틀에만 넣는다 — 13.4절). 재질이 바뀌면 `OnBodyMaterialRefreshed`·`OnBodyContactMaterialRefreshed`에서 모든 인스턴스 body에 `SetBodyMaterial`을 부른다(skeletal 뼈 body와 같은 꼴 — 9.5절 PH9d3b). 삼각형 재질 표는 재질 hook이 아니라 `PushTriangleMaterials` 재정의로 보낸다(43.10절 ERD166 — 기반이 protected virtual이다). 기반 `RefreshBodyContactMaterial`은 슬롯 0 실효 재질이 같으면 접촉 hook을 부르지 않고 삼각형 표만 다시 보내므로, 재질 hook에서만 보내면 슬롯 0이 아닌 슬롯 변경을 놓친다. 재정의는 표를 다시 만들어 지금 표와 다를 때만 모든 인스턴스 body에 `SetBodyTriangleMaterials`를 부른다.
8. **천 환경 충돌**(ClothSimulation 13.4.9절 "ISM 대체 갈래"): 천 쪽은 겹침 결과의 `body`(인스턴스 body)로 `BodyIndex`(인스턴스 번호)와 자세를 읽고, 메시 천 형상(`StaticMeshLoadInfo::clothEnvironment`)을 쓴다. `item`에 기대지 않는다(`multiBodyOverlap`이 꺼진 ISM·`overlapPerBody` 질의는 −1). 천 쪽 구현은 CM6a3 뒤에 물리 세션이 CX7c2b2 ISM 갈래로 한다.

## 13.4 UE와 다른 점

| 항목 | UE | Rocks | 이유 |
|---|---|---|---|
| 묶어 만들기 | 비 Movable만 `InitStaticBodies` | 운동 종류와 상관없이 `CreateBodies` | 만든 직후 결과가 같고 broadphase 넣기가 싸다 |
| hook 안 body 만들기 실패 | `InitBody` 실패가 조용하다 | Warning 뒤 빈 자리 | 조용한 실패 금지 |
| 충돌 값 변경 | 값 틀에만(이미 있는 인스턴스 body 필터는 그대로 — 다시 만들 때 반영) | 모든 인스턴스 body에 바로 | 응답이 바뀐 뒤 옛 필터로 막는 어긋남을 없앤다 |
| `ComponentOverlapComponent` 놓는 쪽 ISM | 받는 쪽도 ISM이면 ISM 문구 Warning·거짓, 아니면 놓는 쪽 값 틀로 잰다 | 받는 쪽과 상관없이 일반 multi-body Warning·거짓(11.4절) | 값 틀은 Rocks에 장면 body가 없다 — 인스턴스를 무시한 결과를 내지 않는다 |
| overlap begin·end 단위 | `bMultiBodyOverlap`이면 (컴포넌트, item)마다 | 컴포넌트 단위 장부(9.8절 — 9.9절 미룬 항목에 ISM도 든다) | 뼈 body와 같은 미룸 |
| 같은 원인 Warning | (없음) | `CreateBodies` 묶음당 한 번 | 공유 형상이 인스턴스 수만큼 같은 경고를 내지 않게 |

## 13.5 단계·시험

| 단계 | 내용 | 선행 |
|---|---|---|
| PH14a | 13.2절: 번호 body 문구(주석), `SetBodyIndex`·`BodyIndex`, `CreateBodies`(두 단계·Jolt 묶어 넣기), overlap 합치기 훑기 건너뜀, 시험 | 없음 |
| (컴포넌트 세션) CM6a3 | 13.3절 | PH14a, CM6a1, 13.6절 |
| (물리) CX7c2b2 ISM 갈래 | 13.3절 8 | CM6a3 |

시험 `Physics/Tests/PhysicsIndexedBodyTests.cpp`(`PhysicsIndexedBody_` 접두):

1. `SetBodyIndex`·`BodyIndex`: 바꾼 뒤 line·shape trace hit `item`, 접촉 hit `item`·`myItem`, multiBodyOverlap overlap `item`, `BodyIndex`가 새 번호다. 없는 handle·옛 세대는 StaleHandle, 컴포넌트 body·음수 번호는 InvalidArgument이고 번호가 그대로다. body는 다시 만들지 않는다(handle·속도·잠듦 유지). 컴포넌트 body의 `BodyIndex`는 `NoBodyIndex`다.
2. `CreateBodies`: 같은 desc 목록을 두 장면에 하나는 `CreateBodies`, 하나는 차례 `CreateBody`로 넣으면 만든 직후 handle·kinematics·정렬한 질의 결과가 같다(빈 칸이 있는 장면 포함, Static·Kinematic·Dynamic과 `startAwake` 섞음 — 깨운 body 집합도 같다). step 뒤 결과는 비교하지 않는다. 크기가 다르면 InvalidArgument, 빈 입력은 성공. 중간 desc가 잘못되면 InvalidArgument, 장면 용량을 넘는 묶음은 CapacityExceeded이고, 둘 다 body 수와 다음 `CreateBody`의 handle이 호출 전과 같다. 같은 원인 Warning은 한 번이다.
3. overlap 합치기: multiBodyOverlap 번호 body 여럿이 한 질의에 걸리면 body마다 결과 하나이고 순서가 기존과 같다. multiBodyOverlap이 아닌 번호 body는 지금처럼 컴포넌트 하나로 합친다.
4. 번호 body의 결과 반영 건너뜀·item 규칙은 기존 9장 시험(`PhysicsArticulatedSceneTests.cpp`)이 그대로 덮는다.

CM6a3 시험(컴포넌트 세션 — 43.9절에 더함): 인스턴스마다 body·빈 자리(scale 0·형상 없음 — 상태는 있음), RemoveAt·RemoveAtSwap 뒤 hit·overlap `item`·`BodyIndex`가 새 인스턴스 번호, 변환 바꾸기·컴포넌트 이동(teleport)·결과 반영·`skipPhysicsMove` 이동은 body를 옮기지 않음, scale 0으로 바꾸기·다시 키우기, `disableCollision`, 재질 대기 중 상태 없음, 컴포넌트 sweep·대상 질의가 인스턴스마다, 놓는 쪽 ISM `ComponentOverlapComponent` 거짓, 부착 weld 거부, 충돌 값·재질 변경이 모든 인스턴스 body에, 값 setter 뒤 새 인스턴스 body가 그 값.

## 13.6 43장에 요청하는 것(컴포넌트 세션)

1. **파생 상태 선확보.** 43.3·43.5절의 선확보는 인스턴스·custom data·통지 버퍼뿐이라 물리 칸 배열을 미리 잡을 통로가 없었다. 43장이 내부 hook `virtual Result<void> ReserveInstanceStates(int32 newCount) noexcept`(protected, 기본 성공)를 더했고(CM6a1), 인스턴스 수를 늘리는 변경 API(`AddInstance`·`AddInstances`·`ReserveInstances`)가 데이터를 바꾸기 전에 부른다(실패면 그 오류·무변경). 물리 칸 확보는 이 hook이 아니라 그보다 먼저 도는 ISM private 처리다(43.10절 ERD164 — 13.3절 3). hook은 렌더·파생 상태용으로 남는다.
2. **정정.** 43장의 `Bodies.cpp` 경로는 `E/Private/InstancedMeshComponentBodies.cpp`다(`InstancedStaticMesh/` 폴더가 아니다). CM6a3 행의 줄 번호는 시뮬레이션·weld 끔 `:101–108`, 빈 자리 `:63–67`·`:95–98`이다(지금 `:262–265`는 `Recreate`, `:224–228`은 `Insert`). "단순 충돌 body"는 메시 body 형상 전체(단순 충돌과 complex — UE `BodySetup`)다. 물리 상태 조건 행에 `BodySetup`이 없어도 상태를 만든다는 것을 더한다.
3. **재구성 순서.** 물리는 `Reset` 통지가 아니라 맞추기의 private 처리로 재구성한다(13.3절 4). 그 처리가 `OnInstancesRebuilt` hook과 구독자 `Reset` 통지보다 먼저 오는 것을 43.10절이 적었다(ERD164).
