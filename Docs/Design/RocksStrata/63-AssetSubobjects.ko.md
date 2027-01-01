# Rocks Strata — 63. 에셋 안 객체의 기록 생성과 삭제(상세 설계)

[목차](README.ko.md)

## 63. 에셋 안 객체의 기록 생성과 삭제(AS1 상세 설계)

에셋 편집기가 에셋 패키지 안에 객체를 만들고 지우며 실행 취소까지 하는 진입점 둘이다. World의 짝은 [40장](40-PeerRequests.ko.md) 40.13절(`NewSubobjectRecorded`·`DestroySubobjectsRecorded`)이고, 구조 기록의 규칙은 [17장](17-StructuralChanges.ko.md)이다.

상태: 개정 5(2027-01-01 — AS1a 구현, 빌드 전). 글꼴 편집기([Font](../Font/README.ko.md) 17장)가 처음 쓴다.

### 63.1 왜 필요한가

에셋에는 자기 안에 객체를 두고 `ObjectRefArray`로 잇는 타입이 여럿이다. 글꼴의 보조 typeface(`FontSubTypeface`), 어빌리티 효과의 modifier와 rule, 행동 트리의 노드, EQS의 option과 test가 그렇다. 지금 편집기는 이런 객체를 실행 취소할 수 있게 만들거나 지우지 못한다.

| 사실 | 근거 |
|---|---|
| 기록 생성·삭제 진입점은 World만 받는다. 자리 검사가 "Outer 사슬이 이 World의 Actor에 닿는가"다 | `StructuralEdits.cpp` `NewSubobjectRecorded`, `SubtreeRecord.cpp` `CheckSubobjectPlace` |
| 패키지 저장은 Outer 사슬이 패키지에 닿는 객체를 **모두** 쓴다. 참조를 따라가지 않는다 | [AssetSystem 5장](../AssetSystem/05-PackageFormat.ko.md) export 집합 |
| 패키지 정책 Registry에서는 Outer가 Inner를 살린다. 소속 객체는 `Discard`로만 죽는다 | `ObjectRegistry.h` 79–83행 |
| 그래서 배열에서 빼기만 하면 끊긴 객체가 파일에 남고, 다시 열어도 남는다 | 위 둘 |
| UE는 배열에서 빼기만 한다. 저장은 참조로 닿는 객체만 쓰고, 실행 취소는 버퍼가 쥔 객체를 되돌린다 | `FTransaction::AddReferencedObjects`, 40.13절의 UE 근거 |

Rocks는 40.13절과 같은 답을 쓴다. 지울 때 스냅샷을 뜨고 `Discard`하며, 되돌릴 때 같은 handle로 되살린다.

**지금 있는 편집기의 방식(2026-12-31 조사).** 에셋 안 객체를 기록하며 만들고 지우는 코드를 따로 둔 편집기는 없다. 이 기능과 겹치거나 옮길 것이 없다.

| 편집기·에셋 | 편집하는 것 | 실행 취소 | 이 기능 |
|---|---|---|---|
| 머티리얼·머티리얼 함수, 애니메이션 그래프, SoundGraph와 patch, 텍스처 그래프 | `GraphDocument` **값** 필드 하나 | `GraphPatchStep` | 쓰지 않는다. 노드는 객체가 아니다 |
| 머티리얼 인스턴스, 그래프 노드의 속성 | 편집용 Registry의 대리 객체 | 대리 객체는 저장되지 않고, 기록은 원래 에셋의 값 | 쓰지 않는다 |
| 머티리얼 함수 인스턴스의 임시 에셋 | 저장하지 않는 임시 패키지 | 없음 | 쓰지 않는다 |
| AnimationComposition | 값 배열(`slotTracks`·`sections`·`events`·`curves`) | `EditFields` | 쓰지 않는다 |
| 메시 창 | struct 배열(`materialSlots`·`clothing`·`displacementMaps`) | `EditFields`·`EditRecorded` | 쓰지 않는다 |
| 지형 spline 등 World 안 객체 | Actor·Component 아래 객체 | 40.13절의 World 진입점 | 쓰지 않는다 |
| Font | `FontSubTypeface` | 없음 | **첫 사용처**(Font 17장) |
| Plume(이미터 버전, 렌더러, 스크립트 버전, 포트) | 하위 객체 배열 | 편집기가 아직 없다 | `EditorPlume`이 쓴다. 그래프는 `GraphPatchStep` 그대로 |
| 능력 효과·태그 효과 표·큐, 행동 트리, EQS, StateTree, SmartObject, IK Rig, 포즈 리타깃, 위젯 에셋 | 하위 객체 배열 | 편집기가 아직 없다 | 저마다의 편집기가 쓴다 |

