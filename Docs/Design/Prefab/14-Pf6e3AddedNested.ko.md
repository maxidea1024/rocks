# prefab 설계 — PF6e3 추가 중첩 구현 명세

[13-Pf6eEditor](13-Pf6eEditor.ko.md) 15.29절의 계속이다(15.29.15절부터 — 500줄 넘어 나눔). 개정 기록은 15.28절에 이어 쓴다.

#### 15.29.15 PF6e3 상세(개정 37)

15.29.5 개요를 바꾼다: 추가 중첩 G를 **spawn이** 층으로 쌓지 않고, 편집기가 **층 원형**(기준 원형 위에 G마다 그 펼친 원형을 접두 `[G]` 층으로 붙여 펼친 원형 하나)을 먼저 만들어 평범한 추적 spawn에 넘긴다. 층 원형은 "추가 중첩 뼈대만 가진 가상 variant"의 펼침이라 기존 펼치기(15.6절)가 그대로 만든다. 그러면 층 노드는 원형 노드(경로 `[G, …]`)가 되어 spawn의 대응·적용·다시 매기기, 수집, 되돌리기, 노드 조회, 명시 override가 지금 코드 그대로 층 노드를 다룬다. spawn에 층 Stage를 넣으면(개요안) spawn 묶음·`OverrideApply`·추적 항목·수집을 모두 여러 원형으로 넓혀야 해 얻는 것이 없다.

**층 원형**(`Prefab/PrefabResolve.h`):

```cpp
// 층 원형 하나의 추가 중첩 층이다(overrides의 NestedInstance 추가 노드 순서).
struct PrefabLayeredNested {
    Guid node;          // 추가 노드 NodeGuid G(층 접두)
    AssetId prefab{};   // 그 prefab
    Transform transform; // 그 추가 노드 transform(층 경로 행 transform과 같다)
};

// base(펼친 기준 원형 — Editor) 위에 set의 NestedInstance 추가 노드마다 nested[i](그 prefab의 펼친
// 원형, 같은 순서)를 접두 [G] 층으로 펼친 원형이다(Docs/Design/Prefab 15.29.15절).
ROCKS_PREFAB_API Result<SharedPtr<const PrefabArchetype>> MakePrefabLayeredArchetype(
    Allocator& allocator, TypeRegistry& types, NamePool* names,
    const SharedPtr<const PrefabArchetype>& base, const PrefabOverrideSet& set,
    Span<const SharedPtr<const PrefabArchetype>> nested, AssetDiagnostic* failure = nullptr) noexcept;
```

1. 계약(어기면 `InvalidArgument`와 Error 로그): base·nested 원소 null 아님, 모두 Editor 구성, set의 NestedInstance 수 = nested 수 ≥ 1, nested[i]의 `Asset()` = i번째 NestedInstance의 `prefab`, 같은 AssetId의 nested 원소는 같은 원형(같은 `ResolvedRevision()`), names 있음(base·nested 원형을 만든 공급과 같은 pool).
2. 가상 뿌리 입력: `PrefabArchetypeInput{asset = DeriveGuid(PrefabLayeredDomain = "Rocks.Prefab.Layered.v1", GuidBytes(base 에셋)), base = base 에셋, overrides = 뼈대}`. 뼈대는 set의 NestedInstance 추가 노드만(주소 = 그 NodeGuid, 원형 노드 주소 0개 — `prefab`·`transform` 그대로) 담은 집합이다. 값·key·삭제·Object 항목은 넣지 않는다 — 그것은 spawn이 층 원형 위에 적용한다.
3. 입력 `PrefabResolveInput{root = 가상 에셋, entries = [가상 뿌리, base, nested…]}` — base·nested는 캐시 원형 항목(키 = 그 원형 `ResolvedRevision()`)이라 펼치기가 그 아래로 내려가지 않는다. 같은 AssetId는 항목 하나(같은 prefab을 두 번 더해도, G의 prefab이 base와 같아도). 가상 뿌리 키는 결과가 쓰지 않는다(아래 4).
4. `ResolvePrefabResolveInput(Editor)`의 결과를 **기준의 (Asset, ResolvedRevision)으로 다시 붙이고**(펼치기 입력의 뿌리 표지로 넘겨 Finish가 그 값으로 만든다 — 원형 접근자에 가상 뿌리 값이 남지 않는다) 층 표 `LayeredNested() → Span<const PrefabLayeredNested>`(평범한 원형은 빔)를 둔다. 그래서 추적 항목 `asset`·`resolvedRevision`이 기준 prefab의 값이다(variant 저장의 base, 중첩 수집의 `prefab`·`baseRevision`이 그대로 맞다). 층 원형은 캐시에 넣지 않는다(키가 내용을 다 담지 않는다 — 추적 항목만 쥔다). **인스턴스 원형은 늘 `record->archetype`이다** — `record->asset`·키로 캐시·공급을 다시 찾으면 층 노드 없는 기준 원형이 나온다(원형을 받는 공개 API — 수집·되돌리기 — 는 노드 수 불일치를 `InvalidArgument`로 거부한다). 진단 귀속: 실패 failure.asset과 해석 진단 층 asset의 가상 뿌리 id는 기준 에셋으로 바꾸고(G 층 진단은 G prefab), 실패하면 Error 로그 한 줄(`... layered archetype of {Base} with {Count} added nested prefabs could not be made`)을 남긴다.
5. 결과 노드 = 기준 노드 → 층마다 G 원형 노드(경로 `[G] + 안쪽 경로`), `NodeEntity` = `Derive(G, X)` 꼴의 주소 Entity, 층 root 경로 행 transform = G의 `transform`, G 안 `SoftEntityId`는 펼치기 (c)가 `Derive(G, ·)`로 다시 매긴 값이다. 노드 수 초과·깊이(경로 길이 1 + G 높이 > `MaxPrefabNestingDepth`)는 펼치기 오류 그대로다. 순환은 nested[i]를 해석할 때 이미 걸린다(G의 사슬이 바깥 prefab을 품으면 G 해석이 순환이다).

**spawn**(`PrefabSpawn.cpp`·`PrefabOverrideApply.cpp`): 집합의 NestedInstance 검사(P6-D8)를 바꾼다.

- 원형이 층 원형이면: 추적 spawn·Editor 구성 `PrefabWorld`만 받고, 집합의 NestedInstance 추가 노드 목록(순서·NodeGuid·prefab·transform)이 `LayeredNested()`와 같아야 한다. 어기면 `InvalidArgument`·`PrefabOverridePathInvalid`와 Error 로그(`... layered archetype does not match the overrides' nested instances`). 층 원형에 overrides가 없으면(null) 같은 거부다.
- 평범한 원형에 NestedInstance가 있으면 지금처럼 `Unsupported`(P6-D8).
- `BuildOverridePlan`은 주 층 원형의 `LayeredNested()`에 있는 NestedInstance를 **원형 안 층**(`AddedNodePlan::layer = InlineLayer` — 객체를 만들지 않음, `added` 출력 null)으로 받고, 그 G는 주소 모호성 검사(경로 머리와 같은 NodeGuid)에서 뺀다(그 머리가 바로 그 층이다). `[G, …]` 주소는 지금처럼 주 층 `FindNode(경로, node)`로 풀린다. 펼치기의 층 묶음 길(`layers.Size() > 1`)은 그대로다.
- 순서(개정 38 — 15.29.16 M1): 펼치기도 추가 중첩 층을 먼저 `Derive(G, ·)`로 다시 매긴 뒤(`RemapAddedLayers`) 집합을 적용한다(`ApplyBundles` → `RemapBundles`). 층 원형은 그 `RemapAddedLayers`까지 미리 한 것이고, spawn은 적용 → 인스턴스 다시 매기기를 그대로 한다 — 같은 순서다. 층 몫 payload의 `SoftEntityId`는 두 길 모두 원형 frame 값(`Derive(G, X)` — 수집이 쓰는 값)이고, 층 지역 값 X는 두 길 모두 따로 받지 않는다(기준 노드 Entity와 같으면 그 노드, 아니면 끝 검사·unmatched — variant 열기는 비우고 진단). 지운 층 노드를 가리키는 값은 두 길 모두 비워진다(진단 모양만 다를 수 있다).
- 집합 S의 추가 Object가 층 노드(`[G, X]` 주소)에 붙는 것은 된다(형식·펼치기·층 원형 spawn 모두 받는다). 15.29.5의 "층 안 추가 노드 거부"는 G 자신의 집합 몫이다.
- 모호성 검사에서 빼는 것은 `LayeredNested()`의 G가 경로 머리와 같은 경우뿐이다. 빈 경로 `main.FindNode(G)`(기준 노드 NodeGuid = G)는 그대로 거부한다. 기준이 이미 G를 중첩 instanceGuid로 쓰면 층 원형을 만들 때 뼈대 적용(펼치기의 원래 검사)이 거부한다.
- 층 원형은 캐시에 넣지 않고(`PrefabArchetypeCache::Insert`가 `LayeredNested()` 비지 않은 원형을 계약 위반으로 거부) lease spawn(`SpawnPrefab`)에도 넘기지 않는다(lease 길은 캐시에서 평범한 기준 원형을 찾는다 — 거부).

