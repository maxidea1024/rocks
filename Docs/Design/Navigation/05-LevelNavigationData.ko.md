# 내비게이션 — 5. 레벨 navigation 데이터(NV5)

[목차](README.ko.md)

NV5는 편집기에서 지은 navmesh tile을 레벨 패키지에 저장하고, 게임 World가 레벨을 편입할 때 그 tile을 붙이고 레벨을 뗄 때 떼는 단계다(ND3 — 쿠킹 데이터는 레벨 패키지). 내려간 레벨의 tile을 질의가 "경로 없음"과 구분하는 결과 표지도 둔다(EIP 19절 NeedsStreaming).

## 5.1 UE 동작

- **저장**: 편집기 빌드가 끝나면(`ARecastNavMesh::OnNavMeshGenerationFinished` — `NS/Private/NavMesh/RecastNavMesh.cpp:3170–3237`) 영구 레벨이 아닌 레벨마다 그 레벨의 경계 volume에 걸친 tile(`GetNavigableBoundsInLevel` → `GetNavMeshTilesIn`)을 `URecastNavMeshDataChunk`에 복사해 `ULevel::NavDataChunks`에 둔다. 걸친 tile이 없으면 남은 chunk를 지운다. 영구 레벨 tile은 `ARecastNavMesh` Actor 직렬화가 담는다(`PImplRecastNavMesh.cpp:514–555` — streaming이면 영구 레벨 경계의 tile만).
- **판**: `NavMeshVersion`이 `NAVMESHVER_MIN_COMPATIBLE`보다 낮으면 읽지 않고 다시 지으라는 Warning이다(`RecastNavMesh.cpp:1330–1337`). tile header 판이 `DT_NAVMESH_VERSION`과 다르면 그 tile을 건너뛴다(`RecastNavMeshDataChunk.cpp:244`).
- **붙이기·떼기**: 레벨이 World에 들면 `OnStreamingLevelAdded` → `AttachNavMeshDataChunk`, 나가면 `OnStreamingLevelRemoved` → `DetachNavMeshDataChunk`(`RecastNavMesh.cpp:3745–3800`). 붙이기는 같은 (x, y, layer)에 tile이 있으면 지우고 바꾼다(`RecastNavMeshDataChunk.cpp:249–257`). 떼기는 자기가 붙인 좌표의 tile을 지금 누가 가졌든 지운다(겹친 두 레벨 가운데 하나를 떼면 구멍이 난다).
- **실행 방식**: streaming은 `Dynamic`이 아닐 때만이다(`SupportsStreaming` — `RecastNavMesh.cpp:4385–4390`, "sub-level streaming이 navmesh를 다시 짓게 하므로"). `DynamicModifiersOnly`는 압축 tile cache layer도 함께 담아(`CopyDataAndCacheData`) modifier 바뀜에 다시 짓는다. 게임 World는 저장된 tile을 쓰고 처음부터 다시 짓지 않는다(`bForceRebuildOnLoad` 기본 거짓).
- **미상주 tile**: UE 질의는 붙지 않은 tile을 따로 알리지 않는다(경로 실패·부분 경로).

