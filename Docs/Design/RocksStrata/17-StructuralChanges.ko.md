## 17. 구조 변경 Transaction(ST4c 상세 설계)

15장 Transaction에 World 구조 변경을 더한다. 대상 연산은 Actor 생성·삭제, Component 추가·삭제, 부모 바꾸기다. 15.4절·15.6절이 ST4c로 미룬 두 가지도 여기서 정한다. 하나는 강한 참조 기록(15.6 (c))이고, 다른 하나는 삭제 취소로 다시 만든 객체의 handle(15.6 (e))이다.

상태: 개정 27(2027-01-01 — 17.11절 ST4c3a4). 개정 24(2026-12-29 — 17.8절 스냅샷 예산 256 MiB, 혼자서 넘은 Transaction을 버릴 때 Warning, Terrain 19.4절). 개정 23(2026-12-16 — 17.9절 일반 하위 객체 진입점, 세부는 40장 40.13절 SO1). 개정 22(2026-12-16 — 17.5절 부가 byte는 등록 전에 읽음, 40장 개정 7). 개정 21(2026-12-16 — 17.5절 부가 byte 블록, 40장 NP1). 개정 20(2026-12-09 — 루트 없는 Actor의 AddComponent 루트 지정 `RootRecord`). 개정 19(2026-12-08 — ST4c3c c3 재확인 반영, 15.4절 대상 순서, 17.11절).

UE 근거는 5.8 소스다.
- `Editor/UnrealEd/Private/EditorTransaction.cpp`
  - `FObjectRecord::AddReferencedObjects` 594–610행 — 기록이 객체를 GC에서 지킨다.
  - `Apply` 870–877행 — `PendingKillChange`에 따라 `ClearGarbage`·`MarkAsGarbage`.
- `Runtime/CoreUObject/Private/Misc/TransactionCommon.cpp`
  - `FPersistentObjectRef` 10–145행.
  - 참조 보존 `AddReferencedObjects` 148–163행.
- `Runtime/Engine/Private/LevelActor.cpp`
  - `UWorld::DestroyActor` 928–974행 — 붙은 자식과 자기 부모에서 떼기. 떼기는 `DetachFromComponent`의 `Modify`로 기록된다(`SceneComponent.cpp:2695-2699`).
- `Editor/UnrealEd/Private/EditorActor.cpp`
  - `DeleteActors` 1107행 — 약 1487행에서 `EditorDestroyActor`를 부른다.

### 17.1 범위

| 연산 | World API | 기록 |
|---|---|---|
| Actor 생성 | `SpawnActor`(편집 World는 등록까지만 — LP-W9) | 생긴 Actor 부분 트리 |
| Actor 삭제 | `DestroyActor` | 지운 Actor 부분 트리 |
| Component 추가 | `AddComponent` | 생긴 Component 부분 트리 |
| Component 삭제 | `DestroyComponent` | 지운 Component 부분 트리 |
| 부모 바꾸기 | `SceneComponent::AttachTo`·`Detach` | 자식, 옛 부모·socket·상대 Transform, 새 부모·socket·상대 Transform |
| 강한 참조 필드 값 | 편집 진입점(15.1절) | 참조 handle(소유 아님 — 17.6절) |

- **대상 World:** 편집 World(`WorldKind::Editor`)만이다.
  - Preview는 게임 hook을 부르고(`RunsGameplayHooks`) Level 배열을 swap-remove로 뗀다. 그래서 순서 왕복이 깨진다.
  - Game·Tryout·Preview의 구조 기록은 `Unsupported`다.
- **범위 밖:**
  - Level 생성·삭제는 문서 수준 연산이다(ST4e).
  - 프리팹 구조 override는 ST4c4(프리팹 PF3과 함께)다.
  - 노드 그래프는 ST4f다.

### 17.2 UE 방식과 Rocks의 차이

**UE.** 삭제는 객체를 garbage로 표시만 한다. Transaction 기록이 그 객체를 GC에서 지키고, undo는 `ClearGarbage`로 같은 UObject를 되살린다. 다른 객체의 포인터·선택·Transaction 기록이 모두 그대로 유효하다. 대가로 삭제한 객체 메모리 전체가 undo 목록이 사는 동안 남는다. 07장 7.1 표는 이것을 하지 않는다고 정했다.

**Rocks — STD17.** 삭제 때 객체 메모리를 돌려주되 handle(슬롯 + generation)은 붙잡아 둔다. 기록에는 직렬화한 스냅샷과 붙잡은 슬롯 목록(`ObjectSlotHold`)을 남긴다. undo는 스냅샷을 같은 handle에 다시 만든다. 그러면 다음이 재매핑 없이 다시 풀린다.
- 다른 객체의 참조
- 선택
- 값 Transaction 기록(handle로 대상을 쥔다)
- Outliner 행

남는 비용은 객체당 슬롯 하나와 스냅샷 byte(예산에 든다 — 17.8절)다.

**버린 대안: 새 handle + 재매핑.** 15장 기록 전체, World 안 모든 객체의 참조 필드(역참조 훑기), 화면 상태를 모두 고쳐야 한다. 하나라도 놓치면 조용히 끊긴 참조가 남는다.

### 17.3 삭제의 생명 주기(STD19)

Rocks 파괴의 끝은 `RequestDestroy`다. 메모리 반환과 generation 증가는 GC가 회수할 때 일어난다. 회수 조건은 RootRef·Borrow·encode pin·backend hold가 0이고, 자식 고리가 비었고, 도달할 수 없는 것이다. 그래서 "붙잡힘" 상태는 회수 뒤에만 생긴다. 구조 삭제는 다음 순서로 끝까지 간다.

1. **들어오는 강한 참조를 끊는다.** 삭제 집합 밖 살아 있는 객체가 집합 안을 강한 참조로 가리키면, 그 필드를 null로 쓰는 값 편집을 같은 Transaction에 기록한다(17.6절). 찾기는 World Registry를 한 번 훑는다(O(World) — 삭제 명령에서만). UE도 삭제 때 참조를 찾는다(`FReferencerFinder`). 같은 이유로 UE는 사용자에게 묻고 Rocks는 기록된 null 쓰기로 처리한다.
2. **부착을 뗀다.** 삭제 부분 트리 밖의 `SceneComponent`가 안쪽에 붙어 있으면 그것을 `Detach(KeepWorld)` 기록으로 뗀다. 같은 Actor 안 다른 Component도 해당된다. 반대로 부분 트리가 바깥에 붙어 있으면 그것도 `Detach` 기록으로 뗀다. 기록 없는 `DetachForDestroy`(`SceneComponent.cpp`)에 맡기지 않는다. UE `DestroyActor`가 자식과 자기 부모 쪽을 모두 떼고 `Modify`하는 것과 같다.
3. **스냅샷을 찍는다**(17.5절). 여러 Actor를 지우면 **모두 찍은 뒤 모두 파괴**한다. 하나라도 찍지 못하면 삭제 전체를 거부한다. 기록 없이 진행해 `incomplete`로 두지 않는다.
4. **파괴한다.**
   - 부분 트리의 handle을 hold에 등록한다(17.4절 — `DestroyActor(actor, hold&)`, 17.7절).
   - 이름은 정리 끝에 놓는다(`Discard` — [World 편집](../WorldEditing.ko.md) 2.4절). 이름이 회수까지 남으면 되살리기가 자기 옛 이름과 부딪힌다. 요청 때 놓지 않는 까닭은 17.7절이다.
5. **정리와 회수.** `World::Settle()`이 프레임 밖 파괴를 정리한다. 이 함수는 이미 있고, Tick·hook 안이면 `Busy`다. 이어서 동기 `Collect(GcReclaim::Immediately)`를 한다.
   - 부분 트리 슬롯이 모두 붙잡힘이 되면 끝이다.
   - 회수되지 않은 슬롯이 있으면(외부 Borrow 등) 그 기록은 "회수 대기"다. 원인 객체와 보유 계수를 Warning으로 남긴다.
   - 적용 때 다시 수집하고, 그래도 남으면 그 기록을 `incomplete`로 둔다.
6. **비용:** 삭제마다 전체 수집이다. ST4c3에서 1M 객체 World의 삭제 지연을 구간별로 잰다(GC 규모 목표 — 엔진이 감당). 의미 있게 크면 Actor 부분 트리만 보는 회수 경로를 코어에 더한다.

### 17.4 코어 추가(ObjectRuntime·ObjectSerialization — ST4c1)

| 추가 | 내용 |
|---|---|
| 슬롯 상태 `Held` | 회수가 hold에 등록된 슬롯(슬롯 hot 레코드의 `held` bit)을 빈 목록에 돌려주지 않고 generation을 그대로 둔 채 `Held`로 둔다. 풀기 결과는 `Destroyed`(weak·Resolve — 파괴 요청 뒤와 같다)이고 `InspectLifecycle`은 `Retired`다. 파괴 요청은 무동작 성공, `Discard`는 `Destroyed`다. 통계 `ObjectStats::heldSlots`가 센다. 슬롯 상태를 나열해 검사하는 곳은 `Free`·`Exhausted`·`Reserved` 목록에 `Held`를 넣지 않아도 "Alive 아님 → `Destroyed`"로 떨어진다. 객체를 요구하는 곳(Borrow 반환 계열 `RequestDestroyLocked`의 Borrow 경로)만 `StaleHandle` 목록에 넣는다. generation 끝 슬롯도 붙잡는다(되살리기는 generation을 올리지 않는다). 놓을 때 `Exhausted`로 격리된다 |
| `ObjectSlotHold` | `ObjectRegistry::HoldSlots(handles)`가 만든다(이동 전용, `Object/ObjectSlotHold.h`). 살아 있음·파괴 요청·Retired 슬롯을 받는다. 공개 전·이미 등록·같은 호출의 중복 handle·같은 (Outer, 이름 열쇠) 둘은 `InvalidArgument`다. 항목마다 등록 때의 Outer handle과 이름 비교 열쇠(해시·byte)를 복사해 둔다. `Discard`는 이름 기록을 회수까지 남기므로 Discard 전후 어느 때나 등록할 수 있다 |
| 되살리기 | `ConstructionContext::ReviveFrom(hold)`. 그 트랜잭션의 Create(선언 subobject 생성 포함)는 (Outer, 이름 열쇠)가 hold 항목과 같으면 그 붙잡힌 슬롯에 같은 generation으로 만든다. 지정 슬롯 표를 따로 넘기지 않는다 — 되살린 부모의 handle이 옛 값과 같으므로 자식의 열쇠도 그대로 맞는다. 슬롯이 `Held`가 아니면 `InvalidArgument`다(살아 있음·회수 대기·이미 되살림). 이름이 점유돼 있으면 그보다 먼저 `AlreadyExists`다. hold에 없는 열쇠는 보통 생성이다. **열쇠 없는 항목:** Actor는 Outer도 이름도 없이 만든다(LP-W1 — Level은 Outer가 아니다). 그래서 Outer도 이름도 없는 Create는 열쇠 없는 hold 항목을 `HoldSlots`에 준 순서대로 하나씩 받는다. 받을 슬롯이 `Held`가 아니면 같은 `InvalidArgument`이고, 남은 항목이 없으면 보통 생성이다. 순서가 맞으려면 hold 목록과 스냅샷 노드 목록이 같은 순서여야 한다(17.5절 — 같은 목록으로 둘 다 만든다). Component는 Actor 아래 이름이 있어 열쇠로 맞는다 |
| 되살리기 실패 | 생성 Rollback은 회수 경로(`ResetReclaimedLocked`)를 탄다. `held` bit가 켜진 슬롯은 거기서 같은 generation의 `Held`로 돌아간다. 실패해도 기록이 남아 다시 시도할 수 있다 |
| 변경 표지 | 되살리기는 generation을 그대로 두므로 슬롯의 변경 표지(`MutationStamp`)를 올린다. 옛 객체에서 읽은 표지로 준비한 쓰기(`PathCommitThroughSetter`·`BeginBatchPublish`)가 되살린 객체에 통과하지 않는다 |
| 놓인 hold | `ReviveFrom` 뒤 hold를 놓거나 이동했으면 그 트랜잭션의 Create는 보통 생성으로 넘어가지 않고 `InvalidArgument`다. 임시 hold는 `ReviveFrom`이 받지 않는다(삭제된 오버로드) |
| 등록 유지 | 되살린 뒤에도 등록은 남는다(코어 규칙). 남은 등록은 같은 슬롯의 다른 등록을 막으므로 구조 기록은 되살린 뒤 hold를 놓는다(17.7·17.8절 — 살아 있는 슬롯은 등록만 지운다). redo 삭제는 빈 hold에 다시 등록한다 |
| 놓기 | hold 소멸·이동 대입 또는 `Release`(소유 스레드가 아니면 Fatal): `Held` 슬롯을 generation +1로 빈 목록에 돌려준다(그 뒤 풀기는 `StaleHandle`, generation 끝이면 `Exhausted`). 살아 있는 슬롯은 등록만 지운다 |
| 그래프 저장 weak 외부 | `ObjectGraphSaveOptions::weakExternals = GraphWeakExternalPolicy::Import`(ST4c1b — 아래 목록) |
| 그래프 로드 | 단계형 복원은 호출자 트랜잭션에 `ReviveFrom`을 걸면 된다(노드 생성이 Create를 거친다). 편의 복원(`LoadObjectGraph`)은 `ObjectGraphLoadOptions::revive`로 hold를 받아 자기 트랜잭션에 건다. weak 전용 import는 죽은 handle(`Held` 포함)도 받는다(아래 목록) |
| Registry 소멸 | 살아 있는 hold가 남아 있으면 Fatal이다(계약 위반 — hold가 해제된 Registry를 가리키게 된다). 기록부는 15.2절 순서로 hold를 먼저 놓는다 |

**weak 외부 import(ST4c1b):**
- **저장 선택:** `GraphWeakExternalPolicy`는 `Default`(지금 동작 — 저장 집합 밖 weak는 외부 정책에 따라 진단 뒤 0)와 `Import`다. `Import`면 저장 집합 밖을 가리키는 null 아닌 weak 값은 모두 import 번호(`ExternalReferenceBit | slot`)로 쓴다. hook에 묻지 않고 진단도 내지 않는다. 강한 import와 같은 slot 표를 쓴다(한 대상은 번호 하나).
  - 살아 있는 대상은 지금처럼 기대 형식을 검사하고, `GraphExternal::type`은 실제 타입이다.
  - 죽은 대상(회수·재사용·논리 파괴·`Held` — 지금 0으로 쓰는 경우)도 handle 그대로 import한다. 타입을 알 수 없어 `type`은 빈 `TypeId`(타입 없는 import)다. 집합 안 노드가 죽었으면 지금처럼 0이다(그 노드는 저장을 실패시킨다).
  - `GraphExternal::weakOnly`는 그 대상의 모든 출현이 weak인지다. 저장 끝의 생존 재확인은 weak 전용 import를 보지 않는다.
  - slot 번호는 encode 순서(필드 배치 순)의 첫 출현 순이다. 필드 선언 순서와 같다고 기대하지 않는다.
  - `externals = Include`나 `referencesOnly`와 함께 쓰면 `InvalidArgument`다. Include의 weak 지연 덮어쓰기와 겹치고, 참조만 보는 검사에는 뜻이 없다.
  - Exclude 정책의 저장 불가 대상은 지금처럼 null과 진단이다.
