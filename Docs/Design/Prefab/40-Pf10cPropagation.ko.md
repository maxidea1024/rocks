# prefab 설계 — PF10c 원형 저장 뒤 전파

[목차](README.ko.md). 결정 E6과 E7([37장](37-Pf10LevelEditing.ko.md) 16.45.3절)의 세부 설계다.

#### 16.45.19 PF10c 세부 설계(2027-01-02)

**이미 있는 것.** `RebasePrefabWorldInstances`(PF7a)가 World의 추적 인스턴스를 모두 보고, 해석 키가 바뀐 것만 제자리로 고치거나 다시 펼친다. 부르는 편집기 코드는 없다. 다시 펼치기는 바꾸기 전 상태의 주소 번호(`PrefabRespawnPrepared::numbers` — 옛 handle → 번호)를 쥐고 본문의 참조를 새 객체로 다시 잇는다. 기록부 쪽은 Sparks reload가 쓰는 `BeginObjectReplace` → `RemapObjects` → `SelectionSet::Remap`이 있다. 이 절은 둘을 잇는다.

**시작.**
- `EditorLevelSession::QueuePrefabRebase()`를 더한다. prefab을 저장한 쪽이 저장에 성공한 뒤 부른다. 열린 레벨이 없거나 서비스가 없으면 아무것도 하지 않는다.
- 대기열은 표지 하나다. 저장한 prefab이 무엇인지는 받지 않는다. 바뀐 인스턴스는 해석 키 비교가 찾고, 저장한 prefab을 중첩한 다른 prefab의 인스턴스도 같은 비교로 잡힌다.
- 인스턴스를 되살린 단계(E7)도 같은 표지를 세운다: 지우기의 undo와 놓기의 redo다. 되살린 항목의 원형은 없앨 때의 것이라 키가 다르면 걸린다. 기록 단계가 따로 알리지 않는다. `PrefabWorld::RestoredInstances()`(되살린 누적 수)가 마지막 전파 때와 다르면 표지가 선 것으로 본다.

**저장하지 않은 prefab.** 편집기의 원형 공급은 연 패키지의 지금 객체로 원형을 만든다. 그래서 키 비교만으로는 저장하지 않은 다른 prefab의 편집이 레벨로 퍼진다(E6 위반).
- `PrefabRebaseOptions::isHeld(AssetId, user)`를 더한다. 새 원형을 해석하는 데 쓰인 prefab(자기, 기준, 중첩) 가운데 하나라도 참이면 그 인스턴스는 그대로 두고 결과에 `held`와 그 prefab을 적는다. 오류가 아니다.
- 서비스는 패키지가 dirty이면 참을 준다. 막은 prefab의 목록을 쥐고, 그 dirty가 풀리면(저장, 되돌리기, 닫기) 표지를 다시 세운다.

**때.** `EditorLevelSession::UpdateWorldFrame`이 `World::UpdateEditorFrame`을 부르기 **앞**에 서비스의 `Tick`을 부른다. Tick과 hook 밖이라 `Settle`이 거부하지 않는다. 새 객체의 편집 효과와 시스템 상태가 같은 프레임에 나가고, `SyncActorList`도 같은 프레임에 맞는다. 표지가 서 있고 아래가 모두 맞을 때 전파한다. 아니면 표지를 두고 다음 프레임에 본다.
- 레벨이 읽기 전용이 아니다. 읽기 전용이면 표지를 내리고 Info 한 줄을 남긴다. `RemoveSkippedObjects`가 읽기 전용을 풀면 표지를 다시 세운다.
- 기록부의 `BeginObjectReplace`가 열린다. 열린 Transaction, 끌기, 열린 편집이 있으면 `Busy`다.
- Tryout이 돌지 않는다. 세션이 `SetPrefabRebasePaused(bool)`로 알린다. 셸이 Tryout을 시작하고 끝낼 때 부른다.
- 셸이 유휴여도 돌아야 한다. `HasPendingWorldFrame`은 표지가 서 있고 지금 돌 수 있을 때도 참이다. 막힌 동안은 참이 아니다. 참이면 셸이 쉬지 못한다.

**순서.**

1. 표지를 내린다. 도는 동안 온 요청은 다음 프레임의 것이다.
2. `BeginObjectReplace`. 열지 못하면 표지를 다시 세운다.
3. `RebasePrefabWorldInstances(placements, sync, {}, {}, options, results)`. `options.replaced`와 `isHeld`를 준다.
4. 결과의 표를 합쳐 `ObjectRemapInput`을 만들고 `RemapObjects` → `SelectionSet::Remap`.
5. 고친 인스턴스가 있으면 그 Level의 패키지를 dirty로 적는다(`MarkPackages`).
6. `EndObjectReplace`.
7. 5에서 적었으면 `NoteUnrecorded`를 부른다. 구간 안에서 부르면 비우기 전의 기록부를 듣는 쪽이 본다. undo로 저장한 때까지 돌아가도 dirty가 풀리지 않는다.

