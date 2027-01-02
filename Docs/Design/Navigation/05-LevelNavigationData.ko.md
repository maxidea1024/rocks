# 내비게이션 — 5. 레벨 navigation 데이터(NV5)

[목차](README.ko.md)

NV5는 편집기에서 지은 navmesh tile을 레벨 패키지에 저장한다. 게임 World는 레벨을 편입할 때 그 tile을 붙이고, 레벨을 뗄 때 함께 뗀다(ND3 — 쿠킹 데이터는 레벨 패키지에 둔다). 질의 결과에는 내려간 레벨의 tile에 막힌 경우를 "경로 없음"과 구분하는 표지도 둔다(EIP 19절 NeedsStreaming).

## 5.1 UE 동작

- **저장**
  - 편집기 빌드가 끝나면 `ARecastNavMesh::OnNavMeshGenerationFinished`가 chunk를 만든다(`NS/Private/NavMesh/RecastNavMesh.cpp:3170–3237`).
    - 영구 레벨이 아닌 레벨마다 그 레벨의 경계 volume에 걸친 tile을 모은다(`GetNavigableBoundsInLevel` → `GetNavMeshTilesIn`).
    - 모은 tile은 `URecastNavMeshDataChunk`에 복사해 `ULevel::NavDataChunks`에 둔다.
    - 걸친 tile이 없으면 남은 chunk를 지운다.
  - chunk는 이 함수에서만 다시 쓴다. 다시 짓지 않고 레벨을 저장하면 읽어 둔 chunk가 그대로 남는다.
  - 영구 레벨의 tile은 `ARecastNavMesh` Actor 직렬화가 담는다(`PImplRecastNavMesh.cpp:514–555`). streaming이면 영구 레벨 경계의 tile만 담는다.
- **판**
  - `NavMeshVersion`이 `NAVMESHVER_MIN_COMPATIBLE`보다 낮으면 데이터를 읽지 않고 다시 지으라는 Warning을 낸다(`RecastNavMesh.cpp:1330–1337`). 그 Actor는 지운다.
  - tile header의 판이 `DT_NAVMESH_VERSION`과 다르면 그 tile만 건너뛴다(`RecastNavMeshDataChunk.cpp:244`).
  - 5.8은 Static 게임 World에 저장된 navigation data가 없으면 Warning을 내고 한 번 다시 짓는다(`SpawnMissingNavigationData` — `NavigationSystem.cpp:4660–4680`, `RequiresInitialRebuild`).
- **붙이기·떼기**
  - 레벨이 World에 들어오면 `OnStreamingLevelAdded` → `AttachNavMeshDataChunk`를, 나가면 `OnStreamingLevelRemoved` → `DetachNavMeshDataChunk`를 부른다(`RecastNavMesh.cpp:3745–3800`).
  - 편집기 World도 붙인다. 편집기는 사본으로 붙인다(`bKeepCopyOfData = !IsGameWorld` — `RecastNavMeshDataChunk.cpp:203–213`).
  - 붙이기:
    - 같은 (x, y, layer)에 tile이 이미 있으면 지우고 새 tile로 바꾼다(`:249–257`).
    - tile 자리가 차면 Warning을 내고 그 tile을 건너뛴다(`:268–275`).
  - 떼기는 자기가 붙인 좌표의 tile을 지금 누가 가졌든 지운다. 그래서 겹친 두 레벨 가운데 하나만 떼어도 구멍이 난다.
- **실행 방식**
  - streaming은 `Dynamic`이 아니거나 World Partition일 때만 한다(`SupportsStreaming` — `RecastNavMesh.cpp:4385–4390`). 주석에 적힌 이유는 sub-level streaming이 navmesh를 다시 짓게 하기 때문이다.
  - `DynamicModifiersOnly`는 압축 tile cache layer도 함께 담는다(`CopyDataAndCacheData`). modifier가 바뀌면 그 layer로 tile을 다시 짓는다.
  - 저장된 데이터가 있으면 게임 World는 처음부터 다시 짓지 않는다(`bForceRebuildOnLoad`는 기본 거짓).
- **미상주 tile**: UE 질의는 붙지 않은 tile을 따로 알리지 않는다. 경로는 실패하거나 부분 경로로 끝난다.

## 5.2 결정

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ND14 | 저장 자리 | `LevelAsset`에 새 bulk 필드 `navigationData`를 둔다. 본문 graph 밖이다. 내용은 Navigation 형식 byte이고, LevelAssets는 해석하지 않는다. codec과 sidecar 배치는 본문 규칙(LevelPackage 2.6절 LP4e)을 따른다 | 본문 graph의 값 상한(64 MiB)과 Validate 비용에서 떨어진다. Rocks에는 영구 레벨 Actor가 없으므로 모든 레벨이 UE streaming 레벨의 chunk처럼 자기 tile을 담는다 |
| ND15 | 만드는 때 | 편집기 레벨 저장(`SaveLevel`·`SaveLevelCopy`)이 편집 World의 navigation system에서 그 레벨의 byte를 받는다.<br>이 편집 세션에서 navmesh를 짓지 않았으면 `ExportLevelData`는 `NotReady`를 돌려준다. 그러면 저장은 읽어 둔 `navigationData` byte를 그대로 옮긴다(Info).<br>편집기 빌드는 명시 호출이다(`NavigationWorldSubsystem::Rebuild` — Strata 메뉴는 ST 단계).<br>쿠킹은 byte를 옮기기만 하고 다시 짓지 않는다 | UE도 빌드가 끝났을 때만 chunk를 다시 쓴다. 다시 짓지 않고 저장해도 데이터가 남는다. 쿠커는 World 시스템(물리 형상·navigation)을 돌리지 않는다 |
| ND16 | 레벨의 tile | agent마다, 그 레벨이 소유한 `NavMeshBoundsVolume` 상자 각각의 빌드 tile 범위(`TilesOf` — 빌드와 같은 집합)에 드는 tile이다. 두 레벨 경계에 걸친 tile은 두 레벨이 다 담는다. 경계 volume이 없는 레벨은 빈 데이터다 | UE와 같다. 넓힌 거르기 상자로 고르면 이웃 tile이 더 들어가므로 쓰지 않는다 |
| ND17 | 맞음 판정 | agent마다 **빌드 지문**을 담는다. 지문은 BLAKE3이고 agent 설정, 생성 설정, area 표 이름 순서, tile 빌드 판 상수를 묶는다.<br>붙일 때 지금 설정의 지문과 다르면 그 agent 데이터를 Warning과 함께 버린다. area 번호 대조(4.8절)도 지문이 맡는다 | UE는 chunk에 설정 대조가 없다(차이 29). 다른 설정으로 지은 tile을 조용히 쓰지 않는다 |
| ND18 | 원점 | 데이터는 그것을 만든 navmesh의 원점을 담는다. 붙이는 navmesh의 원점과 다르면 tile을 옮긴다(재배치 — 5.5절). 원점 차이는 X·Y가 tile 폭의 정수배, Z가 cell 높이의 정수배다(원점 규칙 — 1.3절).<br>navmesh 원점은 처음 붙인 데이터(또는 형상 빌드)가 정한다. 옮긴 범위가 원점에서 2²² cm를 넘는 레벨 데이터는 버린다(Warning). 큰 streaming World는 CR22 World Partition의 몫이다 | 레벨마다 다른 편집 World에서 저장하므로 원점이 다를 수 있다. 원점을 고정점으로 바꾸면 ND2의 정밀도 범위를 잃는다 |
| ND19 | 실행 방식 | 레벨 데이터는 Game·Tryout World가 `Static`(NV5a)·`DynamicModifiersOnly`(NV5d)일 때 붙인다.<br>`Dynamic`, 활성 tile 모드, Editor World는 붙이지 않는다(Debug 로그) | UE `SupportsStreaming`과 같다. Editor는 차이 30이다(Rocks 편집 World는 Dynamic이라, 붙인 tile과 편집 형상을 맞추는 일은 Strata 빌드 몫이다). ModifiersOnly는 tile을 다시 지을 형상이 필요하다. UE는 tile cache layer를 담지만 Rocks ND6에는 layer가 없다 |
| ND20 | 시작 빌드 | `Static` Game·Tryout World의 첫 빌드 규칙:<br>- 레벨 데이터가 하나라도 붙어 있으면 형상 전체 빌드를 하지 않는다. navmesh는 붙은 tile이다.<br>- 붙은 데이터가 없으면 형상으로 짓는다. 이때 패키지 레벨(`GetLevelAsset`이 비지 않음)이 편입되어 있으면 Warning을 낸다(UE `SpawnMissingNavigationData`). 저장 레벨이 없는 World(코드로 만든 장면·시험)는 Warning 없이 짓는다.<br>- 데이터가 붙은 뒤 편입한 레벨, 또는 첫 빌드(형상이든 데이터든) 뒤 편입한 패키지 레벨이 데이터가 없거나 데이터가 모두 버려졌으면 레벨마다 Warning을 한 번 낸다("level … has no usable navigation data; its area has no navmesh"). 그 영역은 구멍이다(Static은 다시 짓지 않는다). 첫 빌드 전에 편입한 레벨은 기억했다가 데이터가 먼저 붙으면 그때 알리고, 형상 빌드면 잊는다(형상 빌드가 그 레벨을 덮는다).<br>- 경계 volume이 없는 레벨의 데이터는 agent마다 상자 0이다(걷는 영역 없음 표지). 붙일 것이 없고 데이터 모드에도 들지 않으며 Warning도 없다.<br>- 첫 빌드 뒤 도착한 데이터(BeginPlay 뒤 비동기 로드)는 형상 tile 위에 쌓인다(ND21) | UE 게임도 저장 tile을 쓰고 다시 짓지 않는다. 저장 레벨이 없는 World의 빌드는 Rocks가 지금 하는 일이다. 일부 레벨만 데이터가 없을 때 다시 짓지 않는 것은 UE와 같고(UE는 데이터 Actor 단위로 판정한다), 조용하지 않게 알린다 |
| ND21 | 겹친 tile | 같은 (agent, x, y, layer)는 나중에 붙인 레벨의 tile로 바꾼다(UE). 앞 tile은 지우지 않고 쌓아 둔다. 맨 아래 항목은 형상 빌드 tile일 수 있다. 나중 레벨을 떼면 아래에 남은 tile을 되돌린다 | UE는 겹친 레벨 하나를 떼면 구멍이 난다(차이 25) |
| ND22 | 미상주 tile | agent마다 다음 좌표를 기억한다: 이 World에서 레벨 데이터로 붙었다가, 그 레벨과 함께 떨어지고, 다른 tile로 채워지지 않은 좌표. 질의가 그 좌표에 막히면 결과 표지 `needsStreaming`이다(5.7절).<br>한 번도 붙지 않은 레벨의 tile은 알 수 없다. World 단위 tile 목록은 CR22 World Partition의 몫이다 | 알 수 있는 것만 구분한다. 경계 volume 가장자리 tile의 열린 변은 미상주가 아니다 |
| ND23 | 실패한 빌드의 대기(L3) | 활성 모드가 아닐 때 전체 빌드가 실패해 이전 navmesh를 둔 agent는, 그 navmesh 경계의 tile을 모두 대기에 다시 넣는다. 활성 모드의 다시 넣기를 넓힌 것이다(`RequeueKeptTiles`). 빌드가 비운 대기와 dirty 영역을 지금 형상으로 담는다.<br>dirty 영역(agent 공통)을 다시 넣지 않으므로 성공한 agent는 다시 짓지 않는다 | 실패한 뒤 이전 navmesh가 옛 tile을 조용히 계속 쓰지 않게 한다(4.10절 L3 — NV5 전에 정함) |