- **1단계:** weak 값의 외부 번호를 받는다(지금은 `CorruptData`). 범위 검사·기대 형식 token·쓰임 집계는 강한 참조와 같다. `GraphExternalUse::weakOnly`가 강한 출현이 없는지를 알린다. `importTypes`의 빈 `TypeId`는 타입 없는 import다. 그 번호를 강한 값이 쓰면 `StaleHandle`이다(강한 출현 import는 생존 객체여야 한다는 2b 판정과 같다). weak 값이 쓰면 기대 형식 양립을 보지 않는다.
- **2b:** import마다 실제 타입을 연다. weak 전용 import가 살아 있지 않으면(`StaleHandle`·`Destroyed` — `Held` 포함) 받고, 타입 판정 없이 그 handle을 쓴다. 강한 출현이 있는 import는 지금처럼 생존 객체여야 한다. 다른 Registry의 handle은 `WrongContext`다. 타입 없는 import가 살아 있으면 판정할 선언 타입이 없으므로 기대 형식 쌍만 본다.
- **적용:** weak 값의 외부 번호는 `imports[i − 1]` handle을 그대로 쓴다. null import는 null이다. 그 객체가 나중에 되살아나면 weak가 풀린다.
- **편의 복원:** `options.imports`의 생존 조건도 weak 전용 import에는 위와 같다.

- 붙잡힘 슬롯은 객체가 없으니 GC 대상이 아니고, hold는 root가 아니다.
- 붙잡힌 handle을 강한 참조 필드에 쓰는 일은 지금 파괴된 handle처럼 거부된다.
- [객체 기반](../ObjectFoundations.ko.md) 923행 "Discard는 되돌릴 수 없다·새 객체로 다시 만든다"와 11절 N5는 그대로 참이다. 되살리기는 회수된 옛 객체를 되돌리지 않고, 같은 handle 값에 새 객체를 만든다. 그 문단에 hold 예외를 더한다(17.10절).
- **통지 재구독:** 파괴 요청은 변경 통지 구독과 회수 관찰 표지를 지운다(CN-D11). 되살린 객체에는 구독이 없다. 구조 적용 통지(17.9절)가 되살린 handle 목록을 내므로 Inspector·Outliner·스크립트 host가 다시 구독한다.

### 17.5 스냅샷

- **저장:** `SaveObjectGraphSet` 하나로 찍는다. 편의 `SaveObjectGraph`는 외부 정책을 `Include`로 바꿔 참조된 다른 Actor까지 끌고 오므로 쓰지 않는다.
  - 노드: 부분 트리 `CollectInners`
  - 정책: `Admit`
  - `writeNodeTable`
  - weak 외부 import 켬
  - `UnsaveablePolicy::Keep`
  - 에디터 데이터·`entityGuid` 포함
  - 리플렉션 밖 데이터는 graph 뒤 부가 byte 블록(형 hook 짝 — 40장 40.6절 NP1, 개정 21). 되살리기는 로드 뒤·편입 전 콜백(`WorldRestoreLoaded`)에서 읽는다(개정 22)
- **외부 참조:** handle 목록으로 기록에 둔다. 강한 외부는 17.3 1·2단계 뒤라 늘 살아 있는 객체다. weak 외부는 `Held`일 수 있다.
- **메모리 전용:** 파일로 쓰지 않으므로 형식 판·안정 ID 이주가 없다(STD20). 같은 프로세스·같은 타입 등록 안에서만 유효하다. 타입 등록이 바뀌면(모듈 재적재 — 지금은 없음) 기록부를 비운다.
- **hold 목록:** 스냅샷 노드 목록을 그대로 `HoldSlots`에 준다(열쇠 없는 Actor의 되살리기 순서 — 17.4절).
- **위치:** 기록이 owner 배열 위치를 함께 담는다. Actor면 Level `actors` 색인과 `levelPosition`, Component면 `ActorRecord.components` 순서와 Actor `components` 색인이다.

### 17.6 기록 형식

`Transaction`에 구조 기록 목록과 순번을 더한다. 순번은 Transaction 안에서 늘어나기만 하는 번호다.

```
StructuralRecord {
    kind            // Subtree(생성·삭제) · Attach
    sequence
    presentSide     // 교환 상태: 지금 대상이 있는 쪽인지
    root            // 부분 트리 루트 handle(Held일 수 있다)
    owner           // Actor면 Level, Component면 Actor
    position        // 17.5절 위치
    snapshot        // Array<uint8> — 대상이 없는 쪽일 때만
    externals       // 스냅샷 외부 handle
    hold            // ObjectSlotHold
    attach          // Attach: child, {parent, socket, relative} × 2(이전·이후)
}
```

- **교환 하나(STD18):** 생성 기록은 "있음" 쪽에서, 삭제 기록은 "없음" 쪽에서 시작하고, 적용은 쪽을 뒤집는다.
  - 있음 → 없음: 17.3절 3–5단계(스냅샷을 다시 찍는다 — 17.11절 ST4c3c). 1·2단계 몫은 별도 기록으로 이미 있다.
  - 없음 → 있음: `RestoreActor`·`RestoreComponent` 뒤 스냅샷 byte를 버린다.
- **새로 만든 객체:** `StructuralStep::CreatedObjects()`가 생성 기록의 부분 트리를 주고, `TransactionHistory::AppendCreated(out)`이 열린 Transaction의 것을 만든 순서로 모은다. 닫기 직전 통지가 새 객체를 마저 설정할 때 쓴다(지형 패치 — Terrain 15.7절). undo와 redo로 되살린 객체는 들지 않는다.
- **Attach 기록:** 현재 쪽의 반대로 `AttachTo`·`Detach`를 부르고, 상대 Transform은 기록 값을 쓴다.
- **강한 참조 값 기록(15.6 (c) 해소):** 강한 참조 필드도 상자로 기록한다. 상자는 handle 값만 담고 소유하지 않는다. 적용 때 쓸 handle은 살아 있어야 한다. 적용 순서(아래)가 그것을 보장한다. 그래도 죽어 있으면 그 객체가 대상별 실패다(객체 원자 — 17.11절 ST4c3a).
- **봉인:** 값 target은 (객체, 필드)의 첫 기록만 남긴다(15.4절). 구조 기록이 하나 들어오면 그 앞의 값 기록은 봉인되고, 이후 같은 (객체, 필드)의 편집은 새 순번의 새 기록을 만든다.
  - 반례: `A.g=C` → Spawn B → `A.g=B`. 봉인이 없으면 redo가 첫 교환에서 B가 아직 없는데 B를 쓰려 한다.
- **적용 순서:** undo는 순번 내림차순, redo는 오름차순이다.
  - 생성 뒤 편집의 undo는 편집 되돌리기 → 삭제 순이다.
  - 편집 뒤 삭제의 undo는 되살리기 → 편집 되돌리기 순이다.
  - 들어오는 참조 끊기 → 삭제의 undo는 되살리기 → 참조 되쓰기 순이다.
- **drag 중 금지:** 진행 중인 `InteractiveEdit`가 있으면 구조 진입점은 `Busy`다. 한 필드(`relative_`)를 drag 기록과 Attach 기록이 함께 가지면 redo가 drag 결과를 잃는다.

### 17.7 World 추가(ST4c2)

| 추가 | 내용 |
|---|---|
| 정리 | `World::SettleForSave()`·`IsSaveSettled()`를 `Settle()`·`IsSettled()`로 바꾼다(같은 동작 — 저장 전용이 아니다). 저장은 그것을 부른다 |
| 부분 트리 | `World::CollectSubtree(root, out)`: 루트 뒤에 Inner를 깊이 우선(같은 Outer 안 이름 순 — `CollectInners`)으로 붙인다. 스냅샷 노드 목록과 hold 목록이 이것 하나를 쓴다(17.4절 열쇠 없는 되살리기 순서) |
| 파괴 hold·이름 놓기 | `DestroyActor(actor, hold&)`·`DestroyComponent(component, hold&)` 오버로드. 요청 시점에 `CollectSubtree` 목록을 빈 hold에 등록하고(비어 있지 않은 hold·이미 파괴 대기·다른 hold가 아직 붙잡은 슬롯은 `InvalidArgument`), 레코드에 이름 놓기 표시를 둔다. 이름은 정리(`DestroyActorNow`·`DestroyComponentNow`)의 회수 요청 뒤 `Discard`로 놓는다 — 요청 때 Discard하면 정리의 등록 해제·시스템 상태 정리가 객체를 읽지 못한다. Discard 실패는 Warning(`DestroyNameReleaseFailed`)이고 이름은 회수 때 풀린다 |
| `AdoptActors` 추출 | 레벨 패키지 [6.7절](../LevelPackage/06-World.ko.md)의 `AdoptActors`(LP-W12)는 아직 코드가 없다. `AdoptLevel` 내부에서 Actor 묶음 편입을 함수로 뺀다. 차이는 셋이다: 묶음 밖 부모를 foreign으로 끊지 않는다(복원 때는 바깥 부착이 이미 기록으로 떨어져 있다), 클러스터 가입을 생성 Transaction 안 Commit 전에 한다(`record.clustered` — 6.9절), Entity 색인 키를 레벨 인스턴스면 `DeriveGuid(instanceGuid, entityGuid)`로 계산한다 |
| 복원 실패 | 로드 뒤 장부에 넣기 전 실패(되살린 루트가 hold에 없음 — 빈 hold·다른 hold로 생긴 보통 생성, 편입 검증, 타입 규칙)는 로드한 노드를 모두 파괴 요청한다. 클러스터 소속은 루트만 놓으면 Level이 끝날 때까지 고아로 남기 때문이다. 회수 뒤 슬롯이 다시 붙잡혀 재시도할 수 있다. 바깥 부모는 이 World 장부의 파괴 대기 아닌 SceneComponent일 때만 다시 붙이고, 부모 사슬 깊이는 바깥 사슬까지 세어 `MaxHierarchyDepth`를 넘으면 `InvalidArgument`다. Component 복원에서 부모를 붙이지 못하면 Warning(`RestoreParentDropped`)이다 |
| `World::RestoreActor(level, 스냅샷, imports, hold, position)` | 스냅샷을 hold 슬롯에 로드하고 `AdoptActors` 내부로 넣는다. `levelPosition` 재번호를 포함해 기록 위치에 넣고, 편집 World 모드면 등록까지만 한다 |
| 부착 되쓰기(개정 18) | `SceneComponent::RestoreAttachment(parent, socket, relative, index)`: 기록한 부착 상태(부모 — null이면 뗌, socket, 상대 Transform, 부모 자식 목록 안 색인 — 끝을 넘으면 끝)를 그대로 되쓴다. 생성 setter를 지나지 않아 편집 통지가 없고, Mobility 검사를 하지 않는다(기록한 상태다). 순환·깊이·World 밖은 `InvalidArgument`다. `SceneComponent::ReorderChild(child, index)`: 자식 목록 안 child를 index 자리로 옮긴다(끝을 넘으면 끝, 자식이 아니면 `InvalidArgument`) |
| `World::RestoreComponent(actor, 스냅샷, imports, hold, position)` | Component 부분 트리를 같은 이름·handle로 되살려 기록 위치에 넣는다. 등록과 시스템 상태(render·physics)는 `AddComponent`의 등록 경로를 그대로 쓴다. [World 편집](../WorldEditing.ko.md) 2.4절 `RestoreComponent(actor, type, name)` 서명을 이것으로 바꾼다 |

- 위치가 범위 밖이면 끝에 넣고 Warning을 남긴다. 순서는 저장 byte에 영향을 주므로 왕복 byte 같음이 완료 조건이다.

### 17.8 예산·수명

- **예산:** 15.5절 예산에 구조 기록을 더한다. 스냅샷 byte는 `DefaultMaxTransactionSnapshotBytes`(256 MiB, UE `UndoBufferSize`와 같다)로 따로 센다. 넘으면 가장 오래된 Transaction부터 버린다.
- **hold 놓기:** 구조 기록은 "있음" 쪽으로 넘어가면(되살리기 성공) 곧바로 hold를 놓는다 — 되살린 뒤 남은 등록이 같은 객체의 다른 삭제(redo 목록을 버릴 새 Transaction의 삭제 포함 — 버리기는 그 Transaction이 닫힐 때다)를 막기 때문이다. "없음" 쪽으로 넘어갈 때(삭제·redo) 빈 hold에 새로 등록한다. Transaction을 버릴 때(예산·redo 목록 해제·`Reset`)는 "없음" 쪽 기록의 hold를 놓는다. 그 대상의 handle은 그때부터 `StaleHandle`이다.
- **해제 순서:** 15.2절 그대로다. hold를 Registry보다 먼저 놓는다(17.4절 — 어기면 Fatal).

### 17.9 진입점(EditorBackend — ST4c3)

`EditorBackend/WorldEditing/StructuralEdits.h`. EditorBackend는 World에 기댄다. 4.3절 headless 정책은 UI·그래픽만 막는다.

| 함수 | 하는 일 |
|---|---|
| `SpawnActorRecorded(history, world, params)` | Spawn 뒤 생성 기록 |
| `DestroyActorsRecorded(history, world, actors)` | 17.3절 1–5단계 |
| `AddComponentRecorded`·`DestroyComponentRecorded` | 같은 방식 |
| `AttachRecorded`·`DetachRecorded` | Attach 기록 |
| `NewSubobjectRecorded`·`DestroySubobjectsRecorded` | 일반 하위 객체(Actor·Component·Level 아닌 Inner) 생성·삭제 기록과 있음 고정 — 세부는 [40장 40.13절](40-PeerRequests.ko.md)(SO1) |

- **열린 Transaction이 없으면** 연산을 하고 기록 없음 진단을 남긴다(15.4절 규칙). 명령 계층(ST4d)은 늘 연다.
- **적용 중이거나 drag 중이면** `Busy`다(15.7절·17.6절).
- **통지:** `TransactionEvent`(UndoApplied·RedoApplied)에 되살린 handle·없앤 handle 목록을 싣는다. 화면 통지는 ST4d의 선택·명령 통지와 함께 정한다.

### 17.10 시험·단계·다른 문서 개정

**시험(완료 기준, `EditorTests` + 코어 시험)**

왕복:
- 각 연산과 조합(Spawn→편집, 편집→삭제, 서로 참조하는 Actor 둘 함께 삭제, 삭제 둘→undo 하나)을 undo·redo 여러 번 왕복한다. 매번 Level 저장 byte가 기록 전과 같아야 한다.
- 삭제 → 곧바로 undo, 생성 → undo → redo를 즉시 반복한다(17.3절 회수 경로).

handle:
- 삭제 → undo 뒤 다음이 같은 객체로 풀린다.
  - 다른 Actor의 weak 참조
  - 부분 트리 밖을 가리키던 weak 참조
  - 선택 handle
  - 이전 값 target
- 삭제 중 풀기는 `Destroyed`다.
- hold를 놓은 뒤 풀기는 `StaleHandle`이고, 그 슬롯은 새 객체가 받는다.

참조·부착:
- 다른 Actor의 강한 참조가 걸린 Actor를 삭제 → undo하면 참조가 되살아난다.
- 바깥 부모에 붙은 Actor를 삭제 → undo하면 같은 상대 Transform으로 다시 붙는다.
- Component를 삭제하면 같은 Actor 안 자식이 기록된 Detach로 떨어지고 undo로 돌아온다.

이름·회수:
- 삭제한 Component 이름을 새 Component가 차지한 뒤 undo하면 `AlreadyExists`이고 그 기록은 `incomplete`다.
- 외부 Borrow가 회수를 막으면 회수 대기 → 적용 때 재수집 → `incomplete`다.
- 증분 GC가 Marking·Sweeping 중일 때 되살린다.

