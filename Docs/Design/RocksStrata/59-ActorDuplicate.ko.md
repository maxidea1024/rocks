# Rocks Strata — 59. Actor 복제(AD1 상세 설계)

[목차](README.ko.md)

## 59. Actor 복제(AD1 상세 설계)

편집 World의 Actor 여럿을 한 번에 복제하고 기록하는 함수 `DuplicateActorsRecorded`다. Duplicate 명령(Strata)과 지형의 script brush 목록이 쓴다. [40장](40-PeerRequests.ko.md) NP3(편집 데이터 hook의 용도 `Duplicate`)을 여기서 쓴다.

상태: 개정 6(2027-01-01 — 원본과 사본의 짝, 59.11절. 식생 FL4d). 개정 5(2026-12-29 — `Terrain`을 복제할 수 있음, AD3b 리뷰 반영). 개정 4는 일부와 등록 전 hook(Terrain AD3b)이다. 개정 3은 AD1 구현이다. 바뀐 것은 59.10절에 있다.

### 59.1 확인한 UE 5.8 사실

줄 번호는 따로 적지 않으면 `UnrealEd/Private/EditorActor.cpp`다.

| 사실 | 근거 |
|---|---|
| 복제는 Actor를 글로 복사해 붙여 넣는 일이다. 소스 Level마다 한 묶음이고, 묶음이 다르면 사본끼리의 참조를 잇지 않는다 | `697–764`, `850–880` |
| 사본은 부르는 쪽이 준 Level(현재 Level)에 든다. 소스의 Level이 잠겼으면 경고만 하고, 만들 Level은 `IsLevelValidForActorPlacement`가 검사한다 | `717–721`, `729`, `AssetSelection.cpp:445` |
| 클래스가 `AActor::ShouldExport()`로 복사를 거부할 수 있다 | `Engine/Classes/GameFramework/Actor.h:2708` |
| 옮기는 양은 World 기준이다. 부모도 사본인 것은 따로 옮기지 않는다. 사본 밖의 부모에 붙은 것은 뗀 뒤 옮기고 같은 socket에 다시 붙인다. 부모는 만들 Level에서 이름으로 찾으므로 다른 Level에 있는 부모는 잃는다 | `639–656`, `EditorFactories.cpp` "Pass 2" |
| 사본의 이름은 겹치지 않게 짓는다. 이름 목록은 한 번 모아 다시 쓴다 | `589`, `658–668` |
| 고른 것이 자식을 함께 고르지 않았으면 자식은 복제하지 않는다 | `850–873`(받은 목록만 본다) |
| `ActorGuid`는 새 값이다. 글로 내보내지 않는 필드(`TextExportTransient`)라 사본은 `SpawnActor`가 준 값을 갖는다 | `Actor.h:1096`, `LevelActor.cpp:706–722` |
| 난수 흐름 속성은 기본값의 씨앗이 0일 때만 사본마다 새 씨앗을 받는다. Actor 클래스가 직접 가진 것만 본다 | `755–759`, `ActorConstruction.cpp:50–57` |
| 선택을 사본으로 바꾸는 일과 편집 모드에 알리는 일은 복제 함수 밖(`edactDuplicateSelected`)이다 | `803–823` |
| `ALandscape`는 복제할 수 있다. 같은 `LandscapeGuid`가 World에 있으면 새 값을 받는다. `ALandscapeStreamingProxy`는 거부한다 | `LandscapeEdit.cpp:5275`, `LandscapeStreamingProxy.h:50` |

