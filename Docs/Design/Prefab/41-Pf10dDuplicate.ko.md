# prefab 설계 — PF10d 인스턴스 복제

[목차](README.ko.md). [37장](37-Pf10LevelEditing.ko.md) 16.45.6절의 세부 설계다. 보통 Actor의 복제는 [RocksStrata 59장](../RocksStrata/59-ActorDuplicate.ko.md)이 정한다.

#### 16.45.20 PF10d 세부 설계(2027-01-02)

상태: 초안이다. 교차 검증 앞이다.

**이미 있는 것.**
- `DuplicatePrefabPlacement`(PF5g2)는 인스턴스 하나를 떠서 바로 놓는다. 뜨기와 놓기 사이에 끼어들 자리가 없어, 함께 복제하는 다른 것을 가리키는 `SoftEntityId`를 고칠 수 없다.
- `ActorDuplicator`는 보통 Actor를 그래프 하나로 복제한다. 사본 밖을 가리키는 참조는 import 목록에 모인다.
- `PrefabPlacementRemapHook`은 배치 하나의 Entity 대응을 내고(`derive`) override 안의 값을 고친다(`apply`). 중첩과 더한 노드까지 본다.
- `PlacedPrefabRecord`의 `Place`가 놓은 인스턴스의 undo와 redo를 맡는다.

**함수는 그대로다.** `DuplicateActorsRecorded`가 인스턴스의 Actor도 받는다. 인스턴스의 Actor 하나는 인스턴스 전체를 뜻한다(E3). `copies`는 소스 자리마다 하나이고, 인스턴스의 Actor면 사본에서 같은 주소의 Actor다. 같은 인스턴스의 Actor가 여럿이어도 사본 인스턴스는 하나다.

**순서.** 실패할 수 있는 읽기를 앞에 모은다. 5까지는 World를 바꾸지 않는다.

1. `SplitPlacedActors`로 보통 Actor와 인스턴스를 나눈다. 보통 Actor에는 지금처럼 일부(`AppendDuplicateParts`)를 더한다.
2. 거부할 것을 모두 본다(아래 표). Level마다 배치 수의 한도도 여기서 본다.
3. `ActorDuplicator::Plan`. 보통 Actor의 새 `entityGuid`가 여기서 나온다.
4. 인스턴스마다 `CapturePrefabPlacement`로 지금 상태를 뜬다. 새 `instanceGuid`를 주고 `entityFrame`을 비운다.
5. Entity 대응표를 만들고 뜬 기록의 override를 고친다.
6. 인스턴스를 놓는다. 노드의 옛 handle과 새 handle의 표를 만든다.
7. 보통 Actor를 만든다(`Create`, `Place`, `Finish`). import와 밖의 부모는 6의 표로 바꾼다.
8. 명시 표지를 옮기고, 짝을 `NoteCopies`로 남기고, 인스턴스 기록과 Actor 기록을 차례로 넣는다.

3은 지금 코드에서 모두 읽기라 앞으로 옮겨도 된다. 6이 7보다 앞이라 인스턴스를 가리키는 강한 참조의 대상이 이미 있다. undo는 거꾸로라 보통 Actor가 먼저 사라진다.

**대응표.** 넣는 값은 세 가지다.

| 소스 | 옛 값 | 새 값 |
|---|---|---|
| 보통 Actor | Level 안의 `entityGuid`, World 안의 ID | `newId`, 레벨 인스턴스면 거기서 유도한 값 |
| 인스턴스의 노드 | `PrefabInstanceEntity(옛 instanceGuid, 옛 entityFrame, e)` | `DerivePrefabEntityId(새 instanceGuid, e)` |
| 인스턴스의 노드(레벨 인스턴스 안) | 위의 값에서 유도한 World 안의 ID | 새 값에서 유도한 ID |

