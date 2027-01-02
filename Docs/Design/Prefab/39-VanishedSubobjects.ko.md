# prefab 설계 — 16.46 클래스에서 사라진 선언 부분

[문서 목록](README.ko.md) · [10장 클래스 subobject](07-Pf1ClassSubobjects.ko.md) · [AssetSystem 5장](../AssetSystem/05-PackageFormat.ko.md)

상태: 설계(2027-01-01, 교차 검증 셋 반영 — 16.46.10절). 그래프의 건너뛰기와 Actor 되살리기(16.46.3절)만 구현했다.

## 16.46 클래스에서 사라진 선언 부분

### 16.46.1 문제

클래스가 `ROCKS_PROPERTY(Subobject)`나 Sparks의 Component 선언으로 가진 부분을 선언 부분이라고 부른다. 저장한 본문은 선언 부분을 NodeTable의 종류 1 노드 `{소유 노드, SubobjectGuid}`로 적는다. 누군가 클래스에서 그 선언을 지우면 본문의 노드를 지금 클래스의 표에서 찾지 못한다.

지금은 그때 다음 일이 생긴다(코드를 읽어 확인했다).

| 자리 | 결과 |
|---|---|
| 레벨 열기, 쿠킹의 원본 읽기 | 표 판정 `CheckWorldBodyTables`가 `CorruptPackage`로 거부한다. 그 Actor가 하나라도 있는 레벨은 통째로 열리지 않는다 |
| prefab 원형 해석 | 같은 판정이라 원형이 없고, 놓인 인스턴스는 모두 펼치지 못한 배치가 된다 |
| 레벨을 연 채 스크립트를 다시 올린 뒤의 저장 | prefab 수집이 옛 원형의 노드 타입을 정하다가 `Fatal`로 에디터를 끝낸다(`PrefabNodeJudge.cpp`). 적용·되돌리기·풀기·쿠킹은 같은 까닭으로 `PrefabOverrideRenumber.cpp`의 `Fatal`에 닿는다 |
| 지운 Actor·Component의 실행 취소 | 담아 둔 그래프를 거부한다(고침 — 16.46.3절) |
| 에셋 패키지 열기 | `UnsupportedVersion`으로 거부한다(AssetSystem 5.8절 결정 1) |

스크립트에서 Component 하나를 지우는 것은 흔한 편집이다. 파일은 손상되지 않았고, 에디터에서 열 수 없으므로 안내하는 "다시 저장"도 할 수 없다. 10.4절과 AssetSystem 5.8절의 "복원은 거부한다" 규칙이 잘못이었다.

UE 5.8은 레벨을 그대로 연다. 블루프린트가 선언한 Component는 `RerunConstructionScripts`가 새 클래스대로 다시 만들면서 사라진다. 이때 새 root가 옛 root의 월드 transform과 부착 부모를 이어받고, 사라진 Component에 붙어 있던 다른 Actor는 월드 위치를 지키며 새 root에 붙는다. C++이 선언한 것은 고아로 읽은 뒤 `AActor::DestroyConstructedComponents`가 파괴하고, 자식은 살아 있는 조상에 월드 위치를 지키며 붙는다(`USceneComponent::OnComponentDestroyed`).

### 16.46.2 규칙

**V1 — 편집 읽기는 사라진 선언 부분을 건너뛴다.** Editor 구성으로 읽는 모든 본문과 에디터 에셋 패키지, 메모리에 담은 그래프가 여기에 든다. 그 노드와 Outer 자손은 만들지 않는다. 가리키던 값은 null이 되고, 필수 필드도 알리기만 한다. 소유 객체와 나머지 노드는 그대로 읽는다.

**V2 — 쿠킹한 것은 지금처럼 거부한다.** 쿠킹 본문의 클래스가 달라졌으면 다시 쿠킹해야 한다. 다만 `CorruptPackage`가 아니라 기본값 지문이 다를 때와 같은 `UnsupportedVersion`과 "recook" 로그로 알린다. 파일이 깨진 것이 아니기 때문이다.

