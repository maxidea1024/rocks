# prefab 설계 — 16.46 클래스에서 사라진 선언 부분

[문서 목록](README.ko.md) · [10장 클래스 subobject](07-Pf1ClassSubobjects.ko.md) · [AssetSystem 5장](../AssetSystem/05-PackageFormat.ko.md)

상태: 설계(2027-01-01, 교차 검증 전). 그래프의 건너뛰기와 Actor 되살리기(16.46.3절)만 구현했다.

## 16.46 클래스에서 사라진 선언 부분

### 16.46.1 문제

클래스가 `ROCKS_PROPERTY(Subobject)`나 Sparks의 Component 선언으로 가진 부분을 선언 부분이라고 부른다. 저장한 본문은 선언 부분을 NodeTable의 종류 1 노드 `{소유 노드, SubobjectGuid}`로 적는다. 누군가 클래스에서 그 선언을 지우면 본문의 노드를 지금 클래스의 표에서 찾지 못한다.

지금은 그때 다음 일이 생긴다(코드를 읽어 확인했다).

| 자리 | 결과 |
|---|---|
| 레벨 열기, 쿠킹의 원본 읽기 | 표 판정 `CheckWorldBodyTables`가 `CorruptPackage`로 거부한다. 그 Actor가 하나라도 있는 레벨은 통째로 열리지 않는다 |
| prefab 원형 해석 | 같은 판정이라 원형이 없고, 놓인 인스턴스는 모두 펼치지 못한 배치가 된다 |
| 레벨을 연 채 스크립트를 다시 올린 뒤의 저장 | prefab 수집이 옛 원형의 노드 타입을 정하다가 `Fatal`로 에디터를 끝낸다(`PrefabNodeJudge.cpp`, `PrefabOverrideRenumber.cpp`) |
| 지운 Actor·Component의 실행 취소 | 담아 둔 그래프를 거부한다(고침 — 16.46.3절) |
| 에셋 패키지 열기 | `UnsupportedVersion`으로 거부한다(AssetSystem 5.8절 결정 1) |

스크립트에서 Component 하나를 지우는 것은 흔한 편집이다. 파일은 손상되지 않았고, 에디터에서 열 수 없으므로 안내하는 "다시 저장"도 할 수 없다. 10.4절과 AssetSystem 5.8절의 "복원은 거부한다" 규칙이 잘못이었다.

UE 5.8은 레벨을 그대로 연다. 블루프린트 Component는 `RerunConstructionScripts`가 새 클래스대로 다시 만들면서 사라진다. 네이티브 default subobject는 보통 객체로 읽은 뒤 `AActor::DestroyConstructedComponents`가 고아로 보고 파괴한다. 사라진 것이 root였으면 새 root가 그 월드 transform과 부착 부모를 이어받고, 거기 붙어 있던 다른 Actor는 새 root에 월드 위치를 지키며 다시 붙는다(`ActorConstruction.cpp`).

### 16.46.2 규칙

**V1 — 편집 읽기는 사라진 선언 부분을 건너뛴다.** Editor 구성으로 읽는 모든 본문과 에디터 에셋 패키지, 메모리에 담은 그래프가 여기에 든다. 그 노드와 Outer 자손은 만들지 않는다. 가리키던 값은 null이 되고, 필수 필드도 알리기만 한다. 소유 객체와 나머지 노드는 그대로 읽는다.

**V2 — 쿠킹한 것은 지금처럼 거부한다.** 쿠킹 본문의 클래스가 달라졌으면 다시 쿠킹해야 한다. 다만 `CorruptPackage`가 아니라 기본값 지문이 다를 때와 같은 `UnsupportedVersion`과 "recook" 로그로 알린다. 파일이 깨진 것이 아니기 때문이다.

**V3 — 진짜 손상은 지금처럼 거부한다.** 표의 정렬·중복 위반, 소유 노드가 앞에 없거나 객체 노드가 아님, 같은 `(소유 노드, SubobjectGuid)`가 둘, 본문에 노드가 있는데 표에 행이 없음이 그렇다.

**V4 — 열린 레벨은 읽기 전용이 아니고 dirty도 아니다.** 파일은 저장할 때까지 그대로다. 저장하기 전에 선언을 되돌리고 다시 열면 값이 모두 돌아온다. 저장하면 사라진 부분의 값도 파일에서 사라진다. 선언을 지운 사람이 정한 일이고, UE도 같다. 타입이 등록되지 않아 건너뛴 객체(LP9)는 플러그인이 꺼졌을 수도 있으므로 지금처럼 읽기 전용이다.