새 편집기는 하위 객체의 기록을 따로 만들지 않고 이 진입점을 쓴다. 옮기는 순서는 필요 없다.

### 63.2 진입점

`EditorBackend/AssetEditing/AssetSubobjectEdits.h`에 둔다.

```text
// 하위 객체를 담는 자리다: 목록 필드를 가진 객체와 그 최상위 필드의 id. outer와 다를 수 있다(행동
// 트리는 부모 노드가 목록을 가지고 Outer는 트리다).
struct AssetSubobjectSlot { ObjectHandle holder; Guid field; };

Result<ObjectHandle> NewAssetSubobjectRecorded(TransactionHistory&, EditorPackageSet&,
                                               ObjectHandle outer, TypeId type, StringView name,
                                               const AssetSubobjectSlot& slot);
template <class T> …                                 // type = ObjectTypeIdOf<T>()

struct AssetSubobjectRemoval { ObjectHandle object; AssetSubobjectSlot slot; };
Result<void> DestroyAssetSubobjectsRecorded(TransactionHistory&, EditorPackageSet&,
                                            Span<const AssetSubobjectRemoval> objects);
```

사용 예(글꼴에 보조 typeface 더하기 — undo 하나):

```text
auto begun = commands.BeginTransaction(header, "Add Sub-Font Family");
CommandHeader inside = header;                       // 거래 번호를 옮기고 판은 묻지 않는다
inside.transactionId = begun의 거래 번호;
inside.expectedRevision = AnyRevision;               // 아래의 만들기가 판을 올린다
auto made = NewAssetSubobjectRecorded<FontSubTypeface>(history, packages, font, name, slot);
commands.EditFields(inside, …, {compositeFont}, [&](…) { 배열 끝에 made를 넣는다 });
commands.EndTransaction(inside);
```

지우기는 반대 차례다: 목록에서 먼저 빼고(값 편집), 지우기를 **거래의 마지막**에 둔다. 되돌릴 때 객체를 먼저 되살리므로, 되살리지 못하면 아무것도 쓰기 전에 멈추고 같은 undo를 다시 할 수 있다.

- **AS1-D1 열린 Transaction이 있어야 한다.** 없으면 NotFound다(`RecordObject`와 같다). World 진입점은 기록 없는 편집도 받지만, 에셋 편집기의 편집은 모두 명령을 지나므로 그런 경로를 두지 않는다. 경로가 하나 줄고, 기록 없는 지우기가 남기는 끊긴 참조도 없다.
- **AS1-D2 삭제는 참조를 먼저 뺀 객체만 받는다.** 항목마다 자기 부분 트리 **밖**에서 그 안을 강한 참조로 가리키는 객체가 있으면 Unsupported와 Warning이고 아무것도 바꾸지 않는다. 같은 목록의 다른 항목도 밖이다. 서로 가리키는 둘을 함께 받으면 스냅샷이 서로를 import로 쥐어, 하나가 되살아나려면 다른 하나가 먼저 살아 있어야 하고 undo가 영영 실패한다. 부르는 쪽이 그 참조를 같은 거래에서 먼저 비운다. 비운 것도 기록되므로 undo가 다시 잇는다. 진입점이 대신 null로 끊으면 `ObjectRefArray`에 null 원소가 남는다. 약한 참조와 Soft 참조는 세지 않는다.
- **AS1-D3 이름은 부르는 쪽이 정한다.** 이미 쓰는 이름은 AlreadyExists다. 40.13절과 같다.

생성의 검사 순서와 오류다. 실패하면 Registry와 기록부는 그대로다.