World:
- 레벨 인스턴스 Entity ID로 되살아난다.
- 클러스터 World에서 되살린 Actor의 소속이 맞다(`InspectClusterMembership`).
- 되살린 Component의 등록과 render·physics 상태가 돌아온다.

예산:
- 스냅샷 byte가 넘으면 오래된 Transaction부터 버리고 hold를 놓는다.

음성:
- 스냅샷을 못 찍으면 삭제를 거부한다.
- Game·Tryout·Preview는 `Unsupported`다.
- 적용 중·drag 중은 `Busy`다.
- `Held`가 아닌 슬롯의 되살리기는 `InvalidArgument`다.
- hold가 남은 채 Registry가 소멸하면 Fatal이다(death 시험).

코어:
- hold·되살리기·놓기의 generation 규칙, `Exhausted`
- 되살리기 로드 실패 뒤 hold·generation 유지
- weak 외부 import 왕복

비용:
- 1M 객체 World 삭제 지연을 구간별로 잰다(17.3절 6).

**단계**

| 단계 | 내용 | 선행 |
|---|---|---|
| ST4c1a | 코어 ObjectRuntime: `Held` 상태·`ObjectSlotHold`·`ReviveFrom` 되살리기·Rollback 규칙·놓기·Registry 소멸 Fatal | — |
| ST4c1b | 코어 ObjectSerialization: weak 외부 import 저장 선택·weak 전용 import의 `Held` 수락·편의 로드 hold 옵션 | ST4c1a |
| ST4c2a | 코어: 열쇠 없는 hold 항목(Actor)의 등록 순서 되살리기 | ST4c1b |
| ST4c2b | World: `CollectSubtree`, 파괴 hold·이름 놓기, `Settle` 이름 정리 | ST4c2a |
| ST4c2c | World: `AdoptActors` 추출, `RestoreActor`·`RestoreComponent` | ST4c2b |
| ST4c3a | 코어 ObjectRuntime: 참조 undo 기록(`CaptureUndoReferences`·`UndoTarget` 참조 필드 — 17.11절) | ST4c2 |
| ST4c3b | EditorBackend: 참조 기록·단계 목록·순번·봉인 | ST4c3a |
| ST4c3c | EditorBackend: 구조 기록·진입점·hold 규칙·통지·스냅샷 예산 | ST4c3b |
| ST4c3d | 1M 객체 삭제 비용 측정 | ST4c3c |
| ST4c4 | 프리팹 구조 override 기록 | 프리팹 PF3 |

**결정**
- **STD17:** 삭제 undo는 같은 handle로 되살린다(슬롯 보류 + 스냅샷, 재매핑 없음).
- **STD18:** 생성·삭제는 교환 기록 하나이고, 값 기록과는 순번·봉인으로 섞는다.
- **STD19:** 구조 삭제는 참조 끊기 → 부착 떼기 → 스냅샷 → 파괴 → 정리·동기 회수까지 한 번에 끝낸다(17.3절).
- **STD20:** 스냅샷은 메모리 전용이고 형식 판이 없다.

**다른 문서 개정(각 단계 커밋과 함께)**
- [객체 기반](../ObjectFoundations.ko.md) 923행·11절 N5: hold 예외(ST4c1).
- [World 편집](../WorldEditing.ko.md) 2.4절(81행)·WE1b(179행): `RestoreComponent` 서명과 이름 놓기 시점(ST4c2).
- [레벨 패키지](../LevelPackage/06-World.ko.md) 6.7절 `AdoptActors`와 219행 구조 복원 문장: `SpawnActor(entityGuid)`+`RestoreComponent`를 17장 방식으로(ST4c2).
- 15장 15.4절 "강한 참조 `Unsupported`", 15.6 (c)·(e): 해소 표기(ST4c3).

### 17.11 ST4c3 상세

ST4c3는 네 묶음이다. 앞 묶음이 뒤 묶음의 기반이다.

**ST4c3a — 코어: 참조 undo 기록(ObjectRuntime, 15.6 (c) 해소)**

강한 참조 필드는 값 상자(`DetachedValue`)에 담을 수 없다. 간선은 Registry가 관리하므로 복사·무할당 교환이 없다(`NotCopyable`). 그래서 참조는 handle 내용만 따로 기록하고, 적용은 대입 묶음(리플렉션 B9i3c)의 참조 게시 경로로 한다.

- **대상 모양:** 최상위 필드가 `ObjectRef<T>`, `ObjectRefArray<T>`, `ObjectRefMap<K, T>`인 경우다. `StructRefArray<S>`는 ST4c3a2가 더한다(개정 24). 강한 참조 멤버를 담은 struct 값은 ST4c3a3이 더한다(개정 25). 정적 배열 원소는 넣지 않는다(지금처럼 `Unsupported` — 기록 불완전 표지).
- **기록:** `CaptureUndoReferences(registry, access, object, field, UndoReferenceValue& out)`. 내용은 단일 handle, 배열 handle 목록(null 포함), Map 사본(`OrderedMap<K, ObjectHandle>` — 키 순서 그대로) 중 하나다. 참조를 소유하지 않는다. 상자는 GC root가 아니고 간선도 아니다. 그래서 기록 뒤 대상이 죽으면 적용 때 드러난다. 값 필드에는 `Unsupported`다(값 상자는 `CaptureUndoValue`).
- **적용:** `UndoTarget`에 `referenceFields`·`references`를 더한다. `ApplyUndo`의 대상 하나는 값 필드와 참조 필드를 함께 원자 교환한다.
  1. 참조 필드마다 살아 있는 자리를 찾는다. 단일은 `PathPrepareReference`, 컨테이너는 준비 사본을 묶는다. 이때 되쓰기 규칙으로 ReadOnly를 막지 않고 검증 hook도 없다.
  2. 지금 내용을 새 상자로 떠 둔다.
  3. 준비 사본 내용을 기록 내용으로 바꾼다.
  4. 간선 변경(옛·새 내용의 다중집합 차이)과 새 대상 재확인(기대 타입)을 값 자리와 함께 `BeginBatchPublish` 하나에 선언하고 게시한다.
  5. 2·3단계는 하나의 무할당 교환이다. 묶을 때 복사한 지금 내용과 기록 내용을 맞바꾼다. 그래서 기록은 준비 단계부터 적용 전 내용을 담는다. 이 뒤 어느 단계든 실패하면(같은 객체의 다른 필드 준비, `PreparePublish`, `BeginBatchPublish`의 `StaleHandle`·`TypeMismatch`·`Busy`) 그 객체의 모든 참조 필드를 역교환해 기록을 그대로 돌려 놓는다(필수 — 시험으로 고정). 단일 참조는 게시 뒤에만 기록을 옛 handle로 바꾼다. 단일 참조가 지금 값과 같으면 그 필드는 바꾸지 않는다(재확인·간선 없음 — 컨테이너에 그대로 남는 원소와 같은 규칙, 리뷰 반영). 그래서 같은 값으로 쥔 죽은 대상이 같은 객체의 다른 필드 undo를 막지 않는다.
  6a. 컨테이너 기록은 기록한 컨테이너의 allocator를 담는다. 적용할 컨테이너의 allocator와 다르면(다른 Registry의 기록) 준비가 `InvalidArgument`다(구간 안 Fatal이 되지 않게).
  6. 교환 전 형식 대조: 기록의 컨테이너 연산 표가 지금 묶은 사본의 것과 다르면(다른 K·T, 타입 재적재) `TypeMismatch`다. 배열 원소 목록의 allocator는 기록과 사본이 같아야 한다(다르면 Fatal — 이동이 allocator를 옮긴다).
  7. 묶기는 원소 수 읽기(`PathCount` + `WithReferences`)로만 한다. 읽기라 ReadOnly 검사가 없다. 단일 참조의 자리 찾기만 되쓰기 표시(`PathRunner::AcceptRestoreWrites` — 내부 전용, 공개 `PathPrepareReference`는 그대로 ReadOnly를 지킨다)로 ReadOnly를 막지 않는다.
  8. 간선 다중집합 차이는 대입 묶음과 같은 함수를 쓴다. 그 함수를 ReflectionText에서 ObjectRuntime 공용(`AppendReferenceChanges` — `Object/PreparedReferences.h`)으로 옮긴다(중복 금지).

  새 대상이 죽었거나(`StaleHandle`·`Destroyed` — `Held` 포함) 타입이 맞지 않으면, 묶음 게시가 실패하므로 그 객체 전체가 대상별 실패다. 기록은 그대로다. 필드 하나만 건너뛰지 않는다. 값 필드와 같은 객체 원자 규칙이다. 17.6절 "그 필드만 대상별 실패"를 이것으로 바로잡는다.
- **통지:** `UndoEvent`에 `referenceFields`를 더한다. Apply·필드 통지·`AfterUndo`는 값 필드와 같은 순서로 받는다. 옛 참조 값은 넘기지 않는다(hook은 지금 값을 읽는다).

**ST4c3a2 — 코어: 원소 struct 배열 기록(`StructRefArray`, 개정 24)**

메시의 `materialSlots`처럼 강한 참조를 담은 struct의 배열을 한 번에 기록하고 되돌린다(MeshEditor MX2b1의 선행). 이것이 없으면 슬롯 추가·삭제·이름·머티리얼 변경이 undo에 남지 않는다.

- **대상:** 최상위 필드가 `StructRefArray<S>`이고 S의 멤버가 다음 중 하나다. 값 연산 표로 깊은 복사가 되는 값, bit 멤버, `ObjectRef<T>`, 그 정적 배열, 이 규칙을 지키는 중첩 struct와 그 정적 배열. 그 밖의 멤버가 있으면 `Unsupported`다(기록 불완전 표지). weak 참조를 담은 S도 `Unsupported`다. 기록 안의 weak는 reload remap(15.13절)이 바꿀 수 없기 때문이다.
- **기록:** 원소마다 블록 하나를 배열의 allocator로 만들어 기본 생성한 뒤 멤버마다 복사한다(`RuntimeStructFieldOps`의 `address`·`value`·`readBit`). 강한 참조는 handle만 옮긴다. 다른 참조 기록처럼 소유하지 않는다(GC root도 간선도 아님). 복사하는 동안 객체를 encode 고정으로 묶어 할당 콜백이 배열을 바꾸지 못하게 한다.
- **NATIVE 멤버:** 기록하지 않는다. 되살린 원소의 NATIVE 멤버는 기본값이다. UE Transaction도 `UPROPERTY`만 직렬화하므로 되살린 배열 원소의 일반 멤버가 기본값인 것과 같다.
- **적용:** `PreparedStructElements`를 묶고 지금 원소를 모두 지운 뒤 기록 블록을 추가 원소로 넣는다. 블록을 복사하지 않고 소유만 옮긴다. 게시가 떼어 낸 옛 블록은 소멸하지 않고 기록이 받는다. 그래서 같은 기록을 다시 적용하면 redo다. 게시 전에 실패하면 블록을 기록에 돌려 놓는다(4·5단계와 같은 객체 원자 규칙).
- **간선·재확인:** 지울 원소와 넣을 원소의 handle 다중집합 차이만 선언한다. 그대로 남는 대상은 죽어 있어도 받는다(`AppendReferenceChanges`와 같은 규칙). 게시도 지운 원소에 있던 대상은 재확인에 실패해도 받아들인다. 살아 있는 대상은 남는 것이든 새로 들어오는 것이든 멤버의 기대 타입(`SatisfiesReference`)을 본다. 원소 struct는 멤버마다 기대 타입이 달라 같은 대상이 다른 멤버로 옮겨 갈 수 있기 때문이다. 다르면 `TypeMismatch`다.
- **형식 대조:** 원소 연산 표나 원소 struct 등록이 다르면 `TypeMismatch`, 배열 allocator가 다르면 `InvalidArgument`다.
- **검증 hook:** 부르지 않는다. 기록 당시 유효했던 값이다(값 상자와 같은 되쓰기 규칙).
- **참조자 찾기:** `CollectStrongReferrers`가 이 모양(`StructArray`)도 낸다. 원소를 복사하지 않고 센다. 맞은 멤버나 필드가 Required면 `required`다. 그래서 강제 참조 끊기와 참조 교체(`ReplaceReferences`)도 원소 안 참조를 처리한다. 기록할 수 없는 S는 전처럼 모양 `None`이다.
- **한계(원소 블록 교체):** 끊기·교체는 배열의 원소 블록을 모두 새 블록으로 바꾼다(UE `FArchiveReplaceObjectRef`는 제자리에서 고친다). 그래서 대상을 가리키지 않는 원소도 NATIVE 멤버가 기본값이 되고, 잡아 둔 원소 주소는 무효가 된다. 원소 struct에 되살릴 수 없는 NATIVE 상태를 두지 않는다.
- **끊기 되돌리기의 변경 감지:** `RevertCut`은 끊은 뒤 내용과 지금 내용의 handle을 비교해 hook 변경을 알린다. 원소의 값 멤버 변경은 handle에 드러나지 않는다. 그래서 이 모양은 owner의 변경 표지(`MutationStamp`)도 비교하고, 달라졌으면 원소 변경을 덮을 수 있다고 Warning을 남긴다(표지는 객체 전체의 것이라 보수적이다).

**ST4c3a3 — 코어: 강한 참조를 담은 struct 필드 기록(개정 25)**

배열이 아닌 struct 필드 하나가 강한 참조를 담은 경우다(예: `AnimationClip::additive`). 에셋을 통째로 기록하는 재임포트(MeshEditor 10.9절)의 선행이다.

- **대상:** 최상위 필드가 struct 값 하나이고, 그 struct가 강한 참조를 담고, 멤버가 모두 ST4c3a2의 규칙을 지키고, 값 멤버를 무할당으로 맞바꿀 수 있어야 한다. weak 참조를 담은 struct와 객체 밖 필드는 `Unsupported`다. 정적 배열 필드도 그대로 `Unsupported`다. 배열 멤버(ObjectRefArray·StructRefArray)는 ST4c3a4가 더한다.
- **기록:** struct 사본 하나를 Registry의 객체 allocator로 만들고 멤버마다 복사한다. ST4c3a2의 원소 복사와 같은 함수다. NATIVE 멤버는 담지 않는다.
- **자리 찾기:** 경로 실행기의 Detach에 내부 전용 출력(`PathRunner::BindPlace`)을 걸어 살아 있는 값의 주소를 얻는다. 값은 복사하지 않는다. 공개 경로 연산은 그대로 `NotCopyable`이다.
- **적용:** 배열과 달리 블록을 바꿔 끼울 수 없으므로 멤버마다 맞바꾼다. 값 멤버는 무할당 교환, bit 멤버는 읽고 쓰기, 강한 참조는 같은 묶음 게시의 간선 교체다. 게시가 끝나면 사본이 적용 전 내용을 담는다. 게시 전에는 기록을 건드리지 않으므로 실패해도 되돌릴 것이 없다. NATIVE 멤버는 객체의 지금 값이 남는다.
- **간선·재확인:** 자리마다 견준다. handle이 같은 자리는 선언하지 않고 대상이 죽어 있어도 받는다. 달라지는 자리의 새 대상은 생존과 기대 타입을 본다. 배열처럼 다중집합으로 견주지 않으므로, 죽은 대상이 다른 멤버로 옮겨 가는 적용은 실패한다.
- **형식 대조:** struct 등록이 다르면(다시 적재됨) `TypeMismatch`, 다른 Registry의 기록이면 `InvalidArgument`다. 다시 묶기(`RebindUndoReferences`)도 struct 등록이 같을 때만 된다.
- **참조자 찾기·끊기·교체:** `CollectStrongReferrers`가 모양 `Struct`를 낸다. 맞은 멤버나 필드가 Required면 `required`다. 끊기와 교체는 기록을 고쳐 적용하는 같은 길이라 따로 할 일이 없다. `RevertCut`은 `StructArray`처럼 변경 표지도 비교한다.