**V3 — 진짜 손상은 지금처럼 거부한다.** 표의 정렬·중복 위반, 소유 노드가 앞에 없거나 객체 노드가 아님, 같은 `(소유 노드, SubobjectGuid)`가 둘, 본문에 노드가 있는데 표에 행이 없음이 그렇다. 사라진 노드는 형제 이름 검사를 지나가므로 둘 겹침은 따로 본다.

**V4 — 열린 레벨은 읽기 전용이 아니고 dirty도 아니다.** 파일은 저장할 때까지 그대로다. 저장하기 전에 선언을 되돌리고 다시 열면 값이 모두 돌아온다. 저장하면 사라진 부분의 값도 파일에서 사라진다. 선언을 지운 사람이 정한 일이고, UE도 같다. 타입이 등록되지 않아 건너뛴 객체(LP9)는 플러그인이 꺼졌을 수도 있으므로 지금처럼 읽기 전용이다.

**V5 — 알린다.** 클래스마다 한 번, Warning으로 소유 클래스 이름, 사라진 부분의 수, 첫 번째 것의 Actor 이름과 Component 타입과 SubobjectGuid를 적는다. 부분의 이름은 파일에 없어서 적지 못한다. Component 타입은 노드의 Record 헤더에서 얻고, 그 타입도 등록되어 있지 않으면 TypeId를 적는다. 쿠킹이 원본을 읽을 때도 같은 Warning을 낸다. `LevelOpenResult::vanishedSubobjects`가 수를 가진다.

**V6 — 자리를 지킨다.** 사라진 Component가 Actor의 root였거나 다른 Component의 부착 부모였으면 16.46.5절로 옮긴다.

**V7 — 타입도 함께 지운 경우.** Component 클래스까지 지우면 본문의 타입 행도 등록되어 있지 않다. 그 타입을 쓰는 노드가 사라진 부분(Outer 자손 포함)뿐이면 V1과 같다. 살아 있는 노드가 하나라도 쓰면 지금 규칙(레벨은 LP9 건너뛰기와 읽기 전용, prefab은 거부)이다.

**V8 — 죽지 않는다.** 기록이 가진 옛 원형의 선언이 지금 클래스에 없는 것은 계약 위반이 아니라 생길 수 있는 상태다. 그것을 `Fatal`로 막는 두 자리는 로그와 오류로 바꾼다. 16.46.6절대로면 그 오류도 나지 않아야 하지만, 나더라도 그 저장만 거부된다.

**V9 — 필수 참조.** 필수 필드가 사라진 부분을 가리켰으면 열리고 펼쳐진다. 지금처럼 저장과 쿠킹은 빈 필수 필드를 거부하므로, 채우기 전에는 저장할 수 없다. V5의 Warning에 그 Actor와 필드를 적는다.

### 16.46.3 그래프(ObjectSerialization)

`ObjectGraphLoadOptions::skipMissingSubobjects`를 켜면 표에 없는 선언 subobject 노드와 Outer 자손을 만들지 않는다. 규칙은 `skipNodes`의 노드와 같다: `GraphNodeSummary`의 `skipped`와 `removed`가 참이고 `Nodes()`의 자리는 null이다. 노드마다 진단 `UnknownNodeSkipped`(이유 `UnknownNodeSkippedSubobject`)를 한 번 낸다. 끄면 지금처럼 `InvalidArgument`다.

- `GraphNodeSummary::vanished`를 더한다. 표에서 사라진 그 노드만 참이다(자손은 `removed`만 참). 부르는 쪽이 사라진 것과 호출자가 지운 것을 가른다. 사라진 것 아래의 선언 subobject 노드는 자손이다.
- 사라진 노드의 `(소유 노드, SubobjectGuid)`가 겹치면 `CorruptData`다(V3).
- 이벤트 연결의 대상이 사라진 노드면 그 연결만 빠진다.
- root와 부착 필드는 그래프가 따로 다루지 않는다. null이 된 것을 16.46.5절이 채운다.
- `World::RestoreActor`와 `World::RestoreComponent`가 켠다(구현했다). Level 묶음에 넣는 콜백은 null 자리를 지나간다.

### 16.46.4 본문(WorldBody)

