# prefab 설계 — PF7g override 마이그레이션과 payload Soft 의존

[목차](README.ko.md)

### 16.36 PF7g 상세(개정 139)

3.7절 D19(override 마이그레이션)와 14.7절 한계(override payload 안 Soft 값이 의존 표에 없음)를 구현 단위로 내린다. 선행인 클래스 migrate 등록 칸은 PF7g0(16.35절)이 넣었다. 두 묶음으로 나눈다.

- **PF7g1**: override 집합을 원형에 맞춰 한 번 올리는 함수. spawn과 편집기 열기가 계획 앞에서 부른다. 옛 스키마 버전 노드의 값 항목·key 항목·추가 노드 Record를 타입 migrate로 올린다.
- **PF7g2**: override payload 안 Soft 값을 레벨·prefab 저장의 의존 표에 넣는다.

설계 교차검증(필수 F1–F4, 중요 F5–F10)을 반영했다. 처음 안은 적용 단계(`OverrideApply::Run`)에서 올렸다. 그러면 이미 정한 계획(실효 루트·흡수 후보·검토 노드)과 추적 기록·unapplied 번호가 서로 다른 집합을 본다. 그래서 계획 앞으로 옮겼다.

#### 16.36.1 UE 근거

UE 5.8(로컬 클론 5.8.4)에서 인스턴스의 원형 대비 차이는 인스턴스 자신의 `UObject::Serialize`(CoreUObject/Public/UObject/Object.h 388행)가 읽는다. 옛 값은 그 클래스가 `FArchive::CustomVer`(Core/Public/Serialization/Archive.h 269행)로 저장 버전을 보고 올린다. 차이 데이터와 전체 데이터가 같은 올리기 코드를 지난다. Rocks도 같다: override 값은 단위 경로 + wire 값이라, 노드 타입의 Record migrate를 그대로 쓰려면 항목을 부분 Record로 묶는다(3.7절). UE는 읽은 패키지를 저장할 때 현재 버전으로 쓴다. 읽기만으로 패키지를 dirty로 만들지 않는다. Rocks도 읽을 때 올린 집합을 쓰고, 저장이 현재 버전 집합을 쓴다.

#### 16.36.2 PF7g1 결정

- **M1 자리 — 계획 앞 변환**: `MigratePrefabOverrideSet`(Prefab, 층 판은 내부 `prefab_override_apply`)가 집합 하나를 원형에 맞춰 올린 사본을 만든다.
  - 순서: 원래 집합으로 계획(`BuildOverridePlan`) → 올릴 것이 있으면 변환 → 올린 집합으로 계획을 다시 만든다. 올릴 것이 없으면 계획 하나로 끝난다(지금 비용 그대로).
  - 주소 → 노드 타입: 계획의 주소 → 실효 노드 번호와 원형의 노드 타입 표(아래 M1a)로 정한다. 추가 노드 주소는 계획의 추가 노드 lease다.
  - spawn은 같은 집합 포인터를 나누는 인스턴스마다 한 번만 올린다(검증·대응 한 번 규칙 — PrefabSpawn.h).
  - 편집기 variant Apply 열기(`MakeApplyLayerSet`)는 저장 집합 V를 Merge 앞에서 이 함수로 올린다. Merge는 같은 타입의 버전이 다르면 거부하기 때문이다(PrefabOverrideMerge.h).
- **M1a 원형 노드 타입 표**: `PrefabArchetype`이 본문 NodeTable에서 읽은 노드마다 타입을 둔다(`NodeType(k)`).
  - 객체 노드는 그 TypeId다.
  - 선언 subobject 노드는 표에 타입이 없다(`GraphNodeTableEntry` 규칙). 그래서 소유 노드 번호와 SubobjectGuid를 둔다. 변환이 소유 타입 스키마의 subobject 표로 푼다.
- **M2 판정**(값·key 항목, 주소마다): 대상 노드 타입의 현재 버전 c와 `typeVersions` 행 r을 본다.
  - r == c면 그대로다.
  - 행이 없거나 r > c면 그대로 두고 적용이 지금처럼 검토(`PrefabOverrideNeedsReview`)한다.
  - r < c이고 타입 migrate(`RuntimeTypeOps::migrate`)가 없으면 그대로 두고 적용이 검토한다. 올리기 한 번(집합 하나)에 그 타입 행마다 Warning 로그를 남긴다("declares no Migrate" — spawn은 같은 집합 포인터를 한 번만 올린다).
  - r < c이고 migrate가 있으면 M3–M5로 올린다.