**ST4c3a4 — 코어: struct 필드가 담은 참조 배열 기록(개정 27)**

struct 필드의 멤버가 `ObjectRefArray<T>`나 `StructRefArray<S>`인 경우다(예: 메시의 `assembly`가 담은 `MeshAssembly::parts`). ST4c3a3은 이 struct를 받지 않았다. 그래서 그 필드가 있는 객체는 통째로 기록할 수 없었고(`RecordObject`), 메시의 이름 바꾸기처럼 객체를 통째로 기록하는 편집이 거절됐다. UE `FTransaction`은 객체 전체를 직렬화하므로 이런 제한이 없다.

- **대상:** ST4c3a3의 struct가 담은 `ObjectRefArray<T>` 멤버와, 원소가 ST4c3a2의 규칙을 지키는 `StructRefArray<S>` 멤버다. 중첩 struct 안의 것도 같다. `ObjectRefMap` 멤버를 담은 struct는 그대로 `Unsupported`다(키 형식을 모르고 복사할 연산이 없다). 받지 않는 멤버가 하나라도 있으면 일부만 기록하지 않고 필드 전체를 거절한다.
- **기록:** 사본 struct의 같은 배열 멤버에 handle과 원소를 복사한다. handle은 값일 뿐이다(GC root도 간선도 아니다). 원소의 NATIVE 멤버는 ST4c3a2처럼 담지 않는다. 되살린 원소의 NATIVE 멤버는 기본값이다.
- **적용:** 배열 객체는 제자리에 두고 버퍼(원소 블록·색인·크기·용량)만 맞바꾼다. 할당하지 않는다. 게시가 끝나면 사본의 배열이 적용 전 원소를 담으므로 같은 기록을 다시 적용하면 redo다. 원소 주소는 무효가 된다.
- **간선·재확인:** 배열 멤버마다 옛·새 handle의 다중집합 차이를 선언한다(ST4c3a2와 같은 규칙). 원소가 자리를 옮겨도 그대로 남는 대상은 죽어 있어도 받는다. 새로 들어오는 죽은 대상은 `StaleHandle`, 기대 타입이 아니면 `TypeMismatch`다. 다른 멤버의 배열에서 옮겨 오는 것은 새로 들어오는 것으로 본다.
- **형식 대조:** ST4c3a3과 같다. 배열의 allocator가 사본과 다르면 `InvalidArgument`다.
- **참조자 찾기·끊기·교체:** 배열 안 간선도 모양 `Struct`의 간선 수에 든다. 전에는 모양 `None`으로 남아 강제 끊기와 교체가 거절됐다.
- 시험: `UndoStructArray_*`(왕복·원소 수 변화·빈 배열, GC, 죽은 대상, 기대 타입, 다른 Registry, 참조 교체, 할당 실패, `ObjectRefMap` 거절), EditorTests `NameReplacer_ChangesSharedMaterialsOnce`.

**ST4c3b — EditorBackend: 참조 기록·순번·봉인**

- **기록기:** `CaptureUndoValue`가 `Unsupported`(`NotCopyable`)이면 `CaptureUndoReferences`를 시도한다. 둘 다 실패해야 기록 불완전이다. 15.4절 "강한 참조 `Unsupported`"는 위 대상 모양 밖만 남는다.
- **단계 목록:** `Transaction`은 순서 있는 단계 목록이다.
  - 값 단계: 지금의 대상 목록 — (객체, 필드)마다 첫 기록.
  - 구조 단계: 17.6절 `StructuralRecord`.
  - 순번은 단계의 위치다.
- **봉인:** 구조 단계를 더하면 마지막 값 단계가 닫힌다. 이후 편집은 새 값 단계를 연다. 닫힌 단계의 (객체, 필드)도 새 단계에서 첫 기록을 다시 만든다(17.6절 반례).
- **적용:** undo는 단계를 뒤에서부터, redo는 앞에서부터 적용한다. 값 단계 하나는 지금의 `Apply`(교환 상태 `redoSide`·건너뜀 규칙 그대로)다. 결과(`TransactionOutcome`)는 단계 결과를 합한다.
- **잠정 기록:** 잠정 기록(drag 중)은 열린 값 단계에만 있다. 구조 진입점은 진행 중 `InteractiveEdit`뿐 아니라 열린 편집(관찰자 `OnBeforeEdit`와 `OnAfterEdit` 사이 — 기록기가 센다)이 있어도 `Busy`다. 그래서 봉인이 잠정 기록을 가르지 않는다. 첫 기록 찾기(`FindTarget`)는 열린 마지막 값 단계만 본다.
- **빈 Transaction 판정:** `End`·`Cancel`의 "확정된 기록 없음"은 확정된 값 기록도 구조 단계도 없음이다(구조 단계만 있는 Spawn을 버리지 않는다). 상자 수·잠정 기록 철회도 단계 목록 전체를 센다.
- **여러 단계의 실패 계약:** 적용에 쓸 작업 배열(단계별 ApplyUndo 대상 목록)은 첫 단계를 쓰기 전에 모두 확보한다. 첫 단계를 쓰기 전 오류는 지금처럼 Failure(아무것도 쓰지 않음)다. 첫 단계를 쓴 뒤의 오류(ApplyUndo 진입 실패·구조 적용 실패)는 Success와 단계별 실패로 집계하고, 그 단계의 교환 상태(`redoSide`·`presentSide`)는 그대로 둔다. 기록기의 적용 결과 받기(`appliedResults_`)는 단계마다 비운다.
- **구조 단계 건너뜀(개정 14에서 없앰):** 구조 단계는 항목마다 있음 표시를 쥐고 방향마다 늘 적용한다(아래 "ST4c3c c2 리뷰 반영"). 건너뜀은 값 대상만 센다.
- **적용 전 구조 검사(개정 11):** undo·redo·Cancel 모두 첫 쓰기 전에 이번 방향의 구조 단계마다 `CheckApply`를 보고 하나라도 아니면(World Tick·hook 안 — `Busy`) 아무것도 쓰지 않고 그 오류로 실패한다(위치·Transaction 그대로). 값 단계를 쓴 뒤 일시적 Busy로 구조 단계가 실패해 undo 위치가 옮겨지고, 이어진 새 편집이 redo 목록과 함께 "없음" 쪽 hold를 버려 삭제가 영구가 되는 일을 막는다.
- **Cancel:** 열린 편집 안(편집 관찰자 콜백)의 Cancel은 구조 진입과 같이 `Busy`다. 적용 전 검사 뒤에도 구조 적용이 실패하면 Transaction을 버리지 않고 닫힌 Transaction으로 남긴다("없음" 쪽 hold를 잃어 삭제가 영구가 되지 않게). 그때 사건은 Started → Finalized이고, id는 취소된 id로 기억되어 바깥 범위의 늦은 `End`·같은 id의 `Cancel`은 아무것도 하지 않는 성공이다. 남은 Transaction의 undo는 쪽이 맞는 것(실패한 구조 단계)만 다시 시도하고, 그 뒤 redo는 취소했던 값 편집까지 되살린다(값 대상의 쪽 규칙 그대로).
- **"쓴 뒤"의 뜻(개정 11):** 값 단계는 쓰인 객체(written·partial)가 하나라도 있어야 쓴 것이다. 대상이 모두 실패한 값 단계 뒤의 첫 실패는 아직 첫 쓰기 전 실패다.
- **참조 기록 고정(A2 — UE `FTransaction::AddReferencedObjects`):** 참조 기록이 가리키는 반대쪽 handle은 기록부가 `RootRef`로 고정한다. 그러지 않으면 편집으로 끊긴 하위 객체가 회수되어 undo가 영구 `StaleHandle`이다. 구조 기록 hold가 덮는 handle은 고정하지 않는다(17.3절 5단계 회수를 막지 않게 — 개정 14부터 기록부 전체의 구조 단계를 본다). 고정은 그 기록이 버려질 때 놓는다.
- **예산 계수:** 참조 기록은 원소 수만큼 상자 수에 센다(10만 원소 배열이 1로 세지지 않게).
- **AfterUndo 순서:** 값 단계마다 ApplyUndo를 부르므로 한 undo 안에서 `AfterUndo`가 단계마다 따로 불린다. 15.4절 "대상 순서"는 단계 안에서만 보장된다.
- **구현 경계(개정 9):** ST4c3b는 World에 기대지 않는다. 구조 단계는 EditorBackend의 추상 `StructuralStep`(`EditorBackend/Transactions/StructuralStep.h`)이고 ST4c3c가 World로 구현한다(`StructuralRecord`). 시험은 가짜 구조 단계로 순서·건너뜀·실패 계약을 고정한다.
  - `StructuralStep`의 연산: `CheckApply()`(지금 적용할 수 있는지 — World Tick·hook 안이면 `Busy`, 할당하지 않는다), `Apply(toRedoSide)`(쪽을 뒤집는다 — 실패하면 쪽 그대로), `Covers(handle)`(이 단계의 hold·부분 트리가 덮는 handle인지 — 고정 제외), `BoxCount()`(예산 계수). 교환 상태(`redoSide`)는 기록부가 단계 칸에 두고 성공할 때만 뒤집는다(값 대상과 같은 규칙).
  - 기록부 진입: `TransactionHistory::CheckStructuralEntry()`가 구조 진입점의 첫 검사다. 열린 Transaction 없음 `NotFound`, 적용 중·열린 편집·진행 중 `InteractiveEdit`(코어 `CheckEditEntry`) `Busy`. 진입점은 World를 바꾸기 전에 이것을 부르고, 바꾼 뒤 `RecordStructural(step)`으로 단계를 더한다(같은 검사를 다시 한다 — 실패는 진입점이 되돌린다). 단계를 더할 때 같은 Transaction의 참조 기록 고정 중 그 단계가 덮는 handle의 고정을 놓는다.
  - 열린 편집 세기: 기록기가 `OnBeforeEdit`의 serial을 열린 목록에 넣고(origin과 관계없이), 같은 serial의 `OnAfterEdit`(Interactive 갱신 제외)·`OnEditCancelled`(origin `Undo` 포함 — 기록 철회만 origin `Undo`를 거른다)가 뺀다(Interactive Cancel 뒤의 `OnAfterEdit(Committed)`는 이미 빠진 serial이라 무동작). 편집 중첩은 호출 재귀라 얕다. 목록은 이름 있는 상수 `MaxNestedEdits`(64) 크기의 고정 칸이고 넘치면 Fatal이다(계약 위반 — 관찰자 재귀 폭주).
  - 참조 기록 고정: 기록 필드(`TransactionField`)가 `UndoReferenceValue`와 고정 목록(`RootRef<Object>`)을 함께 쥔다. 기록 때와 그 대상이 쓰인 적용 뒤마다 기록의 handle(`UndoReferenceValue::AppendHandles` — Map 포함, 코어 추가)을 다시 고정한다. 교환 직후부터 다시 고정할 때까지(관찰자·AfterUndo·통지·되쓰기 콜백이 돈다) 빈 틈이 없도록, 적용은 첫 쓰기 전에 적용할 대상들의 참조 필드 지금 내용(교환 뒤 기록에 들어올 handle)과 기록 내용을 함께 따로 고정해 두고(다리 고정 — 할당 실패는 쓰기 전 실패, 죽은 대상의 읽기 실패는 건너뜀) 적용이 끝나면 놓는다. 기록 내용도 쥐는 까닭(개정 12): 단계 여럿이 같은 (객체, 필드)를 담으면 앞 단계가 객체에 넣은 기록 handle을 뒤 단계 교환이 다시 떼어 내 다시 고정 전까지 아무도 쥐지 않는다. 교환은 처음의 객체 내용과 기록 내용 사이의 순열이므로 둘을 모두 쥐면 적용 동안 빈틈이 없다. null·같은 Transaction의 구조 단계가 덮는 handle·중복은 고정하지 않는다. 고정 실패(죽은 handle·할당)는 Warning이고 기록은 둔다(적용이 그 객체의 실패로 알린다).
  - 예산 계수: 값 상자는 1, 참조 기록은 담은 서로 다른 non-null handle 수(최소 1)다. 고정할 때마다(기록 때·적용 뒤) 다시 센다 — 적용 뒤 기록이 원소가 많은 쪽을 담으면 계수도 커진다(예산은 Transaction을 열 때 본다).
  - 결과: `TransactionOutcome`에 구조 단계 수 결과(`structuralApplied`·`structuralFailed`·`structuralError` — 첫 오류)를 더한다. 값 단계 결과는 `objects`에 합한다.

**ST4c3c — EditorBackend: 구조 기록·진입점**

- **모듈 의존:** EditorBackend가 World에 기댄다(17.9절).
- **진입점:** `EditorBackend/WorldEditing/StructuralEdits.h`의 17.9절 함수들이다. 삭제는 17.3절 1–5단계 그대로다.
  - 1단계 들어오는 강한 참조 찾기는 Registry 훑기다. 코어에 참조자 찾기 API를 더한다(간선 수는 `ObjectRegistry::FindStrongReferrers`, 필드 대응은 `CollectStrongReferrers` — 결과마다 owner·최상위 FieldId·모양, ST4c3c c1). GC trace는 필드를 알려 주지 않기 때문이다. 모양이 ST4c3a·ST4c3a2 밖(struct 멤버·정적 배열 안)이면 삭제 전체가 `Unsupported`다. 끊지 못한 참조를 남긴 채 지우지 않는다.
  - **World 장부 간선은 뺀다:** Level `actors_`(Level → Actor), Actor `components_`·`rootComponent_`처럼 World가 관리하는 소유 간선은 1단계 대상이 아니다. 구조 기록의 위치(17.5절)가 맡는다. 값 기록으로 끊으면 undo 때 `RestoreActor`가 넣은 항목을 값 단계가 다시 써 중복된다.
  - **함께 지우는 루트 사이 참조도 끊는다:** 여러 루트를 함께 지울 때 서로 다른 삭제 루트 사이의 강한 참조도 들어오는 참조처럼 기록하고 null로 쓴다. 스냅샷은 루트마다 따로라, 먼저 되살리는 쪽의 강한 import가 아직 `Held`인 다른 루트를 가리키면 로드가 `StaleHandle`이기 때문이다. 값 단계는 모든 되살리기 뒤에 적용되므로 되쓰기가 성립한다.
  - **null 쓰기는 강제다:** 끊기는 편집 진입점(EditField)이 아니라 참조 기록을 만든 뒤 null 내용을 적용하는 되쓰기다(ReadOnly·Required·CanEdit·검증 hook을 보지 않는다 — UE 강제 삭제가 ReadOnly 참조도 null로 만드는 것과 같다). 기록은 값 단계에 확정 기록으로 넣는다.
  - **redo 삭제·Spawn undo는 3–5단계다:** 되살린 뒤 스냅샷 byte를 버리므로 "있음 → 없음"은 같은 설정으로 다시 찍는다(17.6절 "4·5단계"를 3–5단계로 정정). 다시 찍기 실패(예산·OutOfMemory)는 파괴 없이 그 단계의 실패다.
  - 2단계 부착 떼기는 Attach 구조 단계다.