### 59.2 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| STD421 | 글이 아니라 메모리 그래프로 복제한다. 받은 Actor를 모두 그래프 하나에 저장하고 한 번에 되살린다 | 값의 손실이 없고, 사본끼리의 객체 참조가 저장 번호로 저절로 이어진다. Level이 달라도 이어진다 |
| STD422 | 사본은 소스와 같은 Level에 든다 | `SoftEntityId`는 Level을 기준으로 풀리고([WorldEditing](../WorldEditing.ko.md) 2.5절), 에셋 문구의 id는 같은 에셋 안에서만 나눠 쓸 수 있다([Localization](../Localization/06-Sources.ko.md) 6.4절). 다른 Level에 만드는 일은 붙여 넣기와 함께 한다 |
| STD423 | 하나라도 복제할 수 없으면 아무것도 만들지 않고 실패한다. 무엇을 뺄지는 부르는 쪽이 `CheckActorDuplicate`로 미리 정한다 | 조용히 빠지는 Actor가 없다. UE는 빼고 진행한다 |
| STD424 | 거부할 클래스는 `Actor::CanBeDuplicated()`로 정한다 | UE `ShouldExport`와 같다. EditorBackend가 지형의 타입을 몰라도 된다 |
| STD425 | prefab 인스턴스의 Actor는 `Unsupported`다 | 배치 기록과 펼친 Actor를 함께 만들어야 한다. 남은 일이다(59.8절) |
| STD426 | 자식은 저절로 더하지 않는다 | UE와 같다. 부르는 쪽이 목록에 넣는다 |
| STD427 | 사본은 `deferred`로 넣고 부착, 이동, 이름을 마친 뒤 부모부터 `FinishSpawning`한다 | 등록 hook이 끝난 값을 본다. 먼저 등록하면 옛 자리에서 지형, 물리, 길찾기가 한 번 더 갱신된다 |
| STD428 | 루트를 넘는 부착은 생성 기록의 부착 목록(`AttachRecord`)에 넣는다 | redo는 루트를 하나씩 되살린다. 아직 없는 부모에는 붙일 수 없으므로 모두 되살린 뒤 붙인다. 되살리는 차례에 기대지 않는다 |
| STD429 | 생성 기록은 루트를 넘는 강한 참조를 없앨 때 스스로 끊어 두었다가 모두 되살린 뒤 다시 쓴다 | 하나씩 되살리는 동안 아직 없는 대상의 강한 import는 `StaleHandle`이다. 서로 가리키면 어떤 차례로도 풀리지 않는다. `SpawnActorsRecorded`로 만든 여러 Actor에도 같은 결함이 있어 함께 고쳐진다 |

### 59.3 API

`EditorBackend/WorldEditing/ActorDuplicate.h`.

```cpp
// 복제할 수 없는 까닭이다.
enum class ActorDuplicateRefusal : uint8 {
    None,
    ClassRefuses,    // Actor::CanBeDuplicated가 거짓(World Settings, 레벨 스크립트, 지형의 region 등)
    PrefabInstance,  // prefab 배치가 펼친 Actor
    Transient,       // 저장하지 않는 Actor(클래스, 실행 중 출처, 미리보기, SpawnParams::transient)
};

Result<ActorDuplicateRefusal> CheckActorDuplicate(World& world, ObjectHandle actor) noexcept;

struct ActorDuplicateOptions {
    // 사본을 옮기는 양이다(World 기준, cm). 부모도 사본인 것은 부모를 따라간다.
    Vec3d offset{};
};

// copies는 sources와 크기가 같고 같은 자리에 사본의 handle을 받는다.
Result<void> DuplicateActorsRecorded(TransactionHistory& history, World& world,
                                     Span<const ObjectHandle> sources,
                                     const ActorDuplicateOptions& options,
                                     Span<ObjectHandle> copies) noexcept;
```

- Transaction은 부르는 쪽이 연다. 이 함수는 구조 단계 하나를 더한다. 열린 Transaction이 없을 때의 동작과 진입 검사는 `SpawnActorsRecorded`와 같다.
- 선택은 바꾸지 않는다. 지형의 규칙(사본을 edit layer의 끝에 더하기)도 부르는 쪽이 같은 Transaction에서 한다.
- `Actor::CanBeDuplicated() const`는 에디터 전용 가상 함수다. 기본값은 "Outliner에 보이고(`IsListedInOutliner`) 레벨 스크립트가 아니다"이다. `TerrainRegion`은 거짓으로 재정의한다. `Terrain`을 복제하면 region도 함께 복제한다([Terrain 19장](../Terrain/19-Duplicate.ko.md)). `LevelMeshBatchActor`는 보통 Actor처럼 복제한다.