## 5.3 데이터 형식 `NavLevelData`

byte는 little endian이다. 쓰고 여는 함수는 Navigation 공개 헤더 `Navigation/NavLevelData.h`에 두고, 형식 세부는 비공개로 둔다.

| 칸 | 형식 | 내용 |
|---|---|---|
| magic | 4 byte | `RNLD` |
| formatVersion | uint32 | `NavLevelDataVersion`(3). 판 2도 표면 없는 데이터로 읽고(14.4절), 그 밖은 `Unsupported`다. 판 3이 더한 표면 칸은 14.4절이다. 판 2가 더한 `kind`·`streamed` 칸은 8.3절이다 |
| detourVersion | uint32 | `DT_NAVMESH_VERSION`. 다르면 `Unsupported` |
| layoutKey | uint32 | Detour 배치 표지. `sizeof(dtPolyRef)`, `DT_VERTS_PER_POLYGON`, `DT_POLY_BITS`, `sizeof`(`dtMeshHeader`·`dtPoly`·`dtLink`·`dtPolyDetail`·`dtBVNode`·`dtOffMeshConnection`)를 FNV 같은 결정적 섞기로 묶은 값이다. 다르면 `Unsupported` |
| agentCount | uint32 | ≤ `NavMaxSupportedAgents`(32) |
| agent마다 | | 아래 칸 |
| — name | uint32 길이 + UTF-8 | agent 이름(`NavAgentConfig::name` — 빈 이름은 기본 agent) |
| — fingerprint | 32 byte | 빌드 지문(ND17) |
| — origin | double × 3 | 데이터를 만든 navmesh의 원점(cm, World 축) |
| — tileWidth | float | tile 폭(cm). 지문이 같으면 같으므로 손상 검사에 쓴다 |
| — minHeight·maxHeight | float × 2 | 만든 navmesh 빌드 계획의 높이 범위(원점 기준). 데이터만 있는 navmesh의 계획과 NV5d 다시 짓기가 쓴다 |
| — boxCount | uint32 | ≤ `NavMaxLevelBoxes`(65536). 같은 상자는 쓰기가 하나로 줄인다 |
| — box마다 | double × 6 | 그 레벨 경계 volume의 상자(min·max, World cm). tile 고르기(ND16)와 데이터만 있는 navmesh의 경계가 쓴다 |
| — tileCount | uint32 | ≤ `NavMaxTiles` |
| — tile마다 | | x·y·layer(int32 × 3), byteCount(uint32 ≤ `NavMaxTileBytes`), Detour tile 데이터. link 영역과 `firstLink`는 0으로 둔다(`AppendTileBytes`와 같은 정규형) |

- **정렬**: agent는 설정 순서, box는 (min, max) 사전순, tile은 (y, x, layer) 순서다. 같은 navmesh·같은 레벨이면 scheduler 유무와 상관없이 같은 byte다(결정적).
- **읽기 검사**: 크기 계산은 모두 uint64로 한다. 다음 가운데 하나라도 틀리면 `CorruptData`다. Detour `addTile`에 넘기기 전에 모두 본다. upstream `addTile`은 magic·판·자리 중복만 보고, 질의는 내부 색인을 검사 없이 따라가기 때문이다.
  - 형식 전체:
    - 길이 넘침과 남는 byte.
    - 정렬 어긋남, 같은 좌표·같은 상자·같은 agent 이름이 둘.
    - 비유한 double·float, 양수가 아닌 tile 폭, min > max인 상자.
  - tile header:
    - magic·판이 맞는지, x·y·layer가 칸의 값과 같은지.
    - count 칸이 모두 0 이상인지.
    - `polyCount`·`maxLinkCount`가 1 이상인지(`addTile`은 `links[maxLinkCount − 1]`에 쓴다 — upstream `dtCreateNavMeshData`는 빈 tile을 만들지 않는다), `polyCount ≤ 2^DT_POLY_BITS`인지.
    - off-mesh 연결 칸은 6.3.1절(NV6 개정 — 0이 아니어도 되고, 내보내기는 off-mesh 정점을 연결 끝점으로 되돌린다).
    - header로 다시 계산한 data 크기가 byteCount와 같은지.
    - bmin·bmax가 유한하고 bmin ≤ bmax인지. `bvQuantFactor`가 유한한 양수이고 축마다 (bmax − bmin) × `bvQuantFactor` ≤ 65534인지(질의가 상한 쪽을 qfac × 범위 + 1로 unsigned short에 바꾼다).
    - `offMeshBase == polyCount`, `detailMeshCount == offMeshBase`인지.
    - `bvNodeCount`가 0이거나 `offMeshBase × 2` 이하인지.
  - 다각형:
    - 종류가 지면이고 `vertCount`가 3–`DT_VERTS_PER_POLYGON`인지.
    - 정점 색인이 < `vertCount`(header)인지, 이웃한 두 정점이 같지 않은지(퇴화 변은 바깥 변 portal 계산이 0으로 나눈다).
    - `neis` 값이 다음 셋 가운데 하나인지:
      - 0
      - 내부 이웃이면 1–`offMeshBase`(지면 다각형)
      - `DT_EXT_LINK`면 방향 0–7 또는 `0xff`
  - 정점: 정점·detail 정점 float가 유한한지.
  - detail:
    - `vertBase + vertCount ≤ detailVertCount`, `triBase + triCount ≤ detailTriCount`인지.
    - 삼각형 색인이 (poly vertCount + detail vertCount) 미만인지.
  - BV 노드:
    - leaf의 poly 색인이 < `offMeshBase`인지.
    - escape 색인(음수 i)이 노드 끝을 넘지 않는지.
  - agent: tileCount ≤ `NavMaxTiles`.
- **상한**: 한 레벨의 데이터는 `NavMaxLevelDataBytes`(1 GiB — `MaxLevelBodyBytes`와 같은 값) 안이어야 한다. 넘으면 쓰기는 `CapacityExceeded`, 읽기는 `CorruptData`다.

공개 함수(Navigation — 5.11절 NV5a1):

```cpp
// navmesh에서 boxes(레벨 경계 volume 상자)의 빌드 tile 범위에 드는 tile을 agent 하나의 항목으로 더한다.
Result<void> NavLevelDataWriter::AddAgent(const NavMesh& navMesh, StringView agentName,
                                          Span<const Box<double>> boxes, NamePool* names) noexcept;
Result<Array<uint8>> NavLevelDataWriter::Finish() noexcept;
// byte를 검사하고 agent별 보기로 연다(복사하지 않는다 — byte가 살아 있는 동안만 쓴다).
static Result<NavLevelData> NavLevelData::Open(Span<const uint8> bytes) noexcept;
// 빌드 지문(ND17 — names 필수).
Result<ContentHash> NavBuildFingerprint(const NavAgentSettings&, const NavMeshGenerationSettings&,
                                        const NavAreaTable&, NamePool* names) noexcept;
```

## 5.4 World 접점

World는 형식을 모르고 byte만 넘긴다.

- `LevelAdoptOptions::navigationData`(`LevelNavigationData` — 비면 데이터 없음). 레벨 로더가 채운다. byte를 스스로 쥐거나 Level의 `keepAlive`가 쥔 byte를 가리킨다. 받는 쪽은 `OnLevelAdopting`에서 옮겨 가질 수 있고, 옮긴 값은 Level이 World에서 내려갈 때까지 유효하다(8.6.1절).
- `NavigationSystem`에 가상 함수를 더한다. 기본 구현은 아무것도 하지 않는다.
  - `OnLevelAdopting(ObjectHandle level, LevelNavigationData& data)`
    - `World::AdoptLevel`이 `RecordActorBatch`에 성공한 직후, `FinishActorBatch` 앞에서 부른다. 이 뒤에는 편입이 되돌려지지 않는다(`WorldLevelAdoption.cpp:117–122`).
    - data가 비어도 부른다(ND20 Warning 판정에 쓴다).
    - 붙인 tile은 사본이다. `Whole`과 `Main`은 이 호출 안에서 다 붙이므로 byte를 갖지 않고, `Cell`은 옮겨 가져 다 붙을 때까지 쥔다(8.6.1절). 붙이지 못하면(OutOfMemory 포함) 그 레벨은 Warning을 남기고 데이터 없이 간다(다시 시도하지 않는다).
  - `OnLevelRemoving(ObjectHandle level)`
    - `DestroyLevel`의 첫 요청에서 Actor 파괴를 큐에 넣기 전에 한 번 부른다. 이미 `pendingDestroy`면 부르지 않는다.
    - 우회 파괴 복구(`WorldGarbageCollection.cpp:189`)도 이 경로로 오므로 GC 단계 안에서 불릴 수 있다. 받는 쪽은 World를 바꾸지 않는다(navmesh만 고친다).
    - World 종료 때는 subsystem Deinitialize가 먼저 오므로 불리지 않는다. subsystem이 Deinitialize에서 쌓기와 미상주 집합을 비운다.
  - `Result<uint32> ExportLevelData(ObjectHandle level, Array<uint8>& out)`
    - 편집기 저장이 부른다. 성공 값은 그 레벨 tile 가운데 대기 중이거나 짓는 중인 좌표 수다(저장 쪽이 저장·사본 저장에 따라 Warning·Info를 낸다).
    - 그 레벨에 경계 volume이 없으면 agent마다 상자 0인 데이터를 쓴다(걷는 영역 없음 표지 — 붙이기가 Warning 없이 건너뛴다). 빈 byte는 "저장한 데이터 없음"이라 구별한다.
    - `NotReady`면 이 세션에서 짓지 않은 것이다(ND15). 기본 구현은 `Unsupported`다.
