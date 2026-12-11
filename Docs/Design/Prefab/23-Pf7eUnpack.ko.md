# Prefab 23. PF7e Unpack

[README](README.ko.md)의 16.32절이다. 개정 125에서 PF7e 상세(구현 전 확인)를 적었고, 개정 126에서 리뷰(필수 1·권장 8·사소 7)를 반영하고 PF7e1을 구현했으며, 구현 리뷰(필수 1·권장 4·사소 4)도 반영했다(16.32.8절). 16.4절 P7-D9와 16.31절(PF7e0 — `ObjectRegistry::SetOrigin`)을 잇는다.

### 16.32 PF7e — 인스턴스 풀기(Unpack)

Unpack은 추적 prefab 인스턴스를 평범한 본문 객체로 바꾼다. 같은 객체가 그대로 남되 prefab과의 연결(추적 항목·배치 기록·생성 출처·앵커)만 없어진다. 그 뒤 prefab을 고쳐도 이 객체들은 따라가지 않는다.

#### 16.32.1 UE·Unity 대조

UE 5.8.4(commit `f45729c0b6f097038e72b52d366a62baeca3275b`):

- `ULevelInstanceSubsystem::BreakLevelInstance(LevelInstance, Levels = 1, OutMovedActors, Flags)`(Engine/Private/LevelInstance/LevelInstanceSubsystem.cpp:1640). 기본은 한 층이다.
- `BreakLevelInstance_Impl`(:1686)은 Level Instance의 Actor를 모아 `EditorLevelUtils::CopyActorsToLevel`(:1785)로 현재 Level에 복사한다. 새 Actor라 정체성이 바뀐다. 그 뒤 Level Instance Actor를 파괴한다.
- `Levels > 1`이면 옮긴 Actor 가운데 Level Instance를 다시 깬다(:1855 루프, :1857 재귀). `Levels = 1`이면 안쪽 Level Instance는 Level Instance Actor로 남는다.
- undo가 되지 않는다. 깨기 중에 `GEditor->Trans->Reset`(:1844)으로 undo 버퍼를 비운다.
- Level Script가 있는 Level Instance는 깨지 않는다(:1705의 검사 — 경고 뒤 돌아간다).

Unity(`PrefabUtility.UnpackPrefabInstance(root, PrefabUnpackMode, InteractionMode)`):

- `OutermostRoot`는 바깥 한 층만 푼다(안쪽 prefab 인스턴스는 인스턴스로 남는다). 편집기 기본 메뉴 "Unpack"이 이것이다. `Completely`는 모두 푼다.
- 같은 GameObject가 남고 undo가 된다.

#### 16.32.2 결정

- **U1 — 완전 풀기 먼저, 한 층 풀기는 PF7e3**: PF7e1·PF7e2의 Unpack은 인스턴스와 그 안 중첩 인스턴스를 모두 푼다(Unity `Completely`, UE `Levels` 무한).
  - 지금 배치 형식으로는 한 층 풀기가 Entity를 지키지 못한다. 안쪽 중첩 N의 노드 Entity는 `Derive(I, AddressEntity([N], X))` = `Derive(I, Derive(N, X))`다. instanceGuid 하나 J로 `Derive(J, X)`가 이 값이 되게 할 수 없다(파생 식 12.4·15.2절 — 합성 `Derive(Derive(I, N), X)`와도 다르다).
  - 파생이 합성형이므로 배치 기록에 파생 기준을 더하면 된다. 안쪽 N을 "파생 기준 (I, [N])을 가진 추적 인스턴스"로 남기고, 노드 Entity를 `Derive(I, AddressEntity([N] ++ path, X))`로 계산한다. I의 override 가운데 [N, …] 주소 항목은 접두를 떼어 N의 새 기록으로 옮긴다.
  - 이것이 **PF7e3(한 층 풀기 — Unity `OutermostRoot`, UE `Levels = 1`)**이다. 배치 기록 `entityBase`, spawn·수집·저장·복제(PF5g)의 파생 기준 처리가 필요하므로 PF7e2 뒤에 상세를 적고 구현한다. 그때 기본 동작을 한 층 풀기로 할지도 정한다(UE·Unity 기본은 한 층).
- **U2 — 대상과 단계**:
  - PF7e1은 편집 World의 레벨 배치 추적 인스턴스다.
  - PF7e2는 prefab 편집 세션의 중첩 인스턴스(`Nested()` 원소)다. 풀린 노드가 prefab 본문 노드가 되어 NodeGuid와 다른 인스턴스 override 주소가 함께 바뀐다(16.32.6절). 상세는 PF7e1 뒤에 적는다.
  - 세션 `Variant()`(variant 편집의 기준 인스턴스)는 풀지 않는다(InvalidArgument). 그것을 풀면 variant가 기준 없는 prefab이 된다. 그것은 별도 기능이다.
  - 추적하지 않은 spawn(무효 id)·게임·Tryout World는 Unsupported다(편집기 기능 — UE·Unity도 편집기 전용). 낡은 id는 StaleHandle이다.
