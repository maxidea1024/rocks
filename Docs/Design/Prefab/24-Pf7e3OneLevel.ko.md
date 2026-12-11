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
    - transform: `T_J = TryMultiply(T_L, T_I)`(UE Child × Parent 순)다. 비균일 scale과 회전이 섞여 `TryFromMatrix(M(T_L) × M(T_I))`가 shear이면 InvalidArgument·`PrefabTransformShear`로 거부한다(PF7e1 굽기와 같은 정책).
    - override 집합 = `MergePrefabOverrideSets(layer, O, S_L)`이다. layer는 L 원형이고, O에 추가 중첩이 있으면 `MakePlacementLayeredArchetype` 층 원형이다. Merge가 O 추가 노드 삭제와 참조 번호 다시 쓰기를 이미 한다. S_L은 아래 값 공간 규칙으로 준비한 I 집합 몫이다.
    - 원형 = 그 배치를 `ResolvePrefabPlacement`로 해석한 값(J 층 원형)이다.
  - **대응 확인**: 펼친 I 원형은 중첩 배치 집합을 적용한 결과다. O가 지운 노드는 빠지고, O의 추가 노드·추가 중첩 층이 들어 있다. 그래서 I 원형 [L] 아래 노드는 J 원형 노드와 같은 집합이 아니다. 대조 대상은 `BuildOverridePlan(J 층 원형, O)`의 실효 노드다.
    - J 원형 노드 − O.removed ↔ I의 ([L] ++ p, X)
    - O 추가 노드 ([], G') ↔ I의 ([L], G')
    - O 추가 중첩 층 노드 ([G'] ++ p, X) ↔ I의 ([L, G'] ++ p, X)
    - 짝마다 주소와 kind·subobject id·Outer 구조를 대조한다. Actor는 J 틀로 계산한 Entity `PrefabInstanceEntity(J, 틀, e)`가 지금 World `entityGuid`와 같아야 한다. 어긋나면 InvalidArgument이고 Error 로그다(계약 위반). 이 Entity 대조가 틀·값 공간 계산의 잘못도 잡는다.
    - J 추적 항목의 `nodes`·`added` handle 표는 merged 집합의 `BuildOverridePlan(J 층 원형, merged)` 실효 노드 순서로 I 쪽 handle을 채운다. I 집합이 지운 [L] 아래 노드는 merged의 removed이고 handle은 null이다. merged 추가 노드 순서는 merged `added` 순서를 따른다.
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