1. 기록부: `CheckStructuralEntry`의 오류(열린 Transaction 없음 NotFound, 적용 중·열린 편집 Busy).
2. outer: 살아 있는 객체(아니면 그 조회 오류), 가장 바깥이 이 집합의 열린 패키지(아니면 NotFound). outer가 패키지 자신이면 InvalidArgument다. 패키지 바로 아래는 대표 에셋의 자리다. outer나 그 바깥이 저장되지 않는 객체(실행 중에 만든 것, Transient)면 Unsupported다. 그 아래에 만든 객체도 저장되지 않는다. `slot.holder`는 같은 패키지의 살아 있는 객체이고 `slot.field`는 그 타입의 필드여야 한다(아니면 InvalidArgument).
3. 패키지: 읽기 전용이거나 저장할 수 없으면 PermissionDenied다. `RecordedEdit.cpp` 안의 `CheckWritable`을 밖으로 꺼내 함께 쓴다. 대표 에셋이 `LevelAsset`이면 Unsupported다. 레벨의 dirty는 World 기록부가 맡는다.
4. 타입: 등록되지 않은 타입은 그 조회 오류. `Asset`의 파생이면 Unsupported와 Warning이다(패키지마다 대표 에셋 하나 — AssetSystem 4장). World 장부 타입(Actor·Component·Level)도 Unsupported다. 저장하지 않는 클래스(Transient·Deprecated)도 Unsupported다. 만들면 저장에서 빠지고, 그 객체를 가리킨 배열 원소가 파일에서 null이 된다. 장부 타입은 `World&`를 받는 `IsWorldLedgerType` 대신 `TypeRegistry`를 받는 판정으로 본다.
5. 이름: 빈 이름 InvalidArgument, 쓰는 이름 AlreadyExists.
6. 기록 자리 확보(`ReserveStructural`)의 오류.

기록부와 집합의 Registry가 다르면 무엇보다 먼저 InvalidArgument다.

만들기는 `ConstructionContext`로 한다. 타입이 선언한 subobject도 같은 생성에서 만든다(40.13절 5와 같다). 기록에 실패하면 만든 객체를 `Discard`하고 그 오류를 준다.

삭제의 검사는 위의 1·2·3을 객체마다 하고 다음을 더한다. 빈 목록·중복·한 객체가 다른 객체의 부분 트리 안이면 InvalidArgument, 대표 에셋과 패키지는 Unsupported, 선언 subobject(`ObjectOrigin::ClassSubobject`)도 Unsupported, 부분 트리의 노드 가운데 장부 타입이 있으면 Unsupported, 회수할 수 없는 때(`CheckCollectSafepoint`) Busy, 바깥의 강한 참조는 AS1-D2다. 바깥 참조는 지울 노드를 모두 모아 `FindStrongReferrers`를 한 번만 부른다(열린 객체 전체를 도는 조회라 항목마다 부르지 않는다). 이 조회는 누가 가리키는지만 알려 주므로, 함께 지우는 형제 사이의 참조는 스냅샷의 import로 본다. 2번의 outer는 그 객체의 Outer이고, 스냅샷을 찍은 뒤 지우기나 기록에 실패하면 지운 것을 되살린다. 여러 패키지의 객체를 한 번에 줘도 된다.

타입이 선언한 subobject를 가진 하위 객체도 저장한다([AssetSystem 5.8절](../AssetSystem/05.8-DeclaredSubobjects.ko.md)). 그 객체는 소유 객체와 함께 만들고 지운다.

**한계: 열지 않은 패키지의 참조는 모른다.** 파일의 import는 (에셋 id, 객체 이름의 경로)다. 다른 패키지가 하위 객체를 직접 가리키면, 지우고 저장한 뒤 그 파일을 열 때 참조가 끊긴다. 같은 이름으로 다시 만들면 새 객체에 이어진다. 하위 객체를 밖에서 가리키는 것은 드물고 UE도 막지 않는다.

### 63.3 기록 `AssetSubobjectStep`

`EditorBackend/Private/AssetEditing/AssetSubobjectStep.h`의 `StructuralStep`이다. `SubtreeRecord`를 넓히지 않고 새로 둔다. `SubtreeRecord`의 대부분은 World 장부(Level 목록의 위치, 부착, 자식 순서, 루트 사이 참조 끊기)의 몫이라 에셋에는 필요 없다.

항목마다 드는 것: 루트 handle, owner(Outer), 담는 자리(`AssetSubobjectSlot`), 부분 트리의 노드 목록, 스냅샷 byte, 부가 byte(NP1 hook), import 목록과 강한 import의 고정, 슬롯 묶음(`ObjectSlotHold`), 있음 표시.