- **hold:** 17.8절 규칙이다. 되살리기 성공 뒤 놓고, 삭제·redo 때 빈 hold에 등록한다.
- **통지:** `TransactionEvent`에 그 적용에서 되살린 handle 목록과 없앤 handle 목록을 싣는다. 목록은 통지 동안만 유효하다.
- **예산:** `TransactionLimits::maxSnapshotBytes`(기본 `DefaultMaxTransactionSnapshotBytes` 256 MiB)를 둔다. Begin의 예산 초과 버리기는 상자 수와 스냅샷 byte를 함께 본다.

**ST4c3c 나눔과 API(개정 10)**

- **c1 — 참조자 찾기·강제 끊기(World 비의존):**
  - 코어 `ObjectRegistry::FindStrongReferrers(access, targets, out)`(편집 데이터와 무관한 일반 API): 공개된 살아 있는 객체(파괴 요청·cutoff 제외)를 모두 돌며 GC와 같은 강한 간선 방문(`VisitStrongEdges` — 표 또는 Trace)으로 targets에 닿는 간선 수를 센다. 결과는 (owner, 간선 수)다. 처리 표시 아래 잠금 밖에서 돈다(그 사이 변경은 `Busy`). Outer 간선은 필드가 아니라 세지 않는다. 생성 트랜잭션이 열려 있으면 `Busy`다(staged 객체는 순회에서 빠져 그 참조를 못 본 채 끊고 지우면 Commit이 지운 대상을 가리키는 참조를 게시한다 — `Collect`와 같은 조건, 개정 12).
  - `CollectStrongReferrers(registry, access, targets, out)`(`Object/EditObjects.h`, 편집 데이터 전용): 위 결과의 owner마다 최상위 참조 필드(ObjectRef·ObjectRefArray·ObjectRefMap·StructRefArray — 기록과 같은 모양)를 읽어 필드마다 (owner, FieldId, 모양, 간선 수)를 낸다. 필드로 설명되지 않은 간선(struct 멤버·정적 배열·기록할 수 없는 StructRefArray·수동 Trace 간선)이 남으면 그 수를 모양 `None`·빈 FieldId 항목으로 낸다. 같은 handle이 여러 번 들어 있으면 그 수만큼 센다.
  - 참조 기록 끊기: `UndoReferenceValue::NullTargets(match, user)`(ScriptRuntime 30장 32.32절 EI6c2a에서 `ReplaceTargets(replace, user)`로 일반화 — 끊기는 null을 돌려주는 replace, Map 연산 `replaceMatching`) — 기록 안의 handle 중 match가 참인 것을 null로 바꾸고 그 수를 낸다(Map은 연산 표에 `nullMatching` 칸을 더한다 — 키는 그대로, 값만 null).
  - 기록부 `TransactionHistory::CutStrongReferences(targets, filter, user)`: `CheckStructuralEntry` 뒤 `CollectStrongReferrers`로 찾고 filter(진입점이 World 장부 간선·같은 부분 트리 안 참조를 뺀다)를 통과한 항목을 끊는다. 하나라도 모양 `None`이면 아무것도 쓰지 않고 `Unsupported`다. owner마다 필드를 모아 참조 기록을 찍고(`CaptureUndoReferences`) `NullTargets`로 끊은 내용으로 바꾼 뒤 `ApplyUndo` 한 번으로 강제 되쓴다(ReadOnly 포함 — 기록은 적용 전 내용을 담게 된다). 쓰인 owner의 기록은 열린 값 단계에 확정 기록으로 넣는다(같은 (owner, 필드)의 기록이 이미 있으면 그 옛 기록을 두고 새 기록은 버린다 — 첫 기록 규칙). 대상별 실패가 있으면 쓰인 owner를 그 기록으로 곧바로 되돌리고(기록은 그때 끊기 전 내용을 담는다) 첫 오류로 실패한다 — 실패는 "아무것도 쓰지 않음"이다(진입점이 `TransactionScope`로 닫아도 끊기만 남은 Transaction이 생기지 않는다, 개정 12). 되돌리지 못한 owner만 Error 로그와 함께 기록으로 남아 Transaction의 undo·Cancel이 되돌린다.
  - **Required 필드는 끊지 않는다(개정 12):** 거른 항목 중 Required 필드(값·원소마다 non-null — 저장이 null을 거부한다)가 있으면 `Unsupported`다(owner의 패키지를 저장할 수 없게 만들지 않는다 — 사용자가 먼저 참조를 바꾼다). `StrongReferenceField::required`가 알린다. World 장부 간선(Level `actors` 등 Required)은 거르기가 먼저 뺀다.
  - **관찰자:** 끊기 쓰기는 다른 되쓰기처럼 `OnUndoApplied`(origin `Undo`)로 알린다. dirty는 `RewriteHandler`가 알린다. origin으로 사용자 편집만 고르는 관찰자는 끊기를 보지 않는다.
  - **결과를 받지 못함은 Fatal(개정 12):** 기록기가 대상별 결과(`OnUndoApplied`)를 받지 못하면 어느 대상이 쓰였는지 모른다. 교환 상태와 기록이 어긋나므로 적용·끊기 모두 계약 위반 Fatal이다(관찰자 목록은 진입에서 확인한다).
- **c2 — World 구조 기록·진입점:** `StructuralRecord`(Subtree — Actor 생성·삭제), `SpawnActorRecorded`·`DestroyActorsRecorded`, 스냅샷 예산, 통지 목록.
- **c3 — Component·Attach:** `AddComponentRecorded`·`DestroyComponentRecorded`·`AttachRecorded`·`DetachRecorded`, 삭제 2단계 부착 떼기.

**ST4c3c c2 상세(개정 13)**

- **간선 거르기:** `CutStrongReferences(targets, filter, edge, user)`. `filter`는 항목(owner, 필드)을, `edge`는 그 안의 handle 하나(owner, target)를 거른다. 끊을 handle이 하나도 남지 않은 필드·owner는 쓰지도 기록하지도 않는다. 결과는 실제로 null로 바꾼 handle 수다.
- **World 추가:** `World::CheckSettle()` — `Settle`의 진입 검사만(Tick·hook 안 `Busy`, Created `InvalidArgument`, 종료 이후 `ShuttingDown`). 바꾸지 않는다. 구조 기록의 `CheckApply`가 쓴다.
- **`StructuralStep` 추가(기본 구현이 있어 가짜 단계는 그대로):**
  - `Objects()`: 이 단계가 만들거나 없애는 객체 handle(부분 트리 노드 전부 — 통지용).
  - `ObjectsPresent()`: 지금 그 객체가 있는 쪽인지.
  - `SnapshotBytes()`: 지금 쥔 스냅샷 byte(예산).
- **통지 목록:** `TransactionEvent::revived`·`removed`. undo·redo·Cancel 적용에서 구조 단계가 성공할 때마다 그 단계의 `Objects()`를 `ObjectsPresent()`에 따라 한쪽에 붙인다. 자리는 첫 쓰기 전에 이번 방향 구조 단계 `Objects()` 크기 합만큼 확보한다. 적용 중 부분 트리가 커져 붙이기가 실패하면 Warning이다. 목록은 `UndoApplied`·`RedoApplied`·`Canceled`와 Cancel이 Transaction을 남길 때의 `Finalized`에 실리고, 발행 동안만 유효하다(구독자의 재진입이 지우지 않게 기록부가 적용마다 새 목록을 넘긴다).
- **스냅샷 예산:** `TransactionLimits::maxSnapshotBytes`(기본 `DefaultMaxTransactionSnapshotBytes` 256 MiB). `TransactionHistory::SnapshotBytes()`는 모든 Transaction 구조 단계의 합이다. Begin의 오래된 것 버리기는 Transaction 수·상자 수·스냅샷 byte 중 하나라도 넘으면 계속한다. 혼자서 스냅샷 예산을 넘은 Transaction을 버릴 때는 이름과 크기를 Warning으로 남긴다.
- **기록부 Registry:** `TransactionHistory::Registry()`. 진입점은 그것이 `world.Objects()`인지 본다(아니면 `InvalidArgument` — 다른 Registry의 기록부).
- **레벨 스크립트 루트(LS4b1):** Level의 레벨 스크립트는 액터와 같은 기록을 쓰고 World의 전용 짝(`DestroyLevelScript`·`RestoreLevelScript`)으로 없애고 되살린다. `Level.levelScript`는 장부 간선이라 끊기에 넣지 않는다([LevelScript 11.10절](../LevelScript/06-Implementation.ko.md)).
- **World 구조 기록(`SubtreeRecord`, EditorBackend 내부):** 항목 여럿을 담는다(삭제 한 번의 루트마다 하나, Spawn은 하나). 항목은 루트·Level·위치(Level `actors` 색인)·노드 목록(`CollectSubtree`)·스냅샷 byte·외부 handle·hold·있음 표시다. 기록 종류가 redo 쪽의 있음을 정한다(Spawn은 있음, 삭제는 없음). `Apply(toRedoSide)`는 그에 맞춰 없애기 또는 되살리기다.
  - **없애기(있음 → 없음):** 있는 항목마다 노드 목록·Level·위치를 지금 상태에서 다시 구한다. 모두 스냅샷을 찍는다(17.5절 설정 — 하나라도 실패하면 아무것도 바꾸지 않고 그 오류). 그 뒤 모두 `DestroyActor(root, hold)`, `Settle` 한 번, 동기 `Collect` 한 번이다(`Collect`는 기록부가 덮인 고정을 놓은 뒤의 `Finish` — 개정 14). 회수되지 않은 노드(`InspectLifecycle`이 `Retired`가 아님)는 Warning이다(회수 대기 — 되살리기 전에 다시 수집한다).
  - **되살리기(없음 → 있음):** 회수 대기 노드가 있으면 먼저 `Collect` 한 번이다. 항목을 (Level, 위치) 오름차순으로 `RestoreActor`한다. 위치는 없앨 때의 색인이라, 오름차순으로 넣으면 같은 Level의 여러 항목이 원래 순서로 돌아간다. 성공한 항목은 스냅샷·외부 handle·import 고정을 버리고 hold를 놓는다(17.8절). 실패한 항목은 없음으로 두고 같은 Level의 뒤 항목은 건너뛴 뒤(개정 15 — 위치 색인이 어긋난다) 다른 Level을 계속하고 첫 오류다.
  - **부분 실패:** 있음 표시는 항목마다다. 기록부는 구조 단계를 방향마다 늘 적용하고(개정 14), 이미 그 쪽인 항목은 아무것도 하지 않는다. 그래서 같은 방향을 다시 적용하면 남은 항목만 한다.
  - `CheckApply`는 `world.CheckSettle()`, `Covers`는 정렬한 노드 목록의 이분 탐색, `BoxCount`는 항목 수, `SnapshotBytes`는 스냅샷 byte 합이다.
  - 수명: 기록이 World를 가리킨다. 기록부(`RegistryEditing`)는 World보다 먼저 부순다(hold가 Registry보다 먼저 놓이는 15.2절 순서와 같다).
- **진입점(`EditorBackend/WorldEditing/StructuralEdits.h`):**
  - 공통: 기록부 Registry가 `world.Objects()`가 아니면 `InvalidArgument`, 편집 World가 아니면 `Unsupported`다. `CheckStructuralEntry`가 `NotFound`(열린 Transaction 없음)면 기록 없이 연산하고 Warning을 남긴다(15.4절). 그 밖의 오류는 그대로 돌려준다.
  - `SpawnActorRecorded(history, world, type, params)`: Spawn → 기록(있음 쪽) → `RecordStructural`이다. 기록·더하기가 실패하면 Actor를 파괴 요청하고 그 오류다.
  - `DestroyActorsRecorded(history, world, actors)`:
    1. 검사: 빈 목록·중복은 `InvalidArgument`, 이 World의 파괴 대기 아닌 Actor여야 한다(`GetActorState` 오류 그대로, `PendingDestroy`는 `InvalidArgument`).
    2. 루트마다 `CollectSubtree`로 삭제 집합을 만든다(노드 → 루트 번호, 정렬).
    3. **부착 검사(c3에서 없앰 — 아래 "c3 상세"의 기록된 떼기·승격으로 대신한다):** 삭제 집합 밖 SceneComponent가 안쪽에 붙어 있거나, 한 루트의 노드가 다른 삭제 루트의 노드에 붙어 있으면 `Unsupported`다. 기록 없는 떼기(`DetachForDestroy`)로 잃지 않게 막는다. c3이 기록된 Detach로 대신한다. 부분 트리에서 삭제되지 않는 바깥 부모로의 부착은 받는다 — `RestoreActor`가 다시 붙인다.
    4. `CutStrongReferences(삭제 집합, 거르기)`:
       - 항목 거르기는 World 장부 간선(Level `actors`, Actor `components`·`rootComponent`)을 뺀다.
       - 간선 거르기는 owner와 대상이 같은 루트의 부분 트리면 뺀다. 다른 루트 사이와 바깥 owner의 간선은 끊는다.
       - Required 필드 검사(c1 리뷰)는 간선 거르기가 남긴 handle이 있는 필드만 본다 — 같은 루트 안 Required 참조는 삭제를 막지 않는다.
       - 모양 `None` 항목은 owner가 삭제 집합 밖이면 남겨 `Unsupported`가 된다. owner가 안이면 루트가 하나일 때만 뺀다(부분 트리 안 간선 — 스냅샷이 담는다). 루트가 여럿이면 어느 루트를 가리키는지 알 수 없어 남긴다(`Unsupported` — 루트별로 지운다).
    5. 기록(루트마다 항목, (Level, 위치) 순)을 만들어 스냅샷·파괴·`Settle`(분리)까지 하고 `RecordStructural`한 뒤 동기 `Collect`(회수)한다. 회수를 기록 뒤에 두는 까닭: 4의 끊기 기록이 끊긴 대상(삭제 노드)을 고정하고 있고, 그 고정은 `RecordStructural`이 구조 단계가 덮는 handle로 놓는다. 먼저 수집하면 지운 노드가 회수 대기로 남는다. 분리가 실패하면 아무것도 지우지 않고 그 오류다(일부 파괴 요청만 실패하면 지운 것은 기록한다). `RecordStructural`이 실패하면 기록으로 되살리고 그 오류다.
    - 끊기 뒤의 실패는 개정 14에서 바뀌었다(끊기 영수증으로 되돌린다 — 아래).
  - 시험(EditorTests, 편집 World): Spawn undo·redo 왕복과 같은 handle, 삭제 undo·redo 여러 번(Level 순서·handle·Entity ID), 바깥 강한 참조 끊기와 되살리기, 두 루트가 서로 참조, 루트 하나 안 참조는 그대로, 바깥 부모 부착 유지, 바깥 자식 부착 `Unsupported`, 열린 Transaction 없음 기록 없이 진행, 통지 목록, 스냅샷 예산 버리기, 게임 World `Unsupported`, 다른 Registry `InvalidArgument`.

**ST4c3c c2 리뷰 반영(개정 14)**

