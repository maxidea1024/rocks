# prefab 설계 — PF10d 인스턴스 복제

[목차](README.ko.md). [37장](37-Pf10LevelEditing.ko.md) 16.45.6절의 세부 설계다. 보통 Actor의 복제는 [RocksStrata 59장](../RocksStrata/59-ActorDuplicate.ko.md)이 정한다.

#### 16.45.20 PF10d 세부 설계(2027-01-02)

상태: PF10d1–PF10d4의 코드와 시험을 썼다. 아직 빌드하지 않았다(2027-01-02). 교차 검증에서 바뀐 것은 이 절의 끝에 있다.

**이미 있는 것.**
- `DuplicatePrefabPlacement`(PF5g2)는 인스턴스 하나를 떠서 바로 놓는다. 뜨기와 놓기 사이에 끼어들 자리가 없어, 함께 복제하는 다른 것을 가리키는 `SoftEntityId`를 고칠 수 없다.
- `ActorDuplicator`는 보통 Actor를 그래프 하나로 복제한다. 사본 밖을 가리키는 참조는 import 목록에 모인다.
- `PrefabPlacementRemapHook`은 배치 하나의 Entity 대응을 내고(`derive`) override 안의 값을 고친다(`apply`). `derive`는 지금 열린 `PrefabAsset`을 훑으므로 여기서는 쓰지 않는다.
- `PlacedPrefabRecord`의 `Place`가 놓은 인스턴스의 undo와 redo를 맡는다.

**함수는 그대로다.** `DuplicateActorsRecorded`가 인스턴스의 Actor도 받는다. 인스턴스의 Actor 하나는 인스턴스 전체를 뜻한다(E3). `copies`는 소스 자리마다 하나이고, 인스턴스의 Actor면 사본에서 같은 주소의 Actor다. 같은 인스턴스의 Actor가 여럿이어도 사본 인스턴스는 하나다.

**순서.** 실패할 수 있는 읽기를 앞에 모은다. 5까지는 World를 바꾸지 않는다.

1. 보통 Actor와 인스턴스를 나눈다. 보통 Actor에는 지금처럼 일부(`AppendDuplicateParts`)를 더한다. 인스턴스의 Actor에는 부르지 않는다.
2. 거부할 것을 모두 본다(아래 표). 필요한 수만큼 기록 자리를 잡는다.
3. 인스턴스마다 `CapturePrefabPlacementCopy`로 지금 상태를 뜬다. 새 `instanceGuid`를 주고 `entityFrame`을 비운다. 놓기가 추적 표를 키우면 기록 포인터가 낡으므로 원형과 Level도 여기서 복사한다.
4. `ActorDuplicator::Plan`. 보통 Actor의 새 `entityGuid`가 여기서 나온다. 이름은 짓지 않는다. 붙은 보통 Actor를 옮길지는 부모의 사본이 생기는지에 달렸으므로 3이 앞이다.
5. Entity 대응표를 만들고 뜬 기록의 override를 고친다. 받은 차례로 이름을 모두 짓는다.
6. 인스턴스를 놓는다. 노드의 옛 handle과 새 handle의 표를 만든다.
7. 보통 Actor를 만든다(`Create`, `Place`, `Finish`). import와 밖의 부모는 6의 표로 바꾼다.
8. 짝을 `NoteCopies`로 남긴다. 두 기록을 모두 만들고 검사한 뒤 인스턴스 기록, Actor 기록 차례로 넣는다.

6이 7보다 앞이라 인스턴스를 가리키는 강한 참조의 대상이 이미 있다. undo는 거꾸로라 보통 Actor가 먼저 사라진다. 인스턴스의 등록 hook은 아직 없는 보통 사본을 찾지 못할 수 있다. `SoftEntityId`는 쓸 때 푸는 값이고, 레벨을 열 때도 차례를 믿을 수 없으므로 이미 있는 약속이다.

**대응표.** 넣는 값은 세 가지다.

| 소스 | 옛 값 | 새 값 |
|---|---|---|
| 보통 Actor | Level 안의 `entityGuid`, World 안의 ID | `newId`, 레벨 인스턴스면 거기서 유도한 값 |
| 인스턴스의 노드 | `PrefabInstanceEntity(옛 instanceGuid, 옛 entityFrame, e)` | `DerivePrefabEntityId(새 instanceGuid, e)` |
| 인스턴스의 노드(레벨 인스턴스 안) | 위의 값에서 유도한 World 안의 ID | 새 값에서 유도한 ID |