- 등록 통지 억제(데이터가 덮은 tile을 dirty로 쌓지 않는 일)는 NV5d에서 한다(5.5절 DynamicModifiersOnly — 편입 창 레벨 집합, 해제는 억제하지 않는다). Static에는 색인이 없다. 판정은 시간 구간이 아니라 소속(편입 창 레벨 집합)으로 한다. 편입 프레임의 Registered·DataChanged·Moved가 대상이고, Unregistered와 그 뒤 실행 중 바뀜은 억제하지 않는다(개정 47).

## 5.5 subsystem 동작(NV5a)

- **옮긴 레벨**(Prefab 16.42.2절 T6, 개정 94): `World::GetLevelTransform(level)`이 identity가 아니고 데이터가 비어 있지 않으면 tile을 붙이지 않는다. Warning 한 줄("Level {Level} was adopted with a level transform; its saved navigation tiles are in the level's own coordinates and were not attached; generate navigation at runtime for moved levels")을 낸 뒤 쓸 데이터가 없는 레벨(ND20)로 다룬다. **UE와 다르다**(UE는 그대로 붙여 원래 자리에 길이 생긴다). 저장 tile은 축 정렬 격자라 임의 회전으로 옮길 수 없다. 런타임 생성(NV8)이 생기면 그쪽이 옮긴 레벨을 다시 만든다.
- **붙이기**(`OnLevelAdopting`, ND19 조건일 때):
  1. byte를 열고 agent마다 이름으로 설정 agent를 찾는다. 없으면 Warning을 내고 건너뛴다.
  2. 지문이 다르면 Warning("…was built with different navigation settings; rebuild the level's navigation data")을 내고 건너뛴다.
  3. navmesh가 없으면 데이터만 있는 navmesh를 만든다.
     - 원점은 데이터의 원점이다.
     - 계획은 데이터의 높이 범위와 tile 폭을 쓰고, 거르기 상자는 데이터 상자에서 빌드와 같은 식으로 얻는다.
     - 경계는 데이터 상자다.
     - 빌드 번호는 새로 준다. tile 자리는 붙일 tile 수 × `NavTilePoolHeadroom`이다.
  4. 이후 붙이는 데이터마다 경계에 그 상자를 더하고 높이 범위를 넓힌다(재배치한 값).
- **재배치**(데이터 원점 od ≠ navmesh 원점 on): Recast 축은 (−X, Z, −Y)다(`NavCoordinates.h`).
  - 옮기는 양은 다음과 같다.
    - Recast 이동량: d = (on.x − od.x, od.z − on.z, on.y − od.y)
    - tile 좌표 이동량: Δtx = (on.x − od.x) / w, Δty = (on.y − od.y) / w. 정수여야 한다.
  - 옮기는 것: header x·y, header bmin·bmax, 정점, detail 정점, off-mesh 끝점.
  - 옮기지 않는 것: BV tree. header bmin 기준의 정수 voxel 좌표다.
  - X·Y 차이가 tile 폭의 정수배가 아니거나 Z 차이가 cell 높이의 정수배가 아니면, 그리고 옮긴 범위가 2²² cm를 넘으면(ND18) 그 agent 데이터를 Warning과 함께 버린다.
  - float 덧셈의 반올림 때문에 그 원점에서 지은 tile과 byte가 같지는 않다. Detour 이음 허용치(0.01 — `DetourNavMesh.cpp:332`) 안이라 연결은 된다.
- **기록**:
  - 레벨마다 붙인 (agent, x, y, layer) 목록을 둔다.
  - 좌표마다 쌓기를 둔다. 맨 위가 navmesh에 있는 tile이고, 아래 항목은 떼어 둔 tile byte와 그 주인(레벨 또는 형상 빌드)이다.
  - 자리 상한을 넘어 버린 tile은 기록하지 않는다(떼기가 남의 tile을 지우지 않게).
- **자리 키우기**:
  - 자리가 모자라면 자리 배열을 두 배로 새로 잡는다(8.6.2절). tile은 옮기지 않는다. 실패하면 지금 navmesh 그대로다(원자적).
  - 원점·계획·경계·빌드 번호와 poly ref가 그대로다. 짓는 중 job의 결과도 그대로 쓴다.
  - navmesh 판은 올린다.
  - 상한 `NavMaxTiles`를 넘으면 Warning을 내고 남은 tile을 버린다.
  - UE는 키우지 않고 건너뛴다(차이 31).
- **떼기**(`OnLevelRemoving`):
  - 그 레벨이 맨 위인 좌표는 tile을 지운다. 아래 항목이 있으면 그 tile을 다시 붙인다.
  - 아래 항목은 얹을 때 비어 있었어도(modifier가 통째로 비운 좌표) 쌓기에 남는다. 떼면 빈 좌표로 되돌리고, `DynamicModifiersOnly`는 지금 modifier로 다시 짓는다(NV14-0).
  - 맨 위가 아니면 쌓기에서만 뺀다. 가운데 항목도 같다.
  - 남은 tile이 없는 좌표는 미상주 집합(ND22)에 넣는다. 붙이면 미상주 집합에서 뺀다.
  - 레벨이 남긴 상자는 경계에서 뺀다.