- 켜고 끄는 옵션을 두지 않는다. Editor 구성이면 늘 V1이다. 부르는 곳마다 고르게 하면 한 곳이 빠진다.
- `CheckWorldBodyTables`: Editor에서 소유 타입이 선언하지 않는 subobject 행은 `WorldBodyTableCheck::vanished`에 담고 계속한다. 그런 행이 있으면 등록되지 않은 타입 행도 계속한다(V7). 그 타입을 살아 있는 노드가 쓰면 그래프 1단계가 `NotFound`를 내므로, 그 타입 이름의 Error 로그는 `ValidateWorldBody`가 실패할 때 낸다. Cooked에서 같은 행은 `UnsupportedVersion`이다(V2).
- `WorldBodyStage::Validate`는 사라짐을 표 판정이 아니라 그래프에서 정한다(`options.judged`로 앞선 판정을 쓰는 길이 있다). 사라진 노드와 자손은 타입 없이 지나가고, `(소유 타입, SubobjectGuid)` 행은 쓰인 것으로 센다. 사라진 노드가 있으면 쓰이지 않은 타입 행을 손상으로 보지 않는다(삭제 표지와 같은 완화).
- `SkippedNodes()`는 모르는 타입만 센다(진단의 이유로 거른다). 사라진 노드는 `VanishedNodes()`(노드 번호)로 따로 낸다. 사라진 노드만 쓰는 타입은 `SkippedTypes()`에서 뺀다. 그래서 읽기 전용과 플러그인 안내가 잘못 나오지 않는다.
- `DescribeWorldBody`는 방금 인코딩한 byte만 보므로 바꾸지 않는다.
- 지금 클래스의 지문(`WorldTypeFingerprint`)에 SubobjectGuid를 넣는다. 지금은 값만 있어서, 부분을 지우고 같은 타입의 새 부분을 더하면 쿠킹 키와 원형 키가 그대로다. 그러면 옛 쿠킹본이 거부되는데도 다시 쿠킹되지 않는다.
- 레벨·prefab의 복제와 문구 재발급은 저장한 표가 지금 클래스와 다르면 거부하고 다시 저장하라고 안내한다. 클래스를 바꾼 모든 경우의 지금 규칙이라 그대로 둔다.

### 16.46.5 자리 옮기기(World)

`World/VanishedComponents.h`의 `RelocateVanishedComponents` 하나가 맡는다. 입력은 열린 생성 문맥, 그래프의 노드 표, 만든 노드, 사라진 노드 번호, 외부 참조 표다. 필드를 적용한 뒤, override를 적용하고 편입하기 전에 부른다.

**값 읽기.** 사라진 Component의 부착 부모, socket, 상대 transform은 그 노드의 Record에서 읽는다. Record에 없는 값은 그 Component 타입의 클래스 기본값이다. Transform은 달라진 멤버만 저장되므로 멤버마다 따로 찾는다. 사라진 선언이 준 기본값은 이제 어디에도 없어서, 그 값을 고치지 않았던 부분은 조금 다른 자리에 놓일 수 있다. 타입이 등록되지 않았으면 `SceneComponent`의 기본값을 쓴다.

**규칙.**

1. 사라진 것이 Actor의 root면 새 클래스가 정한 root가 상대 transform과 절대 플래그, 부착 부모, socket을 이어받는다. 부모가 없었으면 없는 것도 이어받는다. 새 root의 저장된 부착 부모는 쓰지 않는다(옛 root 아래에 있던 값이라 순환이 될 수 있다).
2. 선언 부분의 부착 부모가 사라졌으면 새 클래스가 정한 부모에 붙고 저장된 상대 값을 지킨다. 클래스가 부모를 정하지 않거나 그 부모에 붙일 수 없으면(4번의 순환과 Mobility) 3번과 같다.
3. 더한 Component나 다른 Actor의 Component가 사라진 것에 붙어 있었으면 사라진 것을 가졌던 Actor의 root에 붙고, 월드 위치를 지키게 상대 transform을 다시 계산한다. 계산은 옛 부착 사슬을 옛 root까지 곱한다. 옛 root에 직접 붙어 있었으면 상대 값과 socket이 그대로이고, 아니면 socket을 비운다.
4. 붙을 root가 없거나, 옛 사슬이 root에 닿지 않거나, 붙이면 순환이거나, Static 자식을 Static이 아닌 부모에 붙여야 하면 떼고 사슬의 끝을 기준으로 한 자리를 지킨다. 편입이 끊게 두면 끊긴 항목으로 세어 읽기 전용이 된다.