- **고친 인스턴스**는 `rebased`이거나 `current != old`인 것이다. 되돌린 인스턴스는 원형이 그대로여도 객체가 새것이고, 잃은 인스턴스는 보관 배치로 간다. 앞서 펼치지 못한 배치를 이번에 펼친 것은 dirty가 아니다. 레벨에 적힌 배치가 그대로이기 때문이다.
- 한 인스턴스가 실패해도 나머지는 계속한다. 이미 부순 인스턴스의 표는 4에 넣어야 하므로 3의 오류로 중간에 돌아가지 않는다.
- 표를 만들 메모리가 모자라거나 4의 둘 중 하나가 실패하면 Sparks reload와 같게 한다: `RequestReset`, `SelectionSet::ClearReinstanced`, Error 로그. 죽은 handle을 쥔 기록을 남기지 않는다.
- 표지 저장소(`PrefabMarkStore`)는 열쇠가 `PrefabInstanceRecord::key`(레벨 인스턴스 Guid와 instanceGuid에서 나온다)와 Level이라 그대로 맞는다. 사라진 노드의 표지는 다음 저장의 수집이 버린다.

**handle 표.** `PrefabRebaseOptions::replaced`가 참이면 `PrefabRebaseResult`에 둘을 담는다.
- `replaced`: 옛 handle과 새 handle의 짝. 번호 표의 주소를 살아 있는 인스턴스에서 `FindPrefabNode`로 찾는다. 본문 참조를 다시 잇는 것과 같은 길이다. 되돌린 인스턴스도 handle이 새것이므로 담는다.
- `ended`: 짝이 없는 옛 handle. 잃은 인스턴스는 전부 여기 든다.
- 번호 표에 없는 객체가 있다. 번호는 수집이 본 객체에만 매긴다. 부수기 전에 옛 Actor마다 Outer 사슬의 객체를 모두 모아, 번호가 없는 것은 `ended`에 넣는다.
- 부수기 전에 자리를 모두 잡는다. 잡지 못하면 그 인스턴스는 부수지 않고 `OutOfMemory`다.
- 제자리로 고친 인스턴스는 비어 있다.
- "옛 Actor마다"는 부수는 목록 전체다: `record.actors`와 `addedRoots`.
- 편집기의 임시 숨김(`hiddenInEditor`)은 Actor와 World에만 있어 부순 뒤에는 읽을 수 없다. 부수기 전에 숨긴 Actor를 모으고, 짝인 새 Actor에 다시 건다. 되돌린 인스턴스도 같다.

**끝난 참조.** 지금 `SubtreeRecord`, `AttachRecord`, `RootRecord`와 `PlacedPrefabRecord`의 안쪽 부착 기록은 끝난 객체를 만나면 `Destroyed`를 내고 기록부 전체가 비워진다(`PlacedPrefabSnapshot`의 import는 이미 null이 된다). 원형에서 노드 하나를 빼는 것은 흔한 일이므로 이렇게 바꾼다.

| 끝난 것 | 바꿈 |
|---|---|
| 없음 쪽 항목의 스냅샷 import | 형을 쥔 채 null로 바꾼다. 그 참조만 비운 채 되살아난다 |
| 없음 쪽 항목의 부착 부모(부모 없이 없앤 child) | `before`를 부모 없음과 `after.relative`로 바꾼다. 없애기 직전의 World 자리가 거기에 있다. shear로 World 값을 얻지 못했던 child는 상대 값 그대로다 |
| 산 child의 부착 기록에서 child, `before` 부모, `after` 부모 중 하나 | 그 항목을 뺀다. null 부모는 "떼기"라서 바꿔 두면 undo가 child를 떼어 낸다 |
| 루트 바꾸기의 Actor, `before` 루트, `after` 루트 중 하나 | 그 기록을 뺀다 |
| 있음 쪽 항목의 루트(인스턴스 안에 더한 Component) | 그 항목을 뺀다 |
| 없음 쪽 항목의 owner가 끝났거나 새 객체로 바뀜 | 그 항목을 뺀다. 붙잡은 슬롯은 (Outer, 이름)으로 맞추므로 새 Outer 아래에서 되살릴 수 없다 |
| Level | 그대로 기록부를 비운다 |