- **AS1-D4 있음 고정이 없다.** World에서는 기록이 "있음" 객체를 `RootRef`로 쥐어야 했다(40.13절 3). 패키지 정책 Registry는 Outer가 Inner를 살리므로 필요 없다.
- **없애기.** 노드 목록을 다시 구하고 → 모든 항목을 스냅샷 → 강한 import 고정 → `HoldSlots` → `Discard`. 스냅샷이 하나라도 실패하면 아무것도 바꾸지 않는다. `Discard`는 이름 색인과 자식 고리에서 바로 빼므로 그 뒤의 저장에 나오지 않고 이름도 다시 쓸 수 있다.
- **되살리기.** 회수되지 않은 노드가 있으면 먼저 회수한다 → `LoadObjectGraph`(`baseOuter` = owner, `revive` = 슬롯 묶음, import 목록) → 루트 handle과 Outer가 기록과 같은지 본다. 다르면 로드한 것을 버리고 InvalidArgument다. 그다음 부가 byte를 읽는다(실패는 `LastNativeData`로 센다).
- **AS1-D5 회수는 되살리기 직전에만 한다.** World 기록은 지울 때마다 동기 회수한다(17.3절). 에셋 Registry는 열린 에셋 모두를 한 Registry에 두므로 지울 때마다 도는 전체 회수가 크다. 슬롯 묶음은 평소의 GC가 나중에 회수해도 그 슬롯을 붙잡는다.
  - 셸은 창을 닫은 뒤 몇 프레임에 걸쳐 회수한다. 그 사이의 undo도 되어야 하므로 진행 중인 회수를 먼저 닫는다. `SubtreeRecord.cpp`의 `CollectNow`를 Registry를 받는 공용 함수로 꺼내 함께 쓴다.
  - 누가 객체를 빌리고 있어 회수할 수 없는 때(`CheckCollectSafepoint`)는 `CheckApply`가 Busy를 준다. undo 전체가 아무것도 쓰기 전에 멈추고 위치도 그대로다.
  - 회수했는데도 남으면(`RootRef`가 쥐고 있다) 그 항목의 오류다.
- **회수가 끝났는지**는 노드의 상태만으로 알 수 없다. `InspectLifecycle`은 회수를 기다리는 객체와 회수가 끝나 붙잡힌 슬롯을 모두 Retired로 준다. 증분 회수가 도는 중이거나 `HasPendingReclaim`이면 되살리기 전에 회수한다.
- **잃은 항목은 적용할 때마다 다시 정한다.** 되살리기가 한 번 실패하면 그 적용에서는 뒤 기록의 루트가 없다. 잃은 것으로 굳히면, 나중에 되살아난 객체를 그 기록이 다시 없애지 못해 목록에 없는 객체가 파일에 남는다. 이 둘은 `SubtreeRecord`도 같이 고쳤다.
- **"없음"은 쓰기 직전에 정한다.** 한 거래에서 만들고 지운 것을 undo하면 `Prepare` 때는 만든 객체가 아직 되살아나지 않았다. 그때 잃은 것으로 정하면 만들기 기록이 건너뛰어지고 객체가 파일에 남는다. 40.13절 5와 같다.
- **스냅샷 한도와 바깥 참조.** 40.13절과 같은 설정이다(`MakeStructuralGraphLimits`, `ImportAllExternals`, `UnsaveablePolicy::Keep`). 바깥 대상은 살아 있는 객체라 같은 handle로 이어진다. "없음" 동안 강한 import를 고정하는 까닭도 같다: 지운 객체만 가리키던 다른 패키지의 객체가 그동안 사라지지 않게 한다.
- **AS1-D6 import 고정은 한 곳에 둔다.** 고정을 쥐고, 덮인 것을 놓고, 다시 쥐는 코드를 `detail::ImportPins`로 새로 두고 이 기록이 쓴다. `SubtreeRecord`에도 같은 코드가 있지만 처음에는 다른 세션의 변경이 있어 고치지 않았다. AS1b에서 `SubtreeRecord`도 `ImportPins`를 쓰게 바꿨다. 대상 목록을 마련하지 못하면 경고가 아니라 스냅샷의 실패다.
- **기록부와의 계약.** 하나라도 틀리면 undo가 조용히 깨지므로 모두 재정의한다.
  - `CreatedObjects`: 만들기 기록이면 루트와 그 안의 모든 객체다. `SubtreeRecord`의 Spawn과 같다.
  - `Covers(handle)`: 지금 "없음"인 항목의 노드면 참이다. 거짓이면 같은 거래의 값 기록이 지운 객체를 `RootRef`로 쥐어 회수되지 않고 undo가 늘 실패한다.
  - `ReleaseCoveredPins`: 다른 기록이 덮은 import의 고정을 놓는다.
  - `SnapshotBytes`·`BoxCount`: 스냅샷과 부가 byte, 항목 수다. 기록부의 메모리 한도가 이것으로 센다.