### 59.4 순서

쓰기 전에 모두 검사한다.

1. 진입 검사(`EnterStructural`), 목록 검사, Actor마다 `CheckActorDuplicate`. 기록 자리를 확보한다.
2. 옮길 자리: offset이 0이 아니면 옮길 루트마다 소스에서 새 상대 위치를 계산한다. 부모의 크기가 0이라 계산할 수 없으면 여기서 실패한다. 옮길 루트는 부모가 사본이 아니거나 없는 것, 또는 위치가 절대(`absoluteLocation`)인 것이다. 함께 복제하는 부모를 따라가는 루트는 계산하지 않는다. 루트를 정하지 않은 Actor는 부모가 사본이 아니거나 없는 SceneComponent를 모두 루트처럼 옮긴다.
3. 노드 모으기: 소스마다 `World::CollectSubtree`다. 저장하지 않는 객체(`IsUnsaveableObject`)와 그 아래는 뺀다.
4. 저장: `SaveObjectGraphSet`. `UnsaveablePolicy::Exclude`, 집합 밖은 강한 것과 weak 모두 import, 한도는 레벨 본문과 같은 크기다(기본값 4096개는 Actor 천여 개면 넘는다). `DuplicateTransient`와 `NonTryoutDuplicateTransient` 필드는 뺀다.
5. Entity ID: 소스마다 새 Guid를 먼저 낸다.
6. 되살리기: World의 바깥 생성 허가로 만든 문맥에서 `ObjectGraphStage`로 객체를 만들고 필드를 채운다. 이미 없어진 weak 대상(타입이 빈 import)에는 null을 준다. `RemapStagedEntities`는 Level마다 부른다(`entityGuid`는 Level 안에서만 유일하다). `deriveExpanded`가 다른 Level에 있는 소스의 World ID에서 그 사본의 World ID로 가는 대응을 더한다. `PrepareActorCluster` 뒤 Commit하고, 편집 데이터를 노드 하나씩 소스에서 사본으로 옮긴다(용도 `Duplicate`).
7. 넣기: Level마다 `World::AdoptActors`(`Placed`, `deferred`, 구간 하나)다. 같은 Level의 사본끼리의 부착은 여기서 이어진다.
8. 부착: 소스의 부모와 socket을 읽어 사본의 부모와 다르면 `AttachTo(부모, KeepRelativeTransform, socket)`다. 부모가 사본이면 그 사본, 아니면 소스의 부모 그대로다. 저장하지 않는 component에 붙어 있던 것은 복사된 가장 가까운 조상에 World의 자리를 지켜 붙인다.
9. 옮기기와 이름: 2에서 계산한 상대 위치를 쓴다. 회전과 크기는 쓰지 않는다. 이름은 59.6절이다.
10. 사본마다 `OnDuplicated`를 부르고 이벤트를 잇는다(`BindEvents`, 함수를 찾지 못한 연결은 남긴다).
11. 부모부터 `FinishSpawning`을 부른다.
12. 기록: 사본 전부와 루트를 넘는 부착을 생성 기록 하나로 남긴다. 사본끼리의 강한 참조 가운데 끊을 수 없는 것(Required 필드, 되쓸 수 없는 모양)이 있으면 undo할 수 없으므로 `Unsupported`로 실패한다. 삭제의 규칙과 같다. 되쓸 수 없는 모양이라도 자기 Actor 안만 가리키면 끊을 일이 없으므로 받는다. 소스의 부모가 다른 Level에 있으면 부착의 기록이 그 Level의 package도 바뀐 것으로 표시한다.

