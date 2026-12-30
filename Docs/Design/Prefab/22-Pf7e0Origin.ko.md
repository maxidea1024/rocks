# Prefab 22. PF7e0 생성 출처 바꾸기

[README](README.ko.md)의 16.31절이다. 개정 123에서 PF7e0 구현 전 확인을 적었고, 개정 124에서 교차검증을 반영하고 구현했다(16.31.5절). 16.8절이 PF7e(Unpack)의 선행으로 둔 Core 보강이다.

### 16.31 PF7e0 — ObjectRegistry 생성 출처 바꾸기

Unpack(P7-D9)은 인스턴스 Actor와 그 Component를 평범한 Level 본문 객체로 바꾼다. 그 객체들의 생성 출처는 지금 `PrefabNode`(원형 노드)·`InstanceAdded`(인스턴스 추가 노드)이고, 생성 때 정해져 바뀌지 않는다(`ObjectOrigin.h`). Unpack 뒤에는 `Default`여야 한다. 그래야 다시 놓은 인스턴스의 수집·저장·레벨 소속 판정이 평범한 객체로 본다. PF7e0은 Registry에 출처를 바꾸는 API를 더한다.

UE 근거(5.8.4, commit `f45729c0b6f097038e72b52d366a62baeca3275b`):

- `UActorComponent::CreationMethod`는 공개 `UPROPERTY`다(Engine/Classes/Components/ActorComponent.h:430-431).
- `AActor::AddInstanceComponent`(Engine/Private/Actor.cpp:3985-3989)는 이미 만든 Component의 출처를 `EComponentCreationMethod::Instance`로 바꾸고 `InstanceComponents`에 넣는다. `WITH_EDITOR` 밖이라 실행 중에도 불린다. 출처는 생성 뒤에도 바뀌는 칸이다.
- `ULevelInstanceSubsystem::BreakLevelInstance`(LevelInstance/LevelInstanceSubsystem.cpp:1640)는 Actor를 옮기는 방식이다(16.8절).
- 차이: UE `CreationMethod`는 `UPROPERTY`라 직렬화된다. Rocks 출처는 슬롯 cold 칸이라 graph에 저장되지 않는다. 읽어 들인 뒤의 출처는 생성 경로(prefab spawn·추가 노드 spawn·Level 본문 읽기)가 다시 정한다.

#### 16.31.1 결정

- **E1 — API**: `ObjectRegistry::SetOrigin(access, handle, ObjectOrigin origin)`이다. 객체 하나의 출처만 바꾼다(부분 트리가 아니다). Unpack은 Actor와 Component를 하나씩 부른다(PF7e 몫).
- **E2 — 바꿀 수 있는 출처**: 지금 출처와 새 출처가 모두 `Default`·`PrefabNode`·`InstanceAdded` 가운데 하나여야 한다. 세 출처 사이는 어느 방향이든 된다. Unpack은 prefab 출처 → `Default`이고, 그 undo는 거꾸로다.
  - `ClassSubobject`는 클래스 구조가 정한다(선언 subobject 여부). 그쪽으로도 그쪽에서도 바꾸지 않는다.
  - `Runtime`은 저장 제외 표지다(graph Exclude). 게임 실행 중 만든 객체를 저장 대상으로 바꾸는 길을 열지 않는다.
  - 어긋나면 InvalidArgument이고 Error 로그를 남긴다(같은 고정 출처로 바꾸기도 어긋남이다).
  - 바꿀 수 있는 출처끼리 같은 출처로 바꾸기는 성공이고 아무것도 바꾸지 않는다.
  - 읽는 곳 가운데 세 출처를 가르는 곳은 prefab 수집뿐이다(16.31.4절). graph 저장은 세 출처를 같은 일반 객체 노드로 쓴다.