- **U3 — 정체성 유지**: 객체 handle·이름·Outer·Actor `entityGuid`(레벨 지역 파생 값 `Derive(I, AddressEntity(path, X))`)·World Entity 색인을 그대로 둔다.
  - 레벨 본문의 `SoftEntityId`와 세이브 참조가 그대로 맞는다.
  - 다음 저장부터 이 값은 평범한 본문 Actor의 영속 Entity Guid다(P7-D9).
  - UE는 복사라 정체성이 바뀐다. Rocks가 더 낫다.
- **U4 — 생성 출처**: Settle 뒤 인스턴스 Actor마다 부분 트리(`World::CollectSubtree`)를 훑는다.
  - `PrefabNode`·`InstanceAdded` 객체는 `SetOrigin(Default)`로 바꾼다.
  - `ClassSubobject`는 그대로다.
  - 생존이 아닌 객체(`RequestDestroy`만 받은 Inner — `InspectLifecycle`이 Alive 아님)는 건너뛴다(16.31.4절).
  - 중첩 인스턴스 노드도 같은 부분 트리 안이라 모두 바뀐다(U1, 16.31.4절의 "전체를 한 번에").
  - 추적 항목 `nodes`·`added`의 살아 있는 handle이 훑은 부분 트리 밖에 있으면 그 노드는 출처를 바꾸지 못해 어느 인스턴스에도 속하지 않는 prefab 노드로 남는다. 아무것도 바꾸기 전이므로 InvalidArgument(Error 로그)로 거부한다(불변식 — 노드는 인스턴스 Actor 아래에만 있다).
- **U5 — Transform 굽기**: 추적 인스턴스의 root는 앵커로 놓인다(14.6절). 앵커는 저장되지 않으므로 풀 때 relative에 굽는다.
  - 대상은 인스턴스 Actor 부분 트리의 앵커 있는 Component **모두**다. World는 "앵커는 Actor root에만 있다"를 보장하지 않는다(`Actor::SetRootComponent`는 앵커를 옮기지도 지우지도 않는다). root만 보면 남은 앵커가 저장·다시 열기에서 위치를 바꾼다.
  - 굽기는 World 기본 연산 `World::BakeComponentAnchor`다(16.32.3절). relative 쓰기와 앵커·frame 지우기를 한 번에 하고 Transform 통지를 한 번만 낸다. 그래서 관찰자는 중간 상태(구운 relative × 남은 앵커)를 보지 않는다.
  - 구운 relative는 `BakeAnchoredRelative(relative, frame, anchor)`이고, 절대 성분(`absoluteLocation`·`Rotation`·`Scale`)은 옛 relative 성분을 그대로 둔다. 월드 행렬에서 절대 성분은 앵커와 부모를 보지 않고 relative 성분이기 때문이다(SceneComponent `WorldMatrix`). 이것은 AttachTo KeepWorld의 절대 성분 규칙(지금 월드 값 = relative 성분)과 같다.
    - 부착 부모가 있고 부모 frame scale이 비균일이면 절대 성분이 근사다. 절대 scale이면 곱의 회전 분해가, 절대 회전이면 scale 분해가 자식 성분에 따라 달라진다. 부모가 없는 root는 정확하다. AttachTo KeepWorld와 같은 한계이고 UE도 같다(주의만 둔다).
  - 앵커와 frame이 모두 항등이면 곱하지 않고 relative bit를 그대로 둔다(저장 byte가 바뀌지 않는다).
  - shear라 굽지 못하면 Unsupported·`PrefabTransformShear`이고 아무것도 바꾸지 않는다. 모든 대상을 먼저 계산한다(`World::ComputeComponentAnchorBake`).
- **U6 — Level 목록과 장부**:
  - 인스턴스 Actor를 Level `spawnedActors`(Transient)에서 `actors`(영속) 끝으로 옮긴다. 순서는 추적 항목 `actors` 순서다.
  - Actor 장부 칸 둘(`ledgerEntry`·`ledgerInstance`)은 0으로 한다(통지 없음 — PrefabWorld가 직접 센다).
  - 원형 사용 계수는 옮긴 Actor 수만큼 내리고 0이면 자리를 비운다(lease 반납). 자리가 lease를 쥐면 떼기는 계수와 무관하게 그 사본을 undo 상태로 넘긴다. 다시 넣기는 그 사본으로 자리를 얻거나 lease 없는 자리를 채운다. 계수가 남아도 사본을 뜨는 까닭은 둘이다. 풀어 둔 동안 다른 인스턴스가 모두 사라져 자리가 lease를 반납해도 되돌리기가 같은 상주를 얻는다. Restore 실패 뒤 다시 떼기도 채운 lease를 돌려받는다(편집기 공급은 lease 없는 spawn이지만 계약은 일반으로 둔다).
  - 추적 항목은 표에서 떼어 undo 상태로 넘긴다. id는 낡는다(`FindInstance`·`InstanceOf` 무효).
  - World 쪽은 새 API `World::MoveActorsToList`다(16.32.3절).
  - 풀린 Actor는 더 이상 hold가 아니므로 `DestroyActor`가 받는다(일반 삭제·undo). 되돌린 뒤에는 다시 거부한다.