- **덮개는 기록부 전체다(리뷰 상 1·하 7):** 참조 기록 고정·다리 고정·스냅샷 import 고정은 기록부의 모든 Transaction(떼어 둔 redo 목록·예산 초과분 포함)의 구조 단계가 덮는 handle을 빼고 쥔다(`TransactionHistory::IsCovered(handle)`). 다른 Transaction의 참조 기록이 지운 노드를 고정해 회수가 막히고, 그 삭제의 undo가 영구 실패해 앞 기록까지 막히던 길을 닫는다. 구조 단계를 더할 때와 구조 단계가 객체를 바꾼 적용 뒤마다 기록부 전체에서 그 단계가 덮는 고정을 놓는다(값 기록의 고정과 다른 구조 단계의 import 고정 — 그리고 그 단계 자신의 import 고정 중 다른 구조 단계가 덮는 것). 덮인 handle은 그 단계의 hold가 "없음" 동안 같은 generation을 지키고, "있음" 동안은 살아 있는 객체다. 남는 빈틈: "있음" 동안 기록 밖에서 그 객체를 지워 회수되면 덮였던 기록의 적용이 그 객체의 실패로 알린다(로그).
- **덮개는 기록 순서와 맞는다:** undo·redo는 Transaction 순서의 역·정방향이라, 한 handle을 덮는 단계가 "없음"인 동안 그 handle을 쓰는 기록은 그 단계보다 뒤에 적용되지 않는다(삭제 뒤 Transaction은 지운 handle을 담을 수 없고, Spawn 앞 Transaction도 그렇다).
- **스냅샷 import 고정(리뷰 상 2 — UE `FTransaction::AddReferencedObjects`):** "없음" 항목은 스냅샷의 강한 import(바깥 대상)를 `RootRef`로 쥔다. 바깥 대상이 지운 Actor만의 강한 참조로 살던 객체(예: Level 패키지 Outer의 Actor 아닌 객체)여도 회수되지 않는다. 약한 import는 쥐지 않는다(약한 참조 규칙). 되살리면 놓는다. 고정 실패는 Warning이다(되살리기가 그 import의 실패로 알린다).
- **`StructuralStep` 계약(리뷰 중 3·4·8):**
  - `Apply(toRedoSide)`는 항목마다 목표 쪽으로 옮긴다. 이미 그 쪽인 항목은 아무것도 하지 않는다(같은 방향을 다시 불러도 같은 결과). 일부만 옮기고 실패할 수 있다.
  - 기록부는 구조 단계를 방향마다 늘 적용한다(쪽 표시로 건너뛰지 않는다 — 단계 칸의 `redoSide`는 없앤다). 부분 실패 뒤 redo가 남은 항목을 건너뛰거나, 되살린 항목을 둔 채 끊기 값 단계가 다시 적용되는 어긋남이 없다.
  - `Prepare()`(새): 첫 쓰기 전에 부른다. 할당해도 된다(World 기록은 "있음" 항목의 부분 트리를 다시 구한다 — 통지 목록 확보의 크기). 실패는 쓰기 전 실패다.
  - `AppendChanged(revived, removed)`(새): 마지막 `Apply`가 있음·없음을 바꾼 객체를 붙이고 그 수를 낸다(성공·실패 모두). 기록부는 첫 쓰기 전에 각 목록을 이번 적용 모든 구조 단계의 `Prepare` 뒤 `Objects()` 합만큼 확보한다. 적용 중 다시 구한 부분 트리는 그 순간 있는 노드뿐이고, 그것은 `Prepare` 때 있었거나 앞 단계가 되살린 노드라 합을 넘지 않는다.
  - "쓴 것"(개정 15에서 바뀜 — 아래): 구조 단계는 성공했거나 바꾼 객체가 있으면 쓴 것이다. 바꾼 것 없이 실패한 첫 단계만 쓰기 전 실패(Failure)다. 바꾼 것이 있는 실패는 단계별 실패이고 통지 목록에 실린다.
  - `Finish()`(새): 적용으로 객체를 바꾼 단계마다 기록부가 덮인 고정을 놓은 뒤 부른다. World 기록은 여기서 동기 `Collect`로 회수한다(그 전에는 다른 기록의 고정이 회수를 막을 수 있다). `RecordStructural`도 단계를 더하고 고정을 놓은 뒤 `Finish`를 부른다 — 진입점은 회수를 따로 부르지 않는다.
  - `ReleaseCoveredPins(covering)`(새): 이 단계가 쥔 고정(import) 중 covering이 덮는 것을 놓는다.
- **기록 확보(리뷰 중 5의 일부):** `TransactionHistory::ReserveStructural()`이 단계 칸과 단계 목록 자리를 미리 확보한다(구조 진입 검사 포함). 확보한 뒤의 `RecordStructural`은 할당하지 않는다(실패 처리는 개정 15에서 바뀌었다 — 아래). 진입점은 World를 바꾸기 전에 확보한다 — 지운 뒤 기록하지 못해 되살리는 경로(회수를 막는 끊기 고정 때문에 되살릴 수도 없던 경로)를 없앤다.
- **끊기 영수증(리뷰 중 5):** `CutStrongReferences(targets, filter, edge, user, receipt)`가 쓴 (owner, 필드)와 끊기 전 기록을 `CutReceipt`에 남긴다(새로 넣은 기록은 Transaction의 것을 가리키고, 첫 기록 규칙으로 버릴 기록은 영수증이 쥔다). `RevertCut(receipt)`은 그 기록으로 되쓰고(ApplyUndo) 새로 넣은 기록을 Transaction에서 뺀다. 되돌리지 못한 owner는 Error 로그와 함께 기록으로 남는다. 영수증은 같은 열린 Transaction에서만 쓴다(아니면 `InvalidArgument`).
  - 진입점은 스냅샷 실패 등 아무것도 지우지 못한 실패에서 `RevertCut` 뒤 오류다(끊기만 담은 Transaction이 확정되지 않는다).
  - 일부 파괴 요청만 실패하면 지운 것은 기록하고, 남은 Actor로 가는 끊긴 참조는 끊긴 채 기록에 남는다(Error 로그 — undo가 되돌린다). 남은 Actor의 참조만 되돌리면 같은 필드가 지운 Actor를 함께 가리켜 owner 원자 되쓰기가 실패하기 때문이다. 파괴 요청 실패는 검사 뒤라 할당 실패뿐이다.
- **진입·적용 전 검사(리뷰 중 6):** 공통 진입은 `world.CheckSettle()`(Tick·hook 안 `Busy`)도 본다. 삭제 진입과 World 기록의 `CheckApply`는 코어 `ObjectRegistry::CheckCollectSafepoint(access)`(새 — 개정 15에서 이름과 증분 cycle 처리가 바뀌었다, 아래)도 본다. 쓰기 전에 거부해 회수 대기로 남는 일을 막는다.
- **노드 목록 다시 만들기(리뷰 하 9):** 덮개·통지 목록은 새 배열에 만든 뒤 맞바꾼다. 할당이 실패하면 옛 목록을 둔다(Warning).
- **적용 안 정리(리뷰 하 11):** 구조 적용의 `Settle`은 이 기록과 무관한 미룬 편집 효과·파괴 대기도 처리한다. 그 안의 hook 편집은 적용 중이라 기록되지 않는다(15.4절 적용 중 편집 규칙). 문서로만 남긴다.
- **남은 것(리뷰 하 10):** 루트가 여럿일 때 안쪽 owner의 모양 `None`은 같은 루트 안이어도 `Unsupported`다(안전한 쪽 — 루트별로 지운다).
- 시험: 다른 Transaction이 고정한 노드 삭제 뒤 undo·redo, 바깥 비-Actor 객체만 가리키던 Actor 삭제·Collect 뒤 undo, 여러 루트 중 일부 되살리기 실패 뒤 redo·undo와 통지(이름 점유로 실패시킨다), 끊기 영수증 되돌리기, hook·Borrow 안 삭제 진입 `Busy`, 가짜 구조 단계의 늘 적용·부분 실패 계약.

**ST4c3c c2 재검토 반영(개정 15)**

- **확보 풀(재검토 1):** `ReserveStructural(steps = 1)`은 단계 칸 steps개를 기록부의 확보 풀에 쌓고 단계 목록 자리를 steps + 1(hook 값 단계)만큼 잡는다(0은 `InvalidArgument`). 풀에 칸이 남은 동안 `RecordStructural`은 구조 진입 검사를 다시 하지 않는다 — 열린 Transaction(아니면 `NotFound`)과 적용 중이 아님(`Busy`)만 본다. 진입점이 World를 바꾸는 사이 hook이 연 Interactive 편집 등이 이미 바꾼 World의 기록을 막지 않게 한다. 중첩 진입이 칸이나 자리를 먼저 쓰면 자리를 늘린다(그때만 할당). Transaction이 닫히면(End 바깥·성공한 Cancel — 실패한 Cancel은 Transaction과 함께 풀을 남긴다) 버린다. 칸은 소비자에 묶이지 않으므로 남은 칸이 다음 기록의 진입 검사를 건너뛰게 하지 않는다: `ReserveStructural`이 중간에 실패하면 넣은 칸을 돌려놓고(아무것도 바꾸지 않는다), 진입점은 확보 뒤 기록 없이 끝나면 `CancelReservation(steps)`로 돌려놓는다(진입점 안 guard).
- **확보한 기록의 실패는 Fatal이 아니다(재검토 1):** 그 사이 hook이 Transaction을 닫거나 자리를 다시 늘리지 못하면 `RecordStructural`이 실패한다. Spawn은 만든 Actor를 파괴 요청하고 그 오류다. 삭제는 Error 로그 뒤 지운 것을 되살리고(`RestoreAll` — 되살리지 못한 Actor는 Error 로그와 함께 기록 없이 지워진 채다) 끊기를 되돌린 뒤(`RevertCut`) 그 오류다. c3에서는 바꾼 부착도 되돌린다. `RevertCut`은 hook이 닫은 Transaction도 다룬다: Cancel했으면 Cancel이 끊기를 이미 되돌렸으니 무동작 성공이고, End로 닫았으면 그 Transaction이 가장 최근이라 그 기록으로 되돌리고 기록을 빼며, 끊기만 담아 비었으면 End처럼 버린다. 그 뒤 다른 Transaction이 열렸거나 더해졌으면 `InvalidArgument`다(Error 로그 — 끊기는 그 Transaction의 undo가 되돌린다).
- **같은 Level 건너뜀(재검토 2):** 되살리기에서 실패한 항목 뒤의 같은 Level 항목은 건너뛴다(Warning). 위치 색인은 실패한 항목 자리를 셈에 넣은 값이라 넣으면 순서가 어긋난다. 항목이 (Level, 위치) 순이라 같은 Level 항목은 이웃한다. 다른 Level은 계속한다. c3의 Component 항목은 owner Actor가 같은 묶음이다.
- **잃은 루트(재검토 3):** "있음" 항목의 루트가 기록 밖(관찰자·스크립트의 직접 파괴)에서 낡은 handle이거나 파괴 요청 상태(`InspectLifecycle`이 `Alive`가 아님)면, 또는 World 상태가 파괴 대기(기록 밖 파괴 요청 뒤 정리 전 — lifecycle은 아직 `Alive`)면 그 항목을 `lost`로 표시하고 Warning 뒤 모든 적용에서 건너뛴다. `Prepare`는 그 때문에 실패하지 않는다 — 나머지 항목과 같은 Transaction의 다른 단계를 막지 않는다.
- **증분 cycle 닫기(재검토 4):** 코어 검사는 `CheckCollectSafepoint(access)`다(처리·생성 트랜잭션·Borrow 중 `Busy`, 증분 cycle은 보지 않는다 — 접근 규칙 오류는 그 오류). 증분 cycle은 회수 앞에서 닫는다: `Marking`은 `CancelCollection`, `Sweeping`·`Reclaiming`은 `FinishCollectionDeferringReclaim`(분류된 객체는 회수 목록에 남는다 — 다음 `Collect`·`DrainRetired`가 회수한다). 둘 다 같은 safepoint 조건이라 검사를 통과했으면 실패하지 않는다(실패하면 Warning 뒤 회수를 건너뛴다 — 회수 대기, 되살리기 전에 다시 수집한다). 편집 World의 증분 GC는 삭제가 끊어도 된다(다음 프레임이 다시 시작한다).
- **끊기 뒤 hook 편집(재검토 5):** `CutReceipt`는 끊은 직후 각 (owner, 필드)의 내용을 찍어 둔다(미리 확보 — 찍지 못한 항목은 보지 않는다). `RevertCut`은 되쓰기 전에 지금 내용과 견주어 다르면 Warning이다(그 사이 hook이 같은 필드를 바꿨다 — 되돌리기가 그 값을 덮는다). 되돌리기는 그대로 한다(끊기 전 상태가 기준이다). 찍기는 성공한 삭제에도 끊은 필드마다 한 번이다(끊기 자체와 같은 차수 — 영수증은 끊은 직후가 아니면 그 상태를 알 수 없다). 찍지 못하면 Warning이다(감지만 꺼진다).
- **재고정(재검토 6):** 덮개는 기록부 전체라, 덮던 구조 단계가 기록부에서 빠지면 그것 때문에 놓았던 고정이 다시 필요하다. `ReleaseRemoved`가 구조 단계가 있는 Transaction을 버린 뒤와, `Cancel`이 구조 단계가 있는 Transaction을 버린 뒤 기록부 전체를 다시 고정한다(`RefreshAllPins` — 참조 기록은 `PinReferences`로 다시 계산, 구조 단계는 새 가상 `RefreshPins(history)`). World 기록은 "없음" 항목의 강한 import 목록(스냅샷 때 남긴다)을 지금 덮개 밖의 것만 다시 고정한다. 이미 회수된 대상은 고정하지 못해 Warning이다(되살리기가 그 import의 실패로 알린다). 비용: 구조 단계가 있는 Transaction을 버릴 때마다 기록부 전체의 참조 기록을 다시 센다(기록부 예산 안 — ST4c3d에서 꽉 찬 기록부로 잰다).
- **"쓴 것"(재검토 7):** 구조 단계는 바꾼 객체가 있어야 쓴 것이다. 이미 목표 쪽이라 바꾼 것 없이 성공한 단계는 쓴 것이 아니다 — 뒤 단계가 바꾼 것 없이 실패하면 적용 전체가 Failure이고 위치가 그대로다.
- 시험: 삭제 도중 hook이 End로 닫으면 되살리기·끊기 되돌리기·빈 Transaction 버림, 닫힌·Cancel한·뒤에 다른 Transaction이 있는 영수증의 `RevertCut`, `CancelReservation` 뒤 진입 검사, `Sweeping` 중 삭제, 덮던 삭제를 버린 뒤 앞 삭제의 import 재고정(root 수), 정리 전 기록 밖 파괴 뒤 redo의 lost, 바꾼 것 없는 성공 뒤 실패의 Failure, 확보 칸이 남은 동안 Interactive 편집 중 기록·칸을 다 쓰면 `Busy`·닫힌 뒤 풀 버림, redo 쪽 버림과 Cancel 뒤 재고정(Collect에 살아남음), Entity ID 점유로 앞 항목이 실패하면 같은 Level 뒤 항목도 없는 채이고 점유를 치운 뒤 원래 순서로 되살림, 기록 밖에서 지운 Spawn 루트의 undo·redo 건너뜀, `Marking` 중 삭제가 cycle을 닫고 슬롯을 붙잡음, 코어 `CheckCollectSafepoint`(Borrow·생성 중 `Busy`, 증분 cycle 중·취소 뒤 성공).

**ST4c3c c3 상세(개정 16)**