**V5 — 알린다.** 클래스마다 한 번, Warning으로 소유 클래스 이름, 사라진 부분의 수, 첫 번째 것의 Actor 이름과 Component 타입과 SubobjectGuid를 적는다. 부분의 이름은 파일에 없어서 적지 못한다. Component 타입은 노드의 Record 헤더에서 얻고, 그 타입도 등록되어 있지 않으면 TypeId를 적는다. 쿠킹이 원본을 읽을 때도 같은 Warning을 낸다. `LevelOpenResult::vanishedSubobjects`가 수를 가진다.

**V6 — 자리를 지킨다.** 사라진 Component가 Actor의 root였거나 다른 Component의 부착 부모였으면 16.46.5절로 옮긴다.

**V7 — 타입도 함께 지운 경우.** Component 클래스까지 지우면 본문의 타입 행도 등록되어 있지 않다. 그 타입을 쓰는 노드가 사라진 선언 부분뿐이면 V1과 같다. 객체 노드가 하나라도 쓰면 지금 규칙(레벨은 LP9 건너뛰기와 읽기 전용, prefab은 거부)이다.

**V8 — 죽지 않는다.** 원형이나 기록이 가진 노드의 선언이 지금 클래스에 없는 것은 계약 위반이 아니라 정상 상태다. 그것을 `Fatal`이나 `ROCKS_ASSERT`로 막는 자리를 모두 정상 경로로 바꾼다.

### 16.46.3 그래프(ObjectSerialization)

`ObjectGraphLoadOptions::skipMissingSubobjects`를 켜면 표에 없는 선언 subobject 노드와 Outer 자손을 만들지 않는다. 규칙은 `skipNodes`의 노드와 같다: `GraphNodeSummary`의 `skipped`와 `removed`가 참이고 `Nodes()`의 자리는 null이다. 노드마다 진단 `UnknownNodeSkipped`(이유 `UnknownNodeSkippedSubobject`)를 한 번 낸다. 끄면 지금처럼 `InvalidArgument`다.

- `GraphNodeSummary::vanished`를 더한다. 표에서 사라진 그 노드만 참이다(자손은 `removed`만 참). 부르는 쪽이 사라진 것과 호출자가 지운 것을 가른다.
- **root와 부착 부모의 선언을 지키기.** 저장은 소유 객체의 `SubobjectRoot` 필드와 선언 subobject의 `SubobjectAttach` 필드를 기준과 같아도 쓴다. 그 값이 사라진 노드를 가리키면 지금은 null이 되어, 새 클래스가 정한 root와 부착 부모까지 지운다. 이 두 필드의 값이 사라진 노드(또는 그 자손)를 가리키면 쓰지 않고 instancing이 둔 값을 남긴다. 저장한 값이 null이면 지금처럼 null이다.
- 이벤트 연결의 대상이 사라진 노드면 그 연결만 빠진다(`keepUnresolvedEventBindings`와 상관없다).
- `World::RestoreActor`와 `World::RestoreComponent`가 켠다(구현했다). Level 묶음에 넣는 콜백은 null 자리를 지나간다.

### 16.46.4 본문(WorldBody)

- `WorldBodyTableOptions::vanishedSubobjects`와 `WorldBodyLoadOptions`의 같은 이름 칸을 두지 않는다. Editor 구성이면 늘 V1이다. 부르는 곳마다 고르게 하면 한 곳이 빠진다.
- `CheckWorldBodyTables`: Editor에서 소유 타입이 선언하지 않는 subobject 행은 `WorldBodyTableCheck::vanishedSubobjects`(소유 타입, SubobjectGuid — 표 순)에 담고 계속한다. 이 목록이 비지 않고 등록되지 않은 타입 행이 있으면 `deferredTypes`에 담고 계속한다(V7). 노드를 볼 수 있는 `ValidateWorldBody`가 마무리한다: 그 타입의 객체 노드가 있으면 그래프 1단계가 지금처럼 `NotFound`를 낸다.
- Cooked에서 같은 행은 `UnsupportedVersion`이다(V2).
- `WorldBodyStage::Validate`: 사라진 노드와 자손은 타입 없이 지나가고, `(소유 타입, SubobjectGuid)` 행은 쓰인 것으로 센다. 사라진 노드가 있으면 쓰이지 않은 타입 행을 손상으로 보지 않는다(삭제 표지와 같은 완화).
- `SkippedNodes()`는 모르는 타입만 센다. 사라진 노드는 `VanishedNodes()`(노드 번호 목록)로 따로 낸다. 그래서 읽기 전용 판정이 바뀌지 않는다.
- `DescribeWorldBody`도 사라진 선언을 받는다(저장한 byte에서 표를 다시 만드는 자리가 쓴다). 표에는 사라진 행을 넣지 않는다.
- V5의 로그는 `ReportVanishedSubobjects(stage, label, …)` 한 함수가 낸다. Actor 이름은 부르는 쪽이 노드 번호로 묻는 함수를 준다(WorldBody는 World에 기대지 않는다).

