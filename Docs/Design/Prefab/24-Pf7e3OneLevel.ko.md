# Prefab 24. PF7e3 한 층 풀기

[README](README.ko.md)의 16.33절이다. 개정 130에서 PF7e3 상세를 적었고 같은 개정 안에서 교차검증(필수 6·권장 7·사소 4)을 반영했다. 16.32절(PF7e 완전 풀기 — [23-Pf7eUnpack](23-Pf7eUnpack.ko.md))의 U1이 미룬 한 층 풀기다.

### 16.33 PF7e3 — 한 층 풀기

한 층 풀기는 인스턴스의 바깥 층만 평범한 객체로 바꾸고, 그 안의 중첩 인스턴스는 인스턴스로 남긴다. UE `BreakLevelInstance(Levels = 1)`과 Unity `PrefabUnpackMode.OutermostRoot`가 이것이고, 둘 다 기본이다.

#### 16.33.1 UE·Unity 대조

- UE 5.8.4: `ULevelInstanceSubsystem::BreakLevelInstance(LevelInstance, Levels = 1, …)`(LevelInstanceSubsystem.cpp:1640). 기본 한 층이다. 안쪽 Level Instance는 복사된 Level Instance Actor로 남는다(:1855 루프는 `Levels > 1`일 때만 다시 깬다). 복사라 Actor 정체성이 바뀌고 undo가 지워진다(16.32.1절).
- Unity: `PrefabUtility.UnpackPrefabInstance(root, PrefabUnpackMode.OutermostRoot, …)`. 편집기 메뉴 "Unpack"이 이것이다. 안쪽 prefab 인스턴스는 인스턴스로 남고, 바깥 인스턴스의 안쪽 override는 안쪽 인스턴스의 override로 옮겨진다. Prefab Mode(prefab 편집) 안의 중첩 인스턴스도 같은 메뉴로 한 층 푼다. 같은 GameObject가 남고 undo가 된다.
- Rocks는 Unity처럼 정체성·undo를 지키고, 레벨 인스턴스와 prefab 편집 세션의 중첩 인스턴스 둘 다 한 층 푼다.

#### 16.33.2 결정

- **O1 — 모드와 기본**: `PrefabUnpackMode { Outermost, Completely }`를 둔다. `UnpackPrefabInstance`·`UnpackPrefabSessionNested`가 인자로 받고 기본은 `Outermost`다(UE·Unity 기본, 애매하면 UE). PF7e1·PF7e2의 동작이 `Completely`다.
  - 안쪽 중첩이 없는 인스턴스는 두 모드가 같다(`Outermost`도 PF7e1·PF7e2 길을 그대로 탄다).
- **O2 — 파생 틀(entity frame)**: 배치 기록에 파생 틀 `entityFrame`을 더한다.
  - 지금 인스턴스 I의 노드 Entity는 `DerivePrefabEntityId(I, e)`다(e = 원형 `NodeEntity` 또는 추가 노드 NodeGuid). 중첩 N 안 노드는 `Derive(I, AddressEntity([N] ++ p, X))` = `Derive(I, Derive(N, AddressEntity(p, X)))`다(`DerivePrefabAddressEntity`는 경로 끝부터 감싼다).
  - 틀 F(Guid 사슬)의 노드 Entity를 `DerivePrefabAddressEntity(F, e)`로 정의한다. F = [I]이면 지금 식과 같다. 바깥 I를 한 층 풀어 N을 새 인스턴스 J로 남길 때 J의 틀을 [I, N]으로 두면 J 노드 Entity가 풀기 전 값과 bit까지 같다. N 집합의 추가 노드, N 안 추가 중첩 층(`Derive(G, NodeEntity)`), N 안 중첩도 같은 식으로 bit까지 같다(교차검증 확인).
  - `PrefabPlacement::entityFrame`(`Array<Guid>`, `MaxElements = MaxPrefabEntityPathDepth`)이다. 비면 [instanceGuid]다. 원소 0·한도 초과·[instanceGuid] 한 원소(정규형은 빈 배열)는 CorruptData·`CorruptPackage`다.
  - instanceGuid는 그대로 배치 열쇠(Level·prefab 안 유일, 추적 색인 `PrefabInstanceKey`, sync 열쇠)이고, Entity 계산만 틀을 쓴다.
  - 같은 칸을 추적 항목 `PrefabInstanceRecord::entityFrame`, spawn 인자 `SpawnPrefabParams::entityFrame`(`Span` — 비면 [instanceGuid])에 둔다. 수집 `CapturePrefabPlacement`가 그대로 옮긴다.
  - 공용 함수 `PrefabInstanceEntity(instanceGuid, frame, e)`(Prefab/PrefabSpawn.h)가 식 하나다. 인스턴스 Entity를 계산하던 곳은 모두 이 함수로 바꾼다(16.33.3절 표).
  - 레벨 인스턴스 Level의 World 안 ID(`LevelInstanceEntityDomain`)는 그 위에 그대로 감싼다.
  - **내용 해시**: 틀은 중첩 원소 안 선택 칸으로 넣지 않는다(원소 인코딩이 모호해진다). 별칭 칸처럼 뒤쪽에 다른 표지 칸 `(원소 번호, 틀)` 목록을 두고, 틀 있는 원소가 하나도 없으면 칸을 쓰지 않는다. 틀 없는 prefab의 내용 해시는 그대로다. 반사 필드가 늘어 패키지 byte는 바뀔 수 있으므로 TestContent 재쿠킹 필요 여부를 3a에서 확인한다.