자리는 아무것도 옮기기 전에 모두 계산한다. 사라진 것과 살아 있는 것이 섞인 사슬에서 새 root가 먼저 옮겨 가면, 그 뒤에 계산한 자리가 저장할 때와 달라지기 때문이다. 옛 사슬의 socket은 계산에 넣지 않는다. 그 자리를 준 메시가 사라져 알 수 없다. 그래서 사라진 부분의 socket에 붙어 있던 것은 socket 자리만큼 어긋날 수 있다.

UE가 C++ 부분에서 하듯 가장 가까운 살아 있는 조상에 붙이는 방법도 있다. 블루프린트 규칙과 지금의 스크립트 재생성 규칙이 root라서 root로 통일한다. 회전과 비균등 크기가 섞이면 월드 위치를 정확히 지킬 수 없는 것은 엔진의 다른 부착과 같다.

**부르는 곳.** `CommitLevelBody`(레벨을 여는 모든 길과 쿠킹의 원본 읽기가 지난다 — 저장하지 않고 쿠킹해도 편집기와 자리가 같다), prefab 펼치기(16.46.6절), `World::RestoreActor`의 준비 콜백.

**재생성도 같은 규칙으로 고친다.** 스크립트를 다시 올릴 때 잃은 부모의 자식은 새 root에 붙지만 옛 상대 값을 그대로 써서, 잃은 것이 root가 아니면 자리가 튄다(UE는 월드 위치를 지킨다). 3번으로 바꾼다. 그래야 레벨을 연 채 다시 올린 것과 닫고 다시 연 것이 같다. 더한 Component가 잃은 부모에 붙어 있으면 더 나빴다. 끝난 부모에 붙이려다 실패해 그 Actor의 재생성이 통째로 실패했다. 부모가 다른 재생성 Actor의 잃은 부분이어도 같았다. 담을 때 옛 root 기준의 상대 값과 월드 값(`LostParentPlacement`)을 함께 적고, 세 자리(root의 부모, 다른 Actor의 자식, 더한 Component)가 `World::RestoreRegenerationAttachment` 하나를 쓴다.

**부가 데이터 행.** 레벨의 Component 부가 데이터 행(지형·메시의 native 데이터)은 이름 경로와 타입으로 대상을 찾는다. 사라진 부분의 이름은 파일에 없으므로 다음으로 가른다: 그 Actor에 같은 타입의 사라진 노드가 있고, 경로가 풀리지 않거나 다른 타입으로 풀린다. 그런 행은 버리고 레벨마다 Warning 하나로 수를 적는다. 맞추지 못한 행으로 세지 않는다. 사라진 노드 하나는 행 하나만 설명하므로, 남는 행은 맞추지 못한 행 그대로다. 에디터 열기, 행 검사 도구, 원본을 읽는 쿠킹(셀에 구운 안쪽 레벨 포함)이 같은 표(`LevelVanishedRows`)를 쓴다. 쿠킹이 이 행을 가르지 않으면 고아 행으로 보고 멈춘다. 레벨 복제와 문구 재발급은 저장한 표가 지금 클래스와 다르면 먼저 다시 저장하라고 거부하므로 해당하지 않는다.

**놓인 prefab 안의 부분에 붙은 자식**은 배치 참조 행이 잇는다. 행의 대상이 사라졌으면 지금처럼 고아 참조로 보관한다(16.45.16절).

### 16.46.6 prefab

**원형에는 사라진 노드가 남지 않는다.** Editor 구성으로 해석하기 전에 입력(`PrefabArchetypeInput`)을 한 번 정리한다(`RefreshVanishedPrefabInput`, `Prefab/PrefabVanished.h`). 본문에 사라진 부분이 있으면 본문을 임시 Registry에 올리고 자리를 옮긴 뒤 다시 인코딩해 입력의 본문을 바꾼다. 없으면 아무것도 하지 않는다. 그 뒤의 spawn·수집·되돌리기·적용·풀기·쿠킹은 사라진 노드를 만나지 않는다. override는 번호가 아니라 (경로, NodeGuid) 주소로 대상을 찾으므로 번호가 당겨져도 어긋나지 않는다.