- **DynamicModifiersOnly(NV5d)**:
  - 붙이는 World: Static과 같은 Game·Tryout World다. 활성 tile 모드(invoker)는 붙이지 않는다(Debug — ND19). NV5a의 "아직 쓰지 않음" Warning은 없앤다.
  - 시작(ND20): 데이터가 붙어 있으면 형상으로 짓지 않는다. 대신 색인을 형상 없이 채운다(`FillModifierIndex`): 등록된 navigation 요소마다 종류를 나눠 표지를 맞추고, 형상이 아닌 종류(장애물·modifier·경계)만 `CollectElement`로 색인에 넣는다. 고정 색인은 켜지만 비어 있고 "형상 미고정"이다. 미고정 동안 형상 등록·값 바뀜은 Info를 내지 않는다(아직 고정하지 않았다).
  - 형상 고정 시점(차이 26): 데이터 모드에서 tile을 처음 다시 지을 때다. 그 Tick의 짓기(동기·job) 앞에서 World 형상을 한 번 모아 고정 색인·범위·형상을 채운다(`FreezeWorldGeometry` — 전체 빌드의 고정 수집과 같고 짓지 않는다). 실패(OutOfMemory)는 Warning 뒤 그 Tick 짓기를 미루고 다음 Tick에 다시 한다. 데이터가 없어 형상으로 지은 World는 빌드가 이미 고정했다.
  - 고정 형상의 레벨 소속: 고정한 요소마다 소유 Actor의 레벨을 기록한다(레벨 → 요소 목록). `OnLevelRemoving`은 그 레벨 요소를 고정 색인·범위에서 바로 뺀다(Unregistered를 기다리지 않는다 — 배치 펼침·우회 파괴 복구도 같다). 삼각형은 남으므로 버린 index 수가 살아 있는 index 수보다 많아지면 살아 있는 범위의 삼각형만 `AddTriangle`로 새 고정 형상에 다시 넣는다(꼭짓점도 줄어든다).
  - 편입 창(통지 소속 판정): `OnLevelAdopting`이 받은 레벨(데이터 유무와 무관)을 "편입 중 레벨" 집합에 넣고, 새 World 접점 `NavigationSystem::OnLevelAdopted(level)`에서 뺀다(개정 48 — 레벨 로더 `LevelAdopt`가 배치 펼침·참조 복원 뒤, 다음 Tick의 Actor BeginPlay 전에 부른다). `World::AdoptLevel`을 직접 쓰고 부르지 않으면 다음 Tick 처음에 비운다(대체). 그래서 BeginPlay·게임 갱신의 바뀜은 창 밖이다. 편입 안 OnAwake·OnEnable hook이 바꾼 값은 창 안이다(저장 때 담은 것으로 본다 — 차이로 기록). World `HookScope`는 Tick 전체와 컴포넌트 등록도 감싸므로 hook 안 여부로는 가르지 않는다. Actor 등록은 `AdoptLevel` 안(`FinishActorBatch`)에서, 배치 펼침(`SpawnLevelPlacements` — `spawnedActors`)은 그 직후 같은 프레임에 끝나므로 창이 둘 다 덮는다. 통지 때 컴포넌트 소유 Actor의 레벨(`GetActorLevel`)이 집합에 있으면 편입 통지다.
    - 편입 통지는 Registered·DataChanged·Moved다(편입 프레임의 배치 설정 포함 — 개정 47). ModifiersOnly는 형상 이동을 알리지 않으므로(따라가지 않는 종류) 형상은 등록·값 바뀜 때 값으로 고정된다. 로드한 레벨 Actor는 값을 담은 채 등록된다.
    - 고정 뒤 편입 통지의 형상은 그 레벨에 데이터가 붙었을 때만(개정 48 — 데이터 없는 레벨 형상은 어느 tile에도 없으므로 더하면 다시 지은 tile에만 띄엄띄엄 나타난다) 고정 형상 끝에 그 요소 삼각형을 더하고 범위·고정 색인·레벨 소속을 둔다(실패는 Warning — 그 요소 형상 없이 다시 짓는다). 이미 고정한 요소면 옛 범위를 버린 index로 돌리고 다시 더한다. 그 밖의 형상 바뀜은 지금처럼 버린다(처음 한 번 Info).
    - 편입 통지의 dirty 영역은 그 레벨이 쌓기 맨 위인 좌표(방금 그 레벨 데이터로 붙인 tile — 저장 때 modifier를 담았다)를 빼고 쌓는다. 다른 레벨·base 좌표에 닿은 부분은 쌓는다.
    - Unregistered는 억제하지 않는다. 뗀 좌표는 아래 "살아 있는 좌표"가 거르고, 남는 tile은 다시 지어 그 modifier를 뺀다.
    - 편입 창 밖의 실행 중 생성·파괴·이동·값 바뀜은 지금처럼 쌓는다.
  - 경계 volume: ModifiersOnly는 경계 바뀜을 받지 않는다(4.10절 — 데이터 모드도 같다). 개정 46의 데이터 모드 Info는 닿지 않는 갈래라 뺐다(개정 47).
  - 살아 있는 좌표: 데이터 모드(그 agent에 처음 붙인 뒤)에서는 쌓기에 있거나 navmesh 경계(base와 붙은 레벨 상자의 합) 안의 좌표만 다시 짓는다(개정 48 — 저장 때 빈 tile이라 쌓기에 없는 레벨 경계 좌표도 다시 짓는다). 대기 좌표가 살아 있지 않으면(떼어 경계 밖) 짓지 않고 뺀다. 다시 지어 tile이 생긴 좌표는 미상주 집합에서 뺀다. 이렇게 생긴 tile은 쌓기 밖이므로, 레벨을 떼면 그 레벨 상자 안에서 쌓기에도 줄어든 경계에도 없는 좌표의 tile을 지우고 미상주로 둔다(개정 49 — 유령 tile 방지).
  - 데이터 없는 레벨 형상: 첫 고정 때 로드돼 있으면 들어가고(영구 레벨처럼 저장 때 함께 있던 형상을 빼지 않는다), 고정 뒤 편입하면 더하지 않는다(개정 49 — 순서에 따른 차이로 기록).
  - 공개 `Rebuild()`는 레벨 데이터가 붙어 있을 때만 거부한다. 데이터 World에서 모든 레벨을 뗀 뒤 부르면 형상 전체 빌드로 바뀐다(의도 — 명시 호출).
  - 자리 상한(`NavMaxTiles`)을 넘는 새 좌표는 그 묶음의 새 좌표를 모두 버린다(상한까지 일부 넣기는 하지 않는다 — 상한은 비정상 규모다).
  - 붙이기 세대: agent마다 붙이기·떼기 때 올리는 수를 둔다. job은 낼 때 그 수를 담고, 거둘 때 다르면 결과를 버리고 좌표가 살아 있으면 다시 대기에 넣는다(낸 뒤 붙은 데이터 tile을 옛 형상 결과로 덮지 않게, 뗀 좌표에 commit하지 않게). agent 단위라 무관한 좌표 job도 다시 짓는다(드문 일 — 좁히기는 측정 뒤).
  - 떼기로 아래 항목을 되돌린 좌표는 대기에 넣는다(저장 당시 tile이라 그 뒤 modifier 바뀜이 없다 — 고정 형상과 지금 modifier로 다시 짓는다).
  - tile commit 자리: 데이터 모드에서는 commit 전에 새 좌표(지금 tile이 없고 다각형이 있음) 수로 자리를 보고 모자라면 키운다(5.5절과 같은 두 배, 상한 `NavMaxTiles`). 상한이면 새 좌표 tile만 Warning과 함께 버리고 나머지는 commit한다(전체 다시 짓기 요청을 하지 않는다 — 같은 원인으로 되풀이하지 않게).
  - 전체 다시 짓기 요청(할당 실패·색인 어긋남): 데이터 모드 agent가 있으면(개정 48 — 레벨을 모두 내려도 데이터 모드는 이어진다) `Rebuild`(거부) 대신 `FillModifierIndex`로 색인을 다시 채운 뒤 모든 navmesh의 경계 좌표를 대기에 다시 넣는다(살아 있지 않은 좌표는 짓기 때 빠진다). 실패하면 요청을 남겨 다음 Tick에 다시 하고 Warning은 이어진 실패 동안 한 번이다(형상 빌드 재시도와 같다).
  - 고정 형상 compaction은 레벨 떼기와 요소 다시 고정 뒤에 본다(버린 index > 쓰는 index).
  - 고정 시점이 첫 modifier 바뀜이므로 그 전 실행 중 생성된 형상은 고정에 들어가고 그 뒤 것은 빠진다(차이 26 범위).
  - `CollectPendingTile`은 따라가는 색인과 고정 색인 handle을 늘 handle 순으로 정렬해 합친다(같은 tile 입력 순서가 짓는 때와 무관하다).
  - 시험(`NavLevelAttachTests.cpp`): ModifiersOnly 데이터 붙이기(시작 빌드 없음·byte 같음), 고정 전에는 형상 수집 없음(고정 수 0), modifier 이동으로 데이터 tile 다시 짓기(경로가 막힘·형상 고정 한 번), 편입 통지 억제(데이터 레벨 modifier 편입 직후 대기 0, 그 modifier가 다른 레벨 tile에 닿으면 그 좌표만 대기), 실행 중 생성 modifier는 다시 짓기, 실행 중 파괴한 배치 modifier는 다시 짓기, 고정 뒤 편입 레벨 형상 더하기(그 레벨 tile을 다시 지어도 바닥이 남음), 레벨 떼기 뒤 고정 형상에서 빠짐·그 좌표 대기 없음·미상주 유지, 같은 레벨 내리고 올리기 반복에서 고정 형상 크기 일정(compaction), 되돌린 좌표 다시 짓기, job 세대(gate hook으로 짓는 중 떼기 — 옛 결과를 버리고 미상주 좌표에 commit하지 않음), 전체 다시 짓기 요청이 색인 다시 채우기·좌표 다시 넣기로 바뀜.
- **시작 빌드**(ND20): 첫 빌드 때 붙은 데이터가 있으면 형상 빌드 없이 `built_`가 된다. 형상으로 지은 뒤에 붙는 데이터는 같은 좌표를 바꾼다. 원래 tile은 쌓기 맨 아래의 "형상" 항목이 된다.
- **데이터가 붙은 뒤의 `Rebuild()`**: 레벨 데이터가 하나라도 붙어 있으면 `Rebuild()`는 Warning을 내고 `Unsupported`를 돌려준다. Static 실행 World에서 전체 빌드를 다시 하면 붙은 tile과 쌓기가 어긋나기 때문이다. 다시 짓고 싶으면 레벨을 다시 편입한다.
- **질의 판**: 붙이기·떼기는 navmesh 판(`version`)을 올린다. 경로 무효화 통지는 NV6에서 한다.
- **비용·메모리**:
  - 붙이기는 Game 스레드에서 tile byte 복사·검사·`addTile`을 한다. 그동안 메모리는 잠시 byte 두 벌이다.
  - 쌓기 아래 항목의 byte 사본은 겹친 영역만큼 메모리를 더 쓴다.
  - NV5a에서 1만 tile로 재어 기록한다. 크면 검사를 로더 worker 단계로 옮긴다.

## 5.6 저장·쿠킹·로드(NV5b)

- `LevelAsset`에 새 필드를 둔다: `navigationData`(`BulkDataRef`), `navigationCodec`(`WorldBodyCodec`), `navigationRawBytes`(`uint64`). 새 필드마다 `ids add --field`를 한다.
- **편집기 저장**:
  - `SaveLevel`·`SaveLevelCopy`가 `ExportLevelData`를 부른다.
    - `NotReady`(이 세션에서 짓지 않음)·`Unsupported`·navigation system 없음이면 필드를 그대로 둔다. 패키지 저장이 그 bulk를 옛 파일에서 옮긴다(Info — 읽지 않는다).
    - 그 밖의 오류(OutOfMemory 등)도 필드를 그대로 두고 Warning을 낸다. 내비게이션 때문에 레벨 저장을 막지 않는다.
    - 성공하면 그 레벨 tile을 새 bulk로 둔다(경계 없는 레벨도 영역 없음 표지 byte를 둔다).
    - 내보내는 tile은 그 레벨의 `Level::actors`에 있는 경계 volume 상자(`CollectLevelNavBounds`)의 빌드 tile이다. agent 이름 글자는 설정 문맥 이름 pool, 지문은 World registry 이름 pool로 읽는다(붙이기와 같다).
  - 그 레벨 tile 가운데 대기 중이거나 짓는 중인 좌표가 있으면 Warning("navigation data of level … is saved with {Count} tiles still pending")을 내고 지금 tile을 저장한다. 자동 저장 사본(`SaveLevelCopy`)이면 Info다.
  - 패키지 안 bulk(Zstd)로 저장한다.
- **쿠킹**:
  - byte를 그대로 옮긴다. 배치와 codec은 본문 규칙을 따른다(sidecar면 Zstd frame과 `navigationRawBytes`).
  - 지금 프로젝트 설정과 지문이 달라 출시본에서 버려질 데이터는 쿠킹 Warning으로 알린다. 그래서 LevelAssetsEditor가 Navigation에 의존한다(Developer → Runtime).
- **로드**:
  - `LevelLoader`가 본문과 함께 `navigationData`를 읽어 `LevelAdoptOptions::navigationData`로 넘긴다. 읽기는 sidecar 비동기 읽기이고, 푸는 함수는 `DecodeWorldBodyBytes`와 같은 것이다.
  - 손상되었으면 navigation 데이터만 버리고(Warning) 레벨 편입은 계속한다. navmesh가 없다고 레벨 자체를 막지 않는다.