## 5.2 결정

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ND14 | 저장 자리 | `LevelAsset`의 새 bulk 필드 `navigationData`(본문 graph 밖). 내용은 Navigation 형식 byte이고 LevelAssets는 해석하지 않는다. codec·sidecar 배치는 본문 규칙(LevelPackage 2.6절 LP4e)과 같다 | 본문 graph 값 상한(64 MiB)·Validate 비용과 떨어진다. Rocks에는 영구 레벨 Actor가 없어 모든 레벨이 UE streaming 레벨 chunk처럼 자기 tile을 담는다 |
| ND15 | 만드는 때 | 편집기 레벨 저장(`SaveLevel`)이 편집 World navigation system에서 그 레벨의 byte를 받는다. 쿠킹은 byte를 옮기기만 한다(다시 짓지 않는다) | UE도 편집기 빌드 결과를 레벨에 저장하고 쿠킹은 옮긴다. 쿠커는 World 시스템(물리 형상·navigation)을 돌리지 않는다 |
| ND16 | 레벨의 tile | agent마다 그 레벨 소유 `NavMeshBoundsVolume`의 거르기 상자에 걸친 tile(UE `GetNavigableBoundsInLevel`). 두 레벨 경계에 걸친 tile은 둘 다 담는다. 경계 volume이 없는 레벨은 빈 데이터다 | UE와 같다 |
| ND17 | 맞음 판정 | agent마다 **빌드 지문**(BLAKE3 — agent 설정·생성 설정·area 표 이름 순서·tile 빌드 판 상수)을 담는다. 붙일 때 지금 설정의 지문과 다르면 그 agent 데이터를 Warning과 함께 버린다(다시 짓지 않는다). area 번호 대조(4.8절)도 지문이 맡는다 | UE `NAVMESHVER_MIN_COMPATIBLE`·tile 판 건너뛰기와 같은 뜻. 조용히 다른 설정 tile을 쓰지 않는다 |
| ND18 | 원점 | 데이터는 만든 navmesh의 원점을 담는다. 붙이는 navmesh의 원점과 다르면 tile을 옮긴다(재배치 — 5.5절). 원점 차이는 X·Y가 tile 폭, Z가 cell 높이의 정수배다(원점 규칙 — 1.3절) | 레벨마다 다른 편집 World에서 저장하므로 원점이 다를 수 있다. 원점을 고정 점으로 바꾸면 ND2의 정밀도 범위를 잃는다 |
| ND19 | 실행 방식 | 레벨 데이터는 Game·Tryout World의 `Static`만 쓴다(NV5a). `DynamicModifiersOnly`는 NV5d에서 더한다(그 전에는 Warning 한 번 뒤 데이터를 쓰지 않는다). `Dynamic`·활성 tile 모드·Editor World는 쓰지 않는다(Debug 로그 — UE `SupportsStreaming`, Editor는 늘 다시 짓는다) | UE와 같다. ModifiersOnly는 tile을 다시 지을 형상이 필요하다(UE는 tile cache layer를 담는다 — Rocks ND6은 layer가 없다) |
| ND20 | 시작 빌드 | `Static` Game·Tryout World는 첫 빌드 때 레벨 데이터가 하나라도 붙어 있으면 형상 전체 빌드를 하지 않는다(navmesh = 붙은 tile). 붙은 데이터가 없으면 지금처럼 형상으로 짓는다(저장 레벨 없는 World — 코드로 만든 장면·시험) | UE 게임은 저장 tile을 쓰고 다시 짓지 않는다. 저장 레벨이 없는 World의 빌드는 Rocks가 지금 하는 일이다 |
| ND21 | 겹친 tile | 같은 (agent, x, y, layer)를 나중에 붙인 레벨이 바꾼다(UE). 앞 tile은 떼지 않고 쌓아 두고, 나중 레벨을 떼면 앞 레벨이 아직 있으면 그 tile을 되돌린다 | UE는 겹친 레벨 하나를 떼면 구멍이 난다(차이 25) |
| ND22 | 미상주 tile | 이 World에서 레벨 데이터로 붙었다가 그 레벨과 함께 떨어지고 다른 tile로 채워지지 않은 좌표를 agent마다 기억한다. 경로·raycast가 그 좌표에 막히면 결과 표지 `needsStreaming`이다(5.7절). 한 번도 붙지 않은 레벨의 tile은 알 수 없다(World 단위 tile 목록은 CR22 World Partition) | 알 수 있는 것만 구분한다. 경계 volume 가장자리 tile의 열린 변은 미상주가 아니다 |
| ND23 | 실패한 빌드의 대기(L3) | 활성 모드가 아닐 때 전체 빌드가 실패하면 그 빌드가 비운 대기 좌표·dirty 영역을 되돌린다(성공한 agent만 비운다) | 실패 뒤 이전 navmesh가 옛 tile을 조용히 계속 쓰지 않는다(4.10절 L3 — NV5 전에 정함) |

## 5.3 데이터 형식 `NavLevelData`

little endian byte. 쓰고 읽는 함수는 Navigation 공개 헤더 `Navigation/NavLevelData.h`, 형식 세부는 비공개다.