- 지역 값은 같은 Level의 소스에만 쓴다. 두 Level이 같은 에셋의 레벨 인스턴스면 지역 값이 겹치기 때문이다. 겹치면 지역 값이 앞선다(`World::Resolve`와 같다). `ActorDuplicator::RemapEntityIds`의 지금 규칙이다.
- 그래서 표는 Level마다 하나이고, 보통 Actor와 인스턴스의 override가 함께 쓴다.
- 객체 참조는 표가 아니라 handle로 바꾼다. 사본 밖의 대상 가운데 6의 표에 있는 것만 바꾼다. 인스턴스의 노드를 `Transient`로 빼는 일은 없다. 모두 인스턴스 기록이 나른다.

**원형은 소스의 것을 쓴다.** `SpawnPrefabPlacement`는 편집기의 공급에 원형을 다시 묻고, 공급은 열어 둔 패키지의 지금 객체로 만든다. prefab을 고치고 저장하지 않았으면 소스는 옛 모양인데 사본만 새 모양이 된다. 저장하지 않은 prefab은 퍼지지 않는다는 규칙(16.45.19절)과 어긋난다. 그래서 소스 기록의 원형(`PrefabInstanceRecord::archetype`)과 lease로 펼치는 길을 `PrefabLevelPlacements`에 더한다. prefab을 저장하면 소스와 사본이 같은 전파에서 함께 바뀐다.

**자리.**
- 인스턴스는 언제나 `offset`만큼 옮긴다. 밖에 붙은 인스턴스는 뜰 수 없어 거부하므로 부모의 이동을 두 번 받지 않는다. 더하는 것은 World 좌표이고, 그 뒤 레벨 좌표로 바꿔 적는다.
- 함께 복제하는 인스턴스의 component에 붙은 보통 Actor는 사본 인스턴스의 같은 component에 붙인다. 이때 그 Actor는 옮기지 않는다. 지금의 `parentNode == NotCopied`만 보면 부모와 함께 한 번, 스스로 한 번 옮겨진다. 판정을 "부모의 사본이 없음"으로 바꾼다.
- 복제하지 않는 인스턴스에 붙은 보통 Actor는 지금처럼 같은 부모에 붙고 옮긴다.

**이름과 폴더.** `folderId`는 그대로 옮긴다. `label`이 비었으면 사본도 비운다. 놓을 때와 같다. 비어 있지 않으면 겹치지 않는 이름을 짓는다. `ActorLabelSet`이 배치의 이름도 모으게 해서 보통 Actor와 배치가 서로 겹치지 않는다. 받은 차례로 짓는다.

**`OnDuplicated`는 인스턴스의 객체에 부르지 않는다.** 이 hook은 복제하면 새 값이어야 하는 Guid를 바꾼다. 인스턴스에서 부르면 그 값이 override가 되어, prefab을 고쳐도 따라오지 않는다. 같은 prefab을 두 번 놓아도 그 값은 같으므로, 그런 클래스는 이미 prefab 안에서 겹쳐도 되어야 한다. 사본은 한 번 더 놓은 것과 같게 둔다. 보통 Actor의 hook은 지금처럼 부르고, context에는 보통 Actor의 짝만 든다.

**명시 표지(E9).** 표지의 주소는 노드 주소라 사본에서도 같다. 놓은 뒤 `PrefabMarkStore::Acquire`로 사본의 칸을 만들고 소스의 표지를 더한다. 표지는 열쇠로 이어지므로 undo와 redo의 단계는 필요 없다.

**거부.** 하나라도 거부면 아무것도 만들지 않는다(STD423). 명령은 `PlanActorDuplicate`가 먼저 거르고 까닭을 알린다.