- 레벨을 `UnloadLevel`·`DestroyLevel`로 내리면 World가 `OnLevelRemoving`을 부른다(5.4절).
- 단계: NV5b1은 필드·저장(내보내기·옮기기·사본 저장)·쿠킹 옮기기·로더다(로더 시험이 쿠킹한 레벨을 쓰므로 쿠킹 옮기기를 함께 한다). NV5b2는 쿠킹 지문 Warning과 `NavigationSettings` 모듈 등록이다(LevelAssetsEditor → Navigation 의존).
- 쿠킹 옮기기(NV5b1): 에디터 byte를 읽어 풀고, 본문과 같은 조건(sidecar 출력이 있고 프로필 bulk codec이 Zstd)이면 Zstd로 압축해 sidecar 배치로 더한다. 읽기·풀기·압축·더하기 실패는 Warning을 내고 데이터 없이 쿠킹한다.
- 쿠킹 지문 검사(NV5b2):
  - Navigation 모듈 수명 객체가 `NavigationSettings`를 설정 문맥에 등록한다(모듈 `RegisterSettings` — Physics·Input과 같다). 지금까지는 등록하는 모듈이 없어 HostSettings로 부팅한 실행 World가 프로젝트 navigation 설정을 읽지 못하고 기본 agent만 썼다(빠진 등록을 고친다).
  - Navigation 공개 함수 `NavSettingsFingerprints(const NavigationSettings* settings, NamePool& names, Array<NavAgentFingerprint>& out)`: agent마다 (이름 글자, 빌드 지문)을 쓴다. settings가 없거나 agent가 비면 기본 agent 하나(이름 없음)다(subsystem Initialize와 같다). area 표는 names로 만든다(지문은 area 이름 글자로 세므로 pool과 무관하다). 오류: area 표 거부(InvalidArgument), names 오류, OutOfMemory.
  - LevelAssetsEditor `ConfigureLevelCookNavigation(LevelCookProcessor&, const config::ConfigContext* settings)`: 설정 문맥의 `NavigationSettings`로 지문 표를 처리기에 둔다. settings가 null이면 InvalidArgument, `NavigationSettings` 미등록이면 NotFound다(둘 다 Error 로그 — 물리 쿠킹 설정과 같다). 제품 쿠킹 처리기 등록(`ProductCookProcessors`)이 부른다.
  - 쿠킹은 표가 있으면 옮길 byte를 `NavLevelData::Open`으로 열어 agent마다 본다. 열지 못하면 Warning("…navigation data is unusable ({Error}); it is dropped at runtime"), 표에 없는 이름이면 Warning("…agent '{Agent}' is not a supported agent of the project…"), 지문이 다르면 Warning("…was built with different navigation settings; rebuild…")이다. 경고는 실행 진단(`CookContext::warnings`)에도 넣는다. byte는 그대로 옮긴다(쿠킹은 다시 짓지 않는다 — 런타임이 버린다).
  - 표가 없으면(처리기만 쓰는 시험·호스트) 검사하지 않고 레벨마다 Debug 로그를 남긴다.
  - 지문 검사는 쿠킹 byte를 바꾸지 않으므로 cookKey에 넣지 않는다. 설정만 바뀌고 재사용된 레벨 쿠킹은 다시 검사하지 않는다(런타임 붙이기가 Warning으로 알린다).
  - Navigation 공개 함수 `FindUnusableLevelAgents(Span<const uint8> data, Span<const NavAgentFingerprint> expected, Array<NavUnusableLevelAgent>& out)`: 데이터를 열어 런타임 붙이기가 버릴 agent(이름, 이유 NotFound·Unsupported)를 쓴다. 열기 오류는 그대로 돌려준다(데이터 전체가 버려진다). 쿠킹 Warning은 이 결과로 낸다(Navigation 형식 판독을 Navigation 밖에 두지 않는다).
  - 시험: 지문 표·버릴 agent(같은 설정·포함하는 설정 없음, 다른 설정 Unsupported, 없는 이름 NotFound, 손상 오류 — Navigation). 쿠킹 Warning(형식 아닌 byte 하나)과 Configure 오류, navigation 읽기 실패의 로더 Warning(LevelAssetsEditor).
- 로더 읽기(NV5b1): 본문 읽기와 같은 방식(sidecar는 `OpenStreamedBulk` 비동기 읽기, 패키지 안은 `BulkBytes`)으로 함께 읽고 본문 읽기와 함께 기다린다. 읽기·풀기(`DecodeWorldBodyBytes`, 상한 `MaxLevelBodyBytes`) 실패는 Warning을 내고 데이터 없이 편입한다.

## 5.7 미상주 tile 결과(NV5c)

- `NavPathResult`·`NavRaycastResult`에 `needsStreaming`(bool)을 더한다. 두 형식은 World의 `World/Navigation/`에 있다(ND7).
- **경로**:
  - 시작점이나 끝점의 투영이 실패했고, 그 점의 tile 좌표가 미상주 집합에 있으면 `Fail` + `needsStreaming`이다.
  - 부분 경로이거나 `Fail`일 때는 탐색이 닫은 node의 다각형을 본다. 바깥 변(`DT_EXT_LINK`)에 link가 없고 그 변 너머 tile 좌표가 미상주인 다각형이 있으면 `needsStreaming`이다.
    - node pool 안만 본다. 비용은 실패·부분 경로일 때만 든다.
    - 뜻은 "내려간 tile을 지나면 닿을 수도 있다"이다. 목표가 다른 섬에 있고 탐색 범위 끝에 무관한 미상주 경계가 있으면 거짓 양성이 된다. 이를 허용한다(목표 방향 판정은 하지 않는다).
- **raycast**: 막힌 변이 link 없는 바깥 변이고 그 너머 좌표가 미상주면 `needsStreaming`이다.
- 투영과 임의 점은 그대로다. `Result` 오류 코드를 늘리지 않는다.
- Blocked(EIP)는 NV6 경로 무효화와 함께 본다.
- 상세(NV5c):
  - 미상주 집합(ND22)은 NavMesh 내부 상태(`NavMesh::State::unloadedTiles`, 열쇠 `TileKeyOf`)가 갖는다. 질의가 navmesh에서 바로 보므로 `AgentNavMesh(i)`를 직접 불러도 같은 표지다. subsystem은 떼기·붙이기 때 이 집합을 고친다(NV5a2 agent 상태의 집합을 옮긴다). navmesh를 바꾸면(형상 빌드) 새 상태라 비고, 자리 키우기(`ResizeTilePool`)는 상태를 그대로 두므로 남는다. 형상 빌드가 navmesh를 바꾼 agent는 새 상태라 비고(`ResetLevelAgents`도 비운다), ND23으로 옛 navmesh를 둔 agent는 남는다. Deinitialize는 상태째 버리고 EndPlay는 그대로 둔다(뒤의 `OnLevelRemoving` 떼기가 쌓기를 써야 한다).
  - 점의 tile 좌표는 Recast 점(navmesh 원점 상대)의 `dtNavMesh::calcTileLoc`이다(붙이기와 같은 격자).
  - 경로:
    - 시작점 투영 실패(`startRef` 0)이고 그 tile이 미상주면 `Fail`·`startNotNavigable`·`needsStreaming`이다(미상주가 아니면 지금처럼 `Error`·`startNotNavigable`).
    - 끝점 투영 실패이고 그 tile이 미상주면 `needsStreaming`이다. `requireNavigableEndLocation`이면 지금처럼 `Fail`이고, 아니면 투영하지 않은 끝점으로 검색을 잇는다(결과는 부분 경로 규칙).
    - 검색이 부분 경로(`DT_PARTIAL_RESULT`)면 node pool에서 열리거나 닫힌(`DT_NODE_OPEN`·`DT_NODE_CLOSED`) node의 지면 다각형을 본다(node가 모자라 끝난 검색은 경계 근처가 열린 채 남는다). 변의 `neis & DT_EXT_LINK`가 0이 아니고 그 변(`dtLink::edge`)에 link가 없으며, 변 쪽(`neis & 0xff`)의 이웃 tile 좌표가 미상주면 `needsStreaming`이다. 쪽이 8 이상(0xff — 읽기 검사가 받는 값)이면 그 변은 보지 않는다. 처음 찾으면 멈춘다. 부분 경로를 `allowPartialPaths` 거짓으로 `Fail`할 때도 본다.
    - 쪽 번호 표(`dtNavMesh::getNeighbourTilesAt`, Recast tile 격자 = `NavTileCoord`): 0 (+1, 0), 1 (+1, +1), 2 (0, +1), 3 (−1, +1), 4 (−1, 0), 5 (−1, −1), 6 (0, −1), 7 (+1, −1). Rocks 축은 (−X, Z, −Y)라 tile +x는 월드 −X 쪽이다(월드 방향으로 읽지 않는다).
    - 거짓 양성: 목표가 다른 섬이거나 `costLimit`·node 부족으로 멈춘 부분 경로가 무관한 미상주 경계에 닿은 경우다. 투영 실패 판정은 점이 든 tile 하나만 본다(질의 범위가 이웃 미상주 tile에 닿는 경우는 놓친다 — 허용).
  - raycast:
    - 시작점을 품는 다각형이 없고 시작점 tile이 미상주면 `needsStreaming`이다(결과는 지금처럼 시작점에서 막힘).
    - 막혔으면(hit 시간 ≤ 1) 멈춘 다각형에서 선분이 나가는 변(`dtIntersectSegmentPoly2D`의 `segMax` — Detour raycast와 같은 계산)을 본다. 그 변이 위 조건(link 없는 바깥 변, 이웃 tile 미상주)이면 `needsStreaming`이다. 지난 다각형 buffer가 모자라 멈춘 다각형을 다시 찾은 경우는 보지 않는다(변 위 점을 품는 이웃 다각형일 수 있다).
  - 시험(`NavLevelAttachTests.cpp` — 붙이기 fixture를 쓴다): 넓은 바닥을 왼쪽·가운데·오른쪽 세 레벨 데이터로 붙이고 가운데를 떼면 왼쪽→오른쪽 경로가 부분 경로이고 `needsStreaming`, raycast가 막히고 `needsStreaming`이다. 가운데를 한 번도 붙이지 않았으면 둘 다 `needsStreaming`이 없다(경계 끝 열린 변). 끝점이 미상주 tile이면 `Fail`·`needsStreaming`, 시작점이 미상주 tile이면 `Fail`·`startNotNavigable`·`needsStreaming`이다. 가운데를 다시 붙이면 경로가 성공하고 표지가 없다. 미상주 tile 시작 raycast는 `needsStreaming`이다.