| 칸 | 형식 | 내용 |
|---|---|---|
| magic | 4 byte | `RNLD` |
| formatVersion | uint32 | `NavLevelDataVersion`(1) — 다르면 `UnsupportedVersion` |
| detourVersion | uint32 | `DT_NAVMESH_VERSION` — 다르면 `UnsupportedVersion` |
| layoutKey | uint32 | Detour 배치 표지(`sizeof(dtPolyRef)`·`DT_VERTS_PER_POLYGON`·`DT_POLY_BITS`를 묶은 값) — 다르면 `UnsupportedVersion` |
| agentCount | uint32 | ≤ `NavMaxSupportedAgents`(32) |
| agent마다 | | 아래 |
| — name | uint32 길이 + UTF-8 | agent 이름(`NavAgentConfig::name` — 빈 이름은 기본 agent) |
| — fingerprint | 32 byte | 빌드 지문(ND17) |
| — origin | double × 3 | 만든 navmesh 원점(cm, World 축) |
| — tileWidth | float | tile 폭(cm) — 지문이 같으면 같다(손상 검사) |
| — tileCount | uint32 | ≤ `NavMaxTiles` |
| — tile마다 | | x·y·layer(int32 × 3), byteCount(uint32 ≤ `NavMaxTileBytes`), Detour tile 데이터(link 영역·`firstLink` 0 — `AppendTileBytes`와 같은 정규형) |

- 정렬: agent는 설정 순서, tile은 (y, x, layer) 순서다. 같은 navmesh·같은 레벨이면 같은 byte다(결정적).
- 읽기 검사: 길이 넘침·남는 byte·정렬 어긋남·같은 좌표 둘·tile header(magic·판·x·y·layer가 칸과 같음·data 크기가 header 계산과 같음)가 틀리면 `CorruptData`다. Detour `addTile`이 받기 전에 Rocks가 header로 크기를 다시 계산한다(손상 byte가 Detour 안 넘침을 만들지 않게).
- 상한: 한 레벨 데이터는 `NavMaxLevelDataBytes`(1 GiB — `MaxLevelBodyBytes`와 같은 값) 안이다. 넘으면 쓰기 `CapacityExceeded`, 읽기 `CorruptData`.

공개 함수(Navigation):

```cpp
// navmesh에서 boxes(거르기 상자 — 레벨 경계 volume)에 걸친 tile을 agent 하나의 항목으로 out에 더한다.
Result<void> AppendLevelNavigationAgent(const NavMesh& navMesh, StringView agentName,
                                         Span<const Box<double>> boxes, NavLevelDataWriter& out) noexcept;
// byte를 검사해 agent별 보기로 연다(복사하지 않는다 — byte가 살아 있는 동안).
Result<NavLevelDataView> OpenLevelNavigationData(Span<const uint8> bytes) noexcept;
// 빌드 지문(ND17).
ContentHash NavBuildFingerprint(const NavAgentSettings&, const NavMeshGenerationSettings&,
                                const NavAreaTable&) noexcept;
```

## 5.4 World 접점

World는 형식을 모른다(byte만 넘긴다).

- `LevelAdoptOptions::navigationData`(`Array<uint8>` — 비면 없음). 레벨 로더가 채운다.
- `NavigationSystem` 새 가상 함수(기본은 아무것도 하지 않음):
  - `OnLevelAdopting(ObjectHandle level, Span<const uint8> data)` — `AdoptLevel`이 Actor를 등록하기 전에 부른다(data가 비어도 부른다).
  - `OnLevelAdopted(ObjectHandle level)` — 등록이 끝난 뒤(편입 실패로 Level을 되돌리면 대신 `OnLevelRemoving`).
  - `OnLevelRemoving(ObjectHandle level)` — `DestroyLevel` 요청이 Actor 해제를 시작하기 전.
  - `Result<void> ExportLevelData(ObjectHandle level, Array<uint8>& out)` — 편집기 저장이 부른다. 기본은 `Unsupported`.
- 편입 사이(`OnLevelAdopting`–`OnLevelAdopted`)와 떼는 중의 등록·해제 통지는 색인만 고치고, 그 레벨 데이터가 덮은 tile은 dirty로 쌓지 않는다(데이터가 이미 그 형상으로 지은 tile이다). 덮지 않은 tile은 평소대로다.

## 5.5 subsystem 동작(NV5a)