**수집**(`PrefabCollectInput::spawned` — `const PrefabOverrideSet*`, spawn에 준 집합 = 추적 항목 `overrides`):

- 원형이 층 원형이면 spawned가 있어야 하고 그 NestedInstance 목록이 `LayeredNested()`와 같아야 한다(아니면 `InvalidArgument`). 수집은 그 NestedInstance 추가 노드를 spawned의 상대 순서를 지켜 **다른 추가 노드보다 앞**에 그대로 낸다(NodeGuid·prefab·transform — 객체가 없어 payload 참조·부모가 가리키지 않으므로 위치는 번호 안정만 정한다). 손으로 만든 집합처럼 섞인 순서면 첫 저장에서 순서·revision이 바뀌고 그 뒤로는 안정하다. 층 노드는 원형 노드라 값·삭제 항목이 경로 `[G, …]` 주소로 나오고, 참조 값은 층째 주소 표 번호, `SoftEntityId`는 원형 frame `Derive(G, X)`로 되돌린다(되돌림 표가 `NodeEntity`라 그대로다).
- 평범한 원형에 spawned를 주면 NestedInstance가 없어야 한다(있으면 `InvalidArgument`). `CapturePrefabPlacement`는 늘 spawned = 추적 항목 `overrides`를 넘긴다.

**추적 항목 소비자**(15.29.6 사소 — 층 원형에서 바뀌는 것):

| 소비자 | 층 원형 인스턴스 |
|---|---|
| `FindPrefabNode`(Guid·주소) | 층 노드 = 원형 `FindNode([G, …], X)` — 그대로. G 자체(NestedInstance 추가 노드)는 `added` handle null → `NotFound` |
| `RevertPrefabOverride` | 층 노드의 원형 값 = G 원형 값(층 원형 본문) — 그대로 |
| `PrefabExplicitOverrides` | 주소 열쇠 `[G, …]` — 그대로 |
| 수집·`CapturePrefabPlacement` | `spawned`(위) |
| `SetPrefabInstanceTransform` | 층 root 앵커 frame에 G transform — 그대로 |
| 레벨 복제 배치 다시 매기기(`PrefabPlacementRemap`) | ~~레벨 배치는 NestedInstance를 담지 않는다(P6-D8) — 해당 없음~~ PF8b2b(29장 16.37.3절 B9 1): 레벨 배치도 담는다 — prefab 복제와 같은 걷기로 층 노드 `SoftEntityId`를 새 instanceGuid 기준으로 다시 매긴다 |
| `SpawnPrefabPlacement` 길(편집 undo 되살리기·배치 sync → Tryout 복제 spawn hook·`DuplicatePrefabPlacement`·중첩 열기) | 개정 38: Editor 구성 추적 spawn이고 집합에 NestedInstance가 있으면 안에서 층 원형을 만들어 `SpawnPrefabArchetype`(아래 열기) — 다섯 길이 한 곳 |
| 레벨 저장의 배치 수집 | ~~NestedInstance가 있는 배치 기록은 저장 거부(`InvalidArgument`·`PrefabOverridePathInvalid`, P6-D8 — 레벨 에셋은 추가 중첩을 담지 않는다). 개정 41: sync 용도 `Save`에서만 — Tryout 복제 전 sync는 받는다(15.29.19절)~~ PF8b2b(29장 16.37.3절 B9 1): 저장도 Tryout처럼 배치째 쓴다. G는 레벨 Hard 의존이다 |
| `FindAddedSubobject`·추적 항목 `added` | NestedInstance 자리 handle null(건너뜀) — 그대로 |
| 저장 중첩 대상 표·shear | 층 노드 주소 `[N, G, …]`·Entity `Derive(N, Derive(G, X))`, 층 root frame — 그대로 |

**열기**(`OpenPrefabAssetForEditing`): 15.29.4 2의 `Unsupported`를 없앤다. 층 원형 spawn은 공용 부품 하나(~~PrefabEditor Private~~ 개정 39: 런타임 `MakePlacementLayeredArchetype` — 15.29.17절 — 기준과 NestedInstance마다 그 prefab의 원형을 `placements.Archetypes().resolve`로 얻어(공급 계약 — 원형 에셋 = 요청 에셋) `MakePrefabLayeredArchetype` → `SpawnPrefabArchetype`)다. 중첩은 `SpawnPrefabPlacement`가 그 부품을 부르고(위 표 — Editor 구성 추적 spawn일 때, `baseRevision` Warning 그대로), variant는 열기가 직접 부른다(`clearUnmatchedEntities` 켬). Cooked 구성·추적 아닌 spawn은 NestedInstance를 지금처럼 거부한다(P6-D8). NestedInstance가 없으면 지금 길 그대로다. 공급·층 원형 실패면 지금 열기 실패 정리(앞서 spawn한 중첩 파괴 요청·out 빔)다.

**저장 경고**(15.29.16 R4): 세션 저장 입력에 들지 않은 그 Level의 추적 인스턴스(편집 World에 새로 놓은 prefab 인스턴스 — 세션이 따라가지 않는다)가 있으면 저장이 인스턴스마다 Warning을 남긴다(저장은 계속 — 세션 더하기는 PF6e3b·ST).

**중첩 열기 clearUnmatched**: 층이 생겨도 중첩 열기는 `clearUnmatchedEntities`를 끈다(15.29.14 S1 그대로 — 매달린 값은 남고 진단이 없다).

**저장**: 바뀌는 것 없다 — 수집이 NestedInstance와 층 주소를 내고, 모양·걷기(NestedInstance 자식)·의존(Hard)·revision이 이미 그 칸을 다룬다.

**나누기**:

| 단계 | 내용 | 시험 |
|---|---|---|
| PF6e3a | 층 원형, spawn·`BuildOverridePlan` 원형 안 층, 수집 `spawned`, 열기 | 아래 |
| PF6e3b | 세션 추가 중첩 더하기·빼기 — 전제: 같은 instanceGuid 다시 spawn은 Settle 뒤라 Capture(세션 fill — 추가 루트·명시 override·세션 NodeGuid 표) → 파괴 → Settle → spawn → 본문 → 그 인스턴스 행 다시 잇기·세션 표 다시 만들기, Tick·hook 안 불가, 인스턴스에 앵커·부착한 세션 추가 Actor 다시 붙이기, undo 기록 handle 무효 — 개정 40 15.29.18이 정본 | 15.29.18 |

PF6e3a 시험:

- `PrefabLayered_ArchetypeShape`(Prefab): 기준 + 추가 중첩 둘(같은 prefab 두 번 — 경로로 갈림) → 노드 수·경로 머리·`NodeEntity`·경로 transform·`Asset()`/`ResolvedRevision()` = 기준·`LayeredNested()`, 계약 위반(수 다름·에셋 다름·Cooked 원형) `InvalidArgument`.
- `PrefabLayered_SpawnMatchesExpansion`(Prefab): 층 몫 값·삭제·주 층 → 층 노드 `SoftEntityId`·강한 참조가 있는 variant 집합 S로, 층 원형 + S 추적 spawn과 그 variant의 게임 펼침(`GetPrefabArchetype`) spawn이 같은 노드 값·Entity·월드 행렬을 낸다.
- `PrefabSpawn_LayeredArchetypeContract`(Prefab): 층 원형에 overrides 없음·NestedInstance 목록 다름·추적 아님·Cooked 구성 → `InvalidArgument`, 평범한 원형 + NestedInstance → `Unsupported`(그대로).
- `PrefabEditing_VariantAddedNestedRoundTrip`: 손으로 만든 variant 집합(추가 중첩 G + 층 노드 값·층 노드 삭제 + 기준 노드 `SoftEntityId` → G Actor) 저장 → 열기 → 층 Actor Entity `Derive(V, Derive(G, X))`·값·G transform 월드 행렬·진단 없음 → 그대로 다시 저장하면 같은 칸 → 층 노드 값 하나 더 → 경로 `[G, …]` 값 항목, 다시 열면 두 값.
- `PrefabEditing_NestedAddedNestedRoundTrip`: 바깥 본문 + 중첩 N(overrides에 추가 중첩 G) + 본문 → `[N, G, X]` 행·`SoftEntityId` → 열기 → 행 대상·Entity가 맞고 다시 저장하면 같은 칸.
- `PrefabEditing_RevertLayerNode`: 층 노드 값을 G 원형 값으로 되돌리면 다음 저장에서 그 항목이 빠진다. `FindPrefabNode`가 층 노드를 찾고 G 자체는 `NotFound`.
- `PrefabEditing_CollectLayeredContract`: 층 원형 인스턴스 수집에 spawned 없음·목록 다름, 평범한 원형에 NestedInstance spawned → `InvalidArgument`.
- `PrefabEditing_OpenRejectsUnsupportedComposition`은 NestedInstance 몫을 빼고 `PlacePrefabArchetype` 펼친 원형 거부만 남긴다.
- 개정 38 추가(15.29.16 R5):
  - `PrefabLayered_SpawnMatchesExpansion`에 G prefab = 기준 prefab 경우(항목 하나, 주 층 X와 층 `Derive(G, X)` 공존 — payload X → 기준 노드, `Derive(G, X)` → 층 노드가 두 길에서 같음), 층 노드에 붙은 추가 Object.
  - `PrefabLayered_ArchetypeShape`에 G가 구성 prefab(경로 `[G, M, …]`)·깊이 경계(1 + G 높이 = 한도 통과, + 1 `PrefabDepthExceeded`), 캐시 Insert·lease spawn 거부, 실패 진단 asset이 기준.
  - `PrefabSpawn_LayeredArchetypeContract`는 transform만 다름·prefab만 다름·순서 다름을 따로 본다.
  - `PrefabEditing_VariantAddedNestedRoundTrip`에 섞인 추가 노드 순서(첫 다시 저장만 revision 바뀜, 그 뒤 안정·내용 같음), 층 노드에 붙은 추가 Object 왕복, G prefab에서 층 노드를 지운 뒤 다시 열면 그 노드를 가리키던 값이 비고 진단.
  - `PrefabEditing_OpenLayeredFailureCleansUp`: G 패키지 없음 → 앞서 spawn한 중첩 파괴 대기·out 빔.
  - `PrefabEditing_UndoLayeredPlacement`: 층 인스턴스를 Capture → 파괴 → Settle → `SpawnPrefabPlacement`(Editor)로 되살리면 같은 노드·값, Cooked 구성은 `Unsupported`.
  - `PrefabEditing_LevelSaveRejectsNestedInstance`: NestedInstance 배치 기록이 있는 레벨 저장 거부.
  - `PrefabEditing_SaveWarnsUntrackedInstances`: 세션 밖 추적 인스턴스 Warning.

#### 15.29.16 PF6e3 상세 교차검증 반영(개정 38)

- 필수 하나(M1): 펼치기 순서는 `RemapAddedLayers` → `ApplyBundles`라 층 원형 spawn과 같은 순서다 — "펼치기는 층 지역 값 X도 받는다"는 틀렸다(두 길 모두 X를 따로 받지 않는다). spawn 넷째 항목을 고쳤다.
- 권장 다섯:
  - R1: `SpawnPrefabPlacement`가 Editor 구성 추적 spawn이면 층 원형을 만든다(undo·sync·복사·중첩 열기가 한 곳), 레벨 저장은 NestedInstance 배치 기록을 거부(P6-D8 유지 — PF8b2b가 해제, 29장 16.37.3절 B9 1).
  - R2: 인스턴스 원형은 늘 `record->archetype`(다시 찾지 않음), 층 원형의 캐시 Insert·lease spawn 거부.
  - R3: 가상 뿌리 id를 진단에서 기준 에셋으로 바꾸고 실패 Error 로그.
  - R4: PF6e3b 다시 spawn 전제(Settle·다시 잇기)를 표에 적고, 세션 밖 추적 인스턴스 저장 Warning을 PF6e3a에 넣었다.
  - R5: 시험 여덟 갈래를 더했다.
- 사소 여섯: 같은 AssetId nested는 같은 원형·names는 같은 공급 pool(S1), 수집 순서 문구(S2), 다시 붙이기는 Finish가 기준 값으로 만들어 원형 접근자에 가상 값이 남지 않음(S3), 모호성 검사는 경로 머리 일치만 뺌(S4), 중첩 열기 clearUnmatched 그대로(S5), 펼치기의 바깥 묶음 겹침 검사(`CheckFrameCollision`)는 편집 열기·저장 걷기에 없다 — 층이 생겨 후보(`Derive(G, X)`)가 늘지만 파생 해시라 겹칠 일이 거의 없어 기존 한계로 남긴다(S6).

#### 15.29.17 PF6e3a 구현 기록(개정 39)

15.29.15·15.29.16을 그대로 구현했다. 명세와 달라졌거나 명세에 없던 것:

- **층 원형 공용 부품 자리**: ~~PrefabEditor Private~~ → `Prefab/PrefabLevelPlacements.h`의 `MakePlacementLayeredArchetype(placements, base, set, failure)`다. `SpawnPrefabPlacement`가 런타임 함수라 편집기 모듈을 부를 수 없다. Editor 구성 `PrefabWorld`가 아니면 `Unsupported`, 각 NestedInstance prefab을 `placements.Archetypes().resolve`로 얻고(공급 계약 — null 아님·`Asset()` = 요청, 어기면 `InvalidArgument`와 Error 로그) World 레지스트리의 Types·Names로 `MakePrefabLayeredArchetype`을 부른다. 열기의 variant 길도 같은 부품이다.
- **목록 대조 함수**: spawn·수집이 같은 판정을 쓰도록 `MatchPrefabLayeredNested(layered, set, reason)`(`Prefab/PrefabResolve.h`)를 공개했다. 주소 표 길이, NestedInstance 상대 순서·NodeGuid·prefab, transform 성분 정확 일치(층 표가 집합 값을 그대로 복사했다), 수 많음·적음을 본다. Object 추가 노드와 섞인 순서는 받는다.
- **깊이 검사**: 펼치기 깊이 오류가 층에서 늘 걸리지는 않아(G 원형은 캐시 항목이라 펼치기가 그 아래로 내려가지 않는다) `MakePrefabLayeredArchetype`이 G마다 `1 + MaxNestingHeight() > MaxPrefabNestingDepth`를 먼저 보고 `CapacityExceeded`·`PrefabDepthExceeded`(진단 asset = 기준)와 Error 로그를 낸다.
- **lease spawn 거부**: 따로 검사를 두지 않았다. lease 길은 캐시에서만 원형을 얻고 캐시 `Insert`가 층 원형을 거부하므로 구조상 층 원형이 lease로 갈 수 없다(시험은 Insert 거부와 `cache.Size() == 0`).
- **놓기 거부**: `PlacePrefabArchetype`(추적 아닌 편집 놓기)은 층 원형을 `InvalidArgument`·`PrefabOverridePathInvalid`와 Error 로그로 거부한다(spawn 계약 "추적만"을 놓기 입구에서 먼저 본다).
- **수집**: `CollectPrefabOverrides`는 원형 노드 주소 뒤에 spawned의 NestedInstance를 먼저 내고(주소·추가 노드·null handle·빈 TypeLease), 추가 루트 걷기와 기록 걷기가 null handle을 건너뛴다.
- **레벨 저장 거부**: `PrefabPlacementSync::Collect`가 Capture한 배치에 NestedInstance가 있으면 `InvalidArgument`와 Error 로그(`... a level placement cannot store; make a variant instead`)로 레벨 저장을 멈춘다.
- **저장 경고**: `SavePrefab`이 중첩 Capture 뒤 그 Level(variant 인스턴스 또는 첫 중첩의 Level)의 추적 인스턴스 가운데 입력 nested·variant에 없는 것마다 Warning(`... the editing session does not track it, so it is not saved`)을 남긴다.
- **undo Cooked**: 편집기 시험 장면은 늘 Editor 구성이라 `SpawnPrefabPlacement`의 Cooked 몫(평범한 원형 + NestedInstance → `Unsupported`)은 Prefab 시험 `PrefabSpawn_LayeredArchetypeContract`의 평범한 원형 몫이 덮는다.
- **시험 이름**: `PrefabEditing_OpenRejectsUnsupportedComposition`은 `PrefabEditing_OpenHandMadeAddedNested`(손으로 만든 추가 중첩이 층으로 열리고 놓기는 거부)로 바꿨다. 섞인 순서·붙인 Object는 `PrefabEditing_VariantAddedNestedOrderAndAttached`, G에서 층 노드를 지운 뒤 열기는 `PrefabEditing_VariantLayerNodeRemovedUpstream`으로 따로 뒀다. 열기 시험 공용 도우미는 `PrefabOpenTestScene.h`로 옮겼다(`PrefabOpenTests.cpp`·`PrefabLayeredOpenTests.cpp`가 함께 쓴다). Prefab 시험은 `PrefabLayeredTests.cpp`다.
- **확인한 사실**: 층 원형 spawn에서 지운 층 노드를 가리키는 `SoftEntityId`는 비워진다(`PrefabLayered_SpawnMatchesExpansion`이 게임 펼침과 같음을 단언).
- 검증: EngineTests Debug, `--filter Prefab` 271개·`--filter World` 375개 통과.

#### 15.29.18 PF6e3b 상세(개정 40)

개정 42: API·공통 절차·빼기는 15.29.20절이 정본이다(층 재료를 원형이 쥠, 수집 `removed`, 전용 행 훑기, 되돌린 뒤 행 다시 잇기). 아래 더하기 규칙·경계·시험 목록은 15.29.20의 추가와 함께 유효하다.

세션의 variant 인스턴스·중첩 인스턴스 아래에 추가 중첩 G를 더하고 뺀다. 추적 항목(원형·노드 표)은 spawn 때 고정이므로 **인스턴스를 다시 spawn**한다: 다음 배치 기록 P'을 만들고 → 인스턴스 Actor를 파괴 → Settle → `SpawnPrefabPlacement(P')`(층 원형 길 — 15.29.15) → 본문 행 다시 잇기 → 세션 id 바꾸기. 같은 부품이 undo(더하기 전 기록으로 다시 spawn)도 한다.

**API**(`PrefabEditor/PrefabNestedEdit.h` 새 파일):

```cpp
// 세션 인스턴스 다시 spawn 입력이다. 포인터는 호출이 돌아올 때까지 산다.
struct PrefabInstanceEditInput {
    PrefabLevelPlacements* placements = nullptr; // 편집 World 배치 서비스(Editor 구성)
    PrefabInstanceId instance;                   // 세션 Variant() 또는 Nested()의 원소
    PrefabPlacementCaptureInput capture;         // 세션 fill(addedRoots·explicitOverrides·guids — guids가
                                                 // 비면 sync 기본 표가 아니라 InvalidArgument)
    Array<PrefabOverrideIssue>* issues = nullptr; // Capture·spawn·행 진단(null이면 Warning 로그)
    PrefabPlacement* before = nullptr;            // 있으면 바꾸기 전 기록(undo 입력)을 받는다
};

// placement로 다시 spawn한다(undo·redo 공용). 돌려준 값은 새 인스턴스 id다.
ROCKS_PREFABEDITOR_API Result<PrefabInstanceId>
RespawnPrefabEditInstance(PrefabEditSession& session, const PrefabInstanceEditInput& input,
                          const PrefabPlacement& placement, AssetDiagnostic* failure = nullptr) noexcept;

// 추가 중첩 G(node — 0이면 무작위 발급)를 더한다. transform은 바깥 인스턴스 root 공간이다.
ROCKS_PREFABEDITOR_API Result<PrefabInstanceId>
AddPrefabAddedNested(PrefabEditSession& session, const PrefabInstanceEditInput& input, Guid node,
                     AssetId prefab, const Transform& transform, AssetDiagnostic* failure = nullptr) noexcept;

// 추가 중첩 G를 뺀다.
ROCKS_PREFABEDITOR_API Result<PrefabInstanceId>
RemovePrefabAddedNested(PrefabEditSession& session, const PrefabInstanceEditInput& input, Guid node,
                        AssetDiagnostic* failure = nullptr) noexcept;