7부터 실패하면 만든 사본을 모두 지우고 오류를 돌려준다. 아직 넣지 않은 Level의 것은 `DiscardUnadopted`로 버린다. `copies`는 모두 null이다. 6까지의 실패는 World를 바꾸지 않는다.

undo는 부착을 떼고, 사본끼리의 강한 참조를 끊고, 스냅샷을 찍고, 없앤다. redo는 모두 되살리고, 강한 참조를 다시 쓰고, 다시 붙인다.

되살리는 Actor의 이벤트가 아직 없는 Actor를 가리키면 지금은 연결을 버린다. 삭제의 undo에도 있던 결함이다. `World::RestoreActor`가 이은 결과를 미뤄 두고, 구조 기록이 모두 되살린 뒤에 잇는다.

**일부와 등록 전 hook(개정 4).** Actor가 `AppendDuplicateParts`로 알린 일부는 저절로 함께 복제한다. 자세한 규칙은 [Terrain 19.3절](../Terrain/19-Duplicate.ko.md)이다.

- `CollectDuplicateEntries`가 받은 목록 뒤에 일부를 더하고 묶음의 번호를 정한다. `copies`는 받은 목록의 사본만 돌려준다.
- `Finish`가 이벤트를 잇기 전에 사본마다 `Actor::OnDuplicated`, `Component::OnDuplicated`를 부른다. 문맥은 `ActorDuplicateContext`다.
- 편집 데이터는 사본을 만든 뒤 노드 하나씩 옮긴다. 모든 노드의 byte를 한꺼번에 들지 않는다.
- `Terrain`과 region, 패치, brush가 이 함수를 쓴다(AD3).
- 삭제와 생성의 스냅샷도 복제와 같은 그래프 한도(`MakeStructuralGraphLimits`)를 쓴다.

### 59.5 값의 규칙

| 값 | 사본 |
|---|---|
| 반사 필드 | 소스와 같다. 위의 두 표지가 붙은 필드와 `Transient` 필드는 기본값이다 |
| 사본끼리의 참조(강한, weak, `SoftEntityId`) | 사본을 가리킨다. 다른 Level의 사본을 가리키는 `SoftEntityId`도 같다 |
| 밖을 가리키는 참조 | 소스와 같다. 이미 없어진 weak 대상과 저장하지 않는 객체를 가리키던 것은 null이다 |
| 밖에서 소스를 가리키는 참조 | 그대로 소스를 가리킨다 |
| `entityGuid` | 새 난수 |
| 폴더, 레벨 층, 스트리밍 설정 | 소스와 같다 |
| owner, instigator, 에디터에서만 숨긴 상태 | 가져오지 않는다(저장하지 않는 값이다) |
| 난수 씨앗 | 할 일이 없다. World가 Entity ID에서 만든다(`World::RandomSeedOf`) |
| Component의 이름 | 소스와 같다. Actor가 달라 겹치지 않는다 |
| 에셋 문구의 id | 소스와 같다(같은 에셋 안의 복사) |

### 59.6 이름

- 바탕은 소스의 보이는 이름이다(label, 비었으면 타입 도구 이름, 그것도 없으면 타입 이름).
- 겹치지 않게 짓는 규칙은 `MakeUniqueActorLabel`과 같다. 사본이 많아도 World를 한 번만 훑도록 여러 이름은 비공개 `ActorLabelSet`이 짓는다. 이름 하나를 짓는 `MakeUniqueActorLabel`은 모으지 않고 한 번 훑는 방식을 지킨다. 숫자를 나누고 붙이는 규칙과 보이는 이름을 읽는 코드(`ActorLabelText`)는 함께 쓴다.
- 숫자를 붙여 `Actor::MaxLabelBytes`를 넘으면 앞부분을 UTF-8 글자 경계에서 줄인다. 복제가 긴 이름 때문에 실패하지 않는다. `MakeUniqueActorLabel`은 지금처럼 `InvalidArgument`다.
- 이름은 `sources`의 차례로 짓는다.