- **붙이기**(`OnLevelAdopting`, ND19 조건일 때): byte를 열고 agent마다 이름으로 설정 agent를 찾는다(없으면 Warning 뒤 건너뜀). 지문이 다르면 Warning("…was built with different navigation settings; rebuild the level's navigation data") 뒤 건너뛴다. navmesh가 없으면 데이터 원점·설정으로 빈 navmesh를 만든다(tile 자리 = 붙일 tile 수 × `NavTilePoolHeadroom`). 자리가 모자라면 두 배로 키운 navmesh로 옮긴다(tile을 떼어 새 navmesh에 붙인다 — poly ref가 바뀌므로 navmesh 판을 올린다, 상한 `NavMaxTiles`를 넘으면 Warning 뒤 남은 tile을 버린다).
- **재배치**: 데이터 원점 ≠ navmesh 원점이면 tile마다 header x·y를 X·Y 차이 / tile 폭만큼, header bmin·bmax·정점·detail 정점·off-mesh 끝점을 Recast 축 차이만큼 옮긴다(BV tree는 header bmin 기준 양자화라 그대로). 차이가 정수배가 아니거나 옮긴 범위가 2²² cm를 넘으면 그 agent 데이터를 Warning 뒤 버린다.
- **기록**: 레벨마다 붙인 (agent, x, y, layer) 목록, 좌표마다 붙인 레벨 쌓기(맨 위가 navmesh에 있는 tile, 아래는 떼어 둔 tile byte).
- **떼기**(`OnLevelRemoving`): 그 레벨이 맨 위인 좌표는 tile을 지우고 아래 레벨 tile이 있으면 다시 붙인다. 맨 위가 아니면 쌓기에서만 뺀다. 남은 tile이 없는 좌표는 미상주 집합(ND22)에 넣는다. 붙이면 미상주 집합에서 뺀다.
- **시작 빌드**(ND20): 첫 빌드 때 붙은 데이터가 있으면 형상 빌드 없이 `built_`가 된다. 데이터 없는 Static World는 지금과 같다. 형상으로 지은 뒤 붙는 데이터는 같은 좌표를 바꾼다(원래 tile은 쌓기 맨 아래 "형상" 항목 — 떼면 되돌린다).
- **질의 판**: 붙이기·떼기는 navmesh 판(`version`)을 올린다(경로 무효화 통지는 NV6).
- **비용**: 붙이기는 Game 스레드에서 tile byte 복사·검사·`addTile`이다. NV5a에서 1만 tile을 재어 기록하고, 크면 검사를 로더 worker 단계로 옮긴다.

## 5.6 저장·쿠킹·로드(NV5b)

- `LevelAsset` 새 필드: `navigationData`(`BulkDataRef`), `navigationCodec`(`WorldBodyCodec`), `navigationRawBytes`(`uint64`). 새 필드마다 `ids add --field`.
- **편집기 저장**: `SaveLevel`이 `ExportLevelData`를 부른다. navigation system이 없거나 navmesh가 아직 없으면 빈 데이터다(Info). 그 레벨 tile 가운데 대기·짓는 중 좌표가 있으면 Warning("navigation data of level … is saved with {Count} tiles still pending")과 함께 지금 tile을 저장한다(UE도 지금 navmesh를 저장한다). 패키지 안 bulk(Zstd)다.
- **쿠킹**: byte를 그대로 옮기고 배치·codec은 본문 규칙이다(sidecar면 Zstd frame, `navigationRawBytes`). 쿠킹 때 지문 검사(지금 프로젝트 설정과 달라 출시본에서 버려질 데이터를 쿠킹 Warning으로)는 NV5b에 넣는다 — LevelAssetsEditor가 Navigation에 의존한다(Developer → Runtime).
- **로드**: `LevelLoader`가 본문과 함께 `navigationData`를 읽어(sidecar 비동기 읽기·`DecodeWorldBodyBytes`와 같은 푸는 함수) `LevelAdoptOptions::navigationData`로 넘긴다. 손상은 navigation 데이터만 버리고(Warning) 레벨 편입은 계속한다 — navmesh 없는 레벨이 레벨 자체를 막지 않는다.
- 레벨 `UnloadLevel`·`DestroyLevel`은 World가 `OnLevelRemoving`을 부른다(5.4절).

## 5.7 미상주 tile 결과(NV5c)