## 5.8 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| NV5a0 | ND23 — 실패한 전체 빌드가 둔 navmesh의 tile 다시 넣기 | NV4c |
| NV5a1 | `NavLevelData` 쓰기·열기·검사·지문, NavMesh 수준 붙이기(데이터만 있는 navmesh·재배치·tile 떼기·자리 키우기·경계) — World 없음 | NV5a0 |
| NV5a2 | World 접점(5.4절), subsystem 붙이기·떼기·쌓기·자리 키우기 정책·시작 빌드·`Rebuild` 거부(5.5절) | NV5a1 |
| NV5b | NV5b1: `LevelAsset` 필드, `SaveLevel`·`SaveLevelCopy` 내보내기·옮기기, 쿠킹 옮기기, `LevelLoader` 읽기·넘기기. NV5b2: 쿠킹 지문 Warning | NV5a2, 레벨 패키지 LP3–LP5 |
| NV5c | 미상주 집합·`needsStreaming`(5.7절) | NV5a |
| NV5d | `DynamicModifiersOnly` 레벨 데이터. 데이터 tile을 다시 지어야 할 때 그 tile의 형상을 그때 World에서 모아 고정한다(형상 고정 시점이 "처음 다시 지을 때"다 — 차이 26). 계획은 데이터의 높이 범위를 쓴다. 등록 통지 억제(5.4절)도 이 단계다 | NV5a |

## 5.9 시험

- **NV5a0**: 경계를 한도 밖으로 늘려 전체 빌드가 실패해 이전 navmesh를 두면, 그 navmesh 경계의 tile을 모두 tile 경로로 다시 짓는다(다시 지은 수 = 경계 tile 수, 빌드 번호 그대로). 옛 동작이면 0이다.
- **NV5a 형식**:
  - 쓰기 → 열기 왕복: agent·원점·높이·상자·tile byte가 같다.
  - 두 번 쓰기, scheduler 유무에서 byte가 같다.
  - 모든 위치의 byte 변이에서 실패는 `CorruptData`·`Unsupported`이고 Fatal이 없다.
  - 고른 색인 칸(poly 정점, `neis`, detail base·tri, BV escape·leaf, off-mesh base·poly)을 범위 밖 값으로 바꾸고, 비유한 float를 넣으면 `CorruptData`다.
  - 남는 byte, 짧은 byte, 같은 좌표 둘, header 크기 어긋남, 상한 경계, 할당 실패 주입.
- **NV5a World**:
  - 형상 빌드 없이 쓰기:
    - 편집 World에서 지은 레벨 데이터를 Game World(Static)의 같은 레벨 편입에 넘긴다. 형상 빌드 없이(`TileRebuildCount` 0, `BuildCount` 0) 경로·투영이 형상 빌드 결과와 같다.
    - 데이터만 있는 navmesh에서 경계 tile과 문맥 잡기가 된다.
  - 버리기:
    - 지문이 다르면(agent 설정이나 area 표 하나를 바꿈) 그 agent만 버리고 Warning을 낸다.
    - 모르는 agent 이름.
  - 재배치: 다른 원점(세 축 모두, 음수 이동, Z 원점 차이)에서 재배치한 뒤 경로가 같은 원점 결과와 허용치 안에서 같다.
  - 겹침·떼기:
    - 겹친 두 레벨: 나중 레벨이 바꾸고, 떼면 앞 tile이 돌아온다.
    - 쌓기 셋에서 가운데 레벨을 먼저 뗀다.
    - 형상 빌드 뒤 데이터 겹침과 떼기 복원(BeginPlay 뒤 편입).
    - 떼기 뒤 tile이 없다. `DestroyLevel`을 두 번 불러도 한 번만 뗀다.
  - 자리 키우기: 작은 자리에서 시작한다. 키우는 중 OOM 주입은 원자적이다. 상한을 넘으면 쌓기 기록이 없다.
  - 데이터가 붙은 뒤 `Rebuild()`는 `Unsupported`다.
  - 데이터를 쓰지 않는 World:
    - Dynamic·활성 모드·Editor는 데이터를 쓰지 않는다(Debug).
    - 데이터 없는 Static은 지금처럼 형상으로 짓는다. 패키지 레벨이 있으면 Warning이다.
    - 데이터가 붙은 뒤 데이터 없는 패키지 레벨은 Warning이다.
  - EndPlay·Deinitialize 뒤 쌓기와 미상주 집합이 비어 있다.
- **NV5b**:
  - 저장 → 쿠킹 → 로드 → 편입한 navmesh가 편집 World와 같다. sidecar와 패키지 안 둘 다 본다.
  - 편집기에서 열고 짓지 않은 채 저장해도 데이터가 남는다.
  - 손상된 navigation byte는 Warning을 낸 뒤 레벨만 편입한다.
  - 대기 tile이 있는 저장 Warning(사본은 Info), 쿠킹 지문 Warning.
  - 언로드 뒤 tile이 없다.
- **NV5c**:
  - 두 레벨 가운데 하나를 떼면 그쪽 끝점 경로가 `needsStreaming`이다. 시작점 쪽도 같다.
  - 경계 가장자리 너머 끝점은 표지가 없다.
  - raycast도 같다.
  - 다시 붙이면 표지 없이 경로가 나온다.

## 5.10 UE와 다른 점(4.4절에서 이어짐)

25. 겹친 tile은 쌓아 두고, 나중 레벨을 떼면 앞 tile을 되돌린다(ND21). UE는 구멍이 난다.
26. `DynamicModifiersOnly` 레벨 데이터 tile을 다시 지을 때 형상은 처음 다시 지을 때 World에서 한 번 모아 고정한 것이다(그 뒤 편입한 데이터 레벨 형상은 더한다 — NV5d). UE는 tile cache layer를 함께 저장한다.
27. 영구 레벨의 navmesh Actor가 없어 모든 레벨이 자기 경계의 tile을 담는다(ND14). `Dynamic` World는 저장 tile을 쓰지 않는다. UE는 영구 레벨 tile을 Dynamic에서도 읽고, World Partition은 Dynamic에서도 streaming한다.
28. 미상주 tile 표지(ND22)는 UE에 없다.
29. 빌드 지문으로 설정 대조를 한다(ND17). UE chunk는 설정을 대조하지 않는다.
30. (NV15가 없앤다 — 15.4절) Editor World는 레벨 데이터를 붙이지 않는다. 짓지 않은 세션의 저장은 byte를 옮긴다(ND15·ND19). UE 편집기는 chunk 사본을 붙인다.
31. tile 자리가 모자라면 키운다(5.5절). UE는 Warning을 내고 건너뛴다.
32. 레벨마다 다른 편집 World에서 저장하면, 두 레벨에 걸친 tile은 상대 레벨의 형상 없이 지어진다. 이음매에서 경로가 끊길 수 있다. UE도 레벨을 함께 열고 지을 때만 맞다. Rocks Strata의 레벨 묶음 빌드는 ST 단계다.
33. 붙이기에 활성 tile 집합(UE World Partition `ActiveTileSet`)을 반영하지 않는다. 활성 모드는 데이터를 쓰지 않는다(ND19).

## 5.11 구현 반영

- NV5a1(개정 37):
  - 판·배치 불일치 오류는 `ErrorCode::Unsupported`다. `ErrorCode`에 `UnsupportedVersion`이 없다(레벨 패키지의 판 불일치와 같은 코드).
  - Rocks tile은 늘 layer 0이다(ND6 직접 경로). layer 칸은 형식에 두되 0이 아니면 `CorruptData`다.
  - 공개 API(`Navigation/NavLevelData.h`):
    - `NavLevelData::Open`(보기 — `NavLevelAgent`·`NavLevelTile`)
    - `NavLevelDataWriter::AddAgent`·`Finish`
    - `NavBuildFingerprint(agent, generation, areas, NamePool*)` — area 이름 글자를 읽으려고 이름 pool을 받는다.
    - 상수 `NavLevelDataVersion`·`NavTileBuildVersion`·`NavMaxLevelDataBytes`·`NavMaxTileBytes`(64 MiB)·`NavMaxLevelBoxes`(65536)
  - NavMesh 수준 함수는 `NavMeshBuilder`에 둔다: `CreateForLevelData`·`CheckLevelOrigin`·`LevelTile`(재배치 사본)·`TakeTile`(사본을 뜬 뒤 떼기 — FREE_DATA tile은 `removeTile`이 byte를 풀기 때문)·`ResizeTilePool`(자리 배열 키우기 — 8.6.2절)·`SetLevelBounds`. 붙이기는 `LevelTile` + 기존 `CommitTiles`다.
  - Detour navmesh·질의 초기화는 `Build`와 `CreateForLevelData`가 같은 함수(`InitDetour`)를 쓴다.
  - 지문은 tile을 바꾸는 값만 넣는다(agent 반경·높이·단·경사, tile·cell 크기, region·단순화, 분할 방식, area 번호마다 정의 여부·이름·flag). 질의 범위·node 수·heuristic·비용은 넣지 않는다.
  - 시험(`NavLevelDataTests.cpp`):
    - 왕복: 데이터만 있는 navmesh의 tile byte·경로가 원래와 같고, 경계 tile·문맥 잡기가 된다.
    - 두 번 쓰기와 상자 순서가 달라도 byte가 같다. 레벨 상자의 tile만 담는다.
    - 지문 범위.
    - 손상: 작은 데이터의 모든 byte 변이에서 연 데이터는 붙이고 질의해도 안전하다. 판 셋은 `Unsupported`, 짧은·남는 byte, 다각형 정점 색인, 음수 count.
    - 재배치: 세 축 모두 원점이 달라도 경로가 0.5 cm 안이고, 정수배가 아니면 거부한다.
    - tile 떼기와 되돌리기, 자리 키우기(빌드 번호 그대로·판 + 1).
