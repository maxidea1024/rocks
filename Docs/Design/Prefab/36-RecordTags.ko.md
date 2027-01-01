# prefab 설계 — 저장 기록의 색인 태그

[목차](README.ko.md)

### 16.44 저장 기록의 색인 태그(개정 193)

prefab과 레벨을 열지 않고 "어느 값이 여기에 쓰였는지"를 색인으로 찾게 한다. 처음 쓰는 곳은 애니메이션 슬롯이다. 슬롯의 이름을 바꾸기 전에 그 이름을 `SkeletalMeshComponent::slotLayers`에 적은 prefab과 레벨을 찾는다([AnimationComposition 13.17.5절](../AnimationComposition/13-EditorDetail/13.17-SlotManagerDetail.ko.md)).

이미 있는 `LevelNodeTagsHook`은 레벨 본문의 노드만 본다. prefab 본문의 노드, variant와 중첩 배치가 덮어쓴 값, 레벨에 놓은 prefab이 덮어쓴 값은 보지 못한다. prefab은 노드의 타입만 태그로 낸다(`PrefabNodeTag`).

UE에는 대응하는 것이 없다. UE는 쓰는 곳을 찾을 때 에셋을 모두 연다.

#### 16.44.1 결정

| ID | 결정 | 근거 |
|---|---|---|
| RT1 | 살아 있는 객체가 아니라 저장할 기록에서 읽는다. 본문의 노드 record, override의 값, 추가 노드의 record를 모두 같은 방법으로 걷는다 | 태그가 저장된 자료와 늘 같다. World가 필요 없고, 다른 필드만 덮어쓴 노드가 기준의 값을 자기 것처럼 내지 않으며, 펼치지 못해 보관한 배치도 읽는다 |
| RT2 | 읽는 단위는 struct다. struct 타입에 hook을 등록하고, 기록에서 그 스키마 ID의 record를 만날 때마다 부른다 | 필드로 등록하면 같은 struct를 쓰는 다른 필드를 하나씩 적어야 한다. 컴포넌트의 하위 타입이 자기 hook을 등록해도 가려지지 않는다 |
| RT3 | hook은 정한 키 하나의 글 값만 낸다 | 에셋과 파생 에셋의 태그는 Hard 의존과 쿠킹까지 정해야 하고, 묶음 복제에서 사본의 ID로 바뀌어야 한다. 그런 태그는 지금처럼 `LevelNodeTagsHook`과 `PrefabNodeTag`가 낸다 |
| RT4 | 저장이 태그를 한 번에 모아 `PrefabAsset::recordTags`(EditorOnly)에 두고 태그 hook이 그대로 낸다. 레벨은 `LevelAsset::nodeTags`에 함께 둔다 | 본문은 bulk 안에 있어 태그 hook이 읽지 못한다. `classTypes`와 같은 길이다 |
| RT5 | 등록된 hook마다, 저장이 끝날 때까지 그 키의 태그가 하나도 없으면 "없음" 값의 태그를 하나 낸다. 배치나 컴포넌트가 없어도 낸다 | 태그가 없는 것이 "쓰지 않음"인지 "이 기능보다 먼저 저장함"인지 가른다 |
| RT6 | 읽지 못한 것(태그에 담을 수 없게 긴 값도 같다)이 있으면 저장은 그대로 하고 "읽지 못함" 태그를 따로 낸다 | "없음"만 빼면 다른 이름이 있을 때 빠진 것을 알 수 없다. 색인의 태그 때문에 저장을 막지 않는다 |

#### 16.44.2 자료와 API