- **U7 — override와 편집기 표**: 적용한 값은 이미 객체에 있으므로 사라지는 것은 기록뿐이다.
  - 적용하지 못한 항목(`unapplied` — 고아·검토)은 쓸 곳이 없어 버린다. 결과에 수를 담고 Warning 한 줄을 남긴다. undo 상태에는 남는다.
  - 다음은 편집기(ST)가 쥐는 인스턴스 귀속이다. 편집기가 Unpack 편집 안에서 지우고 undo 기록에 둔다.
    - 명시 override 표지(`PrefabExplicitOverrides`).
    - sync fill의 `addedRoots`(편집 세션이 인스턴스에 귀속시킨 평범한 Placed Actor — 추적 항목 `actors`에 없어 U4·U6이 보지 않는다). 풀린 뒤 이 Actor는 귀속 없는 본문 Actor다.
    - `PrefabInstanceId`를 열쇠로 쓰는 편집기 표는 Restore가 준 새 id로 다시 매긴다.
  - 외곽선(outliner)의 prefab 표시는 편집기가 Unpack·Restore 결과로 갱신한다. `MoveActorsToList`는 통지가 없고 EditorBackend는 prefab을 모른다. 선택은 handle이 같아 유지된다.
- **U8 — 배치 기록·행**:
  - 다음 sync가 이 인스턴스를 내지 않아 Level 배치 원소가 빠진다.
  - 본문 → 인스턴스 노드 참조 행(`expandedReferences`)은 다음 저장에서 평범한 객체 참조가 된다(대상이 본문이 되었다 — 행은 저장 때 그래프에서 다시 만들고 소속은 Level 목록으로 판정한다).
  - 풀린 객체 → 다른 추적 인스턴스 노드 참조는 그 인스턴스로 가는 본문 행이 된다.
  - 풀린 root가 다른 추적 인스턴스의 Component에 부착되어 있으면 `attachParent` 자리가 행이 될 수 없어 저장이 `ExpandedPrefabReference`로 거부된다. 풀기 전에도 부착 인스턴스는 저장할 수 없었으므로(수집 InvalidArgument) 퇴행은 아니다. 부모가 본문 Actor면 저장된다.
  - sync 기본 NodeGuid 표(handle 열쇠)는 그대로 둔다. undo로 되살아난 인스턴스의 추가 노드가 같은 NodeGuid를 다시 받는다.
  - 보관 원소(spawn 실패 `CollectFailed`·`KeepPlacement`)는 추적 항목이 없어 풀 수 없다. 풀린 뒤 같은 instanceGuid의 보관 원소를 다시 시도하면 Entity가 겹치고, 편입이 World Entity 유일성으로 거부한다(AlreadyExists — 보관 원소는 남는다).
- **U9 — undo**: `PrefabUnpackState`가 다음을 쥔다.
  - 떼어 낸 추적 항목(원형·override 기록·노드 표·`unapplied`·원점·부착 부모째)과 원형 사용 자리의 lease 사본
  - 바꾼 출처 표 (handle, 옛 출처)
  - 구운 Component 표 (component, 옛 relative, 앵커, frame, 구운 relative, 부착 부모)
  - 인스턴스 Actor 부분 트리의 살아 있는 handle 전체
  - `RestorePrefabUnpack`이 같은 handle로 되돌린다. Actor를 다시 `spawnedActors`로 옮기고, 장부 칸을 다시 쓰고, 계수를 올리고, 항목을 다시 넣고(새 id), 출처·relative·앵커를 되쓴다.
  - redo는 Unpack을 다시 부른다.
  - undo 순서(뒤 편집을 먼저 되돌림)가 되돌릴 때의 상태를 풀었을 때와 같게 만든다는 전제다. 다음이 어긋나면 아무것도 바꾸지 않고 InvalidArgument(Error 로그)다.
    - 출처를 바꾼 객체가 살아 있고 출처가 Default다.
    - 구운 Component에 앵커가 없고, 지금 relative가 구운 값과 같고(다르면 옛 relative로 덮을 때 사용자 변경을 조용히 잃는다), 부착 부모가 풀 때와 같다(다른 부모 frame에 옛 앵커를 두면 월드가 틀린다).
    - 인스턴스 Actor가 Level `actors`의 끝 N개이고 순서가 같다(redo가 다시 끝에 붙이므로 저장 byte 왕복의 전제다).
    - 각 Actor 부분 트리의 살아 있는 handle 집합이 풀 때와 같다(풀린 뒤 더한 Component가 남으면 되살아난 인스턴스의 수집이 새 추가 노드로 잡아 배치 기록이 바뀐다).
    - 같은 열쇠의 추적 항목이 없다(AttachInstance AlreadyExists — 그대로 돌려준다). Level이 살아 있고 파괴 대기가 아니다(MoveActorsToList Destroyed — 그대로 돌려준다).
  - 풀어 둔 동안 원형이 저장되면 전파(`RebasePrefabWorldInstances`)는 PrefabWorld에 없는 이 인스턴스를 건너뛰었다. 에셋 저장은 레벨 undo 밖이다. 그래서 Restore는 되돌린 뒤 같은 인스턴스 전파 `RebasePrefabInstance`를 이어 부른다(키가 같으면 바꾸지 않는다). 전파 결과는 Restore 결과에 담는다. 기존 인스턴스 삭제 undo가 다시 spawn으로 늘 새 원형을 쓰는 것과 같은 결과다.
    - 주의: 그 전파가 노드를 다시 spawn하면 풀기 전 undo 기록이 가리키던 handle은 낡는다. 일반 전파와 같은 한계다.
  - UE는 undo를 지운다. Rocks가 더 낫다.