- `NavPathResult`·`NavRaycastResult`에 `needsStreaming`(bool)을 더한다(World `World/Navigation/` — ND7).
- 경로: 끝점 투영이 실패했고 끝점의 tile 좌표가 미상주 집합에 있으면 `Fail` + `needsStreaming`. 부분 경로(또는 `Fail`)이면 탐색이 닫은 node의 다각형 가운데 바깥 변(`DT_EXT_LINK`)에 link가 없고 그 변 너머 tile 좌표가 미상주인 것이 있으면 `needsStreaming`이다(node pool 안만 — 비용은 실패·부분 경로 때만).
- raycast: 막힌 변이 link 없는 바깥 변이고 너머 좌표가 미상주면 `needsStreaming`.
- 투영·임의 점은 그대로다(`Result` 오류 코드를 늘리지 않는다).
- Blocked(EIP)는 NV6 경로 무효화와 함께 본다.

## 5.8 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| NV5a0 | ND23 — 실패한 전체 빌드의 대기·dirty 되돌리기 | NV4c |
| NV5a | `NavLevelData` 쓰기·열기·지문, World 접점(5.4절), subsystem 붙이기·떼기·재배치·쌓기·시작 빌드(5.5절) | NV5a0 |
| NV5b | `LevelAsset` 필드, `SaveLevel` 내보내기, 쿠킹 옮기기·지문 Warning, `LevelLoader` 읽기·넘기기 | NV5a, 레벨 패키지 LP3–LP5 |
| NV5c | 미상주 집합·`needsStreaming`(5.7절) | NV5a |
| NV5d | `DynamicModifiersOnly` 레벨 데이터: 데이터 tile을 다시 지어야 할 때 그 tile 형상을 그때 World에서 모아 고정(형상 고정 시점이 "처음 다시 지을 때" — 차이 26) | NV5a |

## 5.9 시험

- NV5a0: 경계 밖 실패 빌드 뒤 dirty 좌표가 남고 다음 성공 빌드에 다시 지어진다.
- NV5a 형식: 쓰기 → 열기 왕복(agent·원점·tile byte 같음), 두 번 쓰기 byte 같음, 모든 위치 byte 변이(실패는 `CorruptData`·`UnsupportedVersion`, Fatal 없음), 남는 byte·짧은 byte·같은 좌표 둘·header 크기 어긋남, 상한 경계, 할당 실패 주입.
- NV5a World: 편집 World에서 지은 레벨 데이터를 Game World(Static)의 같은 레벨 편입에 넘기면 형상 빌드 없이(`TileRebuildCount` 0) 경로·투영이 형상 빌드 결과와 같다. 지문 다름(agent 설정·area 표 하나 바꿈)은 그 agent만 버림·Warning. 모르는 agent 이름. 다른 원점(경계를 tile 폭 정수배 옮긴 다른 레벨)의 재배치 뒤 경로가 같은 원점 결과와 같다. 겹친 두 레벨: 나중 레벨이 바꾸고, 떼면 앞 tile이 돌아온다. 떼기 뒤 tile 없음. 편입 중 등록 통지가 dirty를 쌓지 않음(Dynamic이 아닌 방식이라 색인 없는 Static은 해당 없음 — NV5d에서 본다). tile 자리 키우기(작은 자리에서 시작). Dynamic·활성 모드·Editor는 데이터를 쓰지 않음(Debug). 데이터 없는 Static은 지금처럼 형상 빌드.
- NV5b: 저장 → 쿠킹 → 로드 → 편입에서 navmesh가 편집 World와 같다. sidecar·패키지 안 둘 다. 손상 navigation byte는 Warning 뒤 레벨만 편입. 대기 tile이 있는 저장 Warning. 쿠킹 지문 Warning. 언로드 뒤 tile 없음.
- NV5c: 두 레벨 중 하나를 떼면 그쪽 끝점 경로가 `needsStreaming`, 경계 가장자리 너머 끝점은 표지 없음, raycast 같음, 다시 붙이면 표지 없이 경로.

## 5.10 UE와 다른 점(이어서 — 4.4절)

25. 겹친 tile은 쌓아 두고 나중 레벨을 떼면 앞 tile을 되돌린다(ND21). UE는 구멍이 난다.
26. `DynamicModifiersOnly` 레벨 데이터 tile을 다시 지을 때 형상은 그때의 World에서 모은다(NV5d). UE는 tile cache layer를 함께 저장한다.
27. 영구 레벨 navmesh Actor가 없다. 모든 레벨이 자기 경계의 tile을 담는다(ND14). `Dynamic` World는 저장 tile을 쓰지 않는다 — UE는 영구 레벨 tile은 Dynamic에서도 읽는다.
28. 미상주 tile 표지(ND22)는 UE에 없다.