노드를 원형에 남기고 spawn마다 건너뛰는 처음 안은 버렸다. 새 root가 이어받은 자리를 수집이 override로 적어서, 열고 저장만 해도 배치가 그 값에 고정된다.

펼치기(`PrefabExpander`) 안에서 본문 번호와 펼친 번호의 대응표를 두는 안도 버렸다. 그 표를 보아야 하는 자리가 여럿이고, 중첩이 없는 prefab과 prefab 편집은 펼치기를 지나지 않는다.

정리는 해석(`ResolvePrefabResolveInput`), 원형 cache(`GetPrefabArchetype`), prefab 편집이 저마다 시작할 때 부른다. 정리하지 않은 본문을 `ResolvePrefabArchetype`에 바로 주면 `InvalidArgument`다.

정리가 하는 일:

- 살아 있는 노드는 저장된 순서를 지키고, 클래스에 새로 생긴 선언 부분은 뒤에 붙는다. 교차 참조 행의 referrer는 새 번호로 바꾼다. referrer가 사라진 행은 버리고 Warning을 남긴다.
- 대상이 사라진 별칭은 버린다.
- 자리 옮기기는 어떤 override보다 먼저다. 그래서 override가 이긴다.
- 손상된 본문은 건드리지 않는다. 오류는 해석이 지금처럼 낸다.
- 사라진 부분이 있는 본문에 타입이 바뀐 필드도 있으면 정리가 실패한다. 중첩을 펼칠 때의 지금 규칙과 같다.
- 빈 필수 필드를 인코딩이 거부하지 않게 하고, 원형에 표지를 남긴다. 편집 World의 spawn은 그 표지가 있으면 빈 필수 필드를 Warning으로 낮춘다. 쿠킹은 거부한다(V9).

**사라진 root의 override.** 배치나 변형이 사라진 root의 상대 transform이나 부착을 override했으면, 그대로 두면 따로 옮겨 둔 Actor가 prefab의 기본 자리로 돌아간다. 원형이 `(사라진 root의 주소 → 새 root)` 표를 가지고, 옛 스키마 항목을 올리는 단계(`MigrateOverrideSet`)가 그 네 필드(`relativeTransform`, `attachParent`, `attachSocket`, 절대 플래그)의 항목만 새 root 주소로 옮긴다. 옛 주소에 다른 항목이 남지 않으면 주소를 바꾸고, 남으면 새 주소를 끼워 추가 노드의 번호를 민다. 새 root에 같은 항목이 이미 있으면 그것이 이긴다. 사라진 부분의 다른 항목은 지금처럼 고아로 보관한다(16.6절). 저장하면 옮긴 주소로 적힌다.

**이미 펼친 인스턴스.** 스크립트를 다시 올리면 기록은 옛 원형을 쥐고 있다. 재생성 listener(`PrefabWorld::OnRegenerationRemap`)는 표시만 남기고, 프로그램을 적용하고 세대를 바꾼 뒤에 `PrefabWorld::RefreshVanishedInstances`가 정리한다. 적용하는 도중에는 임시 Registry에 묶을 프로그램의 세대가 정해지지 않는다. 편집기는 `ScriptProgramHost::Collect` 뒤에 `EditorLevelSession::FinishScriptReload`로 부른다.