- **U10 — 순서와 원자성**:
  1. 검사(세션 원소·World·id)와 Settle
  2. 대상 모으기: 살아 있는 Actor, 부분 트리, 출처 표, 구울 Component와 구운 값 계산(shear 포함), 용량 확보
  3. 항목 떼기(목록·장부·계수·표 — `DetachInstance`, 실패하면 아무것도 바뀌지 않음)
  4. 출처(실패 없음 — 2에서 생존·바꿀 수 있는 출처를 확인했다)
  5. 굽기(마지막 — 통지가 나간다)
  - 통지 안 관찰자는 이미 풀린 최종 상태(항목 없음·출처 Default·앵커 없음)만 본다. 관찰자가 그 안에서 다음 대상 Component를 바꾸거나 없애는 것은 계약 위반이다. 그 Component의 굽기 실패는 Error 로그를 남기고 나머지를 계속한 뒤 첫 오류를 돌려준다(인스턴스는 풀린 상태이고 undo 상태는 결과에 있다 — 되돌리기는 앵커 남음으로 거부된다). relative가 쓰였는데 통지만 실패한 경우는 굽기가 끝났으므로 성공으로 센다(World 기본 연산이 Warning을 남기고 성공을 돌려준다).
  - **부른 쪽은 Unpack이 오류여도 `out.before.detached.record`가 있으면 undo를 기록해야 한다.** 기록하지 않으면 풀린 인스턴스를 되돌릴 길이 없다.
  - Restore 순서: 상태 확인 → 항목 다시 넣기(`AttachInstance`) → 출처 → 앵커(`World::RestoreComponentAnchor` — 마지막) → 전파. 앵커 되쓰기가 실패하면(할당 실패·관찰자 계약 위반) 다음 순서로 되돌린다.
    1. 항목을 먼저 다시 뗀다(`DetachInstance`). 실패한 되쓰기는 앵커를 남기지 않는다(World 계약).
    2. 다시 떼기가 성공하면 출처를 Default로 돌리고, 앞서 되쓴 Component를 구운 값으로 다시 굽고, state는 다시 뗀 항목을 담는다.
    3. 다시 떼기마저 실패하면 인스턴스 쪽으로 일관되게 둔다. 추적된 채 출처는 되돌렸고 앵커는 실패한 칸 앞까지 되썼다. Error 로그를 남기고, `out.restored`가 그 id이며 state는 빈다. 출처만 Default인 추적 인스턴스를 남기면 다음 수집이 모든 노드를 추가 노드로 잡으므로 그렇게 두지 않는다.
- **U11 — 레벨 인스턴스 Level**: 편집 World의 `OpenLevel`에는 레벨 인스턴스 Guid가 없다(11-Pf5Placement 14.7절). 그래서 PF7e1에서는 생기지 않는 경우다. 편집 World에 레벨 인스턴스 Level이 생기면 같은 규칙이다(Actor 저장 값 `entityGuid`는 레벨 지역 값이고 World 안 ID는 그대로다).
- **U12 — 추가 중첩(층 원형) 인스턴스**: 층 원형 인스턴스도 같은 길이다. 레벨 저장이 거부하던 추가 중첩이 본문 객체가 되므로 저장할 수 있게 된다.

#### 16.32.3 World — 목록 옮기기와 앵커 굽기

```cpp
// actors(이 편집 World의 한 Level에 든 Actor)를 그 Level의 목록 list로 옮긴다(Docs/Design/Prefab
// 16.32절 — prefab Unpack과 그 undo). 원래 목록에서 떼고(편집 World의 actors는 순서를 지켜 뗀다)
// list 끝에 actors 순서로 붙이며 레코드의 목록 표지·위치와 외부 장부 칸 둘을 ledgerEntry·
// ledgerInstance로 바꾼다(통지 없음 — 장부 주인이 직접 센다). Placed로 옮길 때 장부 칸은 0이어야
// 한다(영속 목록 Actor는 장부 칸이 없다). 레코드의 다른 칸(Entity ID·클러스터·hook 상태·앵커)은
// 그대로다. 모두 검사하고 붙인 뒤 떼므로 실패하면 아무것도 바뀌지 않는다.
//
// 오류: 편집 World가 아님 Unsupported, Created InvalidArgument, 종료 이후 ShuttingDown, hook 안
// Busy, 빈 actors·중복·Level이 섞임·이미 list에 있음·Placed인데 장부 칸·ledgerInstance만 있음·장부를
// 묶지 않았는데 장부 칸 InvalidArgument, 이 World의 Actor가 아님 StaleHandle, 파괴 대기 Actor·
// 파괴 대기 Level Destroyed, Level 배열 한도 초과(MaxElements)·할당 실패는 그 오류.
Result<void> MoveActorsToList(Span<const ObjectHandle> actors, ActorAdoptList list,
                              uint32 ledgerEntry = 0, uint32 ledgerInstance = 0) noexcept;

// component 앵커를 relative에 구운 값이다(바꾸지 않는다 — 굽기 전 검사). 값은 BakeAnchoredRelative
// (relative, frame, anchor)이고 절대 성분은 relative 성분 그대로다. 앵커·frame이 모두 항등이면
// relative 그대로다. 오류: 레코드 없음·SceneComponent 아님·Mobility 위반 InvalidArgument, 파괴 대기
// Destroyed, 앵커 없음 NotFound, shear Unsupported.
Result<Transform> ComputeComponentAnchorBake(ObjectHandle component) noexcept;

// component 앵커를 relative에 굽고 앵커·frame을 지운다(16.32절 U5). relative 쓰기는 생성 setter라
// 변경 통지가 나가고 Transform 효과(월드 행렬 dirty·Transform 통지)는 한 번이다. relative가
// null이 아니면 계산하지 않고 그 값을 쓴다(Restore 실패 되돌림 — 지난 굽기 값). 구운 relative를
// 돌려준다. 오류는 ComputeComponentAnchorBake와 같고 relative 쓰기 오류(Busy 등)면 바뀌지 않는다.
// 통지 안 관찰자가 앵커를 다시 걸면 InvalidArgument(Error 로그 — 그 앵커를 둔다). 쓰였는데 통지만
// 실패했으면 성공(Warning 로그)이다.
Result<Transform> BakeComponentAnchor(ObjectHandle component,
                                      const Transform* relative = nullptr) noexcept;

// 앵커 없는 component에 relative·앵커·frame을 함께 둔다(굽기의 undo). 앵커·frame 표를 먼저 넣고
// (할당) relative를 쓴 뒤 Transform 효과는 한 번이다. 오류: 앵커가 이미 있음·무효 Transform
// InvalidArgument, 그 밖은 SetComponentAnchor와 같다 — 실패하면 바뀌지 않는다(앵커를 남기지
// 않는다). 쓰였는데 통지만 실패했으면 성공(Warning 로그)이다.
Result<void> RestoreComponentAnchor(ObjectHandle component, const Transform& relative,
                                    const Transform& anchor,
                                    const ComponentAnchorFrame& frame) noexcept;
```