- **M2a 노드 없는 주소**(F3): 사라진 노드·별칭 겹침·모르는 타입 추가 노드 주소의 항목은 노드 타입을 모른다. 행만 c로 바꾸면 다음 rebase가 그 항목을 새 노드로 옮겼을 때 옛 payload가 버전 c로 적용된다. 그래서 carry와 같은 후보 규칙(16.6절 — 옛 행 타입 가운데 지금 스키마에 `path[0]`을 가진 등록 타입)으로 정한다.
  - 후보가 올리는 타입 T 하나뿐이면 그 주소 항목도 T와 함께 올린다.
  - 후보에 올리는 타입이 있고 후보가 둘 이상이면, 그 올리는 후보 타입들은 모두 실패다(M5).
  - 후보가 없으면 그대로 둔다. 지금 스키마에 없는 경로는 적용·옮김이 늘 고아로 보므로 잘못 적용되지 않는다.
- **M2b EditorOnly**(F4): 에디터 데이터를 뺀 빌드에서는 EditorOnly 필드가 스키마에 없다. 적용은 이를 걷어 냄으로 본다.
  - 경로 단계가 EditorOnly 필드 ID인 항목은 마이그레이션 입력에서 빼고 그대로 둔다.
  - 결과의 EditorOnly 필드 ID는 실패로 보지 않고 버린다(그 빌드는 쓰지 않는다).
  - 같은 규칙이 Cooked 구성(EditorOnly 걷어 냄)에도 맞는다.
- **M3 부분 Record**: 한 주소의 값 항목을 (타입, r) Record 하나로 묶는다.
  - 단위 경로들을 나무로 합친다. 경로 [A]는 필드 A에 (wire, payload)를 둔다. [A, x]·[A, y]는 필드 A에 중첩 Record 하나를 두고 멤버 x·y를 넣는다.
  - 중간 단계는 지금 스키마에서 비Atomic 단일 struct 필드여야 한다. 중첩 Record envelope은 그 struct TypeId와 지금 struct 버전이다. 중간 단계가 풀리지 않는 경로는 지금 원형에 없는 경로다(적용이 고아로 본다). 그 값·key 항목은 입력에서 빼고 그대로 둔다.
  - key 항목 probe: 같은 (주소, 경로)의 지우지 않은 key 항목을 Set·Map wire 하나로 그 경로에 넣는다.
    - key byte(PathKey 정규형)는 그대로 Set 원소·Map 키 wire payload다(PathKey.h). 변환하지 않는다.
    - 원소 tag는 keyKind의 wire다. Map 값 tag는 항목의 `valueWireType`이다. key 단위 Map 값은 스칼라·String이라 길이 접두가 없다.
    - 같은 경로의 항목들이 서로 다른 `valueWireType`을 가지면 묶을 수 없다. 그 타입이 실패한다.
    - 지운 항목만 있는 경로는 빈 컨테이너다. Map 값 tag는 지금 스키마 필드 원소 종류의 wire(`FieldWireType`)다. 지금 스키마에 그 key 필드가 없으면 Set인지 Map인지 몰라 그 타입이 실패한다.
  - migrate는 (allocator, 노드 TypeId, r, c, 부분 Record)로 부른다.