- 지역 값은 같은 Level의 소스에만 쓴다. 두 Level이 같은 에셋의 레벨 인스턴스면 지역 값이 겹치기 때문이다. 겹치면 지역 값이 앞선다(`World::Resolve`와 같다). `ActorDuplicator::RemapEntityIds`의 지금 규칙이다.
- 그래서 표는 Level마다 하나이고, 보통 Actor와 인스턴스의 override가 함께 쓴다.
- 인스턴스의 값 `e`는 소스 기록의 원형(`record.archetype`)의 노드, 더한 노드, `overrides.addresses`에서 낸다. 열어 둔 prefab에서 지운 노드도 소스에는 있으므로 빠지지 않는다.
- 객체 참조는 표가 아니라 handle로 바꾼다. 사본 밖의 대상 가운데 6의 표에 있는 것만 바꾼다.
- 저장하지 않는 객체는 뜬 기록에 없어 짝이 없다. 복제하는 인스턴스 안인데 짝이 없는 대상이면 참조는 비우고, 부모는 짝이 있는 가장 가까운 조상으로 하며 World 자리를 지킨다. 보통 Actor에서 뺀 객체의 규칙과 같다. 고른 Actor에 짝이 없으면 거부한다.
- `ChildActorComponent`가 만든 자식 Actor([EngineRuntime 47장](../EngineRuntime/47-ChildActor.ko.md))는 복제하지 않는다. 사본의 컴포넌트가 새로 만든다. 자식에 붙어 있던 것은 가장 바깥 자식을 만든 컴포넌트(복제하면 그 사본)에 붙고 World 자리를 지킨다. socket은 비운다. 47.8절에서 편집이 붙이는 자리와 같다.
- 함께 복제하는 컴포넌트의 자식을 가리키던 참조는 비운다. 그대로 두면 사본이 소스의 자식에 매인다. 복제하지 않는 컴포넌트의 자식을 가리키던 참조는 밖을 가리키는 참조와 같이 그대로다. 인스턴스가 자식을 가리키면 뜰 수 없어 거부한다(`OutsideReference`). 어느 쪽이든 레벨이 저장하지 못하는 참조다. 자식에 주소가 생기면(CHA4) 사본의 자식으로 잇는다.

**원형은 소스의 것을 쓴다.** `SpawnPrefabPlacement`는 편집기의 공급에 원형을 다시 묻고, 공급은 열어 둔 패키지의 지금 객체로 만든다. prefab을 고치고 저장하지 않았으면 소스는 옛 모양인데 사본만 새 모양이 된다. 저장하지 않은 prefab은 퍼지지 않는다는 규칙(16.45.19절)과 어긋난다. 그래서 소스 기록의 원형(`PrefabInstanceRecord::archetype`)으로 펼치는 길을 `PrefabLevelPlacements`에 더한다. 이 원형은 배치의 층까지 쌓은 것이라 층을 다시 쌓지 않는다. prefab을 저장하면 소스와 사본이 같은 전파에서 함께 바뀐다. 스크립트 재생성이 노드를 잃은 인스턴스(`lostNodes`)는 옛 원형으로 펼치면 잃은 노드가 돌아올 수 있으므로 지금처럼 다시 묻는다. UE는 붙여 넣은 Level Instance를 에셋에서 다시 읽는다. 여기는 전파 규칙 때문에 다르게 한다.

**자리.**
- 인스턴스는 언제나 `offset`만큼 옮긴다. 밖에 붙은 인스턴스는 거부하므로 부모의 이동을 두 번 받지 않는다. 더하는 것은 World 좌표이고, 그 뒤 레벨 좌표로 바꿔 적는다.
- 함께 복제하는 인스턴스의 component에 붙은 보통 Actor는 사본 인스턴스의 같은 component에 붙인다. 이때 그 Actor는 옮기지 않는다. 지금의 `parentNode == NotCopied`만 보면 부모와 함께 한 번, 스스로 한 번 옮겨진다. 판정을 "부모의 사본이 없거나, 루트의 위치가 절대 값임"으로 바꾼다.
- 복제하지 않는 인스턴스에 붙은 보통 Actor는 지금처럼 같은 부모에 붙고 옮긴다.

**이름과 폴더.** `folderId`는 그대로 옮긴다. `label`이 비었으면 사본도 비운다. 놓을 때와 같다. 비어 있지 않으면 겹치지 않는 이름을 짓는다. `ActorLabelSet`이 배치의 이름도 모으게 해서 보통 Actor와 배치가 서로 겹치지 않는다. 지금은 `Plan`이 이름을 지으므로, 밖으로 빼서 받은 차례로 한 번에 짓는다.

**숨김과 선택.** 사본은 보인다. 보통 Actor와 같다. 명령이 고르는 것은 `copies`다. 인스턴스의 Actor 하나를 골랐으면 사본에서도 그 짝 하나가 선택된다.

**`OnDuplicated`는 인스턴스의 객체에 부르지 않는다.** 이 hook은 복제하면 새 값이어야 하는 Guid를 바꾼다. 인스턴스에서 부르면 그 값이 override가 되어 prefab을 고쳐도 따라오지 않는다. 사본은 한 번 더 놓은 것과 같게 둔다.