### 16.46.5 자리 옮기기(World)

`World/VanishedComponents.h`에 함수 하나를 둔다. 입력은 그래프 byte의 NodeTable, 만든 노드, 사라진 노드 번호, `droppedReference`가 모은 (노드, 필드, 대상) 목록이다. 객체를 만든 뒤 편입하기 전에 부른다. 사라진 Component의 부착 부모·socket·상대 transform·절대 플래그는 그 노드의 Record에서 읽는다(`FindRecordUnit`, `LoadStructRecord`). Record에 없는 필드는 그 Component 타입의 클래스 기본값이다. 사라진 선언이 준 기본값은 이제 어디에도 없기 때문이다. 타입도 등록되지 않았으면 읽을 수 있는 것만 쓰고, 나머지는 `SceneComponent` 기본값이다.

| 경우 | 결과 |
|---|---|
| 사라진 것이 Actor의 root | 새 클래스의 root가 사라진 root의 상대 transform, 부착 부모, socket, 절대 플래그를 이어받는다 |
| 새 클래스에 root가 없다 | 아무것도 잇지 않는다. 자식은 아래 규칙에서 붙을 곳이 없으므로 떼고 월드 위치를 지킨다 |
| 선언 부분이 사라진 것에 붙어 있었다 | 새 클래스가 정한 부착 부모에 붙고 저장된 상대 값을 지킨다(16.46.3절). 클래스가 부모를 정하지 않으면 다음 줄과 같다 |
| 실행 중에 더한 Component나 다른 Actor의 Component가 붙어 있었다 | 사라진 것을 가졌던 Actor의 root에 붙인다. 상대 transform을 다시 계산해 월드 위치를 지킨다. socket은 비운다 |

- 사라진 것이 이어져 있으면(V에 붙은 W도 사라짐) 살아 있는 조상이나 그래프 끝까지 transform을 곱한다.
- 부르는 곳: `PrepareLevelBody`(커밋 뒤, 편입 앞), prefab spawn(`PrefabGraphStage`의 모든 그래프와 override를 적용한 뒤, Commit 앞), `World::RestoreActor`.
- 재생성(ScriptRuntime 30장)의 규칙과 결과가 같다: 레벨을 연 채 스크립트를 다시 올린 것과, 닫고 다시 연 것이 같은 자리에 놓인다.
- 레벨의 Component 부가 데이터 행(지형·메시의 native 데이터)이 사라진 Component의 것이면 버리고 V5의 알림에 포함한다. 맞추지 못한 행으로 세어 읽기 전용으로 만들지 않는다.

### 16.46.6 prefab