- **M4 결과 풀기**: 결과를 (타입, c) Record로 다시 검증한다(envelope·TLV). 필드를 걷는다.
  - 지금 스키마에 없는 필드는 실패다(Error 로그). EditorOnly ID는 M2b대로 버린다.
  - 단, 입력에 같은 경로로 넣은 항목은 예외다. 이미 고아였던 항목(지금 스키마에 없는 옛 필드)을 migrate가 모르고 그대로 옮긴 것이다. 값 항목으로 남기고 적용이 지금처럼 고아로 진단한다. 같은 byte로 그대로 온 key probe도 그 key 항목을 남긴다. 그렇지 않으면 고아 항목 하나가 그 타입 전체를 막는다(UE도 모르는 태그 값은 버리고 나머지를 읽는다).
  - 이벤트·Transient·복제 제외·소유 목록 필드가 결과에 나오면 실패다. 적용이 spawn을 거부하는 단위라서다.
  - 비Atomic 단일 struct 필드이고 wire가 Record면 멤버로 내려간다(중첩 envelope은 그 struct TypeId여야 한다).
  - key probe 경로는 넣은 byte와 같아야 한다. 다르거나 없으면 그 필드를 migrate가 바꾼 것이다.
    - 3.7절은 이 key 항목을 고아로 보존하라고 했다. 그런데 `typeVersions`는 타입마다 한 행이다. 옮긴 값 항목(버전 c)과 옛 key 항목(버전 r)을 한 집합에 함께 둘 수 없다(16.6절 typeVersions 충돌 규칙 6과 같은 까닭).
    - 그래서 그 타입 전체를 검토로 둔다(M5). Warning 로그를 남기고 항목은 그대로 보존한다.
    - probe가 아닌 경로에 key 단위 필드(`IsPrefabKeyField`)가 나와도 같다(migrate가 옛 필드의 Set을 새 필드로 옮겼다). 값 항목은 key 단위 필드를 통째로 쓸 수 없다.
  - 나머지 끝 필드는 새 값 항목(주소, 경로, wire, payload)이다. 결과가 뺀 필드의 항목은 사라진다. migrate가 그 속성을 지웠다는 뜻이다(UE도 없어진 속성의 태그 값을 버린다).
  - 참조 값(U32 주소 번호)은 여기서 검사하지 않는다. 적용의 참조 풀기(`ResolveReference` — 주소 수 범위, 밖이면 CorruptData)가 검사한다.
- **M5 타입 단위 전부 아니면 무**: 같은 타입의 주소들(M2a로 붙은 주소 포함)을 모두 올린 뒤 정한다.
  - 한 주소라도 실패하면 그 타입의 결과를 모두 버린다. 그 타입 대상 항목과 행은 그대로이고, 적용이 지금처럼 검토한다.
  - 모두 성공하면 그 타입 주소들의 값 항목을 결과로 바꾸고 `typeVersions` 행을 c로 바꾼다. key 항목은 그대로 둔다.
  - 같은 입력이면 같은 결과다(결정성).
  - 합친 결과 집합이 형식 검증(`ValidatePrefabOverrideSet`)에 실패하면(타입 결과끼리 접두가 겹치는 등 migrate 계약 위반) 올리기 전체를 버리고 원래 집합으로 적용한다(Error 로그). 틀린 값은 적용되지 않으므로 타입 단위로 가려내지 않는다.
  - 결과의 최상위 필드가 spawn이 정하는 단위(Actor `entityGuid`, 입력에 없던 SceneComponent `attachParent` — 적용 SpawnOwnedUnit 표)면 그 타입이 실패다.
- **M6 추가 노드**(F1): Record 버전 v < c이고 노드 타입(선언 subobject는 그 subobject 타입)에 migrate가 있으면 Record 전체를 (v → c)로 올린다. 변환 단계에서 하므로 다시 만든 계획이 검토·루트·흡수 후보를 올린 결과로 정한다.
  - 결과는 envelope과 필드 TLV를 끝까지 검증하고(깨졌으면 그 노드만 검토) `schemaVersion`을 c로 바꾼다.
  - 실패하면 Record를 그대로 둔다(Error 로그). 다시 만든 계획이 지금처럼 검토 노드로 정한다. 선언 subobject가 검토면 소유 추가 Object도 검토다(13.6.3절 결합 그대로).
  - 추가 노드는 자기 버전을 가지므로 노드마다 따로 정한다.
- **M7 올린 집합**: 하나라도 올리면 계획·적용·추적 기록이 모두 올린 집합을 쓴다.
  - 값 항목은 집합 정렬 규칙(주소, 경로 사전 순)으로 다시 정렬한다. 주소·추가 노드 순서는 그대로다.
  - 추적 기록 `PrefabInstanceRecord::overrides`가 올린 집합이다. 그래서 `unapplied`·진단 항목 번호·carry·되돌리기·Unpack이 같은 집합을 본다(F2).
  - `SpawnPrefabParams::migratedOverrides`(선택 출력)가 있으면 올린 집합을 받는다. `PrefabSpawnResult::overridesMigrated`가 참이다. 올린 것이 없거나 spawn이 실패하면 출력은 건드리지 않는다.