그러면 맞지 않는 경우가 하나 있다. 지형의 사본은 edit layer의 Guid를 새로 받고, 지형을 가리키는 patch와 brush는 이 hook에서 layer를 따라간다. 인스턴스 안의 patch는 지형만 사본으로 바뀌고 layer는 옛 값이라 없는 layer를 가리킨다. 그래서 `Actor`에 `RenewsDuplicateIds()`를 더한다(기본 거짓, `Terrain`은 참). 참인 Actor를 함께 복제하는데 인스턴스의 override나 더한 노드가 그것을 가리키면 거부한다. 따로 복제하면 된다.

**명시 표지(E9).** 옮기는 단계가 없다. 뜬 기록은 명시 override를 이미 담고, `PrefabMarkStore::Acquire`가 처음 물을 때 그 override로 칸을 채운다.

**거부.** 하나라도 거부면 아무것도 만들지 않는다(STD423). 명령은 `PlanActorDuplicate`가 먼저 거르고 까닭을 알린다.

| 경우 | 처리 |
|---|---|
| 루트가 밖의 Actor에 붙은 인스턴스. 놓을 때의 부모가 아니라 지금의 부모를 본다 | `Unsupported`, `Attachment` |
| 밖의 객체를 가리키는 인스턴스 | `Unsupported`, `OutsideReference` |
| 뜨면 값을 잃는 인스턴스(더한 노드의 이벤트 연결, 바꾼 루트, 뗀 루트) | `Unsupported`, `NotSaveable`(새 값) |
| 새 Guid를 받는 Actor를 함께 복제하며 가리키는 인스턴스 | `Unsupported`, `OutsideReference` |
| 추적하지 않는 인스턴스, 서비스가 없는 World | `Unsupported` |
| 인스턴스가 읽기 전용 레벨에 있음 | `Unsupported`. `DuplicateActorsRecorded`만 본다. `PlanActorDuplicate`는 기록을 받지 않아 패키지 상태를 모른다 |
| Level의 배치 수 한도 | `CapacityExceeded` |
| 보통 Actor의 일부가 인스턴스의 Actor | `Unsupported`. 지금과 같다 |
| 펼치지 못한 배치 | Actor가 없어 목록에 들 수 없다 |

- 보통 Actor만 있는 목록은 지금과 같은 것을 본다. 읽기 전용 검사를 새로 걸지 않는다.
- `ActorDuplicateRefusal::PrefabInstance`는 "복제할 수 없는 인스턴스"로 뜻이 좁아진다. 까닭은 `PlacedPrefabRefusal`로 함께 준다. 화면의 알림 글은 Strata가 고친다.
- 일부의 검사는 `CheckActorDuplicate`에 기대지 않고 `IsPlacedPrefabObject`로 따로 한다. 기대면 인스턴스에 `None`을 준 뒤 일부인 인스턴스 Actor가 보통 Actor로 복제된다.
- 지형 brush의 복제(`TerrainScriptBrushEditing`)는 인스턴스의 brush를 지금처럼 거부한다. brush 하나를 더하려는 명령이 인스턴스를 통째로 늘리면 안 된다.
- `PlanActorDuplicate`는 값을 뜨는 검사까지 한다. 뜰 때에야 나오는 거부도 명령이 시작하기 전에 알 수 있다. 메뉴의 켜짐은 지금처럼 이 함수를 부르지 않는다.
- 편집 세션이 연 인스턴스를 가르는 소스는 아직 없다. 레벨의 인스턴스를 세션이 직접 여는 길이 생기는 PF10e에서 정한다.

**실패와 되돌리기.**
- 5까지의 실패는 지울 것이 없다.
- 6에서 실패하면 놓은 인스턴스를 모두 없앤다(`PlacedPrefabRecord::Discard`). 7에서 실패하면 만든 Actor를 먼저 지우고 인스턴스를 없앤다.
- 8은 `RecordedDelete::MakeRecords`처럼 두 기록을 만들고 검사(`CheckRootLinks`)한 뒤에 넣는다. 만들지 못하면 7과 같다.
- 인스턴스의 기록이 들어간 뒤 Actor의 기록이 실패하면(hook이 Transaction을 닫음) 둘 다 없애고 오류를 낸다. 이미 들어간 단계는 뺄 수 없다. 그 undo는 World를 바꾸지 않고 Warning을 남긴다.
- 기록 자리는 넣을 기록의 수만 잡는다. 보통 Actor가 없으면 인스턴스 기록만, 인스턴스가 없으면 Actor 기록만 넣는다. 인스턴스가 없을 때의 결과와 단계 수는 지금과 같다.