- **E3 — 대상 상태**: 생존(Alive, GC cutoff 아님) 객체만 받는다. `MarkExternalWrite`와 같은 `CheckLive`다.
  - 무효 handle·다른 Registry handle·회수된 handle(generation 불일치)·공개 전(Reserved)은 StaleHandle이다.
  - 파괴 요청(`RequestDestroy`)·Discard·GC cutoff white·Retired·붙잡힌 슬롯(회수 뒤 되살리기 전)은 Destroyed다.
  - `GetOrigin`은 파괴 요청·Discard 객체도 읽지만 `SetOrigin`은 받지 않는다(비대칭). 파괴된 객체의 출처는 붙잡힌 슬롯이 파괴 때의 값으로 되살리므로(E5) 바꿀 까닭이 없다.
- **E4 — 변경 표지·알림**: 출처는 필드 값이 아니다. 그래서 변경 표지(`MutationStamp`)를 올리지 않고 변경 알림도 내지 않는다.
  - 출처를 읽는 곳(`GetOrigin`·graph 저장·`IsUnsaveableObject`·prefab 수집·구조 편집)은 모두 부르는 그때의 값을 읽고 저장해 두지 않는다. GC는 출처를 보지 않는다.
  - 세 출처 사이의 바꾸기는 graph 저장 byte를 바꾸지 않으므로 저장 dirty 판정과 무관하다.
  - 되살리기는 변경 표지를 올리지만 `SetOrigin`은 올리지 않는다. 되살리기는 같은 handle 값의 새 객체이고, `SetOrigin`은 같은 객체이기 때문이다.
  - 레벨 dirty 표시·편집 undo 기록·관찰자 알림(아웃라이너 prefab 표시, Strata)은 `SetOrigin`을 부르는 편집(PF7e Unpack)이 한다.
- **E5 — 붙잡힌 슬롯**: 되살리기(`ObjectSlotHold`)는 슬롯의 옛 출처를 되살린다(14.2절). 출처 칸은 슬롯 cold 칸 하나라 파괴 때의 값, 곧 바꾼 값이 그 "옛 출처"가 된다. 따로 할 일이 없다. `ClassSubobject`의 예외(호출 출처를 씀)는 그대로다.
- **E6 — 순서와 오류**: 접근(WrongThread·WrongContext) → 종료·재진입(ShuttingDown·Busy) → handle(E3) → 출처 쌍(E2) → 쓰기다. 실패하면 아무것도 바뀌지 않는다. 쓰기는 `gate_` 잠금 안에서 한다(`GetOrigin`과 같은 잠금). Error 로그는 잠금 밖에서 남긴다.
- **E7 — 패키지 정책 Registry**: 에셋 패키지 Registry에서도 같은 규칙이다. 출처는 저장 형식에 넣지 않으므로 패키지 byte가 바뀌지 않는다. 지금 패키지 쪽에서 부르는 곳은 없다.
- **E8 — 문서 고침**: "생성 때 정해져 바뀌지 않는다"를 "생성 때 정하고 `SetOrigin`만 바꾼다"로 고친다. 고칠 곳은 넷이다.
  - `ObjectOrigin.h`
  - `ObjectRegistry::GetOrigin` 주석
  - 슬롯 cold `origin` 칸 주석(`ObjectRegistryInternal.h`)
  - 되살리기 출처 주석(`ObjectRegistryCreate.cpp`)

#### 16.31.2 API

```cpp
// handle의 생성 출처를 origin으로 바꾼다(16.31절 — prefab Unpack이 인스턴스 객체를 평범한 객체로
// 바꿀 때와 그 undo). 지금 출처와 origin이 모두 Default·PrefabNode·InstanceAdded여야 한다.
// 같은 출처면 아무것도 하지 않는다. 변경 표지·알림은 없다. 붙잡힌 슬롯은 바꾼 출처로 되살아난다.
// 순서와 오류: 접근(WrongThread·WrongContext) → 종료·재진입(ShuttingDown·Busy) → handle(생존만
// — 무효·다른 Registry·회수·공개 전 StaleHandle, 파괴 요청·cutoff white·Retired Destroyed) →
// 출처 쌍(InvalidArgument, Error 로그). 실패하면 아무것도 바뀌지 않는다.
Result<void> SetOrigin(const ObjectAccessContext&, ObjectHandle, ObjectOrigin origin) noexcept;
```

#### 16.31.3 시험(`ObjectOriginChangeTests.cpp`, ObjectRuntime)