- **끊긴 참조를 가진 객체.** 하위 객체가 찾지 못한 에셋을 가리키면 패키지는 그 자리를 `openUnresolvedSites`로 기억한다. 지금 `JudgeTarget`은 자리의 객체가 사라졌으면 참조가 남은 것으로 보아 저장을 막고, 버리기를 승인하면 자리까지 지워 undo 뒤에 원래 id를 잃는다. 둘을 고친다: 객체가 없는 자리는 저장할 때 잃을 참조가 없으므로 남은 것으로 세지 않고, 버리기 처리(`SettleUnresolved`)는 그 자리를 지우지 않는다. 되살린 객체는 같은 handle이라 자리가 다시 맞는다. 새 파일에는 그 기록이 빠지고, undo 뒤의 저장은 전처럼 묻는다.
- **패키지 기준**(`VisitPackageAnchors`)은 owner다. 기록부가 owner의 패키지를 dirty로 두고, 그 패키지의 문서만 revision을 올린다.
- **reload remap**(`RemapObjects`)은 `SubtreeRecord`와 같은 규칙이다. 루트·owner·import가 끝난 객체면 Destroyed이고 아무것도 바꾸지 않는다.
- **패키지 닫기.** 집합이 패키지를 닫으면 기록부가 비므로(19.5절 STD27) 기록이 닫힌 패키지를 가리킬 일이 없다.
- **bulk.** 하위 객체가 `BulkDataRef`를 담으면 스냅샷에는 참조만 든다. 저장이 그 bulk를 버리지 않는 것은 패키지 기록의 id 범위로 정해지고(`EditorPackageUndoRetention`), 이 기록도 패키지를 적으므로 함께 지켜진다.

### 63.4 고른 거래를 거꾸로 쓰기

에이전트의 Undo([15장](15-Transactions.ko.md) 15.16절)는 단계가 건드리는 자리(`StructuralStep::VisitClaims`)로 뒤의 거래와 부딪히는지 본다. Strata가 검토했다(2026-12-31).

- 노드마다 `Exists`(기록한 뒤 안에 더한 객체도), owner에 `Inside`, 그리고 담는 자리(`slot.holder`, `slot.field`)에 `Write`다.
- **담는 자리가 필요한 까닭.** 에이전트가 목록에서 X를 빼고 지운 뒤 사용자가 같은 목록을 고쳤다고 하자. 목록 필드는 "뒤에 고침"이라 그대로 남는데 X의 삭제만 부딪힘이 없어 되살아나면, X는 어느 목록에도 없이 파일에 저장된다. 자리를 함께 답하면 목록과 객체가 늘 같이 되돌아가거나 같이 남는다.
- **만들기를 남길 때도 목록을 함께 남긴다.** 에이전트가 X를 만들어 목록에 넣고 사용자가 X를 고쳤으면 만들기는 남는다. 그런데 거래 안에서 목록 편집이 만들기보다 늦어 먼저 판정되고, 목록과 부딪히는 것은 없어 X만 목록에서 빠졌다. 남기는 만들기가 말한 담는 자리(`StepClaim::holdsObjects`)를 기억해 두고 다시 견준다(`CreatedObjectKept`). 부착 자리는 넣지 않는다. 되살린 삭제의 부착 기록에는 지우지 않은 자식도 들어 있다. 같은 목록에 넣은 다른 고른 만들기도 함께 남는다. 목록을 일부만 되돌리지 않는다(단순하게 모두 남긴다).
- 기본 구현에 맡기지 않는다.

### 63.5 시험(EditorTests — `AssetSubobjectEditTests`)

고정물: 하위 객체 목록을 가진 에셋 타입, 하위 객체 타입(다른 에셋을 강한 참조로 가리키는 필드, 부가 byte hook)과 그 파생(선언 subobject 하나), 두 패키지를 연 집합.