**끌어서 복제(Alt).** 기즈모는 제자리에 복제한 뒤 사본의 루트 component를 옮긴다. 인스턴스를 그렇게 옮기면 자리가 override가 된다. 인스턴스를 통째로 옮기는 `PlacedPrefabMove`를 기즈모에 잇는 것은 PF10e다. 그때까지 기즈모는 지금처럼 인스턴스가 든 선택의 끌어서 복제를 하지 않는다. `ActorDuplicatePlan`에 인스턴스가 들었는지를 적어 기즈모가 본다. Ctrl+D와 메뉴의 복제는 된다.

**단계.**

| 단계 | 하는 일 |
|---|---|
| PF10d1 | 소스의 원형으로 펼치는 길, 뜨기와 놓기를 나눈 함수(PrefabEditor), 노드의 짝 |
| PF10d2 | 대응표와 `ActorDuplicator`의 밖 참조, 밖 부모, 이동 판정 |
| PF10d3 | `DuplicateActorsRecorded`, 검사, 이름, 기록 |
| PF10d4 | `WorldCommands`, `PlanActorDuplicate`, 기즈모와 지형 brush의 거르기. 알림 글은 Strata에 넘긴다 |

**시험.**

| 묶음 | 보는 것 |
|---|---|
| 하나 | 사본의 override, 더한 노드, 지운 노드, 중첩이 소스와 같다. 새 열쇠와 새 Entity ID다. 저장하고 다시 열어도 같다 |
| 여럿 | 같은 인스턴스의 Actor 둘을 고르면 사본은 하나이고 `copies`가 저마다의 짝을 준다 |
| 참조 | 보통 → 인스턴스(강한 참조, weak, `SoftEntityId`), 인스턴스 → 보통, 인스턴스 → 인스턴스, 목록에 없는 대상은 그대로 |
| Level | 옮겨 놓은 Level, 레벨 인스턴스, 같은 에셋의 레벨 인스턴스 둘, `entityFrame`이 있는 인스턴스 |
| 자리 | 인스턴스에 붙은 보통 Actor가 한 번만 옮겨진다. 부모를 복제하지 않거나 위치가 절대 값이면 스스로 옮겨진다 |
| 빠지는 객체 | 저장하지 않는 더한 component를 가리키던 참조는 비고, 거기 붙은 Actor는 그 위의 부모에 붙는다 |
| 자식 Actor | 사본이 자식을 새로 만든다. 자식에 붙은 Actor는 컴포넌트의 사본에 붙고, 자식을 가리키던 참조는 빈다. undo와 redo 뒤에도 같다 |
| 원형 | 저장하지 않은 prefab의 사본이 소스와 같은 모양이고, 저장하면 둘 다 바뀐다. prefab에서 지운 노드를 가리키던 참조도 사본을 가리킨다 |
| 표지 | 원형과 같은 값의 명시 override가 사본에도 남고 redo 뒤에도 남는다 |
| 되돌리기 | 섞인 목록의 undo와 redo가 같은 handle을 주고, 참조와 부착이 이어진다 |
| 실패 | 거부마다 World가 그대로다. 할당 실패를 자리마다 일으켜도 반쯤 만든 사본이 없다 |

`PlacedPrefabDuplicateTests.cpp`와 `PrefabPlacementCopyTests.cpp`에 있다. 표지는 `PlacedPrefabMarkTests.cpp`가 본다. 기즈모와 지형 brush의 거르기는 장부의 칸만 채운 흉내로 본다(`LevelViewportGizmoDuplicateTests.cpp`, `TerrainScriptBrushEditingTests.cpp`). 지형처럼 새 Guid를 받는 Actor와 함께 복제하는 거부는 아직 시험이 없다.

**수치.** 인스턴스 1,000개의 복제, undo, redo 시간과 기록 메모리를 Development에서 잰다.

**교차 검증에서 바뀐 것.**

| 처음 | 고친 것 |
|---|---|
| 대응표를 `PrefabPlacementRemapHook::derive`로 만든다 | 소스 기록의 원형으로 만든다 |
| 밖에 붙은 인스턴스는 뜰 수 없다 | 놓을 때의 부모만 본다. 지금의 부모를 따로 본다 |
| 인스턴스의 노드는 모두 기록이 나른다 | 저장하지 않는 객체는 빠진다. 참조와 부모의 규칙을 정했다 |
| 기록은 하나씩 만들어 넣는다 | 둘을 만들고 검사한 뒤 넣는다 |
| 명시 표지를 옮긴다 | 뜬 override가 이미 담는다 |
| 부모의 사본이 없으면 옮긴다 | 위치가 절대 값인 루트도 옮긴다 |
| 정하지 않음 | 지형을 가리키는 인스턴스, 일부의 검사, 값을 잃는 뜨기, 끌어서 복제, 숨김과 선택 |