| 이름 | 모듈 | 내용 |
|---|---|---|
| `ScanWireRecords` | ObjectSerialization | `RewriteWireRecords`의 읽기 전용 짝. 값 하나에 든 struct record를 스키마 ID와 함께 모두 넘기고, 걷지 못한 자리의 수(`opaque`)를 준다. `Bytes`는 struct가 들 수 없는 값이므로 걷지 못한 자리로 세지 않는다. 세면 byte 배열이 있는 에셋은 다시 저장해도 확인되지 않는다. `wants(user, type)`를 주면 참이라고 답한 struct만 넘긴다. 묶음 배열은 그 struct가 있을 때만 원소를 펼친다([PackedStructArray](../PackedStructArray.ko.md) 6.3절) |
| `AssetTypeHookTable::CollectExtensions(kind, out)` | AssetRuntime | 한 종류로 등록된 확장을 등록 순서로 모은다 |
| `LevelRecordTagsHook` | LevelAssetsEditor | `key`, `noneValue`, `unreadableKey`, `collect(allocator, record, values)`. `values`에 더한 글이 `key`의 값이 된다. 읽을 수 없는 record면 거짓을 돌려준다 |
| `RegisterLevelRecordTags(table, structType, hook)` | LevelAssetsEditor | struct 타입에 정확히 등록한다. 빈 글과 예약된 키는 `InvalidArgument` |
| `CollectLevelRecordTags(allocator, table, wireType, payload, sink)` | LevelAssetsEditor | 값 하나를 걷는다 |
| `CollectLevelGraphRecordTags(allocator, table, bytes, limits, sink)` | LevelAssetsEditor | 본문 그래프의 노드 record를 모두 걷는다. 노드마다의 범위는 `ReadGraphNodeTable`이 준다 |
| `FinishLevelRecordTags(allocator, table, sink)` | LevelAssetsEditor | RT5 |
| `LevelPlacementRecordTagsHook` | LevelAssetsEditor | 배치 원소의 타입별 hook. `LevelPlacementSoftValuesHook`과 같은 꼴이다 |
| `CollectPrefabOverrideRecordTags(allocator, table, set, sink)` | PrefabEditor | `PrefabOverrideSet`의 값, key 값, 추가 노드의 record를 차례로 걷는다. 중첩 인스턴스인 추가 노드처럼 record가 빈 것은 건너뛴다 |
| `RegisterPrefabPlacementRecordTags(table)` | PrefabEditor | `PrefabPlacement`에 배치 hook을 등록한다. `ProductAssetHooks`가 부른다 |
| `PrefabRecordTag`, `PrefabAsset::recordTags` | Prefab | `key`와 `value` 글 둘을 갖는 struct와 그 배열(ReadOnly, EditorOnly) |

예약된 키는 `Level.`과 `Prefab.`으로 시작하는 것, 번들 태그, 파생 에셋 태그, `LevelLightingDataTagKey`다. `Prefab.`은 새로 막는다. 막지 않으면 `Prefab.BodyType`을 읽는 쿠킹 키에 섞일 수 있다.

`LevelNodeTag`는 LevelAssets 모듈에 있고 에셋 칸이 있다. Prefab 모듈은 LevelAssets를 쓰지 않으므로 글만 담는 struct를 따로 둔다.

**"읽지 못함"이 되는 것**은 셋이다. hook이 거짓을 돌려주면 그 hook의 `unreadableKey`를, 나머지 둘은 등록된 모든 hook의 `unreadableKey`를 낸다. 값은 `true`다.

1. hook이 읽을 수 없는 record. 옛 버전이나 더 새 버전의 struct일 수 있다. 펼치지 못해 보관한 배치와 주인을 잃은 override는 원래 byte 그대로 저장되므로 record의 버전이 지금과 다를 수 있다. hook은 버전을 보지 않고 필드의 ID와 wire 형식으로 찾는다. 필드가 없거나 형식이 다르면 읽을 수 없는 것이다.
2. `opaque`가 0이 아닌 값. 모르는 wire 형식이다.
3. 배치 hook이 등록되지 않은 배치 원소. `LevelPlacementSoftValuesHook`과 같이 Warning도 남긴다.

손상된 record(`CorruptData`)는 저장 오류다. 같은 byte를 읽는 다른 단계도 실패한다.

#### 16.44.3 저장

**prefab**(`SavePrefab`). 의존 표를 만든 뒤, 본문 bulk를 두기 전에 한다. 실패하면 패키지는 그대로다.

1. 본문이 있으면 `EncodePrefabBody`가 만든 byte를 걷는다.
2. variant면 자기 override를, 중첩 배치마다 그 override를 걷는다.
3. "없음" 태그를 더하고, (키, 값) 순서로 `recordTags`에 쓴다.

태그 hook(`PrefabTags`)은 `meshBatchSource`를 보고 돌아가기 전에 이 태그를 낸다.

**레벨**(`PrepareLevelSave`). 본문의 byte를 걷고, 배치에서 Soft 값을 모으는 자리에서 배치 원소의 hook도 부른 뒤 "없음" 태그를 더한다. 스트리밍 레벨의 쿠킹은 파생 에셋 태그만 쓰므로 이것을 부르지 않는다.