- 굽기·되쓰기는 앵커 표지(`anchored_`)를 먼저 바꾸고 relative를 쓴다. 쓰기의 변경 통지 안 관찰자는 최종 월드 행렬을 본다. 쓰기가 실패하면 표지를 되돌린다(표 지우기는 쓰기 성공 뒤라 다시 넣는 할당이 없다). 그래서 굽기 통지 동안 `GetComponentAnchor`는 아직 앵커를 돌려준다. 관찰자는 앵커를 바꾸지 않는다는 계약이고, 굽기는 쓰기 뒤 표지를 다시 보아 관찰자가 앵커를 다시 걸었으면 표를 지우지 않고 Error 로그와 InvalidArgument다.

#### 16.32.4 PrefabWorld — 항목 떼기·다시 넣기

```cpp
// 뗀 추적 항목과 원형 사용 자리의 lease 사본이다(Unpack undo 상태).
struct PrefabDetachedInstance {
    UniquePtr<PrefabInstanceRecord> record;
    AssetLease lease;  // 떼기 때 자리가 쥐던 lease의 사본(없었으면 무효)
};

// id 추적 항목을 떼어 돌려준다(16.32절 — Unpack). 살아 있는 인스턴스 Actor(World 레코드가 있는
// 것 — 항목 actors를 그것으로 줄인다)를 World::MoveActorsToList(Placed)로 영속 목록에 옮기고(장부
// 칸 0) 원형 사용 계수를 그 수만큼 내린 뒤(0이면 자리를 비운다 — 자리가 lease를 쥐면 계수와
// 무관하게 사본을 먼저 뜬다) 항목을
// 표에서 뺀다(id 낡음, liveActors = 옮긴 수). 소유 스레드에서 부른다. 오류: 무효·낡은 id
// StaleHandle, 살아 있는 Actor 없음 InvalidArgument(Error 로그), MoveActorsToList의 오류, lease
// 사본·할당 실패 — 실패하면 아무것도 바뀌지 않는다.
Result<PrefabDetachedInstance> DetachInstance(PrefabInstanceId id) noexcept;

// DetachInstance가 뗀 항목을 다시 넣는다(Unpack undo): 원형 사용 자리를 얻어(lease가 유효하면 그
// 사본으로) 계수를 올리고 항목을 표에 넣은 뒤 actors를 World::MoveActorsToList(Spawned, 사용 자리
// + 1, 항목 자리 + 1)로 실행 중 생성 목록에 되돌린다. 새 id를 돌려주고 detached는 빈다. 오류:
// null·actors가 빔·liveActors가 actors 수와 다름 InvalidArgument, 같은 열쇠의 항목이 있음
// AlreadyExists, MoveActorsToList의 오류, 할당 실패 — 실패하면 아무것도 바뀌지 않고 detached는
// 그대로다.
Result<PrefabInstanceId> AttachInstance(PrefabDetachedInstance& detached) noexcept;
```

#### 16.32.5 PrefabEditor — `UnpackPrefabInstance`·`RestorePrefabUnpack`