### 59.7 오류

| 경우 | 오류 |
|---|---|
| 빈 목록, 크기가 다른 `copies`, 같은 Actor 둘, 유한하지 않은 offset, 파괴 대기 Actor | `InvalidArgument` |
| 이 World의 Actor가 아님 | `GetActorState`의 오류 |
| `CheckActorDuplicate`가 `None`이 아님 | `Unsupported`와 까닭을 적은 Warning |
| 편집 World가 아님, Tick이나 hook 안, 다른 편집 진행 중 | `SpawnActorsRecorded`와 같다 |
| 둘이 같은 Actor를 일부라고 함, 한 Actor가 같은 일부를 두 번 줌, 자기의 일부임 | `InvalidArgument`와 Warning |
| 일부가 prefab 인스턴스의 것이거나 저장하지 않는 것 | `Unsupported`와 Warning |
| 일부가 이 World의 살아 있는 Actor가 아님, `AppendDuplicateParts`의 실패 | 그 오류와 Warning |
| `OnDuplicated`의 실패, 편집 데이터를 쓰거나 읽지 못함 | 그 오류. 사본을 모두 지운다 |
| 옮긴 자리를 부모 기준으로 나타낼 수 없음 | `InvalidArgument`와 Warning. 아무것도 만들지 않는다 |
| 사본끼리의 강한 참조를 끊을 수 없음(기록할 때만) | `Unsupported`와 Warning |
| 그래프 한도 초과 | `CapacityExceeded` |
| Actor의 등록 실패 | `FinishSpawning`의 오류. 사본을 모두 지운다 |
| component의 등록 실패(`OnRegister`) | `DependencyFailed`와 Warning. World는 그 component만 없애고 Actor를 남기지만, 소스와 다른 사본을 주지 않도록 사본을 모두 지운다 |
| 할당 실패 | `OutOfMemory` |

부모와 자식이 함께 목록에 있는 것은 오류가 아니다. 자식의 사본은 부모의 사본에 붙는다.

### 59.8 남은 일

| 코드 | 내용 |
|---|---|
| AD2 | prefab 인스턴스의 복제(배치 기록을 새 `instanceGuid`로 만들고 펼친다). 편집 World에 prefab 배치를 놓고 지우는 기록이 아직 없으므로 그것이 생긴 뒤에 한다 |
| AD4 | 다른 Level에 만들기와 클립보드(문구 id 재발급 — LZ5c2c) |

### 59.9 시험

EditorTests의 `ActorDuplicate_*`.

| 시험 | 보는 것 |
|---|---|
| 값 | 필드, Component의 수와 이름과 값, 기본값으로 남는 표지 필드, 편집 데이터 hook의 용도, 새 `entityGuid` |
| 참조 | 사본끼리의 강한(서로 가리키는 것 포함), weak, `SoftEntityId`. 밖을 가리키는 참조. 없어진 weak. 레벨 인스턴스 둘에서 같은 Actor를 하나씩, 다른 Level의 사본을 가리키는 `SoftEntityId` |
| 이벤트 | 사본끼리의 연결, 찾지 못한 함수의 연결이 남음, redo 뒤와 여러 Actor 삭제의 undo 뒤에도 이어짐 |
| 부착 | 부모와 자식을 함께, 자식만, socket, 자식이 목록에서 앞에 있는 경우, Level을 넘는 부모, 서로의 다른 component에 붙은 두 Actor, 등록 hook이 끝난 부모와 자리를 봄 |
| 옮기기 | 부모가 있는 것과 없는 것, 회전하고 크기를 바꾼 부모 아래, 함께 복제한 자식이 두 번 옮겨지지 않음, 위치가 절대인 자식, 크기가 0인 부모, 루트를 정하지 않은 Actor |
| 이름 | 숫자, 같은 이름 여럿, 빈 label, 가장 긴 label |
| 차례 | `copies`가 `sources`와 같은 차례, Level 둘 |
| 거부 | 까닭마다 하나와 아무것도 남지 않음 |
| undo와 redo | 구조 단계 하나, 같은 handle, 부착과 자식 차례, 서로 가리키는 강한 참조, 값, redo 뒤 다시 undo. `SpawnActorsRecorded`로 만든 서로 가리키는 둘 |
| 한도 | 노드가 4096개를 넘는 복제 |
| 실패 | 등록 실패, 편집 데이터의 쓰기와 읽기 실패, 할당 실패를 자리마다 |
| 일부 | 일부의 일부, 목록에도 있는 일부, 까닭마다 거부, undo와 redo |
| 짝 | Actor와 Component의 짝, 사본의 사본, 닫힌 뒤와 열린 Transaction이 없을 때는 비어 있음 |
| 등록 전 hook | 때와 차례, 묶음마다 다른 새 Guid, hook의 실패, redo에서 부르지 않음 |