```

**공통 다시 spawn**(세 함수가 P'을 만든 뒤 같은 길):

1. 입력 검사(어기면 상태 불변): placements null·instance가 세션 `Variant()`도 `Nested()` 원소도 아님·guids 빔 `InvalidArgument`, 편집 World·Editor 구성 아님 `Unsupported`(Error 로그), 추적 항목 없음 `StaleHandle`. 먼저 `World::Settle()` — 실패(Tick·hook 안 `Busy` 등)는 그대로 돌려주고 상태 불변이다.
2. P'의 층 원형을 **파괴 전에** 미리 만든다(`MakePlacementLayeredArchetype` — NestedInstance가 있을 때, 기준 원형은 `placements.Archetypes().resolve`). 실패(G prefab 없음·깊이·계약)는 상태 불변으로 돌려준다. 순환(G 사슬이 세션 prefab을 품음)은 여기서 보지 않는다 — 편집 World는 세션 prefab의 저장본을 펼치므로 spawn은 되고, 저장의 머리 걷기가 거부한다(15.29.7).
3. **행 모으기**(세션에 본문이 있고 instance가 중첩일 때): 저장의 행 만들기(`BuildNestedTargets`·본문 인코딩 hook — 15.29.9)를 그 중첩 하나로 돌려 행(referrer NodeGuid·경로·대상 주소)을 얻는다. 저장이 거부하는 자리(`attachParent`·Map·Set·표 밖)는 행이 아니라 이 단계가 실패하지 않고 건너뛴다(파괴로 그 참조는 끊긴다 — 저장은 어차피 거부한다).
4. before가 있으면 지금 인스턴스를 `CapturePrefabPlacement`(input.capture)로 기록한다(실패면 상태 불변).
5. 파괴: 추적 항목 `actors`와 `capture.addedRoots`(세션이 인스턴스에 더한 Actor — P'에 추가 노드로 담겼다)를 `DestroyActor` → `Settle`.
6. spawn: `SpawnPrefabPlacement(placements, 항목 level, P', issues)`. 실패하면 지금 기록 P(4에서 — before가 없어도 이 목적으로 늘 기록한다)로 다시 spawn해 되돌리고 원래 오류를 돌려준다. 되돌리기도 실패하면 Error 로그(`... instance {Instance} was lost while respawning`)와 원래 오류, 세션에서 그 id를 무효로 둔다.
7. 행 다시 잇기: 행마다 referrer를 세션 본문에서 찾고(Actor = Entity, 그 밖 = 대응표 역), 대상 주소를 새 인스턴스에서 풀어(`FindPrefabNode`(주소)) 강한 자리는 `PathWrite`, weak 자리는 weak 값 `PathWrite`로 쓴다. 대상이 없으면(뺀 G의 노드) null과 `PrefabReferenceToRemovedNode`(종류 `CrossReference`) 진단이다. 쓰기 실패는 Error 로그 뒤 진단(`PrefabOverridePathInvalid`)으로 남기고 계속한다 — 인스턴스는 이미 바뀌었다.
8. 세션의 그 id(`variant_` 또는 `nested_[k]`)를 새 id로 바꾸고 새 id를 돌려준다. 옛 handle(인스턴스 Actor·노드, addedRoots, undo 기록의 handle)은 모두 무효다 — 호출자(ST)가 새 항목에서 다시 얻는다. 세션이 더했던 Actor는 이제 인스턴스 추가 노드(`record->added`)라 다음 fill은 addedRoots에 넣지 않는다.

**더하기**: G가 0이면 발급, 0이 아니면 인스턴스 안에서 겹치지 않아야 한다(원형 노드 NodeGuid·경로 머리·기존 NestedInstance·추가 노드 NodeGuid와 같으면 `AlreadyExists`). prefab 0 `InvalidArgument`. P' = 지금 Capture(fill 그대로) + 끝에 NestedInstance(G, prefab, transform) 추가 노드(주소·추가 노드 끝 — 번호 바뀜 없음). 다음 저장의 수집이 NestedInstance를 앞으로 옮긴다(15.29.15 — 첫 저장만 순서가 바뀐다).

**빼기**: G가 항목 `archetype->LayeredNested()`에 없으면 `NotFound`. 다음 원형을 직접 만들어 그 원형으로 수집한다 — 집합을 손으로 지우면 payload 참조 번호를 다시 매겨야 해서다:

- 기준 원형 B = `resolve(record->asset)`. `B->ResolvedRevision()`이 항목 `resolvedRevision`과 다르면(spawn 뒤 기준이 바뀜) `InvalidArgument`와 Error 로그(`... reopen the prefab`) — 노드 대응을 믿을 수 없다.
- 남은 NestedInstance가 없으면 다음 원형 = B, 있으면 `MakePlacementLayeredArchetype(B, 남은 뼈대)`.
- G 층 Actor(경로 머리 G인 Actor 노드)를 먼저 `DestroyActor`(파괴 대기 — 수집 `Number`가 그 참조를 null과 `PrefabReferenceToRemovedNode`로 쓴다), 그 뒤 수집: nodes = 다음 원형 노드 k마다 옛 원형 `FindNode(path_k, node_k)`의 handle(순서 가정 없음), added = 옛 `added`에서 G 자리를 뺀 것, spawned = 남은 NestedInstance만 담은 최소 집합, addedRoots·guids·명시 override = fill 그대로(명시 열쇠 `[G, …]`는 다음 원형에 노드가 없어 수집이 묻지 않는다 — 표 정리는 호출자). 결과로 P'을 채운다(instanceGuid·prefab·baseRevision·transform은 항목 값).
- 수집이 실패하면 G 층 Actor 파괴를 되돌릴 수 없으므로 지금 기록 P(빼기 전 G 층 Actor가 살아 있을 때 먼저 Capture)로 다시 spawn해 되돌린다(공통 6과 같다). 그래서 빼기 순서는 P Capture → 다음 원형 → G 층 파괴 → 수집 → 공통 3·5–8이다.
- G 노드를 가리키던 `SoftEntityId`는 값 그대로 남는다(대응 없음) — 다음 열기·spawn에서 unmatched(variant는 비우고 진단, 중첩은 매달린 값 — 15.29.14 S1).

**경계**:

- variant 세션은 본문이 없어 행이 없다. 중첩 세션의 다른 중첩 인스턴스는 이 인스턴스를 강한 참조로 가리킬 수 없다(수집이 인스턴스 밖 참조를 거부) — `SoftEntityId`는 Entity가 그대로라 다시 잇지 않는다(뺀 G 노드 제외).
- G 안에 G'를 더하는 것(층 안 추가 중첩)은 형식이 담지 못한다(15.29.5) — instance는 세션의 바깥 인스턴스뿐이다.
- ~~레벨 배치는 추가 중첩을 담지 않는다(P6-D8 — 레벨 저장 거부 15.29.15) — 이 API는 세션 인스턴스만 받는다.~~ PF8b2b: 이 API는 세션 인스턴스만 받고, 레벨 인스턴스는 `AddLevelInstanceAddedNested`·`RemoveLevelInstanceAddedNested`(29장 16.37.3절 B9 1)가 같은 몸통으로 받는다.

**시험**(`PrefabEditor/Tests/PrefabNestedEditTests.cpp`):

- `PrefabEditing_AddNestedToVariant`: variant 세션에 G 더하기 → 새 id·세션 `Variant()` 바뀜·층 Actor Entity `Derive(V, Derive(G, X))`·G transform 월드 행렬 → 저장하면 NestedInstance·Hard 의존 → 다시 열면 같은 층.
- `PrefabEditing_AddNestedKeepsEdits`: 기준 노드 값·삭제·세션이 더한 Actor(addedRoots — fill)·명시 override가 있는 인스턴스에 더하기 → 값·삭제·추가 Actor(NodeGuid 그대로)·명시 override 유지, before 기록으로 `RespawnPrefabEditInstance` → G 없는 원래 모양(undo).
- `PrefabEditing_RemoveNested`: G 두 개 중 하나 빼기 → 남은 층 값·Entity 유지, 다른 층·기준 노드가 뺀 G 노드를 가리키던 강한 참조는 null과 진단, 저장하면 남은 NestedInstance 하나, 하나 남은 것도 빼면 평범한 원형 인스턴스(`LayeredNested()` 빔).
- `PrefabEditing_NestedRowsRelinked`: 본문 + 중첩 N(행 대상: 기준 노드·층 노드) → N에 G' 더하기·G 빼기 → 본문 강한·weak 행이 새 handle을 가리키고, 뺀 G 노드 행은 null·진단, 다시 저장하면 그 행이 빠진다.
- `PrefabEditing_NestedEditRejects`: 세션 밖 instance·빈 guids `InvalidArgument`, 겹치는 G `AlreadyExists`, 없는 G 빼기 `NotFound`, 없는 prefab 더하기(층 원형 실패 — 상태 불변: 같은 id·Actor 살아 있음), Tick 안(hook에서 부름) `Busy`.
- `PrefabEditing_RespawnRestoresOnFailure`: P' spawn이 실패하게(같은 Entity Actor를 미리 둠 — `AlreadyExists`) → 원래 기록으로 되돌린 인스턴스가 살아 있고 세션 id가 그 새 id.

#### 15.29.19 PF6e3a 리뷰 반영(개정 41)

- **필수 M1 — Tryout 길**: 배치 sync가 레벨 저장과 Tryout 복제 전 sync(`SyncLevelsForTryout`)에 같은 hook으로 불려 NestedInstance 거부가 Tryout까지 막았다(15.29.15 표의 "Tryout 복제 spawn hook"과 어긋남). World에 `LevelPlacementSyncPurpose{Save, Tryout}`(`World/LevelPlacementSyncPurpose.h`)를 두고 `World::SyncLevelPlacements(level, purpose)` → `LevelPlacementHooks::sync` → `PrefabPlacementSyncHook::sync` → `PrefabPlacementSync::Collect(level, purpose, out)`로 넘긴다. 거부는 `Save`에서만이다. sync hook에는 진단 칸이 없어 진단 코드(`PrefabOverridePathInvalid`)는 Error 로그 문자열에 적는다. 시험: `PrefabEditing_LevelSaveRejectsNestedInstance`에 Tryout sync 성공·`Collect(Tryout)` 기록의 NestedInstance·`Collect(Save)` 거부·그 기록을 Tryout World에서 spawn한 층 인스턴스(층 노드 Entity 같음), World 시험 `RecordSync`가 받은 purpose.
- **권장 R1 — 귀속**: variant 열기의 층 원형 실패 중 기준 에셋으로 귀속된 것(층 계약·뼈대 겹침·깊이)은 그 집합을 가진 variant로 바꾼다(게임 펼침 `GetPrefabArchetype(V)`와 같다). G 공급 실패는 G prefab 귀속 그대로다. 중첩 배치(`SpawnPrefabPlacement`)의 층 실패는 배치 prefab(기준) 귀속 그대로 둔다 — 같은 길의 override 적용 실패도 배치 prefab 귀속이다. 15.29.15 4의 "기준 에셋으로" 귀속은 `MakePrefabLayeredArchetype` 자체의 규칙으로 남는다. 시험 `PrefabEditing_OpenVariantLayeredFailureAsset`.
- **권장 R2 — 주소 표 길이**: `MakePrefabLayeredArchetype`이 `ValidatePrefabOverrideSet` 전에도 불리므로(`SpawnPrefabPlacement`) 첫머리에서 `addresses.Size() ≥ archetypeNodes + added.Size()`를 보고 아니면 계약 위반 `InvalidArgument`와 Error 로그다. 시험은 `PrefabLayered_ArchetypeShape`의 짧은 주소 표.
- **권장 R3 — 상주 lease**: 층 원형은 추적 항목만 쥐어 상주 lease 수명을 따를 수 없다. `SpawnPrefabPlacement`는 lease 있는 공급 + NestedInstance를, `MakePlacementLayeredArchetype`은 lease 있는 G 공급을 `Unsupported`와 Error 로그로 거부한다(lease를 조용히 버리지 않는다). 상주 공급은 지금 Cooked 구성(`PrefabSubsystem`)뿐이고 Editor 구성 + 상주 공급 시험 장면은 AssetManager 쿠킹 장면이 필요해 시험은 두지 않는다(검사 한 줄 — Cooked는 spawn이 NestedInstance를 `Unsupported`로 먼저 거부한다).
- **사소**: `CheckNestedInput` 주석을 그 함수 위로 되돌림(S1). 세션 밖 Warning은 검사가 모두 끝난 뒤(본문 bulk 두기 직전)로 옮겨 실패한 저장은 경고를 남기지 않는다(S2). spawn 층 계약 로그에 instanceGuid가 0이면 발급 자리라고 적는다(S4). 원형을 받는 `SpawnPrefabPlacement` 판(S3)은 PF6e3b에서 다룬다(15.29.20).
- 검증: EngineTests Debug, `--filter Prefab` 272개·`--filter World` 380개·`--filter Level` 130개 통과.

#### 15.29.20 PF6e3b 상세 교차검증 반영(개정 42)

필수 둘·권장 일곱·사소 다섯을 반영한다. 15.29.18의 API·공통 절차·빼기는 **아래가 정본**이다(더하기 규칙·경계는 그대로).

**층 재료를 원형이 쥔다**(R1·R5·S3): 층 원형이 만든 재료를 그대로 다시 쓰면 빼기·더하기·undo의 노드 대응이 정확하고 기준·G의 revision을 다시 볼 필요가 없다.

- `PrefabLayeredNested`에 `SharedPtr<const PrefabArchetype> archetype`(그 G의 펼친 원형)을, 층 원형에 `LayeredBase() → const SharedPtr<const PrefabArchetype>&`(기준 원형 — 평범한 원형은 null)를 둔다. `MakePrefabLayeredArchetype`이 채운다. `MatchPrefabLayeredNested`는 이 칸을 보지 않는다.
- 다음 원형 = `MakePrefabLayeredArchetype(지금 LayeredBase() 또는 평범한 record->archetype, 다음 뼈대, 남은 층 재료 + 새 G 원형)`. 남은 NestedInstance가 없으면 다음 원형 = 기준 원형이다. 공급(`resolve`)은 새 G에만 부른다 — 더하기·빼기는 기준 revision을 갈아타지 않는다(`SpawnPrefabPlacement`와 다르다).
- 다시 spawn은 `SpawnPrefabPlacement`가 아니라 다음 원형으로 `SpawnPrefabArchetype`을 직접 부른다(level·transform·instanceGuid·tracked·overrides·issues는 `SpawnPrefabPlacement`와 같게, variant는 열기처럼 `clearUnmatchedEntities` 켬). 원형을 두 번 만들지 않는다.

**API**(15.29.18을 바꿈):

```cpp
// 다시 spawn 한 번의 전후 기록이다(undo·redo 입력).
struct PrefabInstanceEditState {
    explicit PrefabInstanceEditState(Allocator& allocator) noexcept;
    PrefabPlacement placement;                  // 그때 Capture한 기록
    SharedPtr<const PrefabArchetype> archetype; // 그때 인스턴스 원형(record->archetype)
};

struct PrefabInstanceEditInput {
    PrefabLevelPlacements* placements = nullptr;
    PrefabInstanceId instance;                   // 세션 Variant() 또는 Nested()의 원소
    PrefabPlacementCaptureInput capture;         // 세션 fill — guids는 저장과 같은 세션 표(빔 InvalidArgument)
    Array<PrefabOverrideIssue>* issues = nullptr;
    PrefabInstanceEditState* before = nullptr;   // 있으면 바꾸기 전 상태를 받는다
    PrefabInstanceId* current = nullptr;         // 있으면 실패에도 지금 살아 있는 id(새·되돌린·무효)를 받는다
};

// state(undo 기록)로 다시 spawn한다 — 원형은 state.archetype 그대로.
Result<PrefabInstanceId> RespawnPrefabEditInstance(PrefabEditSession&, const PrefabInstanceEditInput&,
                                                   const PrefabInstanceEditState& state, AssetDiagnostic* = nullptr) noexcept;
Result<PrefabInstanceId> AddPrefabAddedNested(PrefabEditSession&, const PrefabInstanceEditInput&, Guid node,
                                              AssetId prefab, const Transform& transform, AssetDiagnostic* = nullptr) noexcept;
Result<PrefabInstanceId> RemovePrefabAddedNested(PrefabEditSession&, const PrefabInstanceEditInput&, Guid node,
                                                 AssetDiagnostic* = nullptr) noexcept;
```

**수집 입력 `removed`**(R2): `PrefabCollectInput::removed`(`Span<const ObjectHandle>`) — 수집이 `excluded_`에 넣어 그 객체를 가리키는 참조를 null과 `PrefabReferenceToRemovedNode`로 쓴다(파괴 대기와 같은 규칙). 빼기는 G 층 노드 handle 전부(Actor·Component·그 밖 객체 노드)와 아래 S1의 추가 노드를 넘긴다 — **빼기는 수집 전에 아무것도 파괴하지 않는다**. 그래서 Actor·Component가 아닌 G 객체 노드를 가리키는 값도 바깥 참조가 아니다.

**공통 절차**(필수 M1·M2, R3·R6·R7):

1. 입력 검사 → `World::Settle()`(실패 그대로 — 세션 밖 미룬 일도 정리한다, S5). 여기까지·아래 2–4는 **상태 불변**이다(실패하면 World·세션 그대로).
2. 다음 기록 P'과 다음 원형 A'을 만든다(더하기·빼기·undo마다 아래).
3. **행 모으기**(M2 — 저장 부품을 쓰지 않는 전용 훑기, UE `FArchiveReplaceObjectRef`처럼 옛 → 새 대응으로 참조를 바꾼다): 세션 본문 객체(`Actors()`와 그 Component)를 그래프 인코딩으로 훑으며(결과 byte는 버림) `FieldCodecHooks::AdmitExternalReference`가 주는 바깥 대상 가운데 인스턴스 handle 집합(`record->nodes`·`record->added`·addedRoots와 그 Component)에 든 것만 (referrer handle, 필드 경로 사본, weak 여부, 대상 주소 = 경로·NodeGuid)로 모은다. hook은 늘 `Null`을 돌려준다(훑기만). 다시 쓸 수 없는 자리 — `attachParent`(World 부착 구조), Map 키·값·Set 원소 단계 — 는 대상마다 Warning(`... is not relinked after the instance respawns`)을 남기고 모으지 않는다(저장도 거부하는 자리다). 본문 `SoftEntityId`는 Entity가 그대로라 모으지 않는다(아래 R4 예외).
4. 바꾸기 전 상태 S = (지금 Capture — fill 그대로, `record->archetype`)를 만든다(before가 있으면 사본을 준다).
5. 파괴: `record->actors`와 addedRoots를 `DestroyActor`(이미 파괴 대기면 건너뜀) → `Settle`. **여기부터 상태 불변이 아니다** — 실패해도 인스턴스·노드·addedRoots handle이 바뀐다. Settle이 실패하면 같은 열쇠가 남아 되돌릴 수 없다: Error 로그(`... instance {Instance} was lost while respawning`), 세션의 그 id를 무효로, current = 무효, 그 오류.
6. spawn(A', P'). 실패하면 S로 spawn(S.archetype, S.placement)해 되돌리고 원래 오류를 돌려준다(current = 되돌린 id). 되돌리기도 실패하면 5와 같은 "lost" 처리.
7. **행 다시 잇기 — 성공이든 되돌림이든 살아 있는 인스턴스에 한다**(M1): 행마다 대상 주소를 그 인스턴스에서 풀어(`FindPrefabNode`(경로, NodeGuid)) 강한 자리는 `PathWrite`(ObjectReference), weak는 `PathWrite`(WeakObjectReference)로 쓴다. 대상이 없으면(뺀 G 노드) null과 `PrefabReferenceToRemovedNode`(종류 `CrossReference`) 진단, 쓰기 실패는 Error 로그 뒤 `PrefabOverridePathInvalid` 진단으로 남기고 계속한다.
8. 세션: 그 id를 살아 있는 id로 바꾸고, 대응표에서 옛 handle(addedRoots와 그 Component)을 `Forget`한다(새 노드의 NodeGuid는 `record->added`가 들고 있다 — R4). current를 채운다.

**R4 — 세션이 더한 Actor의 Entity**: addedRoots는 다시 spawn 뒤 인스턴스 추가 노드라 Entity가 `Derive(I, NodeGuid)`가 된다. 그 Actor의 지금 Entity를 가리키던 `SoftEntityId`는 다시 spawn 전에도 저장이 거부하는 값이다(15.29.9 — "세션 새 추가 Actor의 지금 Entity"는 거부, `Derive(N, G)`는 저장). 다시 spawn은 값을 다시 쓰지 않고 그런 Actor마다 Warning(옛·새 Entity)을 남긴다 — 다시 쓰면 본문 밖(다른 중첩·Level) 값까지 찾아야 한다.

**더하기**(15.29.18 그대로 + S2): G == 세션 asset이면 `InvalidArgument`(순환). 그 밖 순환은 G의 머리 걷기(`CheckPrefabResolveChain`, 뿌리 = 세션 asset)로 미리 본다 — 저장까지 미루지 않는다. 겹침 검사에 기준 중첩 instanceGuid(경로 머리)도 넣는다(`AlreadyExists`). P' = S.placement + 끝에 NestedInstance, A' = 지금 재료 + 새 G 원형.

**빼기**(R1·R2·S1):

- G가 `LayeredNested()`에 없으면 `NotFound`. A' = 지금 재료에서 G를 뺀 것.
- 노드 대응: A' 노드 k마다 옛 원형 `FindNode(path_k, node_k)` — 재료가 같으므로 늘 있다. 없으면 계약 위반(Error 로그·`InvalidArgument`, 상태 불변 — 파괴 전이다).
- 수집: nodes = 대응한 handle, added = 옛 `added`에서 G 자리와 S1 추가 노드를 뺀 것, spawned = 남은 NestedInstance만 담은 최소 집합, removed = G 층 노드 handle + S1 추가 노드(와 그 아래), addedRoots·guids·명시 override = fill(명시 열쇠 `[G, …]`는 A'에 노드가 없어 묻지 않는다 — 표 정리는 호출자). 결과로 P'을 채운다(instanceGuid·prefab·baseRevision·transform은 항목 값). 수집 실패는 상태 불변이다.
- **S1**: G 층 노드를 부모 사슬에 둔 추가 노드(층 노드에 붙인 Object·Component, 그 아래 추가 노드)는 함께 빠지고 노드마다 `PrefabAddedNodeParentMissing`(종류 Added, node = 그 NodeGuid) 진단을 issues에 남긴다. addedRoots 가운데 G 층 노드에 부착·앵커한 세션 Actor도 같다(빠짐 + 진단 — 5에서 파괴된다).
- G 노드를 가리키던 `SoftEntityId`: 수집 값 그대로 남는다. variant는 6의 `clearUnmatchedEntities`가 비우고 진단한다(R5 — 다음 저장의 V에 매달린 `Derive(G, X)`가 없다). 중첩은 매달린 값(15.29.14 S1).

**undo**: before로 받은 S를 `RespawnPrefabEditInstance(S)`에 넘기면 바꾸기 전 원형·기록 그대로 돌아온다(빼기 undo는 G 층 값·삭제·본문 행까지). redo는 undo 전에 받은 before를 넘긴다.

**시험**(15.29.18 목록에 더함):

- `PrefabEditing_RespawnRestoresOnFailure`에 본문 강한 참조 — 되돌린 뒤에도 다시 이어짐(M1).
- `PrefabEditing_NestedRowsRelinked`에 다른 중첩을 가리키는 본문 참조·`attachParent`가 섞임 — 더하기·빼기 성공, 다른 중첩 참조 그대로, attachParent Warning(M2).
- `PrefabEditing_RemoveNestedKeepsMaterials`: 빼기 전에 남는 G2 prefab을 바꿔 저장해도 빼기 결과의 G2 층이 옛 재료 그대로(R1).
- `PrefabEditing_RemoveNestedObjectNode`: 기준 노드가 G 층의 Actor·Component가 아닌 객체 노드를 가리킬 때 빼기 성공·null·진단(R2).
- `PrefabEditing_RespawnWarnsSessionActorEntity`: 세션 추가 Actor를 가리키는 본문 `SoftEntityId`가 있으면 Warning(R4).
- `PrefabEditing_RemoveNestedFromVariantClears`: variant 빼기 뒤 저장한 V에 `Derive(G, X)` 값이 없음(R5).
- `PrefabEditing_RemoveNestedUndoRedo`: before로 undo → G 층 값·삭제·본문 행이 돌아옴, redo.
- `PrefabEditing_RemoveNestedDropsAttachedNodes`: G 층 노드에 붙인 추가 Component가 빠지고 `PrefabAddedNodeParentMissing` 진단(S1).
- `PrefabEditing_NestedEditRejects`에 기준 중첩 instanceGuid와 같은 G `AlreadyExists`, G == 세션 asset·G 사슬이 세션 asset을 품음 `InvalidArgument`.
- 5단계 Settle 실패(R6)는 결정적으로 만들 길이 없어(파괴 요청 뒤 Settle은 hook 밖에서 실패하지 않는다) 시험하지 않는다 — 처리 경로는 되돌리기 실패와 같은 함수다.

#### 15.29.21 PF6e3b 구현 기록(개정 43)

15.29.20절대로 구현했다. 헤더 `PrefabEditor/PrefabNestedEdit.h`, 본체 `PrefabNestedEdit.cpp`(로그 범주 `Prefab`). 명세와 달라진 점·정한 세부:

- **입력 `set`**: `PrefabInstanceEditInput`에 `EditorPackageSet* set`을 더했다 — 더하기의 순환 미리 보기(`CheckPrefabResolveChain`)가 G 사슬을 풀 공급이다. 다시 spawn·빼기는 쓰지 않는다.
- **S 잡기가 행 훑기보다 먼저**: 15.29.20 순서는 "행 모으기 → S 잡기"지만, 행 훑기 hook이 대상이 인스턴스 노드인지 판정할 때 S 잡기에서 만든 handle → 주소 번호 표를 쓰므로 S를 먼저 잡는다. 둘 다 파괴 전이라 상태 불변 범위는 같다.
- **행 훑기는 `writeNodeTable = true`**: 노드 표 없이 저장하면 본문 Actor와 그 선언 subobject가 함께 나올 때 `ClassifyDeclaredSubobjects`가 `InvalidArgument`를 낸다(subobject rider). 표는 버리는 결과라 비용만 든다. hook의 `Report`는 첫 진단을 기억해 훑기 실패 로그에 싣는다.
- **weak 행은 `PathRestoreWeakReference`**: 15.29.20의 `PathWrite`(WeakObjectReference) 대신 행 쓰기 공용 부품(PF6e2a, weak 자리)과 같은 길인 복원 쓰기(14.8절 PF5f1)를 쓴다 — ReadOnly 자리도 되살리고 setter·변경 통지를 타지 않는다. 강한 행은 `PathWrite`(ObjectReference).
- **오류 대응**: 편집 World·Editor 구성이 아니면 `Unsupported`. 더하기 — G가 이미 있음(NodeInfo·경로 머리·override 주소·기준 중첩 instanceGuid) `AlreadyExists`, G == 세션 asset·사슬 순환의 related == 세션 asset `InvalidArgument`(진단 `PrefabCycle`), 공급 실패는 그 오류, 원형 없음·다른 asset 원형 `InvalidArgument`, 상주 lease `Unsupported`. 빼기 — G가 층에 없으면 `NotFound`.
- **수집 `removed`**: 받은 handle을 수집기의 `excluded_`에 넣어 그 대상을 가리키는 값이 null과 `PrefabReferenceToRemovedNode`가 된다(15.29.20 R2 그대로).
- **세션 접근**: `PrefabEditSession`에 `friend struct PrefabNestedEditAccess`를 두어 id 바꾸기·`Forget`만 연다. `Nested()`·`Variant()` 주석에 "추가 중첩을 더하고 빼면 id가 바뀐다"를 적었다.
- **시험 장면 공유**: `PrefabLayeredOpenTests.cpp`의 장면 도우미를 `Tests/PrefabLayeredTestScene.h`(namespace `layered_test`, inline)로 옮겨 새 시험과 나눴다.

**시험**(`Tests/PrefabNestedEditTests.cpp`, 11개): `AddNestedToVariant`, `AddNestedKeepsEdits`(undo·redo), `RemoveNested`, `NestedRowsRelinked`, `NestedEditRejects`, `RespawnRestoresOnFailure`, `RemoveNestedKeepsMaterials`, `RespawnWarnsSessionActorEntity`, `RemoveNestedFromVariantClears`, `RemoveNestedUndoRedo`, `RemoveNestedDropsAttachedNodes`(모두 `PrefabEditing_` 접두). Prefab 283·World 383·Level 130 통과.

**넣지 않은 시험**:

- `PrefabEditing_RemoveNestedObjectNode`(R2): 시험 prefab에 Actor·Component가 아닌 객체 노드를 가진 층이 없다. 처리는 `removed` 일반 경로(handle + inner)라 `RemoveNested`의 null·진단 단언이 같은 길을 지난다.
- Tick·hook 안 호출의 `Busy`: 세션 공용 검사(`Prepare`)를 다른 편집 함수와 같이 쓴다.
- `AddNestedKeepsEdits`의 명시 override 유지: 값 override·삭제 유지만 단언한다 — 명시 표는 수집 fill이 옮기며 PF6d3 시험이 덮는다.

#### 15.29.22 PF6e3b 리뷰 반영(개정 44)

리뷰(필수 1·권장 4·사소 8)를 반영한다.

- **필수 M1 — 훑을 본문은 Level에서 모은다**: 15.29.20 3의 "세션 본문 객체(`Actors()`와 그 Component)"는 연 뒤 놓은 Actor를 빠뜨린다(`Actors()`는 열 때 고정 — PF3d 한계). 그 Actor가 인스턴스 노드를 가리키면 다시 spawn 뒤 죽은 handle이 조용히 남는다. 훑을 본문 = 그 인스턴스 Level의 Actor 가운데 파괴 대기가 아니고 추적 인스턴스 Actor(`PrefabWorld::InstanceOf`)도 이 인스턴스의 `capture.addedRoots`(함께 파괴된다)도 아닌 것과 그 Inner다. 다른 중첩에 붙인 세션 Actor도 들어간다(살아남으므로 다시 이어진다). 호출자 입력은 늘지 않는다.
- **권장 R1 — 진단은 끝에 한 번 붙인다**: 상태 불변 실패는 `issues`를 바꾸지 않는다. Capture·빼기 수집·spawn·되돌림 spawn 진단은 지역 배열에 모으고 끝에서 하나만 고른다 — 다음 원형 spawn 성공: (더하기 Capture 진단 | 빼기 수집·S1 진단 | 되돌리기는 없음) + 그 spawn 진단 + 다시 잇기 진단. 되돌림: Capture 진단 + 되돌림 spawn 진단 + 다시 잇기 진단(실패한 spawn 진단은 버린다). 잃음: 붙이지 않는다(오류와 Error 로그).
- **권장 R2 — 세션이 G 층 노드에 더한 객체도 진단한다**: G 층 노드 Inner 가운데 원형 노드도 `record.added`도 아니고 Outer가 G 층 원형 노드인 객체(뺀 하위 나무의 뿌리)마다 `PrefabAddedNodeParentMissing`(종류 Added, entry `PrefabOverrideBodyEntry`, node = 세션 NodeGuid)을 낸다.
- **권장 R3 — 되돌리기 state는 파괴 전에 검사한다**: `state.archetype`이 Editor 구성이 아니거나 `MatchPrefabLayeredNested(state.archetype->LayeredNested(), state.placement.overrides)`가 거짓이면 `InvalidArgument`(상태 불변).
- **권장 R4 — 인스턴스 객체지만 주소 번호가 없는 대상은 Warning**: 훑기에서 대상이 numbers 표에 없지만 Outer 사슬에 이 인스턴스의 Actor(`record.actors`·`capture.addedRoots`)가 있으면(수집이 뺀 저장 불가·Runtime 출처 객체) "다시 잇지 않음" Warning을 낸다.
- **사소**:
  - S1: Map·Set·Optional·InstancedStruct 단계 자리는 지금처럼 Warning(행 쓰기 공용 부품과 같은 범위 — 넓히기는 공용 부품과 함께).
  - S2: 다시 spawn이 내는 진단(다시 잇기·S1)의 entry는 `PrefabOverrideBodyEntry`, path는 `PrefabIssueNoPath`다 — 대상은 node. 헤더에 적는다.
  - S3: `record.added`와 `record.overrides.added` 길이가 다르면 계약 위반(Error 로그·`InvalidArgument`, 상태 불변).
  - S4: 파괴 오류 잃음 로그에 "인스턴스 Actor 일부가 남았을 수 있다"를 적는다.
  - S5: 더하기 순환 걷기의 뿌리는 G 하나라 중첩 세션의 실제 깊이(바깥 층 높이)를 세지 않는다 — 깊이 초과는 저장이 잡는다(한계).
  - S6: `PrefabInstanceEditState`가 쥔 원형(층 재료째)은 그 타입 lease를 undo 기록 수명만큼 쥔다 — 헤더 수명 주석.
  - S7: 수집 `removed`가 nodes·added·addedRoots와 겹치면 계약 위반(Error 로그·`InvalidArgument`).
  - S8: 명시 override 표의 `[G, …]` 열쇠 정리는 호출자 몫(헤더에 이미 적음).
- **시험**: `NestedEditRejects`에 issues 비어 있음·노드 handle 불변과 층 목록이 기록과 다른 state(층 원형 + 층 없는 before 기록) → 상태 불변 `InvalidArgument`, `NestedRowsRelinked`에 연 뒤 놓은 본문 Actor의 강한·weak 참조(weak가 살아 있는 대상으로 다시 이어짐), `RemoveNestedDropsAttachedNodes`에 세션이 G 층 노드에 새로 더한 Component 진단과 진단 entry·path 표지. Map·Set 자리 Warning 시험과 객체 노드 빼기 시험은 시험 prefab에 그런 자리·노드가 없어 두지 않는다(15.29.21절).