**이 길을 지나지 않는 저장**은 태그를 그대로 옮긴다.

| 저장 | 태그 |
|---|---|
| prefab의 복제와 묶음 복제 | 글이므로 사본의 ID로 바꿀 것이 없다 |
| 문구 ID 재발급 | Text의 ID만 바꾸므로 태그가 바뀌지 않는다 |
| 레벨의 조명 굽기, 컴포넌트 자료 버리기 | 본문과 배치를 바꾸지 않는다 |

옮기는 코드는 필요 없다. 복제와 재발급은 정한 칸만 잠시 바꾸고 나머지는 원본의 값을 쓴다.

`recordTags`는 `classTypes`처럼 `contentRevision`에 넣지 않는다. 태그만 바뀐 저장이 놓인 인스턴스의 갱신을 부르지 않는다. 쿠킹한 prefab에는 없다.

#### 16.44.4 규칙과 한계

- **record가 통째로 남는 자리에서만 쓴다.** 배열의 원소, Map의 값, Optional, `InstancedStruct`, Atomic struct다. 그냥 struct 하나인 필드는 override와 본문이 멤버마다 따로 적으므로, 일부 멤버만 바꾸면 struct의 record가 없거나 비어 있는 멤버가 있다. 이런 필드가 있는 struct에 hook을 등록하지 않는다. `RegisterLevelRecordTags`의 주석에도 적는다. `slotLayers`는 배열이다.
- **상속한 값은 내지 않는다.** 기준 prefab의 값을 그대로 쓰는 variant, 중첩, 레벨은 "없음"이다. 값을 적은 기준 prefab이 태그를 낸다. 고칠 곳도 그곳이다.
- **클래스 기본값은 내지 않는다.** 본문은 기본값과 같은 값을 적지 않는다. 기본값에 적은 이름은 게임 코드에 적은 이름이다. 추가 노드의 record에는 기본값도 적히므로 나온다.
- **덮어써서 가려진 값은 낸다.** variant가 기준의 값을 덮어써도 기준은 자기 태그를 그대로 낸다.
- **주인을 잃은 override도 낸다.** 기준에서 노드가 없어져도 저장된 값은 남아 있고, 노드가 돌아오면 다시 쓰인다.
- 배열은 통째로 하나의 override다. 원소 하나만 바꿔도 다른 원소의 값이 함께 나온다.
- 이 기능보다 먼저 저장한 에셋에는 태그가 없다. 편집기에서 열어 저장하면 생긴다. 저장할 수 없는 에셋(읽기 전용, 형이 바뀐 값을 가진 prefab)에는 생기지 않는다.

#### 16.44.5 시험

- `ScanWireRecords`: 중첩 record, 배열, Map 값, Optional, `InstancedStruct`, `Bytes`는 세지 않음, 모르는 wire, 손상.
- `CollectExtensions`: 종류 거르기, 순서, 등록 해제 뒤.
- 등록: 빈 글, 예약된 키(`Prefab.` 포함), 같은 타입 두 번.
- 모으기: 값 안의 기록마다 부르기, 옛 버전과 새 버전의 기록, hook의 오류, 손상, 모르는 wire, 배치 원소의 hook.
- prefab: 본문의 값, variant의 값 override, 추가 노드(기본값 포함), 중첩 배치, record가 빈 추가 노드, 다른 필드만 덮어쓴 variant("없음"), 메시 묶음 prefab, hook이 실패하면 저장을 거부하고 그대로인 패키지.
- 레벨: 본문의 값, 배치가 덮어쓴 값, 추가 노드, 펼치지 못해 보관한 배치, 빈 레벨의 "없음".
- 읽지 못함: 필드가 없는 옛 버전 record를 가진 보관 배치(저장은 성공), 배치 hook이 없을 때의 경고, 이름과 "읽지 못함"이 함께 나오는 경우.
- 한계: struct 하나인 필드의 멤버만 덮어쓰면 hook이 불리지 않음(정한 동작임을 고정).
- 복제와 묶음 복제 뒤 색인의 태그, 문구 ID 재발급 뒤의 태그, 태그만 다를 때 같은 `contentRevision`, 쿠킹한 prefab에 칸이 없음.