```cpp
// 풀기에서 바꾼 객체 하나의 옛 생성 출처다.
struct PrefabUnpackOrigin {
    ObjectHandle object;
    ObjectOrigin origin = ObjectOrigin::Default;
};

// 풀기에서 구운 Component 하나다.
struct PrefabUnpackAnchor {
    ObjectHandle component;
    Transform relative;        // 옛 relative
    Transform anchor;
    ComponentAnchorFrame frame;
    Transform baked;           // 구운 relative
    ObjectHandle attachParent; // 풀 때의 부착 부모
};

// 풀기의 undo 상태다(RestorePrefabUnpack이 소비한다).
struct PrefabUnpackState {
    PrefabDetachedInstance detached;
    Array<PrefabUnpackOrigin> origins;
    Array<PrefabUnpackAnchor> anchors;
    Array<ObjectHandle> subtree;  // 인스턴스 Actor 부분 트리의 살아 있는 handle(Actor 순)
};

struct PrefabUnpackResult {
    PrefabUnpackState before;
    uint32 actors = 0;            // 옮긴 Actor 수
    uint32 objects = 0;           // 출처를 바꾼 객체 수
    uint32 bakedAnchors = 0;      // 앵커를 구운 Component 수
    uint32 droppedUnapplied = 0;  // 버린 unapplied 항목 수
};

// placements World의 레벨 배치 추적 인스턴스 instance를 푼다(16.32.2절 U1–U12).
// 오류: 편집 World·Editor 구성 아님 Unsupported(Error 로그), Settle 오류, 무효 id Unsupported,
// 낡은 id StaleHandle, sessions에 null이 있거나 instance가 그 Variant()·Nested() 원소
// InvalidArgument(Error 로그 — PF7e2 전), shear Unsupported(PrefabTransformShear), 굽기 검사 오류,
// 추적 노드가 Actor 부분 트리 밖 InvalidArgument(Error 로그), DetachInstance의 오류, 할당 실패 —
// 여기까지는 아무것도 바뀌지 않는다. 굽기 단계의 실패(관찰자 계약 위반)는 Error 로그 뒤 첫 오류이고
// 인스턴스는 풀린 상태다(out.before 유효 — 부른 쪽은 오류여도 undo를 기록한다).
Result<void> UnpackPrefabInstance(PrefabLevelPlacements& placements,
                                  Span<PrefabEditSession* const> sessions,
                                  PrefabInstanceId instance, PrefabUnpackResult& out,
                                  AssetDiagnostic* failure = nullptr) noexcept;

struct PrefabUnpackRestoreResult {
    PrefabInstanceId restored;   // 다시 넣은 id
    PrefabRebaseResult rebase;   // 이어 부른 전파의 결과(rebase.current가 지금 id)
};

// state(풀기의 before)로 되돌리고 같은 인스턴스 전파를 이어 부른다(U9). 성공하면 state는 빈다.
// 오류: 빈 state·상태 어긋남 InvalidArgument(Error 로그), 편집 World 아님 Unsupported, Settle
// 오류, AttachInstance의 오류 — 실패하면 아무것도 바뀌지 않고 state는 그대로다. 앵커 되쓰기 오류는
// 항목을 다시 떼고 되돌린 뒤 그 오류다(U10 — 다시 떼기마저 실패하면 추적된 채 out.restored). 전파
// 오류는 out.rebase.error(되돌리기는 끝났다 — Warning 로그)다.
Result<void> RestorePrefabUnpack(PrefabPlacementSync& sync,
                                 Span<PrefabEditSession* const> sessions,
                                 PrefabUnpackState& state, PrefabUnpackRestoreResult& out,
                                 AssetDiagnostic* failure = nullptr) noexcept;
```

#### 16.32.6 PF7e2 — 세션 중첩 풀기(줄기)

prefab P 편집 세션의 중첩 인스턴스 N(`Nested()` 원소)을 풀면 N의 노드가 P의 본문 노드가 된다.

- **전제**: 세션은 중첩 N을 instanceGuid N으로 추적 spawn한다. 그래서 풀린 Actor의 `entityGuid`가 `Derive(N, X)` = `AddressEntity([N], X)`다.
- **NodeGuid**: 풀린 노드 (path, X)의 본문 NodeGuid는 `AddressEntity(path, X)`(= `DerivePrefabAddressEntity`)다.
  - 세션 본문 Actor의 NodeGuid는 `entityGuid`이고, 풀린 Actor의 `entityGuid`가 이미 이 값이다.
  - P의 다른 인스턴스 I에서 그 노드 Entity는 `Derive(I, AddressEntity(path, X))`로 풀기 전과 같다. 레벨의 `SoftEntityId`가 그대로 맞는다.
  - Actor가 아닌 노드도 같은 규칙으로 세션 대응표에 넣는다.
  - 새 본문 NodeGuid가 기존 본문 NodeGuid와 겹치면 오류다(해시라 드물지만 불변식).
- **선언 subobject NodeGuid**: 본문 규칙은 `PrefabSubobjectNodeGuid(AddressEntity(path, X), id)`이고 주소 규칙은 `AddressEntity(path, PrefabSubobjectNodeGuid(X, id))`다. 두 값이 다르므로 PF7e2 상세에서 하나를 고른다. 본문 규칙을 고르면 다른 인스턴스 override의 subobject 주소를 옮길 때 대응이 따로 필요하다.
- **다른 인스턴스의 override 주소**: P를 둔 다른 인스턴스의 (path, X) 항목은 원형에 그 경로가 없어 고아가 된다.
  - 해석 자리는 **저장이 남기는 주소 대응 표**(P 에셋에 (N → 본문) 기록)로 한다. spawn 적용의 대체 찾기는 경로가 없을 때 조용히 다른 노드로 가는 대체라 두지 않는다(조용한 대체 금지).
  - 규칙은 "경로 접미 [… , N] + X → [ … ] + Derive(N, X)"다. 파생이 합성형이라 어느 깊이에서도 Entity가 같다.
  - 그래서 P를 중첩한 다른 prefab Q의 [Pi, N, X] 주소와 P variant의 기준 사슬 주소에도 같은 표를 적용한다.
  - 추가 노드·명시 표지 열쇠도 함께 정한다.