- `ObjectOrigin_SetBetweenPrefabOrigins`: PrefabNode로 만든 객체를 세 출처 사이에서 여러 방향으로 바꾸면 `GetOrigin`이 매번 그 값이다. 같은 출처로 바꾸기는 성공이다.
- `ObjectOrigin_SetRejectsFixedOrigins`: ClassSubobject(선언 subobject)·Runtime 객체를 바꾸려 하거나(같은 고정 출처 포함) Default 객체를 ClassSubobject·Runtime으로 바꾸려 하면 InvalidArgument이고 출처가 그대로다.
- `ObjectOrigin_SetRejectsDeadHandles`: 다음 대상은 실패이고 출처가 그대로다.
  - Discard·파괴 요청 객체는 Destroyed다.
  - 무효 handle·다른 Registry handle·공개 전 객체·회수된 handle은 StaleHandle이다.
  - 종료한 Registry는 ShuttingDown이다.
- `ObjectOrigin_SetKeepsMutationStamp`: 바꾸기·같은 출처 바꾸기·실패한 바꾸기 전후 `MutationStamp`가 같다.
- `ObjectOrigin_SlotHoldRestoresChangedOrigin`: PrefabNode 객체를 Default로 바꾼 뒤 파괴·회수하면, 붙잡힌 handle은 Destroyed이고 InstanceAdded 트랜잭션에서 되살려도 Default다.
- `ObjectOrigin_SetInPackageRegistry`: 패키지 정책 Registry에서도 같은 규칙이다.
- `ObjectOrigin_SetRejectsWrongAccess`: 다른 문맥은 WrongContext, 다른 스레드는 WrongThread이고 출처가 그대로다.

시험하지 않는 길과 그 까닭:

- Busy·GC cutoff는 `OpenState`·`CheckLive` 공용 판정을 그대로 쓰고, 그 판정은 각자의 시험이 고정한다.
- ClassSubobject 되살리기 예외는 `DeclaredSubobjectTests.cpp`가 고정한다.
- graph 저장 byte가 세 출처에서 같음과 수집기 연동은 PF7e 시험에 둔다(ObjectSerialization·PrefabEditor 모듈).

#### 16.31.4 PF7e에 넘기는 계약

- **Unpack은 인스턴스 전체를 한 번에 바꾼다**. 수집은 지금 인스턴스 표에 없는 `PrefabNode` 객체를 "prefab node of another instance"로 거부한다(`PrefabOverrideCollect.cpp` `RejectForeignPrefabNode`).
  - 그래서 Unpack은 그 인스턴스의 모든 `PrefabNode`·`InstanceAdded` 객체(중첩 인스턴스 안쪽 포함)를 한 편집 안에서 `Default`로 바꾼다. undo도 전체를 되돌린다.
  - 일부만 바꾸거나 중첩 안쪽만 남기면 바깥 인스턴스 수집이 실패한다.
- **파괴 요청 자식은 건너뛴다**. Unpack 대상은 생존 부분 트리에서 모은다. Discard된 객체는 자식 고리에 없어 처음부터 빠진다. `RequestDestroy`만 받은 객체는 `SetOrigin`이 Destroyed이므로 대상에서 뺀다. 그 출처는 붙잡힌 슬롯이 파괴 때의 값으로 되살린다.
- **dirty·undo·알림은 Unpack 편집이 한다**(E4).

#### 16.31.5 구현

- `Private/ObjectRegistryOrigin.cpp`(새 파일)에 `SetOrigin`을 두었다. 로그 범주는 `Object.Origin`이다.
- 교차검증 반영:
  - 필수: E3·API 오류 코드 정정(파괴 요청·Discard는 Destroyed).
  - 권장:
    - 16.31.4절 계약(전체 바꾸기·파괴 요청 건너뜀).
    - E4 호출자 책임과 되살리기 표지 근거.
    - E3 비대칭 주의.
    - 시험 보강(공개 전·종료·WrongContext·같은 출처 표지).
  - 사소:
    - UE 근거 보충(실행 중 호출·직렬화 차이).
    - E7 패키지 Registry 시험.
    - E8 고칠 곳 넷.