- **O3 — 중첩 배치의 틀**: `PrefabAsset::nested`도 `PrefabPlacement`라 같은 칸을 쓴다. prefab P 안 중첩 배치 M'의 틀 F는 P 안 상대 사슬이다(P 인스턴스의 틀은 spawn 때 바깥에 붙는다).
  - M' 안 노드의 **주소**는 그대로 ([M'] ++ p, X)다(override·행·별칭이 쓰는 열쇠, 원형 주소 색인).
  - M' 안 노드의 **Entity 경로**는 F ++ p다. 노드 Entity는 `AddressEntity(F ++ p, X)`이고, 틀이 비면 지금처럼 주소 경로와 같다.
  - 그래서 원형이 주소 열쇠와 Entity를 가른다.
    - `PrefabArchetypePath`에 `entityPath`(Entity 경로)를 더한다. 비면 `path`와 같다.
    - `NodeEntity(k)` = `AddressEntity(entityPath, X)`(spawn·수집·Entity 대조가 쓰는 값)다.
    - 새 `NodeKey(k)` = `AddressEntity(path, X)`(주소 색인 `nodeIndex_`·별칭 열쇠·명시 표지 열쇠·병합 `slots`)다.
    - 원형 Finish가 지금 한 값으로 채우는 `nodeEntities_`와 `nodeIndex_`를 둘로 가른다. 펼치기의 출력 표 `entities_`도 Entity 표(`EncodePrefabNodes` Actor Entity 대조)와 Key 표(`WriteCrossReferences`의 `addressed`)로 가른다.
    - 지금 `NodeEntity`를 부르는 곳은 뜻에 따라 둘 중 하나로 나눈다(16.33.3절 표).
  - 펼치기는 층 접두 S를 주소 경로에 붙이고, 층 배치 틀(없으면 [S])을 Entity 경로에 붙인다. 묶음 안 SoftEntityId 다시 매기기(`ExpandIssueUnderAttach` — 지금 `Derive(attach, old)`)도 층 틀 사슬로 감싼다.
  - 다른 두 노드의 Entity가 같으면(틀이 겹치는 손상) 해석이 InvalidArgument·`PrefabDuplicateNodeGuid`로 거부한다. 주소 열쇠 유일성 검사와 따로 보고, 펼치기 Entity 겹침 검사(`CheckFrameCollision`, 15.17절)는 Entity 경로로 본다.
  - **Entity 경로 한도**: 한 층 풀기는 주소를 얕게 하지만 Entity 경로는 그대로 두므로, 얕아진 P를 다시 깊이 중첩하면 Entity 경로가 주소 깊이보다 길어진다. 그래서 Entity 경로·틀에는 주소 깊이(`MaxPrefabNestingDepth` = 16)와 다른 상수 `MaxPrefabEntityPathDepth` = 64(PrefabLimits.h)를 둔다.
    - 만드는 쪽이 거부한다: 한 층 풀기(J·M' 틀과 그 안 가장 긴 Entity 경로), 저장(`SavePrefab`이 중첩 배치마다 틀 길이 + 그 원형의 가장 긴 Entity 경로를 본다 — prefab 세션의 중첩 추가는 이 저장이 막는다). InvalidArgument·`PrefabDepthExceeded`이고 Error 로그다.
    - 레벨 인스턴스 집합의 추가 중첩(`AddPrefabAddedNested`)은 주소 깊이와 같은 꼴로 그 결과 해석이 CapacityExceeded·`PrefabDepthExceeded`로 거부한다(미리 따로 보지 않는다 — 추가 중첩 층의 Entity 접두는 틀이 있는 주 층에서만 생긴다).
    - 해석 때 넘는 일은 저장 뒤 안쪽 prefab이 바뀐 경우뿐이다. 주소 깊이가 넘을 때와 같은 `PrefabDepthExceeded`다(지금 규칙과 같은 꼴).
- **O4 — 복제는 틀을 정규형으로**: 레벨 복제 다시 매기기(PF5g `PrefabPlacementRemapHook`)는 새 instanceGuid를 주고 틀을 비운다. 대응표는 옛 Entity(옛 틀로 계산) → 새 Entity(`Derive(새 instanceGuid, e)`)다. 복제본은 새 정체성이므로 틀을 이어 갈 까닭이 없다.
  - 복제 걷기(`AddExpandedEntities`)는 주소 접두로 Entity를 만들지 않고 원형 `NodeEntity`(Entity 경로)를 쓴다. 중첩 배치 틀이 그 안에 들어 있다.
  - 편집기 복사(PF5g2 `DuplicatePrefabPlacement`)는 Capture를 그대로 옮기므로, 새 instanceGuid를 넣는 그 자리에서 틀도 비운다.
- **O5 — 레벨 한 층 풀기(PF7e3b)**: 레벨 추적 인스턴스 I(원형 = 층을 펼친 원형)를 `Outermost`로 풀면 아래와 같다. 모든 검사·준비를 먼저 하고, 바꾸기는 O5의 PrefabWorld 부품 하나로 한 번에 한다.
  - **먼저 거부**:
    - I 원형이 낡았으면(`PrefabInstanceArchetypeChanged` — Apply와 같은 판정) InvalidArgument이고 Error 로그 "rebase first"다. J 원형은 지금 N revision으로 해석하므로 낡은 I와 맞지 않는다.
    - 위의 Entity 경로 한도, 같은 Level의 J 열쇠 겹침(InvalidArgument), shear(아래 transform), J 밖을 강하게 가리키는 값(아래 값 공간)이다.
  - **남는 인스턴스**: I 원형의 직속 중첩 층 L마다(원형 경로 표의 길이 1 행 — 저장 중첩 배치 [N]과 I 집합의 추가 중첩 [G]) 새 추적 인스턴스 J를 만든다. L의 배치 집합을 O라 한다(N이면 Outer 안 N.overrides, G면 그 추가 중첩 항목의 집합).
    - instanceGuid = `DeriveGuid(PrefabUnpackedNestedDomain, I, L)`(결정적 — redo가 같은 값을 만든다).
    - 틀 = `Frame(I) ++ Frame_I(L)`. Frame(I)는 I의 틀(비면 [I])이고, Frame_I(L)은 I 원형 안 L 배치의 틀(비면 [L])이다.
    - prefab = L 배치의 prefab, `baseRevision` = 지금 L prefab revision이다.
    - transform: `T_J = TryMultiply(T_L, T_I)`(UE Child × Parent 순)다. 비균일 scale과 회전이 섞여 `TryFromMatrix(M(T_L) × M(T_I))`가 shear이면 Unsupported·`PrefabTransformShear`로 거부한다(PF7e1 굽기와 같은 코드).
    - override 집합 = `MergePrefabOverrideSets(layer, O, S_L)`이다. layer는 L 원형이고, O에 추가 중첩이 있으면 `MakePlacementLayeredArchetype` 층 원형이다. Merge가 O 추가 노드 삭제와 참조 번호 다시 쓰기를 이미 한다. S_L은 아래 값 공간 규칙으로 준비한 I 집합 몫이다.
    - 원형 = 그 배치를 `ResolvePrefabPlacement`로 해석한 값(J 층 원형)이다.
  - **대응 확인**: 펼친 I 원형은 중첩 배치 집합을 적용한 결과다. O가 지운 노드는 빠지고, O의 추가 노드·추가 중첩 층이 들어 있다. 그래서 I 원형 [L] 아래 노드는 J 원형 노드와 같은 집합이 아니다. 대조 대상은 `BuildOverridePlan(J 층 원형, O)`의 실효 노드다.
    - J 원형 노드 − O.removed ↔ I의 ([L] ++ p, X)
    - O 추가 노드 ([], G') ↔ I의 ([L], G')
    - O 추가 중첩 층 노드 ([G'] ++ p, X) ↔ I의 ([L, G'] ++ p, X)
    - 짝마다 주소와 kind·subobject id·Outer 구조를 대조한다. Actor는 J 틀로 계산한 Entity `PrefabInstanceEntity(J, 틀, e)`가 지금 World `entityGuid`와 같아야 한다. 어긋나면 InvalidArgument이고 Error 로그다(계약 위반). 이 Entity 대조가 틀·값 공간 계산의 잘못도 잡는다.
    - J 추적 항목의 `nodes`(J 원형 노드 순서)·`added`(merged `added` 순서) handle 표를 I 쪽 handle로 채운다(16.33.8절 B5). I 집합이 지운 [L] 아래 노드는 merged의 removed이고 handle은 null이다.
  - **값 공간(S_L 준비)**: override 값의 SoftEntityId는 인스턴스 지역 Entity다(수집이 정규화한다). spawn 다시 매기기는 대응표에 있는 값만 바꾸고 없는 값은 그대로 둔다(`EntityRemap.h`). 그래서 I 집합의 [L, …] 항목을 J로 옮길 때 값을 바꾼다. 부품은 Apply 안쪽 목표의 층 옮기기(`PrefabApplyTargets` — 주소 머리 떼기, 값 대응표, 추가 노드 부모 번호 다시 쓰기)를 함께 쓴다.
    - 값이 J 노드를 가리키면: I 지역 Entity(I 원형의 그 노드 `NodeEntity`)를 J 지역 Entity(J 원형 `NodeEntity` 또는 추가 NodeGuid)로 바꾼다.
    - 값이 J 밖(I 본문, I 추가 Actor, 다른 J)을 가리키면: Level 지역 Entity `PrefabInstanceEntity(I, Frame(I), V)`로 바꾼다(레벨 인스턴스 감싸기 전 값 — 감싸기는 Level 전체에 그 위로 걸린다). J spawn 대응표에 없는 값이라 그대로 남아 맞는 대상을 가리킨다.
    - 강한 Object 참조 값이 J 밖을 가리키면 J 집합에 담을 수 없다(인스턴스 밖 참조는 수집이 `PrefabExternalReference`로 거부한다). 풀기 전에 InvalidArgument·`PrefabExternalReference`로 거부하고 Error 로그에 `Completely`로 풀라고 적는다. prefab 안에서는 층 사이 부착을 표현하지 못하므로(14.8절, 17-Pf7c) 원형 자체에는 이런 참조가 없고, 사용자가 집합 값으로 만든 경우뿐이다.
    - I `unapplied`의 [L] 고아 항목은 Merge가 받지 않는다(O·추가·층 어디에도 없는 주소는 `PrefabOverridePathInvalid`). 그래서 S_L에서 빼고 PF7e1처럼 버린다(수를 Warning 로그). J 항목의 `unapplied`는 비어 있다.
  - **객체 귀속**:
    - I의 본문 층 노드(빈 경로)와 I 집합의 추가 Actor root는 PF7e1처럼 본문 객체가 된다(출처 Default, 앵커 굽기, 영속 목록, Entity 그대로).
    - [L] 아래 노드는 J의 노드가 된다. 출처(`PrefabNode`)는 그대로 두고, 앵커는 다시 저장·읽은 뒤의 값과 같게 다시 건다. J 최상위 root의 앵커 = `T_J`, frame = J 원형의 그 노드 경로 frame이다. 메모리 상태가 다시 열었을 때와 같은 것이 bit 보존보다 우선이고, 월드 행렬은 반올림 차만큼 다를 수 있다. 부착을 바꿔 앵커가 지워진 root는 다시 걸지 않는다.
    - I 집합의 추가 노드 가운데 Outer가 [L] 아래 노드인 비Actor 객체(Component)와 그 선언 subobject 추가 노드는 J 집합의 추가 노드로 옮긴다(NodeGuid 그대로, 출처 InstanceAdded 그대로). 부모가 O 추가 노드면 S_L 부모 주소는 ([], G')다. Component는 Entity가 없고 SoftEntityId가 (소유 Actor Entity, 이름 경로)라 그대로 맞는다.
    - 추가 Actor는 부모를 가질 수 없으므로(`rejectShape`) 본문이 되는 길뿐이다. I 추가 Actor root가 [L] 아래 노드에 부착된 World 상태는 PF7e1 U8과 같이 저장이 `ExpandedPrefabReference`로 거부한다(같은 한계, 주의로 둔다).
    - 본문이 된 객체에서 J 노드로 가는 weak 참조는 `LevelExpandedReference` 행이 된다(대상 SoftEntityId가 그대로다). 본문 Actor와 J Component 사이 `attachParent`(강한 참조)는 행이 될 수 없다(11-Pf5 개정 21) — U8과 같은 한계다.
  - **빈 층**: merged 집합으로 J를 spawn했을 때 살아 있는 Actor가 하나도 없는 층(I 집합이 L의 root를 모두 지움)은 J를 만들지 않는다. 다음 spawn이 "no root to spawn" CorruptData가 되기 때문이다. 그 층의 항목은 버리고 수를 Warning 로그로 남긴다.
  - **PrefabWorld·World 부품**: 지금 `DetachInstance`는 살아 있는 Actor 전부를 영속 목록으로 옮기고, `AttachInstance`는 전부를 실행 중 생성 목록 끝으로 옮긴다. 한 층 풀기에는 다음 부품이 필요하다.
    - `World::RetagActorLedgers(Span<const ActorLedgerRetag>)`: 실행 중 생성 목록에 이미 있는 Actor들의 장부 칸 둘(`ledgerEntry`·`ledgerInstance`)만 바꾼다. 목록·순서·통지는 그대로다. 모두 검사한 뒤 바꾸고 할당이 없어서 실패하면 아무것도 바뀌지 않는다.
    - `PrefabWorld::SplitInstance(I, bodyActors, J 항목 목록) → Result<PrefabSplitState>`: 원자 연산 하나다.
      - 먼저 다음을 모두 확인한다. I가 살아 있음, J 열쇠가 비어 있음, bodyActors와 J Actor들이 I 살아 있는 Actor를 겹침 없이 나눔.
      - 다음 용량을 모두 확보한다. J 항목, 원형 사용 자리·lease 사본, id.
      - 그 뒤 J Actor 장부를 바꾸고(`RetagActorLedgers`), bodyActors를 영속 목록으로 옮긴다(`MoveActorsToList(Placed)`). 옮기기가 실패하면 장부를 되돌린다. 같은 Actor·같은 검사라 되돌리기는 실패하지 않고, 실패하면 Fatal(계약 위반)이다.
      - 표 바꾸기를 확정한다. I 항목을 빼고, I 원형 사용 계수를 모든 Actor만큼 내리고, J 항목을 넣고 각 J 원형 사용 계수를 올린다.
    - `PrefabWorld::UnsplitInstance(PrefabSplitState)`: 역연산 하나로, 같은 순서·같은 원자성이다.
    - 지금 `DetachInstance`·`AttachInstance`는 J가 없는 경우(PF7e1)로 그대로 둔다.
  - **undo**: `PrefabUnpackState`에 `PrefabSplitState`와 바꾼 앵커 표(component, 옛 앵커, `ComponentAnchorFrame` 사본)를 더한다.
    - Restore는 앵커를 `SetComponentAnchor(c, anchor, frame)`로 되쓰고(bit 그대로), `UnsplitInstance`를 한 뒤 PF7e1 Restore의 나머지(본문 출처·굽기 되돌림)를 한다.
    - 확인 단계에 J 항목이 살아 있고 그 Actor·앵커가 풀 때와 같은지를 더한다. J가 전파로 다시 spawn됐으면 handle이 달라 InvalidArgument다(편집기 undo 순서가 맞으면 생기지 않는다).
  - **결과**: `PrefabUnpackResult::remaining`(J id 목록 — 층 순서)을 더한다. 편집기는 명시 표지(I 열쇠의 [L, …])를 J 열쇠로 옮기고(표지 열쇠는 `NodeKey`), `PrefabInstanceId` 표에 J를 더한다(U7과 같은 편집기 몫).
- **O6 — 세션 한 층 풀기(PF7e3c)**: prefab P 편집 세션의 중첩 N(P 안 주소 [N])을 `Outermost`로 풀면:
  - N 원형이 낡았으면 O5와 같이 거부한다. N 본문 층 노드와 N 집합 추가 Actor는 PF7e2처럼 P 본문이 된다(새 NodeGuid U13, 노드 별칭).
  - N 원형의 직속 중첩 층 M마다 P의 새 중첩 배치 M'이 된다.
    - instanceGuid = `DeriveGuid(PrefabUnpackedNestedDomain, N, M)`이다.
    - 틀 = `Frame_P(N) ++ Frame_N(M)`(P 안 상대 — 빈 칸은 각자 [N]·[M])이다.
    - transform = `TryMultiply(T_M, T_N)`이고 shear는 거부한다.
    - 집합 = 병합(O5와 같은 대응 확인·값 공간 규칙)이다. J 밖을 가리키는 SoftEntityId 값은 P 지역 Entity(P 원형 노드 `NodeEntity` 또는 P 본문 NodeGuid)로 바꾼다. 펼치기 다시 매기기도 대응표에 없는 값을 그대로 두므로, P 인스턴스 spawn이 그 값을 다시 매긴다.
  - 세션 World의 M 객체는 세션 중첩 인스턴스 M'으로 다시 추적한다(O5의 `SplitInstance`, 세션 `nested_`의 N 자리에 M'들).
  - **경로 별칭**: 다른 곳(P를 둔 레벨 배치, P를 중첩한 Q, P variant)의 옛 주소 ([N, M] ++ p, X)를 ([M'] ++ p, X)로 잇는다. M'은 본문이 아니라 중첩이라 노드 별칭(본문 NodeGuid로 감)으로는 이을 수 없다. 노드 별칭 to를 주소로 넓히면 M과 그 층의 노드를 하나씩 모두 늘어놓아야 하고, 저장 뒤 M 원형이 바뀌면 따라가지 못한다. 그래서 접두 별칭을 둔다.
    - 형식은 `PrefabPathAlias { Array<Guid> from; Array<Guid> to; }`이고 `PrefabAsset::pathAliases`에 둔다(ReadOnly, 한도 `MaxPrefabPathAliases` = 4096 — 중첩 배치 한도와 같다).
    - 원소 0이 없고, to는 P의 중첩 배치 하나(길이 1)다. from은 길이 2..`MaxPrefabNestingDepth`라 언제나 to보다 길다. from은 정렬되고 중복이 없다.
    - **해석**: `FindNode(path, X)`를 다음 제한 반복으로 정의한다.
      1. 정상 색인에서 찾는다.
      2. 노드 별칭에서 찾는다(끝).
      3. path 앞부분과 같은 from 가운데 가장 긴 것을 to로 바꾸고 1로 돌아간다.
      - 바꿀 때마다 경로가 1 이상 줄어 경로 길이만큼 돌면 끝난다.
      - M'을 뒤에 완전히 풀어도 이어진다(바꾼 [M'] ++ p가 노드 별칭을 만난다). M'을 다시 한 층 풀면 새 접두 별칭 [M', K] → [K']가 이어 준다.
      - 펼친 원형은 층 접두 S로 (S ++ from, S ++ to)를 올린다(`AppendPrefabLayerAliasParts`에 더한다). 올린 from이 주소 한도를 넘으면 그 주소는 생길 수 없으므로 버린다(노드 별칭과 같다).
    - **합성**: N 자산이 가진 접두 별칭 (from_k → to_k)은 [N] ++ from_k → (to_k가 이번에 M'이 된 층이면 그 M') 하나로 합성해 P에 넣는다. to가 길이 1이라는 형식을 지킨다. 노드 별칭은 PF7e2와 같다.
    - **저장**: to 중첩 배치가 본문에 없으면(M'을 지움) 버린다(노드 별칭과 같은 규칙). 내용 해시는 별칭이 있을 때만 칸을 더한다. 정규화(`CanonicalizePrefabOverrideSet`)와 교차 행은 `FindNode`와 `NodeAddress` 길이라 그대로 따른다.
    - **명시 표지**: 표지는 열쇠(주소 Entity)만 쥐어 경로가 없다. 그래서 `ApplyAliases`는 원형 쪽에서 늘어놓는다. 접두 별칭마다 원형에서 to 접두 아래 노드 k를 찾아, 옛 열쇠 `AddressEntity(from ++ 나머지, X)`를 `NodeKey(k)`로 옮긴다.
  - **undo**: 세션 상태에 `PrefabSplitState`, 만든 M' 자리, 더한 접두 별칭 수를 더한다. 되돌리기는 별칭을 빼고 `UnsplitInstance`로 N을 다시 넣은 뒤 PF7e2와 같다.
- **O7 — 완전 풀기와의 관계**: `Completely`는 지금 길(PF7e1·PF7e2) 그대로다. 한 층 풀기 뒤 남은 J·M'을 다시 풀면 같은 규칙이 이어진다. J의 틀이 있으므로 J를 `Completely`로 풀어도 Entity가 그대로다(굽는 값과 Entity는 틀과 무관하다).
- **O8 — 쿠킹·게임**: 틀은 실행 데이터다(쿠킹한 레벨의 J spawn이 같은 Entity를 내야 세이브 참조가 맞는다). 쿠킹 평탄화(PF8)는 중첩 배치 틀과 접두 별칭을 원형 Entity 경로·별칭 표에 반영한다.

#### 16.33.3 바꾸는 곳

인스턴스 Entity·`NodeEntity`·주소 열쇠를 쓰는 곳을 뜻으로 나눈다. 틀이 빈 배치에서는 Entity와 Key가 같으므로 기존 시험은 그대로 통과해야 한다.

| 위치 | 지금 | 바뀜 |
|---|---|---|
| `PrefabArchetype` Finish | 한 값으로 `nodeEntities_`·`nodeIndex_` | Entity 경로 → `nodeEntities_`, 주소 경로 → `nodeIndex_`·별칭 열쇠(Key) |
| `PrefabExpand` `PushOutput` `entities_` | 두 뜻 | Entity 표(`EncodePrefabNodes` Actor 대조) + Key 표(`WriteCrossReferences` `addressed`) |
| `PrefabExpand` `ExpandIssueUnderAttach` | `Derive(attach, old)` | 층 틀 사슬로 감쌈 |
| `PrefabExpand` 추가 중첩 층 G 다시 매기기·`ExpandAddMissingEntities` | `Derive(G, NodeEntity)` | Entity(층 틀) |
| `PrefabExpand` `CheckFrameCollision` | 주소 Entity | Entity 경로 |
| `PrefabSpawn` root Entity·`IssueInstanceEntity`·`InstanceRemap`·이미 있는 인스턴스 확인 | `Derive(I, e)` | `PrefabInstanceEntity`(틀) |
| `PrefabOverrideApply` 층 root Entity·`absorbKeepsEntity` | `NodeEntity` | Entity(추가 NodeGuid와 비교) |
| `PrefabApplyPlan` 주소 Entity 표 | `NodeEntity` | Entity(수집이 정규화한 값과 대조 — 원형 주소는 `PrefabArchetype::AddressEntity`, 추가 노드는 NodeGuid) |
| `PrefabApplyTargets` 안쪽 목표 값 대응표 | `AddressEntity(p ++ rel) → AddressEntity(rel)` | 두 원형의 `AddressEntity`(틀을 뗀 Entity 경로) |
| `PrefabOverrideCollect` Entity 표·지운 Actor 표·추가 노드 | `Derive(I, …)` | `PrefabInstanceEntity`(틀) |
| `PrefabRevertPlanner` | `Derive(I, …)` | `PrefabInstanceEntity`(틀) |
| `PrefabEditing` 저장 대조(어긋나면 Fatal) | `Derive(I, AddressEntity(address))` | 주소 → `FindNode` → `NodeEntity` → 틀로 감쌈 |
| `PrefabEditing` 명시 표지 열쇠 | `NodeEntity` | Key |
| `PrefabExplicitOverrides` 표지 열쇠·`ApplyAliases` | `NodeEntity` 호출 포함 | Key(`NodeKey`) |
| `PrefabOverrideMerge` `slots` | 주소 Entity | Key |
| `PrefabPlacementRemap` `AddExpandedEntities`·대응표 | 주소 접두로 Entity | 걷기 접두를 Entity 접두(중첩 배치 틀, 없으면 [N])로 + 새 틀(O4) |

원형에 없는 주소(고아)의 Entity는 `PrefabArchetype::AddressEntity`가 가장 긴 접두 경로 행의 Entity 경로에 나머지 주소를 이어 계산한다. 사라진 경로 행 아래 더 깊은 중첩 틀은 알 수 없어 주소로 잇는다. 복제 걷기(`PrefabPlacementRemap`)는 원형 대신 prefab 에셋을 걸으므로 override 집합 주소의 경로 안쪽 틀을 모른다. 살아 있는 노드는 각 prefab `nodeInfo`를 Entity 접두로 걸어 맞게 대응하고, 집합 주소만 있는 고아는 주소로 계산한다(그 값을 가리키는 Actor는 없다 — 고아 값의 SoftEntityId만 옛 공간에 남는 한계).
| `PrefabSessionUnpack` 새 NodeGuid·Actor `entityGuid` 대조 | `Derive(세션 인스턴스, …)` | 세션 인스턴스 틀 |
| `PrefabSessionUnpack` 별칭 열쇠 | 주소 Entity | Key |
| 펼친 원형 별칭 표 | 주소 Entity | Key |

#### 16.33.4 단계

- **PF7e3a — 파생 틀**: O2·O3·O4와 16.33.3절 표 전부.
  - 형식 칸(`entityFrame`, 경로 행 `entityPath`, `NodeKey`), `MaxPrefabEntityPathDepth`, 검증, 해시 뒤 칸.
  - 시험:
    - 틀 있는 레벨 배치·중첩 배치의 spawn Entity
    - 수집 왕복(틀 보존)
    - 틀 있는 중첩 배치를 가진 prefab 저장(저장 대조 길)·다시 읽기
    - 펼치기 Entity 겹침 검사
    - 복제가 틀을 비우고, 복제 걷기가 중첩 틀을 쓰는지
    - 손상 거부와 Entity 경로 한도
    - 틀 없는 배치는 내용 해시 그대로
- **PF7e3b — 레벨 한 층 풀기**: O1·O5.
  - 첫 항목은 부품이다: `World::RetagActorLedgers`, `PrefabWorld::SplitInstance`·`UnsplitInstance`(원자성 시험 — 중간 실패 뒤 아무것도 바뀌지 않음).
  - 그다음 `UnpackPrefabInstance(…, mode)`·Restore다.
  - 시험:
    - 구조: 중첩 하나·둘, 추가 중첩 G, 중첩 안 중첩
    - J 상태: J Entity 같음, 월드 행렬 같음(반올림 차 허용), 풀기 직후 J 수집이 merged 집합과 같음(가짜 diff 없음)
    - override 옮김: 값·지우기·추가 Component·그 선언 subobject
    - 값 공간: J 노드를 가리키는 SoftEntityId, I 본문 Actor를 가리키는 SoftEntityId, J 밖 강한 참조 거부
    - 객체 귀속: 본문 Actor, 모든 root를 지운 층(J 없음)
    - 거부: 낡은 I, shear, 열쇠 겹침, Entity 경로 한도
    - 레벨 인스턴스 Level 안의 J(`LevelInstanceEntityDomain`)
    - 저장·다시 열기(J 배치 틀), J 전파, J를 다시 풂
    - undo·redo byte 왕복
- **PF7e3c — 세션 한 층 풀기**: O6. 접두 별칭 형식·해석(제한 반복)·펼치기 올리기·저장·합성·`ApplyAliases`, 세션 M' 추적.
  - 시험:
    - 저장·다시 열기
    - P를 둔 레벨 배치의 [N, M, …] override가 M'으로 적용, Entity 같음
    - M'을 뒤에 완전히 풀거나 한 층 더 푼 뒤 옛 [N, M, …] 주소 해석
    - 합성, 접두 별칭의 명시 표지 옮기기
    - undo

#### 16.33.5 교차검증 답

- 1:1 대응: 노드마다 주소를 대조하는 것만으로는 부족하다. 펼친 원형은 지운 노드를 빼고 추가 노드를 넣기 때문이다. 대조 대상은 `BuildOverridePlan(J 층 원형, O)`의 실효 노드이고, 주소·kind·subobject id·Outer와 Actor Entity를 함께 본다(O5 대응 확인).
- 접두 별칭 대 노드 별칭 넓히기: 접두 별칭을 따로 둔다. 해석은 노드 별칭과 제한 반복으로 잇고, 명시 표지는 원형 쪽에서 늘어놓아 옮긴다(O6).

#### 16.33.6 PF7e3a 구현

- **형식**:
  - `MaxPrefabEntityPathDepth` = 64(`PrefabLimits.h` — `MaxPrefabNestingDepth + 1` 이상 static_assert).
  - `PrefabPlacement::entityFrame`(`MaxElements = 64` — 시험 `PrefabPlacement_EntityFrameMaxElementsMatchesLimit`), `IsCanonicalPrefabEntityFrame`.
  - `PrefabInstanceEntity(I, 틀, e)`, `SpawnPrefabParams::entityFrame`, 추적 항목 `entityFrame`.
  - 원형 경로 행 `entityPath`(비면 path), `NodeKey`·`NodeEntity` 가름, 주소 → Entity `PrefabArchetype::AddressEntity`(고아 포함).
  - 해시 뒤 칸 `EntityFrameSection = 2`(틀 있는 중첩 배치가 있을 때만 — 틀 없는 구성의 golden은 그대로).
- **거부**:
  - spawn: 정규형이 아닌 틀 InvalidArgument. 배치 해석·모양 검증: CorruptData·`CorruptPackage`(Loaded).
  - 해석: Entity 경로 한도 CapacityExceeded·`PrefabDepthExceeded`, 틀이 겹친 두 노드 InvalidArgument·`PrefabDuplicateNodeGuid`(펼치기 `CheckOutputEntities`와 Finish 둘 다 본다).
  - 저장: `CheckNestedEntityDepth` InvalidArgument·`PrefabDepthExceeded`.
  - 수집·되돌리기: 입력 틀이 살아 있는 첫 원형 Actor의 entityGuid와 어긋나면 InvalidArgument(Error 로그 — 틀을 빠뜨린 호출자를 크게 알린다).
- **World**: Entity 대응표 겹침 검사(`from` 둘·`to` 둘)가 로그 없이 InvalidArgument를 내던 것을 Error 로그로 바꿨다.
- **복제**: 레벨 복제 hook과 편집기 복사가 틀을 비운다. 옛 Entity는 옛 틀로 계산한다.
- **시험**:
  - Prefab: `PrefabEntityFrame_*` 다섯(Key·Entity 가름, spawn 틀, 겹침, 한도, 검증·해시), 해시 golden 시험에 틀 칸 토글.
  - PrefabEditor: `PrefabPlacementRemap_FramedPlacementClearsFrame`, `PrefabPlacement_FramedPlacementRoundTrip`(capture·복사·저장·다시 열기), `PrefabPlacement_FramedSelfReferenceRoundTrip`(수집 왕복), `PrefabEditing_SaveFramedNestedPlacement`(저장 대조 길·다시 읽기·고아 Entity), `PrefabEditing_SaveRejectsFramedEntityPathOverLimit`(경계 대조), `PrefabEditing_ResolvePlacementRejectsNonCanonicalFrame`.
- TestContent에는 prefab 콘텐츠가 없어 다시 쿠킹할 것이 없다.

#### 16.33.7 PF7e3b1 구현 — 나누기 부품

- **World `RetagActorLedgers(Span<const ActorLedgerRetag>)`**:
  - 실행 중 생성 목록에서 이미 장부 칸이 있는 Actor의 칸 둘(`ledgerEntry`·`ledgerInstance`)만 바꾼다. 목록·순서·Entity·통지는 그대로다.
  - 편집 World만 받는다. 거부 순서: Unsupported, Created InvalidArgument·종료 이후 ShuttingDown, hook·tick 안 Busy, 빈 입력·장부 없음 InvalidArgument, 원소마다 새 칸 0·기록 없음·파괴 대기·장부 밖·중복.
  - 검사도 바꾸기도 할당하지 않는다. 중복은 레코드의 일회용 표지 `retagMark`로 찾고 함수가 끝나면 늘 내린다. 그래서 방금 바꾼 값을 같은 Actor에 되돌려 쓰는 호출은 실패하지 않는다(나누기의 되돌리기 길이 이것을 믿는다).
- **PrefabWorld `SplitInstance(I, bodyActors, parts)` → `PrefabSplitState`**:
  - I의 살아 있는 Actor를 본문(영속 목록으로)과 J 항목들(`PrefabSplitPart` — 다 채운 record와 lease)로 겹침 없이 다 나눈다.
  - J 검사: record 완비(원형·asset·instanceGuid·Actor·`liveActors`), I와 같은 Level, 열쇠 = `PrefabInstanceKey(Level의 레벨 인스턴스 Guid, instanceGuid)`, 정규 틀, J끼리 열쇠 다름(InvalidArgument), 표에 이미 있는 열쇠 AlreadyExists.
  - 순서: 용량(결과·J 자리·색인·장부 칸 목록·빈 사용 자리 목록)을 먼저 잡고, J 원형 사용 자리를 얻고(실패하면 거꾸로 되돌림), J 항목 자리를 `InsertInstance` 규칙으로 미리 정한다. World 바꾸기는 장부 칸 바꾸기 → 본문 영속 목록 옮기기이고, 뒤가 실패하면 앞을 되돌린다. 표 확정은 실패하지 않는다.
  - I 항목은 떼어 `state.original`(record와 lease 사본)에 둔다. I id는 낡는다.
- **`UnsplitInstance(state)`**:
  - 검사: 원래 열쇠가 비어 있음(아니면 AlreadyExists), 본문 Actor가 원래 Actor이고 살아 있으며 장부 밖, J가 살아 있고 Actor를 잃지 않았으며 그 Actor의 장부 칸 둘이 나눌 때와 같음, 본문 ∪ J = 원래 Actor. 어긋나면 InvalidArgument(Error 로그)이고 state는 그대로다.
  - 원래 항목을 먼저 넣어 미리 정한 자리(빈 자리 목록 끝 — 나누기가 넣은 I 자리)를 쓰고, J를 뒤에서부터 지워 빈 자리 목록 순서를 나누기 전으로 되돌린다. 본문 Actor는 실행 중 생성 목록 끝으로 돌아가므로 Level 목록 안 자리는 원래와 다를 수 있다.
  - `state.original`은 `UnsplitInstance`로만 되돌린다(`AttachInstance`에 넘기면 J Actor까지 다시 붙는다).
- **시험**:
  - World: `World_RetagActorLedgers`(거부 전부·표지가 남지 않음·종료 이후·Created), `World_MoveActorsToListRejects`에 hook 안 바꾸기 Busy.
  - Prefab: `PrefabWorld_SplitAndUnsplitInstance`, `PrefabWorld_SplitRejects`(나누기 거부·본문 파괴 대기로 옮기기 실패 뒤 되돌림), `PrefabWorld_SplitTwoPartsReusesFreeSlots`(빈 자리 재사용·빈 자리 목록 순서 복원), `PrefabWorld_SplitUndoReleasesSharedClaims`(같은 새 원형 J 둘의 사용 자리 되돌림·이미 있던 자리), `PrefabWorld_SplitRejectsBadParts`(J 항목 검사 아홉), `PrefabWorld_UnsplitRejects`(열쇠 차지·장부 칸 바뀜·남의 본문 Actor·파괴된 본문 Actor).

#### 16.33.8 PF7e3b2 구현 전 확인 — 레벨 Outermost 풀기

O5를 코드로 옮길 때 정할 것을 적는다(교차검증 반영 — 필수 넷·권장 여덟·사소 다섯). 둘로 나눈다. PF7e3b2a는 J 만들기와 풀기, PF7e3b2b는 Restore와 나머지 시험이다.

- **B1 — API**:
  - `PrefabUnpackMode { Outermost, Completely }`(PrefabUnpack.h)와 `PrefabUnpackOptions { mode = Outermost; EditorPackageSet* set = nullptr; }`를 둔다. `UnpackPrefabInstance(placements, sessions, instance, out, failure, options)`가 마지막 인자로 받는다(기본 모드 Outermost).
  - Outermost는 층 집합을 저장물에서 읽으므로 `set`이 있어야 한다. 직속 중첩 층이 있는데 `set`이 null이면 InvalidArgument(Error 로그)다. 직속 층이 없거나 모든 층이 빈 층(B6)이면 PF7e1 길(`DetachInstance`)이다.
  - `set`은 배치 원형 공급이 읽는 패키지 집합과 같아야 한다(계약 — 어긋남은 B5 대조가 InvalidArgument로 잡는다).
  - 기존 호출·시험은 중첩 인스턴스를 완전히 풀던 곳에 `Completely`를 준다. 세션 풀기의 모드는 PF7e3c에서 더한다.
- **B2 — 직속 층과 쌓기**: I 원형 A의 길이 1 경로 행마다 층 L 하나다(행 순서 = `remaining` 순서). 저장물 사슬 [P, P의 기준, …, 기준 없는 B]를 `set`에서 읽는다(Apply 열기와 같은 `CopyPrefabPackageInput`).
  - **만든 자리**:
    - 가장 깊은 B의 `nested`에 L이 있으면 O = 그 `overrides`, L prefab·transform·틀은 그 배치다. 쌓기는 그보다 얕은 사슬 층부터다.
    - 없으면 사슬 variant 층 V_k(기준 쪽부터)나 I 집합에서 NodeGuid가 L인 NestedInstance 추가 노드를 찾는다. O는 빈 집합이고 prefab·transform은 그 추가 노드다. 쌓기는 그 집합 자신부터다(그 집합의 [L, …] 칸 항목이 층 노드 값이다).
  - **쌓기**: 차례마다 그 집합 Σ의 L 몫 S를 뽑아(B3) `acc = MergePrefabOverrideSets(layer(acc), acc, S)`다. 차례는 기준 쪽 variant 층부터 P까지이고, 마지막이 I 집합이다.
    - layer(acc)는 `{prefab L, overrides acc}` 배치를 `ResolvePrefabPlacement`로 푼 spawn 원형이다(acc에 추가 중첩이 있으면 층 원형).
  - **고아 걸러내기**: Merge 전에 S의 원형 칸 가운데 layer(acc)·acc 추가 노드로 풀리지 않는 칸과 그 항목을 뺀다. 펼치기가 원형 issue로 넘긴 사슬 고아다. 수는 `droppedUnapplied`에 더하고 Warning 한 줄을 남긴다.
  - **타입 버전**: 사슬 집합끼리 같은 타입의 버전이 다르면 Merge가 NeedsReview로 거부한다. 그대로 InvalidArgument로 돌려주고 Error 로그에 사슬 prefab을 다시 저장하라고 적는다(올리기 길은 두지 않는다).
  - 찾지 못한 층, 길이 1 행 prefab이 만든 자리 prefab과 다름은 InvalidArgument("rebase first")다. 낡은 I 검사(`PrefabInstanceArchetypeChanged`)를 먼저 한다.
- **B3 — L 몫 뽑기**(`UnpackLayerExtractor` — Apply 목표 옮기기와 같은 번호·값 부품):
  - 먼저 Σ를 `CanonicalizePrefabOverrideSet(A, Σ)`로 정규화한다(별칭 주소를 지금 주소로).
  - **귀속**: Σ 원형 칸은 A 노드로 풀고, 그 노드의 소유 Actor 노드 경로 머리로 층을 정한다(빈 경로면 본문). variant 추가 노드는 A에서 빈 경로 원형 노드라 경로 머리로는 가를 수 없다(`CollectBundleOutput` 주 층 0행). Σ 추가 노드는 Outer 사슬 끝 원형 칸의 층이다. L에 귀속하는 것만 남긴다.
  - **주소**:
    - 경로 머리가 L인 원형 칸은 머리를 떼어 L 주소로 옮긴다.
    - 빈 경로 원형 칸(variant 추가 노드 G)은 ([], G) 그대로다. J 쪽에서는 acc의 추가 노드다.
    - 추가 노드는 빈 경로 그대로이고 부모 번호를 다시 쓴다. NodeGuid가 L인 NestedInstance 추가 노드 자신은 남기지 않는다(J가 된다).
  - I 집합이면 `unapplied` 항목을 빼고 수를 센다(`droppedUnapplied`).
  - **참조 번호**: `RenumberPrefabValueReferences`·`RenumberPrefabRecordReferences`로 다시 쓴다.
    - 다른 층·본문·L NestedInstance 자신의 주소를 가리키면 J 밖 강한 참조다. InvalidArgument·`PrefabExternalReference`이고 Error 로그에 Completely로 풀라고 적는다.
    - 잃은 칸(고아)이나 남지 않는 추가 노드를 가리키는 참조는 번호 0(null)으로 쓰고 항목은 남긴다. spawn이 이미 null로 둔 값(`PrefabReferenceToRemovedNode`)이라 살아 있는 상태와 같다. 버리는 것은 칸 자체가 잃은 항목과 부모가 남지 않는 추가 노드뿐이다.
  - **SoftEntityId**(`RemapPrefabOverrideSetEntities` — 모두 Entity 경로 기준, 주소 경로가 아니다): Σ 값은 A 지역 Entity다(variant 기준 묶음은 다시 매기지 않는다). O(쌓기 시작 acc)는 이미 L 지역이라 표를 거치지 않는다. 표는 다음과 같다.
    - J 원형 노드 k: from = `DerivePrefabAddressEntity(F_L, J층.NodeEntity(k))`, to = `J층.NodeEntity(k)`. F_L은 A의 [L] 행 `entityPath`(비면 [L])다. 지운 노드도 덮는다.
    - acc 추가 노드 가운데 경로 [L]에 있던 O 추가 노드 G': from = `DerivePrefabAddressEntity(F_L, G')`, to = G'.
    - variant·I 추가 노드는 양쪽 모두 NodeGuid라 바꾸지 않는다.
    - J 밖 A 노드(I가 만든 것): `PrefabInstanceEntity(I, Frame(I), NodeEntity)`(Level 지역)다. I가 지운 것(I `nodes` handle null)은 Guid{}로 지운다. spawn `InstanceRemap`의 지우기 대응과 같다.
    - J 밖 I 추가 노드: 만든 것은 NodeGuid → `PrefabInstanceEntity(I, Frame(I), NodeGuid)`, 만들지 않은 것은 Guid{}다.
    - 표에 없는 값(인스턴스 밖 Level Entity)은 그대로다.
  - typeVersions는 남긴 값·key 노드 타입 행만 둔다.
- **B4 — J 배치와 원형**:
  - instanceGuid = `DeriveGuid(PrefabUnpackedNestedDomain, I instanceGuid, L)`이다. 도메인은 새 상수 `"Rocks.Prefab.UnpackedNested.v1"`(PrefabUnpack.h)다.
  - 틀 = Frame(I) ++ F_L이다. 그 길이와 J 원형의 가장 긴 Entity 경로의 합이 `MaxPrefabEntityPathDepth`를 넘으면 InvalidArgument·`PrefabDepthExceeded`다.
  - transform = `TryMultiply(T_L, T_I)`이다(T_L = [L] 행 `transforms[0]`). shear면 Unsupported·`PrefabTransformShear`다.
  - `attachParent`는 I의 값을 이어받는다. T_I와 T_J가 같은 부모 기준이다.
  - J 원형 = `ResolvePrefabPlacement(J 배치)`의 spawn 원형이고, `baseRevision` = 그 원형 `ResolvedRevision()`이다.
  - 열쇠 = `PrefabInstanceKey(Level 레벨 인스턴스 Guid, J instanceGuid)`다. 추적 표나 같은 Level의 보관 배치(`CollectFailed`)에 같은 instanceGuid가 있으면 InvalidArgument(Error 로그)다.
- **B5 — 대응 확인과 handle 표**: J record의 `nodes`는 J 원형 노드 순서다.
  - J 노드 k마다 I 쪽 노드를 찾는다. 경로가 있으면 A의 ([L] ++ path_k, X_k)이고, 빈 경로면 A의 ([L], X_k)다(J 층 원형 빈 경로 = L 본문). 찾으면 kind·subobject id가 같아야 하고 handle은 `I.nodes[찾은 노드]`다. 못 찾으면 merged `removed`여야 하고 handle은 null이다.
  - J record의 `added`(merged `added` 순서):
    - NodeGuid가 뽑은 I 추가 노드면 `I.added`의 그 handle이다.
    - O 추가 노드면 A ([L], NodeGuid)의 `I.nodes` handle이다.
    - variant 추가 노드면 A ([], NodeGuid)의 `I.nodes` handle이다.
  - A의 [L] 귀속 노드(B3 귀속 규칙)는 모두 한 번씩 짝이 있어야 한다. 예외는 만들지 않은 노드(I `nodes` handle null)다. I나 사슬이 지운 O 추가 노드·variant 추가 노드와 그 선언 subobject가 그렇고, merged가 그 추가 노드를 지웠으므로 짝이 없다.
  - J `actors`는 J 원형 실효 루트 순서의 살아 있는 I Actor다. 대조 기준은 Level 지역 값 `Actor::GetEntityGuid()`다. 이것이 `PrefabInstanceEntity(J, 틀, J.NodeEntity(k))`(추가 Actor는 그 NodeGuid)와 같아야 한다. World id(레벨 인스턴스 감싸기)는 대조하지 않는다.
  - 어긋나면 InvalidArgument(Error 로그 — 계약 위반)다.
  - **J `unapplied`**: merged 항목 가운데 J 원형에서 풀리지 않는 칸(고아 — O의 고아)과, typeVersions가 지금 타입 버전과 다른 노드의 값·key(검토)를 담는다. 다시 spawn했을 때 `unapplied`가 될 항목이라 수집이 옮긴다.
- **B6 — 빈 층**: 층에 귀속한 A 노드 가운데 살아 있는 I Actor가 없으면 쌓기 전에 J 없이 버린다. 쌓기·뽑기의 거부(타입 버전·J 밖 참조·대응)로 풀기 전체가 막히지 않게 하려는 것이다. Warning 한 줄을 남기고 `droppedLayers`로 센다(쌓지 않았으므로 항목 수는 적지 않는다). 살아 있는 Actor가 있는데 J `actors`가 비면 대응 어긋남(InvalidArgument)이다.
- **B7 — 객체 귀속·출처·앵커**:
  - 본문 Actor는 I의 살아 있는 Actor 가운데 어느 J에도 없는 것이다. 그 부분 트리는 PF7e1처럼 출처를 Default로 바꾸고 앵커를 굽는다.
  - J 부분 트리의 출처는 그대로다. 다만 J merged의 추가 노드인데 A에서는 원형 노드(PrefabNode)였던 객체는 InstanceAdded로 바꾼다. O 추가 노드와 variant 추가 노드가 그렇다(다시 열면 J 집합 추가 노드로 spawn된다).
  - J 루트 앵커: 앵커가 있는 J 실효 루트 Component마다 `SetComponentAnchor(c, T_J, MakePrefabPathAnchorFrame(J 원형, 그 노드 경로))`다. 추가 루트는 항등 frame이다. 옛 앵커와 frame을 undo 표에 둔다.
- **B8 — 순서**:
  1. 검사·Settle
  2. 낡은 I
  3. 층마다 J 만들기(B2–B6, 바꾸지 않는다)
  4. 모으기(PF7e1 핵심 — 본문 Actor만)
  5. `SplitInstance`(원자)
  6. 출처
  7. J 앵커 다시 걸기
  8. 본문 앵커 굽기
  - 5까지 실패하면 아무것도 바뀌지 않는다. 7·8의 실패(변경 통지 관찰자 계약 위반)는 Error 로그 뒤 나머지를 하고 첫 오류를 돌려준다. `out.before`는 찬다.
- **B9 — 상태와 결과**:
  - `PrefabUnpackState`에 `split`(PrefabSplitState)과 `reanchored`를 더한다. `reanchored`는 component, 옛 앵커, 옛 frame, 건 앵커다.
  - J마다 나눌 때의 `resolvedRevision`과 원형 포인터, overrides 해시도 둔다(B10 확인).
  - J가 있으면 `detached` 대신 `split.original`이 원래 항목을 쥔다.
  - `PrefabUnpackResult`에 `remaining`(J id — 층 순서)과 `droppedLayers`를 더한다.
  - 편집기 몫: 명시 표지 I 열쇠 [L, …]를 J 열쇠로 옮기고 `PrefabInstanceId` 표에 J를 더한다. undo 기록에 그 반대를 둔다.
- **B10 — Restore(PF7e3b2b)**:
  - **확인**: PF7e1 확인(본문 Actor만)에 더해 본다.
    - J 항목이 살아 있음
    - `actors`가 나눌 때와 같음
    - `resolvedRevision`·원형 포인터·overrides 해시가 같음(전파 in-place 갱신을 잡는다)
    - 다시 건 앵커가 그대로임
  - **적용**:
    1. J 앵커를 옛 값으로 되쓴다.
    2. `UnsplitInstance`를 한다.
    3. 출처를 되돌린다.
    4. 본문 앵커를 되쓴다(마지막).
  - 1이 실패하면 앞에서 되쓴 칸을 건 값으로 되돌리고 실패한다. 2가 실패하면 J 앵커를 건 값으로 되돌리고 실패한다. 이때 아무것도 바뀌지 않는다. 되돌리는 쓰기마저 실패하면 Error 로그 뒤 계속한다(관찰자 계약 위반).
  - 4가 실패하면 다시 나누지 않는다. Error 로그 뒤 추적된 채 `out.restored`가 그 id이고 state는 빈다(PF7e1 "다시 떼기마저 실패" 갈래와 같다).
  - 그 뒤 같은 인스턴스 전파는 PF7e1과 같다. 편집기는 낡은 J id를 `PrefabInstanceId` 표에서 뺀다.
- **B11 — 시험 나누기**:
  - PF7e3b2a: 16.33.4절의 구조·J 상태·override 옮김·값 공간·객체 귀속·거부·레벨 인스턴스 Level에 더해 다음을 본다.
    - variant P가 중첩 노드 아래에 Component를 추가한 경우
    - 사슬 고아 항목
    - I가 지운 본문 노드를 가리키는 값
  - PF7e3b2b: 저장·다시 열기, J 전파, J 다시 풀기, undo·redo byte 왕복, Restore 확인 거부(전파 in-place 갱신 포함).

#### 16.33.9 PF7e3b2a 구현 — 레벨 Outermost 풀기

- **API**: `PrefabUnpackMode`·`PrefabUnpackOptions`·`PrefabUnpackedNestedDomain`(PrefabUnpack.h), `PrefabUnpackReanchor`, `PrefabUnpackState::split`·`reanchored`, `PrefabUnpackOrigin::unpacked`(풀 때 쓴 출처 — 본문은 Default, 넘겨받은 추가 노드는 InstanceAdded), `PrefabUnpackResult::remaining`·`droppedLayers`.
  - 기존 완전 풀기 호출·시험은 `Completely`를 명시한다.
  - B9의 J별 확인 값(`resolvedRevision`·원형 포인터·overrides 해시)은 Restore와 함께 PF7e3b2b에서 더한다. 그때까지 나눈 상태의 `RestorePrefabUnpack`은 `detached` 기록이 없어 InvalidArgument다.
- **층 만들기**(`PrefabUnpackLayers.h/.cpp` — `BuildPrefabUnpackLayers`):
  - `UnpackLayerBuilder`가 B2·B4·B5·B6을 하고 `UnpackLayerExtractor`가 B3을 한다. 결과 `PrefabUnpackLayers`는 J 항목(`PrefabSplitPart`), J 루트 앵커, 넘겨받을 추가 노드 객체, 본문 Actor, J Actor, 버린 항목·층 수다. 실패하면 out을 비우고 World는 그대로다.
  - 뽑기는 A 노드마다 칸(`Other`·`Mine`·`Lost`·`Self`)을 매긴다. 추가 노드는 부모 칸을 물려받고, 남는 추가 노드는 고정점 반복으로 정한다. 참조 판정은 `Other`·`Self` 칸을 가리키면 J 밖 참조(거부)이고, `Lost` 칸이나 남기지 않는 추가 노드를 가리키면 그 항목을 버린다(센다).
  - 틀 길이 검사를 층 배치 해석 앞에 둔다. 틀이 이미 한도를 넘으면 해석이 손상(CorruptData)으로 거부하기 때문이다. 그래서 B4대로 InvalidArgument·`PrefabDepthExceeded`가 된다. J 원형 경로까지 더한 합은 해석 뒤에 본다.
  - 빈 층(B6)은 그 층이 넣은 루트 앵커를 되돌리고(`TryPopBack`) 넘겨받을 객체도 남기지 않는다.
  - `RemapPrefabOverrideSetEntities`에 `clearEmpty`를 더했다. 표의 to가 Guid{}면 값을 지운다(B3 "I가 지운 것은 Guid{}").
- **적용**(PrefabUnpack.cpp `SplitPrefabUnpack`): 넘겨받는 객체의 출처와 다시 걸 앵커를 먼저 state에 적는다. 그다음 `SplitInstance` → 출처 → J 루트 `SetComponentAnchor` → 본문 앵커 굽기 순서다. 모으기(`CollectPrefabUnpack`)는 `remaining` Actor의 부분 트리를 덮음 검사에만 넣고 본문만 모은다.
- **리뷰 반영**:
  - I가 지운 O·variant 추가 노드는 짝 검사의 예외다(B5). 잃은 칸·남지 않는 추가 노드를 가리키는 참조는 null로 쓰고 항목을 남긴다(B3). 그전에는 살아 있는 추가 Component를 버려 어느 인스턴스도 추적하지 않는 InstanceAdded 객체가 남았다.
  - 넘겨받는 객체는 살아 있는 것만이다(지웠지만 아직 모으지 않은 객체에 출처 조회를 하지 않는다).
  - 빈 층은 쌓기 전에 판정한다(B6).
  - 원형 없는 추적 항목에 Outermost를 요청하면 Error 로그 뒤 InvalidArgument다(완전 풀기로 바꾸지 않는다).
  - 사슬 타입 버전 다름 로그는 차례(사슬 prefab 또는 레벨 인스턴스)를 적는다.
  - `remaining`·`droppedLayers`는 성공 뒤에 채운다. `remaining` 자리는 나누기 전에 잡는다.
  - 공개 문서의 undo 기록 판정은 `detached.record`나 `split.original.record`다.
- **시험**(`PrefabUnpackOneLevelTests.cpp` — 열여섯):
  - `KeepsNestedInstance`(J Guid·틀·transform·앵커·월드 행렬·저장 다시 열기)
  - `MovesOverrides`(값·지우기·추가 Component·두 SoftEntityId 공간)
  - `NestedInNested`
  - `EmptyLayerDetaches`
  - `AddedNestedLayer`
  - `VariantChain`(V가 중첩 노드 값과 그 아래 Component를 더함 — 넘겨받은 Component 출처 InstanceAdded)
  - `ChainOrphanDropped`
  - `RejectsExternalReference`
  - `ValueToRemovedBody`
  - `InLevelInstance`(`LevelInstanceEntityDomain`)
  - `InstanceRemovesAuthoredAdded`·`InstanceRemovesVariantAdded`(I가 지운 O·variant 추가 노드)
  - `KeepsAddedWithOrphanReference`(잃은 노드를 가리키는 I 추가 Component가 J로 넘어가고 참조는 null)
  - `TwoLayers`(J 순서·앵커 둘·빈 본문)
  - `VariantAddedNestedLayer`(사슬 variant가 추가 중첩으로 만든 층)
  - `Rejects`(set 없음·열쇠 겹침·shear·Entity 경로 한도·낡은 I)
- **시험하지 못한 길**:
  - "짝 없는 선언 subobject는 Outer가 넘겨받은 추가 노드일 때만" 규칙(B5)은 선언 subobject를 가진 Component fixture가 없어 시험이 없다. 코드 길만 있다.
  - 사슬 타입 버전 다름(NeedsReview), 보관 배치(`CollectFailed`)와 J 열쇠 겹침, I 집합 SoftEntityId가 O 추가 Actor를 가리키는 경우(표의 O 추가 행)는 PF7e3b2b 시험과 함께 더한다.

#### 16.33.10 PF7e3b2b 구현 전 확인 — 나눈 상태 Restore

B10을 코드로 옮길 때 정한 것이다.

- **J 확인 값**(B9): `PrefabUnpackState::remainingChecks`에 J마다 `PrefabUnpackRemainingCheck { key, resolvedRevision, archetype(SharedPtr — 포인터 재사용을 막는다), overrides(HashPrefabOverrideSet) }`를 둔다. 나누기 직후 J 항목에서 채운다. World Name pool이 없으면 계약 위반 InvalidArgument다(편집 World는 늘 있다).
- **J id 다시 찾기**: J id는 J 자신의 풀기·되돌리기나 전파 다시 spawn으로 바뀐다. 그래서 Restore는 `split.parts`의 옛 id 대신 확인 값의 열쇠로 지금 id를 찾아(`FindInstanceByGuid`) 그 칸을 고친 뒤 확인한다. 편집기가 J id를 고쳐 둘 필요가 없다. 찾지 못하면 상태 어긋남이다.
- **J 루트 앵커 frame**: `PrefabUnpackReanchor`에 건 frame(`frame`)을 더한다. 되돌리기 1단계가 실패하면 이미 되쓴 칸을 건 앵커·frame으로 되돌리기 때문이다.
- **확인**(아무것도 바꾸기 전):
  - PF7e1 확인을 본문 쪽으로 쓴다. 출처 표는 그대로이고, 목록 끝 순서와 부분 트리는 `split.bodyActors`를 기준으로 본다.
  - J마다: 열쇠로 찾은 항목이 있고, 원형 포인터·`resolvedRevision`·overrides 해시가 확인 값과 같다.
  - 다시 건 루트마다: 지금 앵커가 건 앵커와 bit가 같다.
  - J Actor가 나눌 때와 같은지는 `PrefabWorld::CheckUnsplitInstance`(`UnsplitInstance`의 검사만 하고 아무것도 바꾸지 않음)가 확인 단계에서 본다. 그래서 2단계 `UnsplitInstance`는 할당·World 바꾸기 오류로만 실패한다(16.33.11절).
- **적용**: B10 순서다(J 앵커 옛 값 → `UnsplitInstance` → 출처 → 본문 앵커).
  - 1단계 실패: 되쓴 칸을 건 값으로 되돌리고 그 오류를 돌려준다.
  - 2단계 실패: J 앵커를 모두 건 값으로 되돌리고 그 오류를 돌려준다. 두 경우 모두 state는 그대로다.
  - 4단계 실패: 다시 나누지 않는다. 나머지 칸을 되쓰고 Error 로그를 남긴다. 추적된 채 `out.restored`가 그 id이고 state는 빈다. 첫 오류를 돌려준다.
  - 그 뒤 같은 인스턴스 전파(`RebasePrefabInstance`)는 PF7e1과 같다.
- **시험**:
  - 되돌리기 byte 왕복(풀기 전 = 되돌린 뒤, 풀기 뒤 = 다시 하기 뒤)과 J 다시 풀기(J를 완전히 풀고 되돌린 뒤 I 되돌리기 — J id가 바뀜)
  - 저장·다시 열기 뒤 J 전파(Leaf를 다시 저장하면 J가 새 원형을 받음)
  - Restore 거부: J 파괴, J override 바뀜(다시 spawn 뒤 — 16.33.11절 시험 공백), 전파 in-place 갱신(원형 포인터·revision 바뀜), J 루트 앵커 바뀜, 본문 어긋남
  - 4단계 실패 갈래(변경 관찰자가 본문 앵커 되쓰기를 막음 — PF7e1 시험 장치를 쓴다)
  - b2a에서 넘긴 시험: 사슬 타입 버전 다름, 보관 배치와 J 열쇠 겹침, I 집합 SoftEntityId가 O 추가 Actor를 가리킴

#### 16.33.11 PF7e3b2b 구현 — 나눈 상태 Restore

16.33.10절을 코드로 옮기며 정한 것과 리뷰 반영이다.

- **확인 순서**: J 확인(`CheckSplitRestore`) → 본문 확인(PF7e1 `CheckPrefabUnpackRestore`) → `split.parts` 고치기와 `CheckUnsplitInstance`(`CommitSplitParts`) 순서다.
  - J 확인이 먼저인 까닭: J 원형 갱신이 넘겨받은 객체를 없앤 경우에 본문 확인의 "an unpacked object is gone" 대신 그 원인을 말한다.
  - 확인 단계는 state를 바꾸지 않는다. J마다 찾은 지금 id를 지역 배열에 모았다가 확인이 다 끝난 뒤 `split.parts`와 바꾼다. `CheckUnsplitInstance`가 실패하면 옛 id로 되돌린다.
- **Prefab `CheckUnsplitInstance`**: `UnsplitInstance` 검사부(원래 항목, 같은 열쇠 없음, 본문 Actor 생존·장부 밖, J 생존·`liveActors`·장부 칸, J ∪ 본문 = 원래 Actor)를 바꾸지 않는 공개 함수로 뗐다. `UnsplitInstance`도 같은 본체(`CheckUnsplit`)를 쓴다.
  - 고친 까닭: 전에는 1단계에서 J 루트 앵커를 (T_I, A 경로 frame)으로 되쓴 뒤 `UnsplitInstance`가 계약 검사로 거부할 수 있었다. 그 되돌림마저 실패하면 J 루트가 틀린 앵커·frame으로 남았다(월드 행렬은 같지만, 뒤의 `MoveInstance(J)`가 frame에 T_L을 한 번 더 넣는다).
- **다시 건 앵커 확인**: 앵커 bit와 frame(`identity`·행렬·성분)이 둘 다 건 값과 같아야 한다. 실패 되돌림이 건 frame을 쓰므로 거부 기준도 같게 했다.
- **적용 실패 갈래**:
  - 1단계(J 루트 `SetComponentAnchor`) 실패는 편집 World에서는 frame 표 할당 실패뿐이다. Mobility 검사는 게임 초기화 뒤에만 막는다(UE `CheckStaticMobilityAndWarn`). 그래서 시험 장치가 없다.
  - 3단계(출처) 실패는 PF7e1과 같이 Error 로그 뒤 계속하고, 돌려주는 오류에 넣지 않는다. 출처 쓰기는 생존 객체 표 쓰기라 확인을 지난 뒤에는 실패하지 않는다.
  - 4단계(본문 앵커) 실패는 다시 나누지 않는다(16.33.10절). 시험: 첫 본문 앵커 되쓰기의 relative 변경 통지 관찰자가 다음 본문 Component에 앵커를 건다. 장면은 본문 SubobjectActor 둘(`OneLevelScene::secondBody`)이다.
- **overrides 해시 갈래**: 추적 항목 `overrides`는 spawn 때만 쓴다. 저장·수집·제자리 전파는 바꾸지 않는다(제자리 전파는 원형 포인터가 바뀌어 앞 검사가 잡는다). 같은 원형·revision으로 다른 overrides를 다시 spawn하는 공개 길은 지금 없다. 전파는 키가 같으면 하지 않는다. 그래서 이 갈래는 방어 검사이고 시험이 없다. 같은 키 다시 spawn(예: 편집기 "인스턴스 다시 불러오기"가 키 비교 없이 다시 spawn하게 바뀜)이 생기면 그때 시험을 더한다.
- **편집기 처리(PF7e3c 몫)**: J 원형이 바뀌어(원형 저장 뒤 전파 제자리 갱신) 되돌리기가 거부되면 그 undo 기록은 다시 쓸 수 없다. 편집기는 그 기록을 버리고 사용자에게 알린다. 거부는 안전한 쪽을 고른 것이다: J 제자리 갱신이 노드를 더하거나 빼면 원래 항목의 handle 표가 낡는다. PF7e1 떼기 상태는 되돌린 뒤 전파로 맞추므로 다르다.
- **시험 데이터**: `PrefabUnpackOneLevelTests.cpp`가 커져 공용 장면·도우미를 `PrefabUnpackOneLevelTestScene.h`로 옮겼다. 되돌리기 시험은 `PrefabUnpackOneLevelRestoreTests.cpp`에 있다.
- **시험**(되돌리기 열, b2a에서 넘긴 셋):
  - 되돌리기: RoundTrip(byte 왕복·redo), ReunpackRemaining(J 완전 풀기 뒤 거부, J 되돌린 뒤 성공 — J id 바뀜), RejectsRemainingGone, BodyAnchorFailureKeepsTracked, RejectsDrift(본문 Component·J 앵커·J Actor 파괴), RejectsInPlaceUpdate, RemainingPropagates(저장·다시 열기 뒤 J 전파), TwoRemainingOneMoved(J 둘 가운데 하나만 id 바뀜), AdoptedOriginBack(넘겨받은 객체 출처 InstanceAdded → PrefabNode), NestedOneLevel(한 층 풀기 안의 한 층 풀기를 안쪽부터 되돌림)
  - b2a에서 넘긴 것: RejectsTypeVersionMismatch(사슬 타입 버전 다름 — `PrefabOverrideNeedsReview`), Rejects 안 보관 배치와 J 열쇠 겹침(`KeepPlacement`), ValueToAuthoredAddedActor(I 집합 SoftEntityId가 O 추가 Actor를 가리킴 — 저장·다시 열기 뒤에도 같은 Actor)

#### 16.33.12 PF7e3c 구현 전 확인 — 접두 별칭과 세션 한 층 풀기

O6을 코드로 옮길 때 정한 것이다. 접두 별칭 자체(형식·해석·펼치기·저장·표지)와 세션 한 층 풀기는 서로 독립으로 시험할 수 있어 둘로 나눈다.

- **PF7e3c1 — 접두 별칭**
  - **에셋 형식**: `PrefabPathAlias { Array<Guid> from; Guid to; }`를 `PrefabAsset::pathAliases`(ReadOnly, `MaxElements` = `MaxPrefabPathAliases` = 4096)에 둔다. O6은 to를 `Array<Guid>`로 적었지만 길이가 늘 1이라 `Guid` 하나로 줄인다. 펼친 원형에서만 층 접두가 붙어 길어진다.
    - 규칙: from 길이 2..`MaxPrefabNestingDepth`, 원소에 빈 Guid 없음, to는 빈 값이 아님, from 경로 사전 순(`ComparePrefabAliasPath`)으로 정렬되고 겹치지 않음.
    - to는 그 prefab의 중첩 배치 instanceGuid여야 한다(펼치기가 중첩 목록과 대조한다 — 어긋나면 CorruptData·CorruptPackage). 노드 별칭과 달리 본문 없는 prefab도 가질 수 있다(중첩만 담은 prefab의 중첩을 한 층 풀 수 있다).
    - variant는 갖지 않는다(노드 별칭과 같다 — variant 세션의 중첩 한 층 풀기는 PF7e3c2가 거부한다).
  - **원형**: `PrefabArchetypePathAlias { Array<Guid> from; Array<Guid> to; }` 목록(`PathAliases()`)과 색인(from 경로 열쇠 → 행, 같은 열쇠 사슬)을 둔다.
    - to 경로 행이 원형에 없으면(층 집합이 그 중첩을 지움) 버린다. 옛 주소는 고아가 된다(지운 노드 주소와 같은 결과). 16.33.13절이 사슬 규칙으로 고쳤다(to가 남은 별칭 from 앞부분이어도 남긴다).
    - 같은 from이 다른 to로 가면 계약 위반이다(InvalidArgument·Error 로그 — 노드 별칭과 같다).
  - **해석**: `FindNode(path, X)`는 정상 색인 → 노드 별칭 → 접두 별칭 순이다. 접두 별칭은 path 앞부분과 같은 from 가운데 가장 긴 것을 to로 바꾸고 처음으로 돌아간다.
    - 할당하지 않는다(경로 버퍼는 `MaxPrefabNestingDepth` 길이 지역 배열). 바꿀 때마다 경로가 1 이상 줄어 많아야 경로 길이만큼 돈다.
    - 정상 노드가 먼저라 옛 주소와 같은 주소의 정상 노드가 있으면 그 노드가 답이다.
  - **펼치기**: 층 원형의 접두 별칭을 층 접두 S로 올린다((S ++ from, S ++ to) — `AppendPrefabLayerAliasParts` 옆). 올린 from이 경로 한도를 넘으면 버린다. 이 prefab 자신의 별칭은 S = []이다.
  - **해시**: `PrefabComposition`에 칸을 더하고, 별칭이 있을 때만 노드 별칭 칸 뒤에 넣는다. 별칭 없는 prefab의 revision은 그대로다.
  - **복사·저장**: 노드 별칭이 지나는 길을 모두 따른다. 해석 입력 복사(`CopyPrefabArchetypeInput`), 에셋 hook 복사, 세션 열기 복사, 저장 입력 `PrefabSaveInput::pathAliases`가 그 길이다.
    - 저장은 to가 이번 중첩 배치에 없는 별칭을 버린다(M'을 지움 — 노드 별칭과 같은 규칙). 16.33.13절이 사슬 규칙으로 고쳤다.
    - 정렬·중복 검사와 한도 검사도 한다.
  - **정규화**: `CanonicalizePrefabOverrideSet`과 교차 행·한 층 풀기 층 나누기는 `FindNode`와 `NodeAddress`를 쓰므로 그대로 따른다.
  - **명시 표지(`ApplyAliases`)**: 표지 열쇠에서 주소를 되찾을 수 없으므로 원형 쪽에서 늘어놓는다. 원형 노드마다 그 주소로 풀리는 옛 주소를 모두 만든다. 경로 앞부분이 어떤 접두 별칭의 to이면 그 부분을 from으로 바꾼 주소이고, 이를 되풀이로 넓힌다(경로가 길어지므로 한도에서 멈춘다). 그 옛 열쇠의 표지를 `NodeKey(k)`로 옮긴다.
    - 노드 별칭 from 주소도 같은 방식으로 넓힌다(M'을 뒤에 완전히 푼 경우).
    - 이 넓히기는 Runtime 공개 부품(`VisitPrefabAliasSources`)으로 둔다. 세션 완전 풀기(PF7e3c2)도 함께 쓴다.
  - **시험**:
    - 원형 해석: 직접, 두 번 이은 별칭, 접두를 바꾼 뒤 노드 별칭, 정상 노드가 가림, 한도
    - 손상 거부: 짧은 from, 빈 Guid, 정렬, to 없음, variant
    - 펼치기 올리기: Q가 P를 중첩할 때 [Q_P, N, M] 주소
    - 레벨 배치 override: 옛 주소 값이 저장·다시 열기 뒤 M' 노드에 적용되고, 수집 뒤 정규 주소가 됨
    - 해시: 별칭 없으면 그대로
    - 저장: to를 지우면 별칭을 버림
    - `ApplyAliases` 옮기기와 정규화
- **PF7e3c2 — 세션 한 층 풀기**: O6의 나머지다. `UnpackPrefabSessionNested`에 `PrefabUnpackOptions::mode`를 더하고(기본 Outermost — 레벨과 같다) 다음을 한다.
  - N 층 나누기는 PF7e3b2a 부품을 함께 쓴다(`UnpackLayerBuilder`·`UnpackLayerExtractor`). J = M'이다: instanceGuid `DeriveGuid(PrefabUnpackedNestedDomain, N, M)`, 틀 `Frame_P(N) ++ F_M`이다. M'을 세션 PrefabWorld에서 `SplitInstance`로 나누고 세션 `nested_`의 N 자리를 M'들로 바꾼다.
  - N 본문 층 노드와 N 집합 추가 Actor는 PF7e2처럼 P 본문이 된다(새 NodeGuid, 노드 별칭).
  - **별칭**:
    - 직속 층 M마다 [N, M] → M'을 만든다.
    - N 자산의 접두 별칭 (from_k → to_k)은 [N] ++ from_k → M'(to_k)로 합성한다. to_k는 N의 직속 중첩이라 늘 이번 M' 가운데 하나다.
    - N 자산의 노드 별칭은 PF7e2와 같다.
    - 세션 완전 풀기(`Completely`)도 N 자산의 접두 별칭을 버리지 않는다. N 원형 노드마다 `VisitPrefabAliasSources`로 넓힌 옛 주소를 [N]을 붙여 노드 별칭으로 더한다.
  - **undo**: 세션 상태에 `PrefabSplitState`, 만든 M' 자리, 더한 접두·노드 별칭 수를 더한다. 되돌리기는 별칭을 빼고 `UnsplitInstance`로 N을 다시 넣은 뒤 PF7e2와 같다. J 확인은 16.33.10절과 같다.
  - 시험은 16.33.4절 PF7e3c 목록이다.

#### 16.33.13 PF7e3c1 구현 — 접두 별칭

- **자료**:
  - `PrefabAsset::pathAliases`(`PrefabPathAlias { Array<Guid> from; Guid to; }`)다. 한도는 `MaxPrefabPathAliases = 4096`이다.
  - 원형은 `PrefabArchetypePathAlias { Array<Guid> from; Array<Guid> to; }`(`PathAliases()`)다. 색인은 셋이다: from 경로 열쇠 사슬, to 경로 열쇠 사슬(`FirstPathAliasTo`·`NextPathAliasTo`), from 머리 집합이다.
  - from 머리 집합 덕분에 빗나간 `FindPathAlias`는 해시 한 번으로 끝난다.
  - `HasAddressAliases()`는 노드 별칭이나 접두 별칭이 하나라도 있으면 참이다.
- **사슬 규칙(16.33.12절 고침)**: to가 지금 중첩 배치여야 한다는 규칙은 사슬을 끊는다.
  - 예: N을 한 층 풀어 [N, M] → M'을 저장한 뒤 M'을 완전히 풀면, 저장이 이 별칭을 버린다. 그러면 남은 옛 주소 ([N, M] ++ p, X)가 고아가 된다.
  - 그래서 사슬이 이어지는 별칭은 남긴다.
  - **형식**: to가 중첩 배치인지는 보지 않는다(`CheckPrefabAssetPathAliases`에서 `nested` 인자를 뺐다).
  - **원형 마무리**: to가 경로 행이거나, 남은 노드 별칭 from 경로의 앞부분이거나, 남긴 다른 접두 별칭 from의 앞부분이면 남긴다. 더 남길 것이 없을 때까지 되풀이한다. 나머지는 버린다(층 집합이 대상 중첩을 지움).
  - 같은 from이 다른 to로 가면 InvalidArgument·PrefabDuplicateNodeGuid다(올린 층 별칭과 자기 별칭이 겹칠 때).
  - **평범한 해석**: 접두 별칭을 싣는다. 중첩이 없어도 노드 별칭으로 이어질 수 있다.
  - **저장**: to가 이번 중첩 배치이거나, 남는 노드 별칭의 from 머리이거나, 남긴 다른 접두 별칭의 from 머리이면 남긴다(되풀이). from 머리가 이번 중첩 배치인 별칭은 Warning 로그와 함께 버린다. 그 주소는 다시 놓인 중첩의 주소이고, 남기면 그 안 고아 주소가 다른 노드로 풀린다.
- **정규화 입구**: 노드 별칭만 보고 건너뛰던 다섯 곳이 `HasAddressAliases()`를 본다. 접두 별칭만 있는 원형(본문 없는 N을 한 층 풂)도 정규화·충돌 검사를 한다.
  - 다섯 곳: `CanonicalizePrefabOverrideSet`, spawn 한 노드 충돌, Apply plan, 수집 carry, 병합 입력.
- **명시 표지(`ApplyAliases`)**:
  - 경로 행마다 한 번 넓힌다(노드는 행을 공유한다).
  - 넓힌 옛 주소는 정방향 `FindNode`가 같은 노드로 풀 때만 옮긴다. 정상 노드가 가리거나 더 긴 from이 먼저 맞으면 그 주소는 다른 노드의 주소다.
  - `VisitPrefabAliasSources`는 앞부분 길이마다 to 색인으로 찾는다. 별칭 목록을 훑지 않는다.
- **해시·빈 판정**: 본문 revision의 구성 판정(`composed`)과 `IsEmptyPrefabAsset`이 접두 별칭(과 노드 별칭)을 본다. 중첩 없이 접두 별칭만 남은 prefab도 해시 칸이 들어간다.
- **계약 위반**: 원형 마무리의 "to가 from보다 짧음" 위반은 원형 전체를 거부한다. 올리기는 양쪽에 같은 접두를 붙이고 asset 별칭은 형식 검사가 from 2 이상·to 1을 보장하므로, 오면 펼치기의 잘못이다.
- **리뷰 반영**: 노드 별칭만 보던 정규화 입구, 사슬을 끊던 저장·형식 규칙, 정방향 확인과 행마다 넓히기·to 색인, 다시 놓인 중첩 머리 별칭 버리기, 구성 판정·빈 판정, 빗나간 찾기 머리 집합을 반영했다.
- **PF7e3c2로 넘김**:
  - 세션 한 층 풀기의 undo가 `pathAliases_`를 되돌린다.
  - M'을 뒤에 완전히 풀어 노드 별칭으로 이어지는 저장 흐름 시험은 세션 풀기 흐름으로 한다.
- **시험**:
  - Runtime 열둘: 해석, 두 번 이음·노드 별칭, 층 올리기, 넓히기, 형식 거부, 해시, spawn 적용, 사슬 남기기, 가장 긴 from, 같은 from 다른 to, 정규화·충돌, spawn 충돌.
  - PrefabEditor 넷: 저장 사슬 남기기·다시 놓인 머리 버리기·세션 복사, 저장 거부, 표지 옮기기, 정방향 확인.

16.33.14절부터는 [25-Pf7e3c2Session](25-Pf7e3c2Session.ko.md)에 있다.