- **세션 표**: `Nested()`에서 빼고 세션 본문 Actor 목록과 대응표에 더한다. undo는 세션 자리를 되돌린다.
- 상세(대응 표 형식, 선언 subobject 규칙, 시험)는 PF7e1 구현 뒤 16.32 다음 절에 적는다.

#### 16.32.7 시험(PF7e1)

World(`WorldActorListTests.cpp`·`WorldComponentAnchorBakeTests.cpp`):

- `World_MoveActorsToListPlacedAndBack`: 옮기면 목록·위치·장부 칸이 바뀌고 통지가 없다. 편집 World `actors` 순서가 지켜진다. 되돌리면 장부 칸과 함께 실행 중 생성 목록 끝에 붙는다. 옮긴 뒤 파괴의 목록 떼기가 맞는 원소를 뗀다.
- `World_MoveActorsToListRejects`: 다음은 모두 실패이고 아무것도 바뀌지 않는다.
  - 게임 World·Created·Shutdown 뒤
  - hook 안(Subsystem Initialize)
  - 파괴 대기 Actor·파괴 대기 Level
  - Level 섞임·중복·이미 그 목록·기록 없는 handle
  - Placed인데 장부 칸·ledgerInstance만·장부 없음
- `World_BakeComponentAnchor`: 앵커·frame이 있는 root와 root 아닌 Component를 구우면 월드 행렬이 그대로이고 앵커가 없으며 Transform 통지는 한 번이다. 절대 위치·회전·scale root도 월드가 같다. 항등 앵커는 relative bit가 같다. shear는 Unsupported이고 바뀌지 않는다. `RestoreComponentAnchor`는 옛 relative·앵커·frame을 되살리고 앵커가 있으면 InvalidArgument다.
- `World_BakeComponentAnchorObserverReanchors`: 굽기 통지 안 관찰자는 최종 월드 행렬(굽기 전과 같다)을 본다. 관찰자가 앵커를 다시 걸면 InvalidArgument이고 그 앵커가 남는다.

Prefab(`PrefabUnpackRecordTests.cpp`):

- `PrefabWorld_DetachAndAttachInstance`: 떼면 `FindInstance`·`InstanceOf`가 무효, `LiveActors`가 줄고(같은 원형의 다른 인스턴스는 그대로) 목록이 옮겨진다. 일부 Actor를 지운 인스턴스(liveActors < actors)도 산 Actor만 옮긴다. 다시 넣으면 새 id, 계수·장부 칸이 되살아난다. 풀린 Actor는 `DestroyActor`가 받고 다시 넣은 뒤에는 거부한다.
- `PrefabWorld_AttachRejectsKeyInUse`: 같은 열쇠 항목이 있으면 AlreadyExists이고 detached가 그대로다. 파괴 대기 Actor면 Destroyed이고 기존 자리 계수는 그대로, 새로 만든 자리는 비운다.

PrefabEditor(`PrefabSpawnLeaseTests.cpp` — lease 장면, 편집 World):

- `PrefabWorld_DetachKeepsLeaseCopy`: lease를 쥔 자리에서 떼면 사본이 남는다. lease 없는 자리에 다시 넣으면 사본을 채운다. 다른 인스턴스가 남아도 다시 떼면 사본을 돌려받는다. 그 인스턴스가 사라져 자리가 lease를 반납해도 사본이 상주를 붙잡고 다시 넣기가 lease를 쥔다. `Acquire` 뒤 실패하면 채운 lease를 비우고 사본은 detached에 남는다.

PrefabEditor(`PrefabUnpackTests.cpp`):

- `PrefabUnpack_KeepsIdentity`: handle·이름·`entityGuid`·World Entity ID가 그대로다.
- `PrefabUnpack_OriginsBecomeDefault`: PrefabNode·InstanceAdded는 Default가 되고 ClassSubobject는 그대로다. 중첩 인스턴스 노드도 바뀐다.
- `PrefabUnpack_BakesAnchors`: 월드 행렬이 그대로이고 앵커가 없다(중첩 경로 frame root 포함).
- `PrefabUnpack_ShearRejects`: 아무것도 바뀌지 않는다.
- `PrefabUnpack_LevelSaveRoundTrip`: 저장 뒤 배치 원소가 없고 Actor가 본문에 있다. 다시 읽으면 Entity·Transform이 같다.
- `PrefabUnpack_DropsUnapplied`: 고아 항목 수가 결과에 있다.
- `PrefabUnpack_RestoreRoundTrip`: 되돌리면 항목 값·앵커·출처·목록·계수가 같고, sync 기록 byte가 풀기 전과 같다. 다시 풀기(redo) 뒤 저장 byte가 첫 풀기와 같다.
- `PrefabUnpack_RestoreRejectsDrift`: 구운 root가 움직임·앵커 있음·출처 다름·부분 트리에 Component 더함·목록 끝이 다름·Actor 파괴면 실패이고 그대로다. 어긋남을 되돌리면 되돌리기가 된다(열쇠 재사용은 `PrefabWorld_AttachRejectsKeyInUse`).
- `PrefabUnpack_RestoreRollsBackAnchorFailure`: 관찰자가 다음 Component에 앵커를 걸어 되쓰기가 실패하면 그 오류이고, 항목을 다시 떼고 출처가 Default이며 앞서 되쓴 앵커는 다시 구워진다(월드 같음). 원인을 치우면 되돌리기가 된다.
- `PrefabUnpack_RestoreRebases`: 풀어 둔 동안 원형을 다시 저장하면 Restore가 전파해 새 원형 값이다.
- `PrefabUnpack_Rejects`: 다음은 거부된다.
  - 세션 원소·null 세션
  - 편집 World가 아님(Tryout — 풀기·되돌리기)·빈 state 되돌리기
  - 낡은 id(StaleHandle)·무효 id(Unsupported)
