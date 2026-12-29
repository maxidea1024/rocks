# prefab 설계 — 노드와 override의 색인 태그

[목차](README.ko.md)

### 16.44 노드와 override의 색인 태그

prefab과 레벨을 열지 않고 "어느 값이 여기에 쓰였는지"를 색인으로 찾게 한다. 처음 쓰는 곳은 애니메이션 슬롯이다. 슬롯의 이름을 바꾸기 전에 그 이름을 `SkeletalMeshComponent::slotLayers`에 적은 prefab과 레벨을 찾는다([AnimationComposition 13.17.5절](../AnimationComposition/13-EditorDetail/13.17-SlotManagerDetail.ko.md)).

지금은 레벨 본문의 노드만 값을 태그로 낸다(`LevelNodeTagsHook`). 다음 셋은 찾지 못한다.

1. prefab 본문의 노드. prefab은 노드의 타입만 태그로 낸다(`PrefabNodeTag`).
2. variant와 중첩 배치가 덮어쓴 값과 추가한 노드.
3. 레벨에 놓은 prefab이 덮어쓴 값과 추가한 노드.

UE에는 대응하는 것이 없다. UE는 쓰는 곳을 찾을 때 에셋을 모두 연다.

#### 16.44.1 결정

| ID | 결정 | 근거 |
|---|---|---|
| NT1 | 본문의 노드는 살아 있는 객체에서, override는 저장 기록(payload)에서 읽는다 | 본문의 record는 클래스 기본값과 같은 값을 적지 않으므로 기록만으로는 빠진다. override의 값과 추가 노드의 record는 모두 적혀 있다. 기록을 읽으면 World가 필요 없고, 다른 필드만 덮어쓴 노드가 기준의 값을 자기 것처럼 내지 않으며, 펼치지 못해 보관한 배치도 읽는다 |
| NT2 | override에서 읽는 단위는 struct다. struct 타입에 hook을 등록하고, 기록에서 그 스키마 ID의 record를 만날 때마다 부른다 | 필드의 경로로 등록하면 같은 struct를 쓰는 다른 필드와 하위 타입을 하나씩 적어야 한다 |
| NT3 | prefab 본문은 레벨의 노드 hook을 함께 쓴다. `LevelNodeTagsHook`에 `usesPrefabs`를 더하고, 참인 hook만 prefab의 저장이 부른다 | 스플라인 메시와 지형의 hook은 에셋과 파생 에셋의 태그를 낸다. prefab에서 부르면 Hard 의존과 파생 에셋 쿠킹까지 정해야 한다. 그 둘은 지금처럼 `PrefabNodeTag`를 쓴다 |
| NT4 | prefab에서는 글 태그만 받는다. 에셋이나 파생 에셋의 태그가 오면 Error 로그와 함께 `Unsupported`로 저장이 실패한다 | 에셋 태그를 글로 바꾸면 묶음 복제에서 사본의 ID로 바뀌지 않는다. 조용히 버리지 않는다 |
| NT5 | 저장이 태그를 한 번에 모아 `PrefabAsset::nodeTags`(EditorOnly)에 두고 태그 hook이 그대로 낸다 | 본문은 bulk 안에 있어 태그 hook이 읽지 못한다. `classTypes`와 같은 길이다 |
| NT6 | 등록된 struct hook마다, 저장이 끝날 때까지 그 키의 태그가 하나도 없으면 "없음" 값의 태그를 하나 낸다 | 태그가 없는 것이 "쓰지 않음"인지 "이 기능보다 먼저 저장함"인지 가른다. 상속만 하는 variant와 덮어쓴 것이 없는 배치도 확인된 것이 된다 |

#### 16.44.2 자료와 API

| 이름 | 모듈 | 내용 |
|---|---|---|
| `ScanWireRecords` | ObjectSerialization | `RewriteWireRecords`의 읽기 전용 짝. 값 하나에 든 struct record를 스키마 ID와 함께 모두 넘긴다 |
| `AssetTypeHookTable::CollectExtensions(kind, out)` | AssetRuntime | 한 종류로 등록된 확장을 등록 순서로 모은다 |
| `LevelNodeTagsHook::usesPrefabs` | LevelAssetsEditor | NT3. 기본은 거짓이다 |
| `LevelRecordTagsHook` | LevelAssetsEditor | `key`, `noneValue`, `collect(allocator, record, values)`. `values`에 더한 글이 모두 `key`의 값이 된다. 그래서 다른 키나 에셋 태그를 낼 수 없다 |
| `RegisterLevelRecordTags(table, structType, hook)` | LevelAssetsEditor | struct 타입에 정확히 등록한다. 빈 키, 빈 `noneValue`, 예약된 키는 `InvalidArgument` |
| `CollectLevelRecordTags(allocator, table, wireType, payload, sink)` | LevelAssetsEditor | 값 하나를 걷는다 |
| `FinishLevelRecordTags(allocator, table, sink)` | LevelAssetsEditor | NT6 |
| `LevelPlacementRecordTagsHook` | LevelAssetsEditor | 배치 원소의 타입별 hook. `LevelPlacementSoftValuesHook`과 같은 꼴이고, 등록되지 않은 원소는 같은 방식으로 경고한다 |
| `CollectPrefabOverrideRecordTags(allocator, table, set, sink)` | PrefabEditor | `PrefabOverrideSet`의 값, key 값, 추가 노드의 record를 차례로 걷는다 |
| `RegisterPrefabPlacementRecordTags(table)` | PrefabEditor | `PrefabPlacement`에 배치 hook을 등록한다. `ProductAssetHooks`가 부른다 |
| `PrefabBodyEncodeResult::nodes` | Prefab | 본문 노드의 handle(노드 순서). `LevelBodyEncodeResult::nodes`와 같다 |
| `PrefabNodeTagValue` | Prefab | `key`와 `value` 글 둘을 갖는 struct |
| `PrefabAsset::nodeTags` | Prefab | `Array<PrefabNodeTagValue>`, ReadOnly, EditorOnly |