- **import의 형.** `LoadObjectGraph`는 죽은 강한 import를 거부하고, 형이 없는 null import도 거부한다. 그래서 `SubtreeEntry`의 import는 `PlacedPrefabSnapshot`처럼 `{target, type, nativeType, strong}`을 쥔다. `World::RestoreActor`와 `RestoreComponent`는 import마다의 형을 선택으로 받아(`WorldRestoreLoaded::importTypes`) `LoadObjectGraph`에 넘긴다. 형을 준 null import는 빈 참조로 읽는다. 푸는 규칙은 `SnapshotImports`로 옮겨 둘이 함께 쓴다. 알리지 않았는데 죽어 있는 강한 대상은 `SubtreeRecord`에서는 지금처럼 실패다. 다른 기록이 그 객체를 되살린 뒤 다시 할 수 있다.
- **미리 보기.** 뺀 항목의 노드는 다른 기록에도 있다. 더한 Component의 삭제를 빼면, 앞 단계의 참조 끊기에는 그 Component가 옛 값으로 남고 더 앞의 추가 기록에도 루트로 남는다. 그래서 `RemapObjects`는 본 걷기 앞에 단계마다 `CollectDropped`를 묻는다. 뺄 항목의 노드를 `ended`에 더하고, 더 늘지 않을 때까지 되풀이한다. 본 걷기는 넓힌 표로 한 번 한다. 선택은 산 객체만 쥐므로 원래 표로 충분하다.
- **빈 단계.** 항목이 모두 빠진 단계는 그대로 두고 `HasEffect()`가 거짓을 낸다. 지금의 `DropNoEffect`가 그런 Transaction을 dirty 인계까지 맞춰 지운다. 단계를 빼면 `HasNoEffect`가 빈 Transaction을 알아보지 못한다.
- 항목을 빼면 그 편집은 되돌릴 수 없다. 기록부가 통째로 비는 것보다 낫다. 뺀 수를 `ObjectRemapOutcome`에 더하고 Warning 한 번에 적는다.
- **Sparks reload에도 걸린다.** 형이 사라진 객체의 기록이 그 항목만 빠진다. [Strata 15장](../RocksStrata/15-Transactions.ko.md) 15.13절의 "비움" 규칙과 로그 문구, 그 규칙을 보던 시험(`EndedRootResets`, `DestroyedComponentOwnerReplacedResets`)을 함께 고친다.
- 지형과 선언 하위 객체의 단계(`TerrainRectChangeStep`, `AssetSubobjectStep`)는 그대로 비운다. 둘 다 prefab 노드를 대상으로 삼지 않는다. 지형 도구는 인스턴스의 지형을 고치지 않고([16.45.16절](38-Pf10Stages.ko.md)), `AssetSubobjectStep`은 에셋 패키지의 객체만 다룬다.

**저장 안 한 편집.** 전파 앞의 값 편집은 기록(Capture)에 override로 담겨 새 객체에 적용된다. 그 편집의 undo는 표로 이어진 새 객체에 옛 값을 쓴다. 옛 값이 새 원형과 다르면 저장이 override로 잡는다(16.45.7절 "제자리 갱신"과 같다).

**알림.** 인스턴스마다 실패는 `PlacedPrefabIssue`로 모아 `EditorLevelSession::PrefabRebaseIssues`가 준다. 저장 진단(`PlacedPrefabIssues`)과 나눈다. 저장할 때마다 비워지는 목록이라 섞으면 사라진다. 편집기 알림은 Strata 몫이다(PF10e).

**단계.**

| 단계 | 내용 |
|---|---|
| PF10c1 | 끝난 참조: import의 형, 미리 보기, 기록 단계의 바꿈, Strata 15.13절과 시험 |
| PF10c2 | 전파 결과의 handle 표, 임시 숨김, `isHeld`(`PrefabEditor`)와 시험 |
| PF10c3 | 서비스의 대기열과 순서, 세션 API, 되살린 뒤 맞추기(E7), 만남 시험 |

**시험.** 16.45.10절의 전파 줄과 아래다.
- 표: 같은 prefab을 두 번 중첩, 사용자가 더한 노드, 노드 안의 하위 객체, 되돌린 인스턴스, 잃은 인스턴스, 모든 할당 자리의 실패.
- 기록: 값 편집 → 다시 펼침 → undo·redo, 더한 Component → 다시 펼침 → undo, 사라진 노드의 기록 뒤에 남은 다른 기록의 undo.
- 때: 열린 Transaction, 끌기, Tryout, 읽기 전용 레벨, 전파 중에 온 요청.
- 끝난 참조: 강한 import와 weak import가 각각 끝난 뒤의 undo, 더한 Component의 추가·편집·삭제가 섞인 기록의 undo와 redo, 산 child의 부모가 끝남, 루트가 끝남, 항목이 모두 빠진 Transaction.
- 저장하지 않은 prefab: 다른 prefab이 dirty인 동안 그 인스턴스가 그대로인지, 저장·되돌리기·닫기 뒤에 맞춰지는지.
- 확인할 것: 제자리 갱신의 쓰기가 사용자 override 표지로 잡히지 않는지, 인스턴스 노드에 붙은 바깥 Actor가 다시 펼친 뒤에도 붙어 있는지, 셸이 유휴일 때도 도는지, Remap 실패 뒤 기록부가 비는지.
- 만남: 놓기 → 전파 → undo → redo, 지우기 → 저장 → undo → 다음 프레임, 레벨 dirty.