- `PrefabUnpack_LayeredInstance`: 추가 중첩 인스턴스를 풀면 저장할 수 있다.
- `PrefabUnpack_AttachedInstance`: 부착 부모 기준 앵커를 굽고 부모는 그대로다. 부모가 본문 Actor면 풀린 뒤 저장되고, 다른 추적 인스턴스의 Component면 그 인스턴스도 풀어야 저장된다(U8).

#### 16.32.8 PF7e1 구현 메모(개정 126)

- **World**: `MoveActorsToList`는 `WorldActorLists.cpp`, 앵커 굽기·되쓰기는 `WorldComponentAnchorBake.cpp`다.
  - 굽기는 앵커 표지(`anchored_`)를 먼저 내리고 생성 setter로 relative를 쓴 뒤 표를 지운다. 쓰기가 실패하면 표지만 되돌린다(표를 다시 넣는 할당이 없다). 되쓰기는 표를 먼저 넣고(할당) 표지를 올린 뒤 쓴다. 쓰기의 Transform 효과는 `SetRelativeTransform`처럼 잡아 두었다가 한 번 낸다.
  - 쓰였는데 통지가 실패한 경우는 굽기·되쓰기가 끝났으므로 Warning 로그 뒤 성공이다. 오류로 돌려주면 Unpack은 끝난 굽기를 실패로 세고, Restore 되돌림은 그 칸을 앵커 있는 채 남긴다(`SetRelativeTransform`은 오류를 돌려주지만 여기서는 그 이유가 없다).
  - 통지 안 관찰자가 앵커를 다시 걸면(계약 위반) 굽기는 그 앵커를 지우지 않고 InvalidArgument다(표지와 표가 어긋나지 않게).
  - `MoveActorsToList`의 Level 배열 한도는 `AddReference`가 막는다(붙인 것을 떼고 그 오류).
- **Unpack은 계산한 값을 그대로 쓴다**: 2단계에서 `ComputeComponentAnchorBake`로 얻은 값을 5단계에서 `BakeComponentAnchor(component, &baked)`로 쓴다. 다시 계산하지 않으므로 되돌리기의 "relative = 구운 값" 확인이 bit로 맞는다.
- **AttachInstance의 lease 채움**: 이미 있는 사용 자리에 lease가 없고 떼기 사본이 있으면 `Acquire`가 사본을 채운다. 뒤 단계가 실패하면 그 채움도 지운다. 기존 자리는 계수가 0보다 크다는 전제다(spawn 도중에는 부르지 않는다).
- **떼기의 lease 사본**: 처음에는 계수가 0이 될 때만 사본을 떴다. 그러면 채운 lease를 다시 떼기가 돌려받지 못하고, 풀어 둔 동안 다른 인스턴스가 사라지면 되돌리기가 상주를 잃는다. 그래서 자리가 lease를 쥐면 늘 사본을 뜬다.
- **열쇠 충돌 시험**: 같은 instanceGuid로 새로 spawn하면 풀린 Actor와 Entity가 겹쳐 편입이 먼저 거부한다. 그래서 `PrefabWorld_AttachRejectsKeyInUse`는 떼어 낸 record의 열쇠를 다른 항목 열쇠로 바꿔 만든다.
- **시험이 닿지 않는 길**:
  - 쓰였는데 통지만 실패한 경우. 통지 실패는 관찰자 Resolve 오류 정도라 주입할 수 없다.
  - Restore 되돌림의 다시 떼기 실패.
  - 추적 노드가 Actor 부분 트리 밖에 있는 경우. 객체를 부분 트리 밖으로 옮기는 API가 없다.
  - 되쓰기 할당 실패. 관찰자 계약 위반 경로(`PrefabUnpack_RestoreRollsBackAnchorFailure`)가 같은 되돌림을 지난다.
- 시험: World 다섯(`WorldActorListTests.cpp` 둘, `WorldComponentAnchorBakeTests.cpp` 셋), Prefab 둘(`PrefabUnpackRecordTests.cpp`), PrefabEditor 열넷(`PrefabUnpackTests.cpp` 열셋, `PrefabSpawnLeaseTests.cpp` 하나). 회귀: Prefab 547·ComponentAnchor 7·World_Adopt 10·LevelPlacement 13.