- NV5a1 리뷰 반영(개정 38):
  - 읽기 검사를 넓혔다(5.3절): 빈 tile(`polyCount`·`maxLinkCount` 0), `polyCount` 상한, off-mesh 연결 거부, `bvQuantFactor` 양수·양자화 범위, 퇴화 변, 안쪽 이웃은 지면 다각형만, tileCount 상한, 같은 agent 이름.
  - 쓰기는 같은 상자를 하나로 줄인다(복제한 경계 volume — 읽기는 엄격한 증가 순서). 원점 한도 밖 상자는 `CapacityExceeded`(Warning)다.
  - 지문은 이름 pool이 필수이고(없으면 `InvalidArgument` — area 이름 바꿈을 놓친다), 빌드 고정 값(다각형 정점 수, detail 표본 간격·오차, 변 길이, 가장자리 여유, span 높이 상한)도 담는다. 고정 값은 비공개 `NavBuildLimits.h`에 모아 빌드와 지문이 같이 쓴다.
  - `CheckLevelOrigin`은 축마다 원점 차이가 2 × 2²² cm를 넘으면 거부한다. `LevelTile`은 tile 번호를 int64로 옮긴 뒤 한도를 본다(int 넘침 없음, 로그 없음).
  - `SetLevelBounds`는 빌드 계획을 바꾸고 빌드 번호는 그대로다. tile 빌드 문맥을 쥔 쪽은 다시 잡는다. 재배치한 데이터의 높이는 붙이는 쪽이 od.z − on.z만큼 옮긴다.
  - 시험: 전 byte 변이가 함께 맞추지 못하는 칸을 골라 바꾼다(link 영역 없는 tile, `bvQuantFactor` 0·1e30, 방향 8 바깥 변, 다각형 수 + 1 이웃, 퇴화 변, detail 삼각형 색인, BV escape·leaf). 같은 상자 둘 왕복, 이름 pool 없는 지문, 아주 먼 원점도 본다.
  - 할당 실패 주입(`ResizeTilePool`의 배열·`TakeTile` 사본)은 두지 않았다. Detour 할당은 프로세스 힙 hook(`RecastRuntime`)이라 실패를 주입할 장치가 없다. 두 함수는 할당을 모두 마친 뒤에만 navmesh를 바꾼다(코드로 확인).
  - 정점이 header 범위 안인지는 보지 않는다(밖 접근이 아니라 질의 품질 문제다).
- NV5a2(개정 39):
  - World: `LevelAdoptOptions::navigationData`를 넘긴다(5.4절). `AdoptLevel`은 `FinishActorBatch` 앞, `DestroyLevel`은 `pendingDestroy`를 켠 직후 Actor 파괴 큐 앞에서 부른다. `ExportLevelData`는 NV5b에서 구현한다(지금은 기본 `Unsupported`).
  - subsystem(`NavigationLevelData.cpp`, 상태는 비공개 `NavLevelDataState.h`):
    - 상태는 Static Game·Tryout World만 Initialize가 만든다. 다른 World의 데이터는 Debug 로그, ModifiersOnly는 World마다 Warning 한 번이다.
    - agent 이름은 설정 문맥 이름 pool(없으면 World pool)의 글자로 맞춘다. 지문은 World registry 이름 pool로 셈한다(area 표와 같은 pool).
    - 쌓기 열쇠는 (x, y)를 묶은 64 bit이고 agent마다 따로다. 형상 빌드 tile은 owner가 null인 항목이고, 형상 항목 하나만 남으면 쌓기를 지운다.
    - 경계는 "base(처음 붙일 때 뜬 형상 빌드 경계·높이) + 붙은 레벨 상자"로 붙이기·떼기마다 다시 정한다. 데이터만 있는 navmesh는 base가 없다. 레벨이 모두 떨어지면 높이 범위는 그대로 둔다.
    - 자리는 새 좌표 수(navmesh에 없는 좌표)로 셈하고 모자라면 max(두 배, 필요 수)로 키운다(상한 `NavMaxTiles`).
    - 떼기는 사본 없는 `NavMeshBuilder::RemoveTile`을 쓴다(할당 실패로 떼지 못하는 일이 없게).
    - 붙이기 도중 실패(OutOfMemory·commit)는 붙인 데까지 기록하고 Warning("{n} of {m} tiles attached")을 낸다. 붙이기 전 검사(원점·tile 재배치·경계·자리)가 실패하면 그 agent 몫을 버리고, 새로 만든 navmesh면 비운다.
    - 형상 빌드(`RebuildNavMeshes`)가 navmesh를 바꾼 agent는 쌓기·미상주·base를 비운다(붙은 레벨이 있으면 `Rebuild`가 거부하므로 그때 쌓기는 비어 있다).
    - 데이터 없는 레벨 Warning: 데이터가 붙어 있으면 편입 때 바로, 아니면 형상 빌드 전까지 기억했다가 처음 데이터가 붙을 때 낸다. 형상으로 지으면 기억을 비운다.
    - 처음 데이터가 붙으면 대기 중인 형상 빌드 재시도를 그친다(Info — `Rebuild`가 거부하므로 Tick마다 Warning이 나지 않게).
    - 시험 접근: `AttachedLevelCount`, `IsTileUnloaded`(NV5c 결과 표지도 같은 집합을 쓴다).
  - 시험(`NavLevelAttachTests.cpp`): 형상 대신 데이터(BeginPlay 빌드 없음·byte 같음·`Rebuild` 거부·떼면 미상주), 쌓기와 되돌리기(맨 위·가운데 떼기, 형상 tile byte 복원), 자리 키우기(넓은 레벨·떼면 좁은 레벨 tile만), Static Game만(Dynamic·Editor·ModifiersOnly Warning 한 번), 쓸 수 없는 데이터(손상·모르는 agent·지문), 데이터 없는 레벨 Warning(늦은 알림·바로 알림·패키지 레벨 형상 빌드 Warning·패키지 없는 World 무경고).
  - 1만 tile 측정(5.5절 비용)은 아직이다.
- NV5a2 리뷰 반영·NV5b1 앞부분(개정 40):
  - BV 양자화 상한은 65534다(질의가 상한 쪽에 1을 더한다). 시험은 상한 바로 아래·바로 위 `bvQuantFactor`를 본다.
  - 붙이기는 agent 이름을 모두 먼저 맞춘 뒤 tile을 붙인다(이름 pool 오류로 붙인 몫이 기록 없이 남지 않게). 지문 계산 오류는 "설정이 다름"과 따로 오류 코드를 붙여 알린다.
  - 모든 agent의 상자가 0인 데이터는 걷는 영역 없음 표지다. 붙일 것이 없고 데이터 모드에 들지 않으며 Warning이 없다. `ExportLevelData`는 경계 volume 없는 레벨에 이 표지를 쓴다.
  - 데이터 없는 레벨 Warning을 넓혔다: 첫 빌드(형상이든 데이터든) 뒤 편입한 패키지 레벨도 바로 알린다(ND20).
  - 되돌림 commit·떼기 `RemoveTile` 실패도 Warning으로 알린다.
  - `ExportLevelData`(`Result<uint32>` — 대기 중·짓는 중 좌표 수)와 `CollectLevelNavBounds(World&, level, boxes)`를 더했다. tile 좌표 순서는 `NavBoundsTiles.h`의 `TileCoordBefore` 하나다.
  - 시험: 형상 빌드 뒤 패키지 레벨 Warning(코드 레벨 무경고), 원점이 X·Y·Z 모두 다른 두 레벨 재배치(경로·투영 높이·첫 레벨 뗀 뒤), 저장 왕복(짓기 전 `NotReady`, 같은 tile byte, 영역 없음 표지, 두 번 붙이기 무시).
  - 남긴 것: 퇴화 변 좌표 같음(색인 다름)은 보지 않는다(밖 접근 아님). 자리 상한을 넘을 때 덜어내는 수는 바꾸는 좌표를 빼지 않는다(뒤 commit 실패가 받는다).
- NV5b1(개정 41):
  - `LevelAsset::navigationData`·`navigationCodec`·`navigationRawBytes`(stable id 등록). 에디터 저장은 codec None(패키지가 Zstd로 담는다).
  - 저장(`LevelEditing.cpp` `StageLevelNavigation`): navigation system이 없거나 `NotReady`·`Unsupported`면 Info, 다른 오류·stage 실패면 Warning을 내고 필드를 그대로 둔다(옛 bulk를 옮긴다). 대기 tile이 있으면 저장은 Warning, 사본 저장은 Info다. 사본 저장은 필드를 되돌리고 navigation bulk도 저장소에서 뗀다.
  - 쿠킹(`LevelCook.cpp`): 위 쿠킹 옮기기. 쿠킹 값 맞바꾸기(`ExchangeLevelValues`)가 navigation 필드도 바꾸고 되돌린다.
  - 로더(`LevelLoader.cpp`): 본문 읽기 전에 navigation 읽기를 건다(sidecar는 비동기 읽기, 패키지 안은 `BulkBytes`). `Reading` 단계는 본문(sidecar면)과 navigation 읽기를 함께 기다린다. 패키지 안 본문이어도 navigation 읽기가 걸려 있으면 `Reading`으로 간다. 취소·종료·`Quiet`가 두 읽기를 모두 본다. 풀기는 `StartBody` 앞이고 `FinishAdopt`가 `LevelAdoptOptions::navigationData`로 넘긴 뒤 버퍼를 비운다.
  - 시험: `LevelEditing_SavesNavigationData`(새 byte·`NotReady`·OutOfMemory·system 없음은 옛 byte·사본 저장 되돌림과 사본 byte), `LevelLoader_PassesNavigationData`(sidecar Zstd·sidecar None·패키지 안 Zstd 프로필에서 편입이 같은 byte를 받음, 데이터 없는 레벨은 빈 byte). 시험 대역은 `LevelAssetsEditor/Tests/RecordingNavigation.h`다.
  - 남긴 것: 손상 navigation sidecar·풀기 실패의 Warning 경로 시험(본문 손상 시험과 같은 gate IO로 NV5b2에서 더한다).