- 원형: `RefreshVanishedPrefabArchetype`이 옛 원형을 기준으로 둔 빈 집합을 지금 클래스로 다시 펼친다. 자리 옮기기(16.46.5절)와 빈 필수 필드 표지는 입력 정리와 같다. 에셋, 해석 키, 경로 표, 진단은 그대로이고, 같은 reload에서 새로 생긴 선언 부분은 뒤에 붙는다. 사라진 것이 없으면 새로 생긴 부분만으로는 바꾸지 않는다.
- 공유와 층: 같은 원형은 한 번만 정리한다. 추가 중첩을 가진 원형은 층 재료(`LayeredBase`, `LayeredNested`)도 정리한다.
- 기록: `nodes`와 `lostNodes`를 주소로 옮긴다. 새로 생긴 부분은 소유자의 살아 있는 선언 부분을 가리킨다. 사라진 부분의 override는 `unapplied`에 남는다. 사라진 root의 자리를 고친 것은 살아 있는 새 root가 이미 이어받았으므로 남기지 않는다. 사라진 것을 지운 항목도 남기지 않는다. 사라졌던 root를 클래스가 다시 선언하면 새 root로 옮기던 행을 버린다.
- 실패: 옛 원형과 기록을 그대로 두고 Error를 남긴다. 그 인스턴스의 저장은 V8이 거부하고, 레벨을 다시 열면 풀린다.
- 한계: 노드가 `MaxPrefabNodes`를 넘어 그래프가 나뉜 원형에서 다른 그래프의 사라진 부분에 붙어 있던 것은 자리를 옮기지 않는다. 그런 원형에서 사라진 부분을 다른 그래프가 가리키고 그 타입의 등록까지 풀렸으면 정리가 실패한다. 원형이 타입을 쥔 동안에는 등록을 풀 수 없어 지금은 생기지 않는다. Tryout World에서는 부르지 않는다. Tryout은 쿠킹 구성으로 펼쳐 `RefreshVanishedInstances`가 할 일이 없고, 인스턴스를 수집하거나 저장하지도 않는다. 시뮬레이션 변경 유지는 편집 World의 기록만 고친다.

**해석 키와 타입.** 원형 키 계산과 원형 마무리의 타입 lease는 등록되지 않은 타입에서 실패한다. 사라진 부분이 있는 Editor 본문이면 키에는 미등록 표지를 넣고 lease는 건너뛴다. 객체 노드가 그 타입을 쓰면 원형을 만들 때 `NotFound`로 거부한다(V7).

**prefab을 열어 저장**하면 본문에서 사라진 부분이 없어진다. 배치가 가진 그 부분의 override는 그때도 고아로 남는다.

### 16.46.7 에셋 패키지

AssetSystem 5.8절 결정 1을 이 절의 규칙으로 바꾼다(UI와 합의). 에디터 패키지는 V1·V4·V5로 읽는다. 쿠킹 패키지는 지금처럼 `UnsupportedVersion`이다. 그 코드는 UI의 여섯째 묶음(b2032e3cd0)에 있으므로 구현은 그것이 트렁크에 든 뒤에 한다. 지금 선언 부분을 가진 제품 에셋은 없어서 급하지 않다.

건너뛴 export는 사라진 export와 그 Outer 자손이다. `CheckDeclaredSubobjects`가 그 목록을 그래프보다 먼저 만든다. 함께 고칠 자리:

- `CrossCheck`의 저장 버전 대조에서 건너뛴 노드를 뺀다(버전이 0이다).
- `BulkIndex`, `Dependencies`의 Hard, `ObjectImports`의 쓰임 검사: 건너뛴 export가 있을 때만 남는 것을 받는다. 디코딩한 값의 대상이 목록에 있는지는 계속 본다. 읽기 전용으로 피하지 않는다.
- `NoteRecordSoftReferences`와 이름 충돌 검사는 건너뛴 export를 보지 않는다.
- `InstantiatePackages`는 아무도 쓰지 않고 쓰이는 import의 outer도 아닌 import를 풀지 않는다. 대상이 지워졌어도 실패하지 않게 한다.
- V7: 미등록 타입 때문에 켠 `readOnly`와 거부를, 그 타입을 쓰는 export가 모두 건너뛸 것이면 되돌린다.
- 같은 이름으로 지웠다 다시 선언하면(Guid만 다름) 다른 패키지의 import는 이름으로 새 객체에 이어진다. 같은 패키지 안의 참조는 null이다.
- 선언의 **타입이 바뀌어** 값을 버리면 읽기 전용이고 **선언을 지우면** 쓸 수 있는 것은 의도한 차이다. 타입이 바뀐 부분은 아직 있어서 사용자가 값도 남았다고 여기지만, 지운 부분은 값이 사라질 것을 안다.