- 생성: 목록에 넣고 undo하면 이름과 객체가 없고 목록도 앞과 같다. redo하면 같은 handle·이름·Outer·필드 값이다. 세 번 되풀이한다.
- 삭제: 목록에서 빼고 지우면 저장한 파일의 export에 없다(파일을 다시 읽어 센다). undo하면 같은 handle·값·부가 byte이고, 저장하면 export에 다시 있다. 선언 subobject가 소유 객체를 따라 없어지고 돌아오는지, 그 값이 저장한 파일에 있는지도 본다.
- 삭제하지 않고 목록에서 빼기만 하면 export에 남는다(이 기능이 필요한 까닭을 적는 시험이다).
- 한 Transaction에서 만들고 지우기: undo와 redo를 두 번씩.
- 지운 이름으로 다시 만들기: 새 객체가 그 이름을 쓰는 동안 앞의 undo는 새 객체를 먼저 없앤 뒤 되살린다.
- 지운 하위 객체만 가리키던 다른 패키지의 객체가 회수 뒤에도 살고, undo 뒤 참조가 같은 handle이다.
- 지운 뒤 GC를 돌리지 않은 undo, 돌린 undo 둘 다 되살린다. 지운 객체를 빌린 채 undo하면 Busy이고 아무것도 바뀌지 않으며, 놓은 뒤 같은 undo가 된다. `RootRef`가 쥐고 있으면 그 항목의 오류다.
- 서로 가리키는 형제: A→B, B→A, 둘 다일 때 함께 지우기는 거부된다. 참조를 같은 거래에서 먼저 비우면 되고, undo가 둘과 참조를 모두 되돌린다.
- 끊긴 참조를 가진 객체: 지우기 → 저장(막히지 않음) → undo → 저장(잃는 참조를 다시 묻는다) → 원래 id가 남아 있다.
- 증분 회수의 Marking 단계와 그 뒤 단계에서 각각 undo한다.
- 지운 하위 객체를 값으로도 기록한 거래(고치고 지우기): undo가 되살리고 앞 값으로 돌린다(`Covers`).
- 에이전트의 Undo(`AssetSubobjectReversalTests`): 목록을 뒤에 고쳤으면 X가 되살아나지 않고 목록도 그대로다. 안 고쳤으면 둘 다 돌아온다. 만든 객체를 뒤에 고쳤으면 없애지 않는다.
- 거부: 열린 Transaction 없음, 집합 밖의 객체, 읽기 전용 패키지, 패키지 자신 아래, `Asset` 파생 타입, Actor 타입, Transient 클래스, 레벨 패키지, 저장되지 않는 outer, 틀린 담는 자리, 빈 이름, 쓰는 이름, 빈 목록, 중복, 중첩, 대표 에셋, 선언 subobject, 바깥 강한 참조가 남은 객체. 모두 객체 수·기록·dirty가 그대로다.
- 할당 실패: 생성과 삭제의 할당마다 실패시켜 앞 상태 그대로인지 본다.
- dirty와 revision: 두 패키지 가운데 고친 쪽만 dirty이고 그 문서의 revision만 오른다. undo로 저장 때 상태에 돌아오면 깨끗하다.

### 63.6 단계

| 단계 | 내용 |
|---|---|
| AS1a | 63.2·63.3절과 63.5절 시험. `CollectNow`·`CheckWritable` 꺼내기, 끊긴 자리의 판정(AssetDatabase) |
| AS1b | `SubtreeRecord`가 `ImportPins`를 쓰게 바꿈, `VisitClaims`와 남기는 목록(63.4절). 코드와 시험을 썼고 묶음 빌드 전이다(2027-01-01) |

### 63.7 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-31 | 첫 판(글꼴 편집기의 선행 작업) |
| 2 | 2026-12-31 | 교차 검증과 Strata 검토 반영: 담는 자리, `CreatedObjects`·`Covers` 계약, 형제 사이 참조, 끊긴 참조, 진행 중인 회수, 레벨 거부, 다른 편집기 조사 |
| 3 | 2026-12-31 | AS1a 구현하며 정한 것: 바깥 참조 조회는 한 번, 형제 참조는 스냅샷 import로 판정, Registry가 다르면 InvalidArgument. 리뷰 반영: 회수 대기 판정, 잃은 항목, 대상 목록 할당 실패(World 기록의 같은 결함 둘도) |
| 4 | 2027-01-01 | 선언 subobject를 가진 하위 객체는 아직 저장할 수 없다는 한계를 적고, 시험의 고정물을 나눴다(셋째 묶음의 시험 실행에서 찾음) |
| 5 | 2027-01-01 | 선언 subobject를 저장할 수 있게 되어 한계를 지웠다(AssetSystem 5.8절) |
| 6 | 2027-01-01 | AS1b: 고른 거래를 되돌릴 때 객체와 목록이 함께 움직인다. 만들기를 남기면 목록도 남긴다. import 고정을 한 곳으로 모았다 |