- NV5b2(개정 42):
  - 쿠킹 지문 검사(5.6절) — `NavSettingsFingerprint.h`, `LevelCookProcessor::SetNavigationFingerprints`, `ConfigureLevelCookNavigation`(`ProductCookProcessors`가 물리 설정 뒤에 부른다). 쿠킹 사본: sidecar 밖 None 배치면 빌린 span을 사본으로 둔다(`bulk.Add`가 쓰기 끝까지 빌린다).
  - Navigation 모듈 `RegisterSettings`(`NavigationSettings`).
  - 리뷰 반영(개정 41): 영역 없음 표지 레벨은 `levelsWithoutArea`에 두어 BeginPlay 형상 빌드의 "No level navigation data is attached" Warning에서 뺀다(내릴 때 지운다). 붙이기는 데이터에 없는 지원 agent마다 Warning("…has no data for supported agent '{Agent}'…" — 이름 글자)을 낸다(그 agent navmesh는 그 레벨 자리가 빈다). 데이터에 있었지만 버린 agent(지문 다름·붙이기 실패)는 자기 Warning만 낸다. 저장 Info 문구가 원인 둘(이 세션에서 짓지 않음, export 미지원)을 적는다.
  - 레벨 복제 hook(`DuplicateLevel`)은 본문 bulk만 바꾸고 navigation bulk는 원본 byte를 그대로 복사한다(같은 원점·같은 tile — 사본을 옮기면 다시 지어 저장한다).
  - 시험: `NavLevelAttach_FindsUnusableAgents`, `NavLevelAttach_WarnsMissingSupportedAgent`, `NavLevelAttach_ExportRoundTrip`(영역 없음 패키지 레벨만 있는 BeginPlay 무경고), `LevelLoader_PassesNavigationData`(쿠킹 codec·푼 수, 쿠킹 뒤 에디터 필드 되돌림), `LevelLoader_WaitsBothReadsAndCancels`(한 읽기만 끝나면 편입 없음, 둘 다 걸린 동안 취소), `LevelLoader_DropsUnusableNavigationData`(navigation 읽기 실패, 쿠킹 Warning), `LevelCook_ConfiguresNavigationFingerprints`. gate IO에 `CompleteFirst`·`FailFirst`를 더했다.
  - NV5b2 리뷰 반영: 로더 시험은 두 순서(navigation만 끝남, 본문만 끝남)에서 편입이 없음을 보고(gate IO `CompleteLast`), 취소가 두 읽기를 모두 거두는지 단언한다.
  - 남긴 것: 실행 진단 `Unsupported`는 데이터 판 불일치와 지문 다름을 가리지 않는다(로그 문구로 가린다). 쿠킹 지문은 호스트 설정 문맥으로 센다(플랫폼별 navigation 설정이 생기면 대상 플랫폼 문맥으로 — UE는 대상 플랫폼 설정으로 쿠킹한다). 쿠킹 처리기를 거치는 NotFound·지문 다름 갈래와 사용자 area가 있는 지문 동등성, HostSettings 모듈 등록 경로 시험은 함수 단위 시험으로 대신한다.
  - 손상 sidecar byte로 navigation만 깨는 시험은 하지 않는다(블록 해시가 본문과 같은 블록을 덮어 레벨 전체가 `CorruptData`다). 풀기 실패 경로는 읽기 실패와 같은 Warning 갈래다.
- NV5c(개정 44):
  - `NavPathResult::needsStreaming`·`NavRaycastResult::needsStreaming`(World). 미상주 집합은 `NavMesh::State::unloadedTiles`로 옮겼고(subsystem 붙이기·떼기가 고친다), `TileKeyOf`·`TileOfKey`는 `NavBoundsTiles.h`로 옮겼다.
  - 질의(`NavMeshQueries.cpp`): `PointTileUnloaded`(calcTileLoc), `EdgeFacesUnloaded`(link 없는 바깥 변·쪽 표·쪽 8 이상 무시), `SearchTouchesUnloaded`(열림·닫힘 node, 지면 다각형), `ExitFacesUnloaded`(segMax). 집합이 비면 바로 거짓이라 데이터 없는 World는 비용이 없다.
  - 교차검증 반영: 쪽 0xff 거르기, 집합 수명 서술(EndPlay는 그대로), 열린 node도 봄, buffer 모자란 raycast는 보지 않음, 쪽 표·축 경고·거짓 양성 종류.
  - 시험(서·중·동을 X축·Y축 두 배치로 — 쪽 0·4와 2·6, 쪽 표 부호 오류는 probe로 실패 확인): `NavLevelAttach_ReportsUnloadedTiles`(가운데 떼기 — 부분 경로·엄격 Fail·끝점(요구하면 Fail, 요구하지 않으면 부분 경로)·시작점·raycast 두 갈래·무관한 방향 raycast는 표지 없음·다시 붙이면 성공), `NavLevelAttach_OpenEdgesAreNotUnloaded`(한 번도 붙지 않은 가운데 — 표지 없음, 시작점은 `Error`).
- NV5d(개정 47):
  - 붙이는 World에 ModifiersOnly Game·Tryout World(활성 tile 모드 제외)를 더했고 NV5a의 "아직 쓰지 않음" Warning을 없앴다.
  - 상태: `NavDynamicState`에 `frozenByLevel`·`frozenGarbage`·`geometryPending`·`adoptingLevels`, `NavDirtyArea::dataLevel`, `NavPendingTiles::attachStamp`·`NavTileJob::attachStamp`.
  - subsystem: `FillModifierIndex`, `FreezeWorldGeometry`, `FreezeElement`, `DropFrozenLevel`·`CompactFrozenGeometry`, `TileLive`·`TileTopOwnedBy`, `BumpAttachStamp`, `QueueRestoredTile`, `CommitRebuiltTiles`(데이터 모드 자리 키우기 — 세 commit 자리가 쓴다), `RequeueLevelDataTiles`. 시험 접근 `GeometryFreezeCount`(전체 빌드 고정도 센다)·`FrozenIndexCount`(쓰는 index)·`FrozenStoredIndexCount`(버린 범위 포함).
  - 구현 중 정정: 경계 Info 갈래 없앰(ModifiersOnly는 경계를 받지 않는다), 편입 창은 등록·값 바뀜·이동(형상은 이동을 알리지 않으므로 값 바뀜 때 다시 고정).
  - 시험 접점: `NavTileJobTestHooks::failCommit`(commit 실패 → 전체 다시 짓기 요청 경로). gate 도우미(`TileWorkers`·`TestGate`·`TileJobHooksScope`·`GateOpener`)를 `Tests/NavTileJobGate.h`로 옮겼다. Actor 파괴는 Tick 끝에 해제를 알리므로 시험은 파괴 뒤 두 Tick을 돈다.
  - 시험: `NavLevelAttach_GameWorldsByGeneration`(활성 tile ModifiersOnly는 붙이지 않음, ModifiersOnly는 붙임), `NavLevelAttach_ModifiersOnlyRebuildsDataTiles`(Static과 같은 byte, 고정 0 → 구멍 한 번에 고정 1, 치우면 고정 바닥으로 다시 지음), `NavLevelAttach_ModifiersOnlyAdoptionNotices`(편입 구멍 둘 — 자기 tile은 대기 없음·기본 레벨 tile은 다시 지음, 배치 구멍 파괴, 편입 형상 더하기, 떼기 뒤 빠짐·대기 없음·미상주, 5번 올리고 내리기에서 담은 index < 쓰는 index × 3), `NavLevelAttach_ModifiersOnlyRequeuesRestoredTiles`, `NavLevelAttach_ModifiersOnlyDropsStaleJobs`, `NavLevelAttach_ModifiersOnlyFullRebuildRequeues`. probe(세대 검사·되돌린 좌표 넣기·편입 거르기·compaction을 끔)로 실패를 확인했다.
  - 남긴 것: 데이터 없이 형상으로 지은 World의 전체 빌드 고정은 레벨 소속을 기록하지 않는다. 붙이기 세대는 agent 단위다. 편입 프레임에 위치만 바꾼 형상은 등록 때 위치로 고정된다. 시작 때 `FillModifierIndex` 실패는 전체 다시 짓기 대체로 가서 모든 좌표를 다시 짓는다(색인만 다시 채우는 재시도는 측정 뒤).
- NV5d 리뷰 반영(개정 48):
  - M-1: 편입 창은 `OnLevelAdopted`(World 접점 새 가상 함수, `LevelAdopt`가 부름)에서 닫는다. 다음 Tick은 대체다.
  - M-2: 살아 있는 좌표는 navmesh 경계(`NavMesh::State::bounds`) 안이다. 다시 지어 생긴 tile 좌표는 미상주에서 뺀다(N-4).
  - L-1: 고정 뒤 편입 형상은 데이터가 붙은 레벨만 더한다. L-2: 전체 다시 짓기 대체는 데이터 모드 agent가 있으면이다(`AnyAgentCaptured`).
  - N: 상한이면 새 좌표만 버림·빈 결과는 자리를 세지 않음(N-3), 다시 고정 뒤 compaction(N-1), 삼각형 없는 형상 Debug(N-2), 편입 기록 실패 Warning 문구(N-5).
  - 재확인 반영(개정 49): M-A 떼기 때 쌓기 밖 tile 지우기(`DropTilesLeftOutside`), `BuildsEmptySavedTiles`가 자리 키우기(처음 자리 = 데이터 tile 수)와 떼기 뒤 tile 0·미상주를 본다. N-a·N-c·N-d는 5.5절에 규칙으로 적었다.
  - 시험: `NavLevelAttach_ModifiersOnlyAdoptionWindowCloses`(데이터 없는 레벨 형상 미고정 포함), `NavLevelAttach_ModifiersOnlyBuildsEmptySavedTiles`(저장 때 구멍 덮인 좌표가 장애물 바뀜으로 생김·자리 키우기), `NavLevelAttach_ModifiersOnlyRequeuesBaseTiles`(형상 빌드 뒤 붙임 — base 항목 되돌림 다시 짓기), `NavLevelAttach_ModifiersOnlyRebuildsAfterAttachDuringJob`(짓는 중 붙이기 — 붙이지 않은 같은 장면보다 job 하나 더). `AdoptionNotices`의 판별력 없는 대기 단언은 뺐다. probe(창 닫기·데이터 레벨 조건·경계 판정·되돌림 넣기·세대 검사를 끔)로 실패를 확인했다.