| 경우 | 처리 |
|---|---|
| 편집 세션이 연 인스턴스 | `Unsupported`, `BeingEdited` |
| 밖의 Actor에 붙은 인스턴스, 밖의 객체를 가리키는 인스턴스 | `Unsupported`, `Attachment`나 `OutsideReference` |
| 추적하지 않는 인스턴스, 서비스가 없는 World | `Unsupported` |
| 읽기 전용 레벨 | `Unsupported`, `ReadOnlyLevel` |
| Level의 배치 수 한도 | `CapacityExceeded` |
| 보통 Actor의 일부가 인스턴스의 Actor | `Unsupported`. 지금과 같다 |
| 펼치지 못한 배치 | Actor가 없어 목록에 들 수 없다 |

- `ActorDuplicateRefusal::PrefabInstance`는 "복제할 수 없는 인스턴스"로 뜻이 좁아진다. 까닭은 `PlacedPrefabRefusal`로 함께 준다. 화면의 알림 글은 Strata가 고친다.
- `CheckActorDuplicate`는 기록을 뜨지 않는다. 밖을 가리키는 값은 뜰 때에야 나오므로, 그 거부는 복제할 때 나온다.

**실패와 되돌리기.**
- 5까지의 실패는 지울 것이 없다.
- 6에서 실패하면 놓은 인스턴스를 모두 없앤다(`PlacedPrefabRecord::Discard`). 7에서 실패하면 만든 Actor를 먼저 지우고 인스턴스를 없앤다.
- 기록 자리 둘을 1 앞에서 잡는다. 인스턴스의 기록이 들어간 뒤 Actor의 기록이 실패하면(hook이 Transaction을 닫음) 둘 다 없애고 오류를 낸다. 이미 들어간 단계는 뺄 수 없지만, 없는 인스턴스를 없애는 undo는 아무것도 하지 않는다.
- 보통 Actor가 없으면 인스턴스 기록만, 인스턴스가 없으면 Actor 기록만 넣는다. 인스턴스가 없을 때의 결과와 단계 수는 지금과 같다.

**단계.**

| 단계 | 하는 일 |
|---|---|
| PF10d1 | 소스의 원형으로 펼치는 길, 뜨기와 놓기를 나눈 함수(PrefabEditor), 노드의 짝 |
| PF10d2 | 대응표와 `ActorDuplicator`의 밖 참조, 밖 부모, 이동 판정 |
| PF10d3 | `DuplicateActorsRecorded`, 검사, 이름, 표지, 기록 |
| PF10d4 | `WorldCommands`와 LevelEditor의 거르기. 알림 글은 Strata에 넘긴다 |

**시험.**

| 묶음 | 보는 것 |
|---|---|
| 하나 | 사본의 override, 더한 노드, 지운 노드, 중첩이 소스와 같다. 새 열쇠와 새 Entity ID다. 저장하고 다시 열어도 같다 |
| 여럿 | 같은 인스턴스의 Actor 둘을 고르면 사본은 하나이고 `copies`가 저마다의 짝을 준다 |
| 참조 | 보통 → 인스턴스(강한 참조, weak, `SoftEntityId`), 인스턴스 → 보통, 인스턴스 → 인스턴스, 목록에 없는 대상은 그대로 |
| Level | 옮겨 놓은 Level, 레벨 인스턴스, 같은 에셋의 레벨 인스턴스 둘, `entityFrame`이 있는 인스턴스 |
| 자리 | 인스턴스에 붙은 보통 Actor가 한 번만 옮겨진다. 부모를 복제하지 않으면 스스로 옮겨진다 |
| 원형 | 저장하지 않은 prefab의 사본이 소스와 같은 모양이고, 저장하면 둘 다 바뀐다 |
| 표지 | 원형과 같은 값의 명시 override가 사본에도 남고 redo 뒤에도 남는다 |
| 되돌리기 | 섞인 목록의 undo와 redo가 같은 handle을 주고, 참조와 부착이 이어진다 |
| 실패 | 거부마다 World가 그대로다. 할당 실패를 자리마다 일으켜도 반쯤 만든 사본이 없다 |

**수치.** 인스턴스 1,000개의 복제, undo, redo 시간과 기록 메모리를 Development에서 잰다.