- **M8 편집기 되쓰기**: 레벨 배치 sync(`CapturePrefabPlacement`)는 추적 기록의 `overrides`(올린 집합)와 `unapplied`로 다시 모은다. 그래서 따로 되쓰지 않고 레벨도 dirty가 되지 않는다. 다음 저장이 현재 버전으로 쓴다. 저장 기록을 따로 쥔 다른 편집기 호출자는 `migratedOverrides`로 받아 바꾼다. 게임 World와 쿠킹 결과는 되쓰지 않는다(쿠킹이 올린 집합을 쓰는 일은 PF8).
  - 저장 집합(버전 r)과 추적 기록·수집 집합(버전 c)을 Merge하는 편집기 경로는 Merge 앞에서 저장 집합을 그 집합으로 푼 원형으로 올린다: Apply 열기의 variant 본문 층(`MakeApplyLayerSet`)과 중첩 층(R_i = Merge(O_i, S_i)의 O_i), 한 단계 풀기의 쌓기(시작 집합 O와 사슬 variant 집합에서 뽑은 층 몫). 풀기는 옛 버전 행이 있을 때만 그 집합으로 층 원형을 풀어 올린다.
  - 한계: 풀기에서 위 사슬 집합의 층 몫이 아래 사슬 집합이 더한 추가 중첩 안 노드를 가리키면, 그 몫만으로 푼 원형에는 그 노드가 없어 주소가 고아(M2a)로 남는다. 그 타입이 옛 버전이면 Merge가 거부하고 "re-save the chain prefabs first" 오류다(사슬 prefab을 다시 저장하면 풀린다).
- **M9 계약**(`RecordMigration` 설명에 적는다):
  - override 문맥에서 참조 값(U32)은 prefab 주소 번호다(graph 로드에서는 노드 번호). migrate는 참조 값을 값으로만 옮긴다.
  - 부분 Record의 없는 필드는 "모름"(원형 값)이다. graph 문맥처럼 기본값이 아니다. migrate는 없는 필드에서 값을 만들지 않는다. 만들면 그 값이 원형의 올바른 값을 덮는다.
- **M10 한계**:
  - 비Atomic struct 멤버 단계의 중첩 envelope은 지금 struct 버전이다(집합에 struct 버전 기록이 없다). 멤버 ID는 버전 사이에 유지되므로 멤버 단위 값은 그대로 맞는다. 단, struct가 멤버 배치를 바꾸며 버전을 올렸으면 그 struct migrate는 이 길에서 불리지 않는다. Atomic struct 값은 payload 안 Record envelope이 자기 버전을 지니므로 적용 때 struct migrate가 불린다.
  - 중간 struct 필드 자체를 migrate가 옮겼으면(옛 struct 필드 ID) 그 경로 항목은 입력에서 빠져 고아로 남는다(M3).
  - key probe는 지우지 않은 항목만 담는다. 지운 항목은 같은 필드 판정을 따른다.
  - 빈 컨테이너를 기본값으로 보고 필드를 빼는 migrate는 "필드를 바꿨다"로 판정되어 그 타입 전체가 검토된다. 보수적인 쪽이라 받아들인다.

#### 16.36.3 PF7g2 결정

- **N1 Core 걷기**: `ScanWireSoftReferences(scratch, wireType, payload, visit, user)`(ObjectSerialization `ObjectRecord.h`)를 더한다.
  - 스키마 없이 값 하나 안의 null 아닌 `SoftObjectReference` wire(asset Guid + 객체 경로)를 모두 visit에 넘긴다.
  - 내려가는 곳은 `ScanWireNumbers`와 같다: Record 필드, Record 목록, Optional 안, Map 값, ValueArray 원소, InstancedStruct 내용. 차이는 Set 원소와 Map 키도 본다는 점이다(Soft 값은 키가 될 수 있다). 두 걷기는 한 구현을 나눈다.
  - Bytes 블록·모르는 tag는 opaque로 센다.