UE 기준(5.8): 편집 Actor 삭제는 `UWorld::DestroyActor`가 붙은 자식 Actor를 `KeepWorldTransform`으로 떼고 자신도 부모에서 `KeepWorldTransform`으로 뗀다(LevelActor.cpp `Detach this actor's children`·`Detach from anything we were attached to` — 모두 Modify로 Transaction에 남는다). Component 삭제(서브오브젝트 편집기)는 Instance Component만 받고 `USceneComponent::DestroyComponent(bPromoteChildren = true)`로 자식을 승격한다(SceneComponent.cpp:1351 — 루트가 아니면 자신을 부모에서 `KeepWorld`로 떼고, 자식 중 EditorOnly 아닌 첫 자식(없으면 첫 자식)을 그 부모에 `KeepWorld`로 붙이고, 나머지 자식을 승격한 자식 아래에 `KeepWorld`로 붙인다).

- **진입점(`EditorBackend/WorldEditing/StructuralEdits.h`):**
  - `AddComponentRecorded(history, world, actor, type)`(템플릿 `<T>` 포함): `World::AddComponent`의 결과를 Spawn 종류 부분 트리 기록으로 남긴다(루트가 Component). 실패 규칙은 `SpawnActorRecorded`와 같다(확보 → 추가 → 기록, 기록 실패면 파괴 요청). **루트 없는 Actor(개정 20):** 새 Component가 SceneComponent이고 Actor에 루트(`Actor::RootComponent()`)가 없으면 그것을 루트로 둔다(UE 5.8 `USubobjectDataSubsystem::AddNewSubobject` — SubobjectDataSubsystem.cpp 1143–1151행). 루트 지정은 같은 Transaction의 둘째 단계 `RootRecord`(Actor, 전 루트 null, 뒤 루트)로 남는다(확보 2) — undo는 뒤에서부터라 루트를 비운 뒤 Component를 없애고, redo는 되살린 뒤 루트를 다시 둔다(부분 트리 되살리기는 Actor의 `rootComponent`를 되돌리지 않는다). 두 단계를 다 만든 뒤 루트를 두고 Spawn·`RootRecord` 순으로 기록한다. 만들기·루트 지정·첫 기록이 실패하면 추가 전체를 되돌린다(Component 파괴 요청·기록 없음). 둘째 기록만 실패하면(첫 기록 바로 뒤라 같은 조건이 바뀌지 않아 사실상 없다) 루트만 비우고 Warning을 남긴다 — Component는 기록된 추가로 남는다. Transaction 밖이면 기록 없이 루트만 둔다.
  - `DestroyComponentsRecorded(history, world, components)`: 아래 Component 삭제다.
  - `AttachRecorded(history, world, child, parent, rules = KeepWorldTransform(), socket = {})`·`DetachRecorded(history, world, child, rule = KeepWorld)`: 부착 하나를 바꾸고 부착 기록으로 남긴다(UE 편집 부착·떼기의 기본이 `KeepWorldTransform`이다). child·parent는 이 World의 파괴 대기 아닌 SceneComponent다. 오류는 `SceneComponent::AttachTo`·`Detach`의 오류다(아무것도 바꾸지 않는다). 이미 그 상태면 기록 없이 성공이다.
- **부착 기록(`AttachRecord` — `StructuralStep`):** 항목은 (child, 전 상태, 뒤 상태)이고 상태는 (부모, socket, 상대 Transform)이다. 적용은 redo면 앞에서부터 뒤 상태로, undo면 뒤에서부터 전 상태로 항목마다 옮긴다. 지금 상태가 목표와 같으면 건너뛴다(같은 방향을 다시 불러도 같다 — 같은 child가 여러 항목에 나와도 순서대로 거치면 끝 상태가 맞다). 옮기기는 목표 부모가 없으면 `Detach(KeepRelative)`, 있으면 `AttachTo(부모, KeepRelativeTransform, socket)` 뒤 상대 Transform이 다르면 `SetRelativeTransform(목표)`다(성분 비교 — 기록한 값을 그대로 되쓴다). 실패한 항목은 Warning 뒤 계속하고 첫 오류다(Mobility 거부·없는 부모 등). `Covers`·`Objects`는 비어 있다(부착은 객체를 없애거나 되살리지 않는다). `AppendChanged`는 옮긴 항목 수만 낸다. `CheckApply`는 `CheckSettle`이다. 기록은 진입점이 World를 바꾸면서 항목을 더한다(그때 할당 — 할당이 실패하면 이미 옮긴 항목을 거꾸로 되돌리고 그 오류).
- **부분 트리 기록의 Component 항목:** 항목의 루트가 Actor면 owner는 Level·위치는 Level actors 색인이고, Component면 owner는 소유 Actor·위치는 `Actor::Components()` 색인이다. 없애기는 `DestroyComponent(root, hold)`, 되살리기는 `RestoreComponent(owner, snapshot, imports, hold, position)`이다. (owner, 위치) 오름차순·같은 owner 뒤 항목 건너뜀·잃은 루트 규칙은 Actor 항목과 같다. 한 기록은 한 종류의 루트만 담는다.
- **부분 트리 기록이 부착을 함께 쥔다:** 삭제 기록은 안에 부착 기록 하나를 둔다(단계 하나 — 확보 1, 기록 실패의 되돌리기 하나). 없애기는 부착 항목을 뒤 상태로 옮긴 뒤(redo 다시 적용 — 처음 삭제 때는 이미 그 상태라 건너뛴다) 루트를 없앤다. 되살리기는 루트를 되살린 뒤 부착 항목을 전 상태로 옮긴다. 스냅샷은 떼어 낸 뒤 찍으므로 되살린 루트는 바깥 부모 없이 돌아오고 부착 기록이 원래 부모·socket·상대 Transform으로 다시 붙인다.
- **Actor 삭제의 떼기(c2의 부착 검사를 대신):** 파괴 전에 기록하며 뗀다(KeepWorld). (1) 삭제 노드인 SceneComponent의 부모가 같은 루트의 부분 트리 밖이면(바깥 또는 다른 삭제 루트) 뗀다. (2) 삭제 노드에 붙은 자식이 삭제 집합 밖이면 뗀다(다른 삭제 루트의 자식은 (1)이 그쪽에서 뗀다). 같은 루트 안 부착은 스냅샷이 담는다.
- **Component 삭제(UE 승격):** 받는 것은 이 World의 파괴 대기 아닌 Component다(소유 Actor도 파괴 대기가 아니어야 한다). 루트 Component(`Actor::RootComponent()`)와 선언 subobject(`ObjectRegistry::GetOrigin`이 `ClassSubobject` — UE Native 생성 Component)는 `Unsupported`다(되살리기가 `rootComponent`·subobject 필드를 되돌리지 않는다 — UE도 Instance Component만 지운다). 목록 순서대로 하나씩 SceneComponent면 UE `DestroyComponent(true)`의 비루트 경로를 기록하며 한다: 자신을 부모에서 떼고(KeepWorld — 부모가 없으면 건너뜀), 지금 자식 중 EditorOnly 타입(`TypeFlags::EditorOnly`) 아닌 첫 자식(없으면 첫 자식)을 그 부모에 붙이고(KeepWorld, socket 없음 — UE와 같다. 부모가 없으면 뗀다), 나머지 자식을 승격한 자식 아래에 붙인다(KeepWorld). 다른 Actor의 자식도 같다(UE 비루트 경로는 owner를 거르지 않는다). 뒤 Component의 자식 목록은 앞 Component 처리 뒤의 것이다. 승격한 자식은 지운 Component의 옛 색인에 넣는다(개정 18).
- **삭제 순서(Actor·Component 같다):** 진입 검사·`CheckCollectSafepoint` → 검증 → 삭제 집합 → 1단계 끊기(영수증) → `ReserveStructural(1)` → 기록 만들기 → 기록하며 떼기·승격 → 없애기(`Detach` — 스냅샷·파괴·정리) → `RecordStructural`(회수). 끊기 뒤 실패는 부착 기록을 전 상태로 되돌리고(`Apply` undo 쪽) `RevertCut` 뒤 오류다. 없애기가 아무것도 지우지 못하면 같다. 기록 실패면 되살리기(`RestoreAll`) 뒤 부착을 되돌리고 `RevertCut`이다(c2 재검토와 같은 길).
- **통지:** 부착 변경은 SceneComponent의 부착 통지(기존 경로)로 알린다. TransactionEvent의 revived·removed는 부분 트리 노드만이다.
- 시험: AttachRecorded·DetachRecorded undo·redo 왕복(부모·socket·상대 Transform 정확히), 같은 상태 기록 없음, 바깥 Actor가 붙은 Actor 삭제 undo가 다시 붙임(월드 위치 유지 확인), 바깥 부모에 붙은 Actor 삭제·undo, 서로 붙은 두 루트 함께 삭제·undo, AddComponentRecorded undo·redo(같은 handle·이름·Components 순서), DestroyComponentsRecorded 승격(EditorOnly 아닌 첫 자식이 부모로, 나머지는 그 아래 — KeepWorld 월드 위치 유지)·undo가 원래 계층·순서로, 부모와 자식 Component 함께 삭제, 루트·선언 subobject `Unsupported`, 잃은 Component 루트 건너뜀.

**ST4c3c c3 리뷰 반영(개정 18)**

- **되돌리기 쓰기는 값 기록이 아니다(중 1):** 리뷰는 부착 옮기기의 `SetRelativeTransform`이 생성 setter의 통지를 지나 `Apply` 밖의 되돌리기(삭제 실패의 `fail`, 기록 실패의 되살리기, `ChangeAttachment`·`Record`의 되돌려 놓기)가 열린 Transaction에 상대 Transform 값 단계를 남긴다고 보았다. 확인 결과 생성 setter의 `Notify`는 구독자 통지(CN-D9)이고, 기록부의 값 기록은 편집 경로(`EditField` 등 `EditBatch` — `RecordBefore`)에서만 생긴다. 그래서 그 기록은 생기지 않는다(시험 `RestoreAttachmentIsNotRecorded`가 직접 setter도 확인한다). 그래도 옮기기는 World에 더하는 `SceneComponent::RestoreAttachment(parent, socket, relative, index)` 하나로 바꾼다(17.7절). 기록한 부착 상태(형제 색인 포함)를 그대로 되쓰고 Mobility 검사를 하지 않는다(UE 트랜잭션 직렬화가 `AttachParent`·`AttachChildren`·`RelativeLocation`을 되쓰는 것과 같다). 생성 setter를 지나지 않으므로 앞으로 setter가 기록에 이어져도 되돌리기가 값 기록을 남기지 않는다.
- **형제 순서(중 2):** 부착 상태에 부모 자식 목록 안 색인을 더한다(부모 없으면 0). 같은 부모·socket·상대 값이어도 색인이 다르면 다른 상태다. 옮기기는 그 색인 자리에 넣는다(끝을 넘으면 끝). 항목은 기록 순서대로 상태를 남기므로, 뒤에서부터 전 상태로 옮기면 원래 목록이 돌아온다. Component 삭제의 승격은 UE처럼 승격한 자식을 지운 Component가 있던 색인에 넣는다(UE SceneComponent.cpp:1411·1445 `AttachChildren.Insert(ChildToPromote, Index)`). 넣기는 World에 더하는 `SceneComponent::ReorderChild(child, index)`다(UE `AttachChildren.Remove`·`Insert`). 개정 16의 "승격한 자식을 옛 자리에 끼우지 않는다"를 지운다.
- **부분 트리 안 순서:** 되살리기는 노드 순서(`CollectSubtree`)로 자식 목록을 다시 링크한다. 그래서 스냅샷 때 자식이 둘 이상인 노드마다 자식 순서를 항목에 남기고, 되살린 뒤 부착 기록보다 먼저 `ReorderChild`로 맞춘다. 실패는 Warning이다(순서만 다르다). 저장·로드는 지금처럼 순서를 영속하지 않는다(부모에서 유도 — UE도 `AttachChildren`은 Transient다).
- **살아 있지 않은 대상(중 3):** 부착 항목의 child나 목표 부모가 살아 있지 않으면(lifecycle이 Alive가 아님 또는 Component 파괴 대기) Warning 뒤 그 항목을 건너뛰고 성공이다. 잃은 루트(c2 재검토)의 노드, 되살리기에 실패한 항목의 노드, `AttachRecorded` 뒤 기록 밖에서 지운 child가 여기에 든다. 표시를 남기지 않는다 — 되살리기가 나중에 성공하면 다음 적용이 다시 옮긴다.
- **스냅샷 실패는 아무것도 바꾸지 않는다(하 4):** `Detach`가 노드 목록·스냅샷에 실패하면 먼저 옮긴 부착을 전 상태로 되돌린 뒤 오류다.
- **부모 없는 비루트 Component(하 5):** UE는 부모 없는 비루트 Component 삭제를 ensure 실패로 보고 승격하지 않는다(`ChildToPromote`가 null — 모든 자식을 `KeepWorld`로 떼기만 한다). Rocks도 그렇게 한다.
- 시험: `RestoreAttachment`·직접 setter는 열린 Transaction에 기록을 남기지 않음, Component 삭제 승격의 형제 순서(부모 [a, X, b] → [a, c1, b], undo → [a, X, b]·X [c1, c2, c3], redo), 바깥 부모 목록 가운데 붙은 Actor 삭제 undo의 순서, 되살린 부분 트리 안 자식 순서, 잃은 Actor의 부착 항목을 건너뛰는 redo·undo, 기록 밖에서 지운 child의 `AttachRecorded` undo, 부모 없는 비루트 Component 삭제의 떼기만.

**ST4c3c c3 재확인 반영(개정 19)**

- **되돌린 실패는 쓴 것이 아니다:** `Detach`가 노드 목록·스냅샷 실패로 부착을 되돌린 뒤 옮긴 수를 0으로 둔다(`AttachRecord::ResetMoved`). 순변경이 없는데 `AppendChanged`가 0보다 커 쓴 뒤 실패로 세던 문제다(c2 재검토 "바꾼 것 없는 결과는 쓴 것이 아님").
- **승격 자리를 못 찾으면 실패다:** 지울 Component가 부모 자식 목록에 없으면 World 계층이 어긋난 것이다. 끝에 붙이지 않고 `Log::Error` 뒤 `InvalidArgument`다(조용한 대체 금지).
- **알려진 한계 — 건너뛴 항목 뒤 형제 순서:** 부착 항목이 살아 있지 않은 대상으로 건너뛰면(되살리기 실패 등), 같은 부모 목록을 쓰는 뒤 항목의 색인은 건너뛴 항목의 효과를 전제로 기록된 것이라 한 칸씩 어긋날 수 있다. `ReorderChild`가 범위를 고정하므로 계층은 맞고 순서만 다르다. 실패 경로에서만 생긴다.
- 시험: World `SceneFoundation_RestoreAttachmentAndReorderChild`(socket만 바뀜·떼기·부모 바꾸기 뒤 자리·순환·자기 자신·무효 relative 거부·게임 World Static 루트 되쓰기·ReorderChild 끝 고정과 자식 아님).

**15.4절 대상 순서(개정 19):** 값 단계 하나의 대상을 적용 전에 Outer 사슬이 깊은 것부터 둔다(같은 깊이는 기록 순 — 안정). 하위 객체·Component가 owner보다 먼저 `AfterUndo`를 받는다(UE `ChangedObjects.KeyStableSort`가 Component를 먼저 두는 것과 같은 효과 — EditorBackend는 World를 모르므로 Outer 깊이로 정한다). 깊이는 `ObjectRegistry::GetOuter`로 세고 상한 `MaxOuterDepth`(1024)다. 정렬 작업 배열은 다른 작업 배열과 함께 첫 단계를 쓰기 전에 확보한다. 시험: `Transaction_TargetsApplyDeepestOuterFirst`.

**ST4c3d — 비용 측정**