- **원형**: 사라진 노드도 원형에 남는다. 노드 번호·NodeGuid·주소가 그대로라 놓인 배치의 override와 중첩의 번호가 어긋나지 않는다. `PrefabArchetypeNodeType`은 지금처럼 소유 노드와 SubobjectGuid를 가진다. 그래프 import 타입 표에서는 대상이 없는 것과 같은 빈 타입이 된다.
- **spawn**: 그래프가 사라진 노드를 건너뛴다. 추적 항목의 `nodes`는 null이고, 그 번호를 `lostNodes`에 넣는다. `lostNodes`는 스크립트 재생성이 지운 선언 부분을 적는 자리이며 뜻이 같다: 수집은 이 노드를 사용자가 지운 것으로 적지 않고, 가리키는 override를 옛 주소째 `unapplied`로 옮긴다. 그래서 배치의 override도 선언을 되돌리면 다시 살아난다.
- **노드 타입 정하기**: `JudgePrefabNodes`와 `PrefabNodeTypeTable::Read`는 사라진 노드의 lease를 비우고 계속한다. 빈 lease는 `IsNativeA`가 거짓이라 대부분의 판정이 저절로 맞다. `Schema()`나 기준 레코드를 묻는 자리는 먼저 `IsValid()`를 본다. Outer가 사라진 노드인 객체 노드도 사라진 것으로 본다.
- 사라진 노드인데 객체가 살아 있으면 재생성이 아직 끝나지 않은 것이다. 로그를 남기고 `InvalidArgument`로 그 저장만 거부한다.
- **prefab을 열어 저장**: 저장한 본문에 사라진 노드가 없다. 배치가 가진 그 노드의 override는 그때부터 고아다(지금 규칙 그대로).
- **쿠킹 펼치기**(`PrefabExpand`, `PrefabCookFlatten`): 원본은 Editor 구성으로 읽으므로 V1이고, 결과 본문에는 사라진 노드가 없다.
- `PrefabInheritedText.cpp ArchetypeNodeType`은 `CorruptData` 대신 "이어받은 문구 없음"으로 답한다.

### 16.46.7 에셋 패키지

AssetSystem 5.8절 결정 1을 이 절의 규칙으로 바꾼다. 에디터 패키지는 V1·V4·V5로 읽는다: `CheckDeclaredSubobjects`가 거부하는 대신 사라진 export를 모아 알리고, `PackageLoad`가 `skipMissingSubobjects`를 켠다. 다른 패키지의 import가 사라진 export를 가리키면 끊긴 참조다(7.33절). 쿠킹 패키지는 지금처럼 `UnsupportedVersion`이다. 그 코드는 UI의 여섯째 묶음(b2032e3cd0)에 있으므로 구현은 그것이 트렁크에 든 뒤에 한다. 지금 선언 부분을 가진 제품 에셋은 없어서 급하지 않다.

### 16.46.8 구현 순서

1. VS1: 그래프 — `vanished`, root·부착 선언 지키기, 이벤트.
2. VS2: 본문 — 표 판정, `Validate`, `VanishedNodes`, 알림.
3. VS3: 자리 옮기기와 `RestoreActor`, 레벨 열기 결과와 부가 데이터 행.
4. VS4: prefab — 원형, spawn의 `lostNodes`, 타입 정하기의 두 `Fatal`과 같은 가정을 한 자리.
5. VS5: 에셋 패키지(여섯째 묶음 뒤).

### 16.46.9 시험

| 묶음 | 보는 것 |
|---|---|
| 그래프 | 건너뛰기, 자손, 참조 null, 필수 참조는 알림만, root·부착 필드는 클래스 값, 저장한 null root는 null, 이벤트 연결, 끄면 거부, 손상은 켜도 거부 |
| 본문 | Editor는 열고 목록에 담음, Cooked는 `UnsupportedVersion`, 타입도 등록되지 않음(사라진 것만 쓰면 열림, 객체 노드가 쓰면 거부), 표에 없는 행·중복 행은 손상, 알림은 클래스마다 한 번 |
| 자리 | root가 사라짐(부모에 붙은 Actor, socket, 회전과 크기), 새 root 없음, 사라진 것이 이어짐, 다른 Actor의 자식, 선언 형제 |
| 레벨 | 저장 → 선언 제거 → 열기(읽기 전용·dirty 아님, 파일 byte 그대로) → 저장 → 다시 열기(알림 없음), 저장 전에 선언을 되돌리면 값이 그대로, 저장 뒤에 되돌리면 기본값, 쿠킹이 되고 게임이 읽음 |
| prefab | 놓인 인스턴스가 펼쳐짐, 사라진 부분의 override가 저장과 다시 열기를 지나도 남고 선언을 되돌리면 적용됨, 레벨을 연 채 다시 올린 뒤의 저장·적용·되돌리기·풀기, 중첩과 변형, 부분 그래프 |
| 되살리기 | 지운 Actor·Component의 실행 취소(묶인 Level 포함), 필수 참조, root가 사라진 Actor |
| Sparks | 실제 프로그램 둘(선언 있음·없음)로 레벨 왕복 하나 |