- **N2 Prefab 걷기**: `CollectPrefabOverrideSoftValues(allocator, set, Array<SoftObjectRef<>>& out)`(Prefab `PrefabOverride.h`)를 더한다.
  - 걷는 것: 값 항목 payload, key 항목 값, Soft 종류 key(PathKey byte는 wire payload와 같다), 추가 노드 Record.
  - 결과는 (asset, 경로) 정렬·중복 제거한 Soft 값을 out에 합친다.
  - opaque가 0이 아니면 Debug 로그를 남긴다(Bytes 블록 안 Soft 값을 놓쳤을 수 있다).
- **N2a EditorOnly 나누기**(개정 190): PrefabEditor 내부 함수 `CollectPrefabOverrideSoftUses(allocator, types, set, uses)`가 N2의 값을 쓰임(`WorldBodySoftUse`)으로 바꾼다. 레벨 저장(N4), 쿠킹(N6), prefab 저장(N5)이 모두 이 함수를 쓴다.
  - EditorOnly 필드에만 있는 값은 editorOnly 쓰임이고, 다른 필드에 한 번이라도 있으면 plain 쓰임이다. 묶음 prefab의 `sourceLevel`처럼 편집기만 쓰는 값이 Hard 의존이 되어 쿠킹에 딸려 가는 것을 막는다.
  - N2를 두 번 부른다. 첫 번째는 모든 값을, 두 번째는 고르기 콜백(`PrefabSoftValueFilter`)으로 EditorOnly가 아닌 자리의 값만 모은다. 둘의 차이가 EditorOnly 값이다.
  - 값·key 항목은 경로의 첫 필드를 가진 타입을 집합의 `typeVersions`에서 찾아 스키마로 경로를 읽는다. 필드 ID는 바뀌지 않고 타입 사이에서 겹치지 않으므로, 원형에 없는 노드의 항목과 옛 버전 항목도 된다. 추가 노드는 EditorOnly 필드를 뺀 record(16.37.3절 B3 8)를 걷는다.
  - 타입이나 필드를 찾지 못하면 plain으로 둔다. 쓰임을 잃어 쿠킹에서 빠지는 것보다 의존이 하나 많은 편이 낫다. 컨테이너 원소 struct의 EditorOnly 멤버도 plain이다(record에서 빼는 쪽과 같은 한계).
- **N3 배치 원소 hook**: LevelAssetsEditor에 원소 타입별 확장 `LevelPlacementSoftValuesExtension`과 `RegisterLevelPlacementSoftValues`를 더한다(AssetTypeHookTable — 다시 매기기 확장 `LevelPlacementRemapExtension`과 같은 꼴).
  - 확장 값은 `const LevelPlacementSoftValuesHook*`다. 칸 `collect(allocator, types, element, uses)`는 원소(InstancedStruct)의 스키마 밖(payload byte 안) Soft 쓰임을 uses에 합친다(정렬·같은 값 하나를 지킨다).
  - PrefabEditor `RegisterPrefabPlacementSoftValues`가 PrefabPlacement 몫(N2a로 `overrides`를 걷는다)을 등록한다. 제품 hook 묶음(ProductAssetHooks)이 다시 매기기 등록 다음에 부른다.
  - 원소가 있는데 확장이 없는 타입(hook 표가 없을 때 포함)은 타입마다 Warning을 남긴다(조용히 빼지 않는다 — spawn의 hook 없음 진단과 같다).
  - World 배치 hook이 아닌 까닭: 쿠킹(N6)에는 World도 배치 hook도 없다. 저장과 쿠킹이 같은 hook 표(`EditorPackageSet::Hooks`·`CookContext::hooks`)를 쓴다. 원소의 스키마 안 Soft 필드(`PrefabPlacement::prefab`)는 본문 인코딩이 이미 센다.
- **N4 레벨 저장**: `LevelEditing`이 본문 인코딩 뒤 Level 배치 원소를 N3 hook으로 걸어 Soft 쓰임을 `encoded.softUses`에 합친다(WorldBody `MergeWorldBodySoftUses` — 인코딩과 같은 정렬·병합 규칙). 그다음 의존 분류를 한다.
  - 버전 r payload(검토·carry 항목)도 걸어야 하므로 스키마 없이 걷는다. 그래서 LazyLoad·Required를 모르고 plain(Hard 후보)으로 둔다. EditorOnly는 N2a가 나눈다.
  - 대가: LazyLoad Soft override가 편집기에서 미리 읽힌다.