`LevelNodeTag`는 LevelAssets 모듈에 있고 에셋 칸이 있다. Prefab 모듈은 LevelAssets를 쓰지 않으므로 글만 담는 struct를 따로 둔다.

#### 16.44.3 저장

**prefab**(`SavePrefab`). 의존 표를 만든 뒤, 본문 bulk를 두기 전에 한다. 실패하면 패키지는 그대로다.

1. 본문의 노드마다 `usesPrefabs`인 가장 가까운 노드 hook을 부른다.
2. variant면 자기 override를, 중첩 배치마다 그 override를 걷는다.
3. NT6의 "없음" 태그를 더한다.
4. 에셋 태그가 있으면 NT4로 실패한다. 아니면 (키, 값) 순서로 `nodeTags`에 쓴다.

**레벨.** 본문 노드의 태그를 모은 뒤, 배치에서 Soft 값을 모으는 자리에서 배치 원소의 hook도 부르고 "없음" 태그를 더한다. 배치가 하나도 없는 레벨에도 더한다. 스트리밍 레벨의 쿠킹은 파생 에셋 태그만 쓰므로 노드 hook만 부른다.

**그 밖의 길.** 내용을 저장하는 길은 모두 `SavePrefab`을 지난다. 지나지 않는 둘은 `nodeTags`를 그대로 옮긴다.

- 복제와 묶음 복제: 글 태그뿐이라 사본의 ID로 바꿀 것이 없다.
- 문구 ID 재발급: Text의 ID만 바꾸므로 태그가 바뀌지 않는다.

`nodeTags`는 `classTypes`처럼 `contentRevision`에 넣지 않는다. 태그만 바뀐 저장이 놓인 인스턴스의 갱신을 부르지 않는다. 쿠킹한 prefab에는 없다.

#### 16.44.4 규칙과 한계

- **상속한 값은 내지 않는다.** 기준 prefab의 값을 그대로 쓰는 variant, 중첩, 레벨은 "없음"이다. 값을 적은 기준 prefab이 태그를 낸다. 고칠 곳도 그곳이다.
- **덮어써서 가려진 값은 낸다.** variant가 기준의 값을 덮어써도 기준은 자기 태그를 그대로 낸다.
- **주인을 찾지 못하는 override도 낸다.** 기준에서 노드가 없어져도 저장된 값은 남아 있고, 노드가 돌아오면 다시 쓰인다.
- 배열은 통째로 하나의 override다. 원소 하나만 바꿔도 다른 원소의 값이 함께 나온다.
- 수동 codec이 쓴 byte(`Bytes`) 안은 보지 않는다. 그 안에는 리플렉션 struct의 record가 없다. 손상된 record는 저장 오류다.
- 여러 필드를 합쳐야 정해지는 태그에는 쓸 수 없다. 일부 필드만 덮어쓰면 나머지를 알 수 없다.
- 이 기능보다 먼저 저장한 에셋에는 태그가 없다. 쓰는 쪽은 "확인할 수 없음"으로 본다.

#### 16.44.5 시험

- `ScanWireRecords`: 중첩 record, 배열, Map 값, `InstancedStruct`, `Bytes`, 손상.
- `CollectExtensions`: 종류 거르기, 순서, 등록 해제 뒤.
- 등록: 빈 키, 예약된 키, 같은 타입 두 번.
- prefab: 본문의 값, 클래스 기본값으로만 정한 값, variant의 값 override, 추가 노드, 중첩 배치, 다른 필드만 덮어쓴 variant("없음"), `usesPrefabs`가 거짓인 hook은 부르지 않음, 에셋 태그를 낸 hook의 실패와 그대로인 패키지, 할당 실패.
- 레벨: 배치가 덮어쓴 값, 추가 노드, 펼치지 못해 보관한 배치, 배치가 없는 레벨의 "없음", 배치 hook이 없을 때의 경고.
- 복제와 묶음 복제 뒤 색인의 태그, 문구 ID 재발급 뒤의 태그, 태그만 다를 때 같은 `contentRevision`, 쿠킹한 prefab에 칸이 없음.