1M 객체 편집 World에서 Actor 하나 삭제의 구간을 잰다. 구간은 참조 훑기, 스냅샷, 파괴, `Settle`, 동기 `Collect`, 되살리기다. 결과는 이 절에 숫자로 남긴다. 의미 있게 크면(사람이 느끼는 지연 — 100 ms 이상) Actor 부분 트리만 보는 회수 경로를 코어에 더하는 후속 단계를 연다(17.3절 6).

측정(개정 17, 2026-12-07): 도구는 `Programs/StrataBench`다(CompileWithEditor Program, Development). 편집 World에 Actor 200,000개를 두고 Actor마다 루트 SceneComponent 하나와 그 아래 자식 3개를 붙였다(살아 있는 객체 1,000,001개). 지우는 Actor 하나는 노드 5개, 스냅샷 6,166 byte다. 다섯 번 재서 최소(괄호는 최대)를 적는다.

| 구간 | 1M 객체 | 100k 객체 |
|---|---|---|
| `CollectSubtree` | 0.003 ms (0.024) | 0.002 ms |
| `CollectStrongReferrers`(Registry 전체 훑기) | 35–40 ms (48) | 3.1 ms |
| `SaveObjectGraphSet`(스냅샷) | 0.11 ms (0.35) | 0.10 ms |
| `DestroyActor(hold)` | 0.007 ms | 0.006 ms |
| `Settle` | 0.02 ms | 0.016 ms |
| 동기 `Collect`(1,000,001개 검사) | 0.16 ms (0.22) | 0.016 ms |
| `RestoreActor` | 0.16 ms (0.29) | 0.14 ms |
| 기록 삭제 전체(`TransactionScope` 끝까지) | 33–40 ms (53) | 2.5 ms |
| undo | 0.18 ms (0.23) | 0.12 ms |
| redo | 0.68 ms (1.05) | 0.08 ms |
| 기록부가 가득 찬 뒤 삭제(가장 오래된 구조 Transaction 버림·`RefreshAllPins`) | 35–39 ms (50) | — |

결론:
- 기록 삭제의 비용은 거의 모두 참조자 훑기다. 훑기는 객체 수에 선형이다(객체당 약 37 ns). 1M에서 100 ms 기준 아래다.
- 회수(`Settle`·동기 `Collect`)는 1M에서도 0.2 ms 아래다. 그래서 17.3절 6의 "Actor 부분 트리만 보는 회수 경로" 후속은 열지 않는다.
- undo·redo는 훑지 않는다(끊기 기록을 되쓴다). 1 ms 아래다.
- 기록부가 가득 차 구조 Transaction을 버릴 때의 `RefreshAllPins`는 재는 범위 안에서 보이지 않는다(가득 찬 기록부의 삭제가 빈 기록부와 같다).
- 남는 위험: 훑기가 선형이라 약 2.5M 객체에서 100 ms에 닿는다. 그 규모의 World가 생기면 훑기를 작업자로 나누는 후속(GC 표식과 같은 `WorkerScheduler` 분할)을 연다. 지금은 열지 않는다.

### 17.12 개정 기록

| 개정 | 날짜 | 내용 |
|---|---|---|
| 27 | 2027-01-01 | 17.11절 ST4c3a4: struct 필드가 담은 `ObjectRefArray`·`StructRefArray`의 undo 기록. 참조 끊기·교체도 그 배열 안 참조를 처리한다. 메시의 `assembly` 필드(Polyte PY15e)가 있는 객체를 통째로 기록하지 못하던 문제의 수정 |
| 26 | 2026-12-25 | 17.6절: 열린 Transaction이 새로 만든 객체를 묻는 `StructuralStep::CreatedObjects`와 `TransactionHistory::AppendCreated`(지형 TN15a3c) |
| 25 | 2026-12-23 | 17.11절 ST4c3a3: 강한 참조를 담은 struct 필드 하나의 undo 기록(사본 하나, 적용은 멤버마다 교환). 참조 끊기·교체도 struct 안 참조를 처리한다. MeshEditor MX2d2b의 선행 |
| 24 | 2026-12-22 | 17.11절 ST4c3a2: `StructRefArray` 필드의 undo 기록(원소 블록을 멤버마다 복사, 적용은 블록 소유 교환). 참조 끊기·교체도 원소 안 참조를 처리한다. MeshEditor MX2b1 머티리얼 슬롯 편집의 선행 |
| 23 | 2026-12-16 | 17.9절: 일반 하위 객체 진입점 `NewSubobjectRecorded`·`DestroySubobjectsRecorded`(40장 개정 23 — SO1, 지형 TNR20) |
| 21 | 2026-12-16 | 17.5절: 스냅샷이 리플렉션 graph 뒤 native 부가 byte 블록을 함께 쥔다(40장 40.6절 NP1) |
| 22 | 2026-12-16 | 17.5절: 부가 byte는 `World::RestoreActor`·`RestoreComponent`의 로드 뒤·편입 전 콜백에서 읽는다(40장 개정 7 — UE 등록 전 순서) |
| 20 | 2026-12-09 | 17.11절 c3: 루트 없는 Actor에 SceneComponent를 더하면 루트로 둔다(UE `AddNewSubobject`), 기록 `RootRecord`(Rocks Strata 24장 STD70 — Outliner self-test의 부착) |
| 19 | 2026-12-08 | ST4c3c c3 재확인(17.11절): 되돌린 `Detach` 실패의 옮긴 수 0, 승격 자리 없음 `InvalidArgument`, 건너뛴 항목 뒤 형제 순서 한계, World 시험. 15.4절 대상 순서(값 단계 대상을 Outer 깊이 순으로 안정 정렬) 구현 |
| 18 | 2026-12-08 | ST4c3c c3 리뷰(17.11절): 부착 옮기기는 World `SceneComponent::RestoreAttachment`(생성 setter를 지나지 않는 되쓰기 — 직접 setter도 값 기록을 남기지 않음을 확인), 부착 상태의 형제 색인·`ReorderChild`·UE 승격 색인 넣기, 부분 트리 안 자식 순서 기록, 살아 있지 않은 대상 항목 건너뜀, `Detach` 스냅샷 실패 때 부착 되돌림, 부모 없는 비루트 Component는 떼기만 |
| 17 | 2026-12-07 | ST4c3d 측정(17.11절): 1M 객체 편집 World에서 기록 삭제 33–40 ms(거의 모두 `CollectStrongReferrers` 선형 훑기), 회수 0.2 ms 아래라 부분 트리 회수 후속은 열지 않음, undo·redo 1 ms 아래, 가득 찬 기록부의 `RefreshAllPins` 비용 보이지 않음, 측정 도구 `Programs/StrataBench` |
| 16 | 2026-12-07 | ST4c3c c3 설계(17.11절): `AddComponentRecorded`·`DestroyComponentsRecorded`·`AttachRecorded`·`DetachRecorded`, `AttachRecord`(항목별 전·뒤 부착 상태), 부분 트리 기록의 Component 항목·안에 쥔 부착 기록, Actor 삭제의 기록된 떼기(UE `UWorld::DestroyActor`), Component 삭제의 UE 승격(`DestroyComponent(true)` 비루트 경로), 루트·선언 subobject `Unsupported`, c2 부착 검사 없앰 |
| 15 | 2026-12-07 | ST4c3c c2 재검토(17.11절): `ReserveStructural(steps)` 확보 풀·확보 기록의 진입 검사 생략·`CancelReservation`, hook이 닫은 Transaction의 `RevertCut`, 확보 기록 실패 Fatal 없앰(Spawn 파괴·삭제 되살리기와 `RevertCut`), 같은 Level 뒤 항목 건너뜀, 잃은 루트 `lost`, 코어 `CheckCollectSafepoint`(이름 바꿈)·증분 cycle 닫기, 끊기 뒤 hook 편집 Warning, `RefreshAllPins`·`StructuralStep::RefreshPins`, 바꾼 것 없는 성공은 쓴 것이 아님 |
| 14 | 2026-12-07 | ST4c3c c2 리뷰(17.11절): 덮개는 기록부 전체(`IsCovered`), 스냅샷 강한 import 고정, `StructuralStep` 늘 적용·항목별 부분 실패·`Prepare`·`AppendChanged`·`Finish`·`ReleaseCoveredPins`(단계 칸 `redoSide` 없앰), `ReserveStructural`, 끊기 영수증 `CutReceipt`·`RevertCut`, 진입 `CheckSettle`·코어 `ObjectRegistry::CheckCollect`, 노드 목록 맞바꾸기 |
| 13 | 2026-12-07 | ST4c3c c2 상세(17.11절): 간선 거르기(`EdgeFilter`), `World::CheckSettle`, `StructuralStep`의 `Objects`·`ObjectsPresent`·`SnapshotBytes`, `TransactionEvent::revived`·`removed`, `maxSnapshotBytes`, `SubtreeRecord`(항목 여럿·없애기·되살리기·부분 실패), `SpawnActorRecorded`·`DestroyActorsRecorded`(부착 검사 — c3 전까지 `Unsupported`, 루트 사이 참조 끊기) |
| 12 | 2026-12-07 | ST4c3c1 리뷰: `CutStrongReferences` 대상별 실패는 쓰인 owner를 되돌려 "아무것도 쓰지 않음", Required 필드 끊기 `Unsupported`(`StrongReferenceField::required`), `FindStrongReferrers`는 생성 트랜잭션 중 `Busy`, 다리 고정은 기록 내용까지(단계 사이 빈틈), 대상별 결과를 받지 못하면 Fatal, 끊기의 관찰자 origin |
| 11 | 2026-12-07 | ST4c3b 리뷰: undo·redo·Cancel 모두 적용 전 구조 단계 `CheckApply`, 값 단계의 "쓴 것"은 쓰인 객체가 있을 때, 적용 동안 다리 고정, origin `Undo` 편집 취소도 열린 편집을 닫음, 열린 편집 안 Cancel `Busy`, 취소 유지 경로 의미, 예산 계수 다시 세기 |
| 10 | 2026-12-07 | ST4c3c를 c1(참조자 찾기 `FindStrongReferrers`·`CollectStrongReferrers`, `NullTargets`, `CutStrongReferences`)·c2(Actor 구조 기록·진입점)·c3(Component·Attach)로 나눔 |
| 9 | 2026-12-07 | ST4c3b 구현 경계(17.11절): 추상 `StructuralStep`(World 비의존 — ST4c3c가 구현), `CheckStructuralEntry`·`RecordStructural`, 열린 편집 serial 목록(`MaxNestedEdits`), 참조 기록 고정(`AppendHandles` 코어 추가·적용 뒤 다시 고정), 예산 계수, 구조 결과 칸 |
| 8 | 2026-12-07 | ST4c3 설계 교차 검증 반영(17.11절): 참조 교환은 준비 때 맞바꾸고 실패하면 역교환, 형식 대조·allocator Fatal, 묶기는 원소 수 읽기, 다중집합 차이 공용화(`AppendReferenceChanges`). 기록부: 열린 편집 중 구조 진입 Busy, 빈 Transaction 판정에 구조 단계, 여러 단계 실패 계약(첫 단계 뒤는 단계별 실패), 구조 단계 건너뜀, Cancel 구조 Busy·실패 시 확정 유지, 참조 기록 반대쪽 handle 고정(hold 제외 — A2), 원소 수 예산. 진입점: 참조자 찾기 코어 API, World 장부 간선 제외, 함께 지우는 루트 사이 참조 끊기, 강제 null 되쓰기, redo 삭제 3–5단계 |
| 7 | 2026-12-07 | ST4c3 상세 설계(17.11절): 참조 undo 기록은 코어 `CaptureUndoReferences`·`UndoTarget` 참조 필드(단일·ObjectRefArray·ObjectRefMap, 객체 원자 — 17.6절 "그 필드만" 정정), Transaction 단계 목록·봉인, 진입점·hold·통지·스냅샷 예산, 1M 비용 측정. ST4c3을 a–d로 나눴다 |
| 6 | 2026-12-07 | ST4c2 리뷰 반영: redo hold 재사용을 없앴다 — 기록은 되살린 뒤 hold를 놓고 삭제마다 빈 hold에 등록한다(남은 등록이 새 삭제를 막는 문제, 17.4·17.7·17.8절). 복원 실패는 로드한 노드를 모두 파괴 요청한다(클러스터 고아). 되살린 루트가 hold에 없으면 `InvalidArgument`(조용한 새 handle 금지). 바깥 부모는 파괴 대기가 아니어야 하고 깊이는 바깥 사슬까지 센다 |
| 5 | 2026-12-07 | ST4c2 구현 반영: 이름은 요청 때가 아니라 정리 끝에 놓는다(17.3절 4단계 정정 — 17.7절), `SettleForSave`→`Settle`, redo는 같은 hold를 다시 쓴다(이미 그 루트를 붙잡은 hold), `RestoreActor`·`RestoreComponent` 서명에 외부 handle 목록(`imports`)을 더했고 편집 World가 아니면 `Unsupported`다 |
| 4 | 2026-12-07 | ST4c1b 구현 반영: 타입 없는 import를 강한 값이 쓰면 `StaleHandle`(2b 생존 규칙과 같음), 저장 끝 생존 재확인은 weak 전용 import 제외, slot은 encode 순서. ST4c2 착수 중 정정: Actor는 Outer도 이름도 없어 (Outer, 이름) 열쇠가 없다 — 열쇠 없는 항목은 등록 순서로 되살린다(17.4·17.5절, 코어 보강 ST4c2a) |
| 3 | 2026-12-07 | ST4c1b 설계(17.4절 weak 외부 import 목록 — 저장 `GraphWeakExternalPolicy::Import`, 타입 없는 import, 1단계·2b·적용, 편의 복원 `revive`). ST4c1a 구현 반영(17.4절). 되살리기는 지정 슬롯 표 대신 `ConstructionContext::ReviveFrom`이 (Outer, 이름 열쇠)로 hold 항목을 찾는다. 등록은 되살린 뒤에도 남아 redo가 같은 hold를 쓴다. generation 끝 슬롯도 붙잡고 놓을 때 `Exhausted`다. `Held`의 `InspectLifecycle`은 `Retired`다. 리뷰 반영: 되살리기는 변경 표지를 올리고, 놓인 hold로 하는 Create는 `InvalidArgument`다. ST4c1을 ObjectRuntime(1a)·ObjectSerialization(1b)으로 나눴다 |
| 2 | 2026-12-07 | 교차 검증 반영. 회수 시점 문제를 17.3절 생명 주기로 풀었다(참조 끊기 → 부착 떼기 → 스냅샷 → 파괴·이름 놓기 → `SettleForSave`·동기 회수, 회수 대기). 스냅샷을 `SaveObjectGraphSet`+`Admit`+weak 외부 import로 바꿨다. 되살리기 실패 Rollback은 `Held`로 돌아간다. 강한 참조 값 기록과 봉인을 넣었고, drag 중 `Busy`로 했다. 같은 Actor 안 자식과 바깥 부모도 기록된 Detach로 한다. `AdoptActors` 추출(foreign 부모·클러스터·인스턴스 Entity ID·위치)을 정했다. `ProcessDestroyRequests`는 빼고 `SettleForSave`를 재사용한다. Preview를 범위에서 뺐다. Registry 소멸 때 hold가 남으면 Fatal이다. 통지 재구독을 명시했다. UE 인용을 정정했다(`TransactionCommon.cpp` 경로·148–163행, `LevelActor.cpp` 928–974행). 시험과 다른 문서 개정 목록을 늘렸다 |
| 1 | 2026-12-07 | 첫 초안 |