- **N5 prefab 저장**: `PrefabEditing` 저장이 자기 `overrides`와 `nested[i].overrides`의 Soft 값을 같은 규칙으로 의존 쓰임에 더한다. 그 뒤 `PrefabReferenceRules`로 분류한다.
- **N6 쿠킹**: Cooked 의존·Strip은 PF8이 스키마로 정한다. PF8 전까지 `LevelCook`이 Strip 뒤 Level 배치 원소를 N3 hook으로 걸어 Soft 값을 세고, 0이 아니면 Warning을 남긴다. 쿠킹 결과에서 그 대상이 빠질 수 있다는 흔적이다(조용히 놓치지 않는다). 세기는 흔적용이라 걷지 못한 payload는 Error 로그 뒤 쿠킹을 계속한다(할당 실패만 오류).

#### 16.36.4 시험

- **PF7g1**(Prefab 시험 `PrefabOverrideMigrateTests`, WorldTestFixtures `PrefabMigrateActor`(v2, migrate 있음)·`PrefabMigrateStaleActor`(v2, migrate 없음)를 원형 노드로 쓰는 장면 — prefab 노드는 Actor라 ReflectionTestFixtures `MigrateNode`를 쓰지 않는다):
  - 옛 버전(r = 1) 값 항목이 migrate로 올라 적용된다. 옛 필드 ID 항목이 새 필드에 쓰인다. `migratedOverrides`의 `typeVersions` 행이 2이고, 추적 기록 `overrides`도 같다.
  - 현재 버전 집합은 migrate를 부르지 않고 출력도 건드리지 않는다.
  - migrate 없는 타입(`PrefabMigrateStaleActor` 행 r < c)은 검토 진단이고 값은 원형 그대로다.
  - 같은 타입 두 주소 중 하나의 payload가 손상되면(migrate가 CorruptData) 그 타입 전부 검토다.
  - 사라진 노드 주소 + 같은 타입의 살아 있는 주소: 후보가 하나면 함께 올라가고, 행이 c가 된다.
  - key probe: Set 필드를 그대로 두는 migrate는 key 항목을 유지한다. 필드를 바꾸는 migrate는 그 타입을 검토로 둔다.
  - 추가 노드 Record(v1)가 올라 만들어지고, 최상위 추가 Actor면 루트·`actors`에 든다. 실패하면 검토 노드다.
  - 올린 뒤 unapplied 번호가 추적 기록의 집합 항목을 가리킨다(F2). 이미 고아인 항목은 남아 고아로 진단된다.
  - 없는 필드에서 값을 만들지 않는다: count 항목이 없는 집합을 올려도 count 항목이 생기지 않는다.
  - Cooked 구성: EditorOnly 경로 항목이 있어도 타입이 올라간다.
  - 결정성: 같은 입력을 두 번 올리면 byte가 같다.
  - 편집기(PrefabEditor 시험 `PrefabMigrateMerge_OldVariantMergesAfterMigrate`): 옛 버전 V는 Merge가 거부하고, 올린 V는 S_L과 합쳐진다. Apply 열기(`MakeApplyLayerSet`)가 이 순서로 부른다. 레벨 배치 기록은 M8대로 추적 기록에서 다시 모은다. 중첩 층 O_i와 한 단계 풀기의 쌓기도 같은 순서다(M8).
- **PF7g2**:
  - Core `ScanWireSoftReferences`: Record·목록·Optional·Map 키와 값·Set·ValueArray·InstancedStruct 안 Soft 값을 찾는다. null은 넘기고 Bytes는 opaque로 센다. 손상은 CorruptData다. 숫자 걷기는 그대로다.
  - Prefab `CollectPrefabOverrideSoftValues`: 값·key·추가 노드에서 모으고 정렬·중복을 제거한다.
  - 레벨 저장: 배치 override가 다른 에셋을 Soft로 가리키면 의존 표에 그 에셋이 있다. 확장 없는 원소 타입은 Warning이다.
  - 레벨 쿠킹: 배치 override Soft 값이 있으면 Warning이다.
  - prefab 저장: variant `overrides` payload의 Soft 값이 의존 표에 있다.