### 59.10 교차 검증에서 바뀐 것

독립 설계, 반례, 사실 확인을 따로 받아 코드로 확인했다.

| 초안 | 바뀐 것 |
|---|---|
| Actor 하나가 구간 하나 | Level마다 구간 하나. `CollectActorGroups`가 다른 구간의 부모를 거부한다 |
| 부모가 앞에 오는 차례면 redo가 된다 | 차례로는 Level을 넘는 부착, 서로의 component에 붙은 것, 강한 참조를 풀 수 없다(STD428, STD429) |
| 편입한 뒤 부착하고 옮긴다 | `deferred`로 넣어 등록 전에 마친다(STD427) |
| 사본에서 부모를 읽어 둔다 | 편입 전 사본의 부모는 읽을 수 없다. 소스에서 읽는다 |
| 그래프 하나에 Entity 대응 하나 | Level마다 대응한다. 다른 Level을 가리키는 값은 World ID로 대응한다 |
| 없어진 weak는 저절로 null | 되살릴 때 null import를 준다 |
| 기본 그래프 한도 | 레벨 본문과 같은 한도 |
| `EntityRef`를 고친다 | `EntityRef`는 저장하는 필드가 아니다. `SoftEntityId`만 고친다 |
| UE 사실 여섯 줄 | 근거와 조건을 고쳤다(59.1절) |

### 59.11 원본과 사본의 짝

사본을 만든 것을 보고 딸린 자료도 복사하려는 플러그인이 쓴다. 식생은 바위의 사본에 그 위의 풀을 복사한다([Foliage 12.7절](../Foliage/12-Fl4Details.ko.md)).

```cpp
// EditorBackend/Transactions/CopiedObject.h
struct CopiedObject {
    ObjectHandle source;
    ObjectHandle copy;
};

// TransactionHistory
Result<void> NoteCopies(Span<const ObjectHandle> sources, Span<const ObjectHandle> copies) noexcept;
Result<void> CollectOpenCopies(Array<CopiedObject>& out) const noexcept;
```

- `DuplicateActorsRecorded`와 [`DuplicateComponentsRecorded`](62-ComponentDuplicate.ko.md)가 복제한 모든 객체(Actor, Component, 그 하위 객체)의 짝을 구조 단계를 기록하기 전에 남긴다. 남기지 못하면(할당 실패) 복제도 실패하고 사본을 지운다.
- 읽는 때는 `TransactionClosingListener` 안이다. 닫거나 취소하면 버린다. undo와 redo에는 없다. 읽는 쪽이 그때 만든 것은 같은 Transaction에 들어 함께 되돌아간다.
- 같은 Transaction에서 지운 객체도 들어 있다. 저장하지 않는 객체(생성 함수가 만든 Component)는 복제하지 않으므로 짝이 없다.
- 뒤에 생길 붙이기(AD4)도 원본이 살아 있으면 같은 함수로 남긴다.