색인의 의존에는 다시 저장하기 전까지 건너뛴 노드의 것이 남는다. Hard 대상이 지워진 채 쿠킹하는 경우는 구현할 때 시험으로 정한다.

### 16.46.8 구현 순서

1. VS1: 그래프의 `vanished`와 겹침 검사, 본문의 표 판정·`Validate`·알림, 지문의 SubobjectGuid.
2. VS2: 자리 옮기기, `CommitLevelBody`·`RestoreActor`, 레벨 열기 결과와 부가 데이터 행, 재생성 규칙.
3. VS3: prefab — 해석 전에 입력을 정리, 키와 lease, 필수 필드 표지, 사라진 root의 override.
4. VS4: 이미 펼친 인스턴스의 원형 바꾸기와 두 `Fatal`.
5. VS5: 에셋 패키지(여섯째 묶음 뒤).

### 16.46.9 시험

| 묶음 | 보는 것 |
|---|---|
| 그래프 | 건너뛰기, 자손, 참조 null, 필수 참조는 알림만, 이벤트 연결, 겹친 노드는 손상, 끄면 거부, 손상은 켜도 거부 |
| 본문 | Editor는 열고 목록에 담음, Cooked는 `UnsupportedVersion`, 타입도 등록되지 않음(사라진 것만 쓰면 열리고 읽기 전용 아님, 살아 있는 노드가 쓰면 지금 규칙), 표에 없는 행·중복 행은 손상, 알림은 클래스마다 한 번, Guid만 바꾸면 키가 바뀜 |
| 자리 | root가 사라짐(부모에 붙은 Actor, socket, 회전과 크기), 새 root가 옛 root의 자식이던 것, root에서 P를 지나 S로 이어진 것을 S 아래로 뒤집은 클래스(순환), 새 root 없음, 사라진 것이 이어짐, 다른 Actor의 자식, 선언 형제, Static 자식과 Movable root, Transform 멤버 하나만 저장된 것 |
| 레벨 | 저장 → 선언 제거 → 열기(읽기 전용·dirty 아님, 파일 byte 그대로) → 저장 → 다시 열기(알림 없음), 저장 전에 선언을 되돌리면 값이 그대로, 저장하지 않고 쿠킹한 자리가 편집기와 같음, 필수 참조가 비면 저장 거부, 부가 데이터 행 |
| 재생성 | root가 아닌 부분을 지운 뒤 다시 올린 자리와 닫고 다시 연 자리가 같음 |
| prefab | 놓인 인스턴스가 펼쳐짐, **열고 저장만 하면 override가 0**, 사라진 root의 자리 override, 다른 override는 고아로 남고 선언을 되돌리면 적용됨, 중첩·변형, 교차 참조 행의 번호, 사라진 대상의 별칭, 필수 참조, 타입까지 지움 |
| 다시 올리기 | 레벨을 연 채 다시 올린 뒤의 저장·적용·되돌리기·풀기가 끝나고 override가 늘지 않음, 추가 중첩을 가진 인스턴스 |
| 되살리기 | 지운 Actor·Component의 실행 취소(묶인 Level 포함), 필수 참조, root가 사라진 Actor |
| Sparks | 실제 프로그램 둘(선언 있음·없음)로 레벨 왕복 하나 |

### 16.46.10 교차 검증에서 바뀐 것

- 원형에 사라진 노드를 남기는 안을 버리고 해석할 때 정리한다(가짜 override, 펼치기의 번호 어긋남, 빈 lease에서 죽는 자리들이 한꺼번에 없어진다).
- 자리 옮기기를 레벨 열기가 아니라 모든 읽기가 지나는 커밋 앞에 둔다.
- root와 부착 필드를 그래프가 따로 지키는 안을 버렸다(자리 옮기기가 클래스 표로 채운다).
- 재생성이 자리를 지킨다는 가정이 틀려서, 재생성을 고치기로 했다.
- 더한 규칙: 순환과 Mobility(4번), 필수 참조(V9), 사라진 root의 override, 지문의 SubobjectGuid, 미등록 타입의 키와 lease, 겹친 노드의 손상 검사.
