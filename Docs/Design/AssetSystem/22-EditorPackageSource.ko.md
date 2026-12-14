## 22. 에디터 패키지 원천 — SP-AS5

개정 11(2026-12-15, 설계 — 리뷰 3차 반영 확정 뒤 SP-AS6 요청 MAS14 반영, AS5a 구현 리뷰 반영, AS5b 세부, AS5c 세부, AS5d 세부, AS5d2 세부, AS5d2b 구현 맞춤). Rocks Strata 선행 SP-AS5([08장](../RocksStrata/08-Prerequisites.ko.md), [35장](../RocksStrata/35-Tryout.ko.md) STD177, [37장](../RocksStrata/37-LevelViewport.ko.md) 37.8절)를 정한다.

요청:
- 에디터 프로세스의 `AssetManager`가 쿠킹 결과 없이 프로젝트·`/Engine` 에디터 패키지의 에셋을 읽는다. EditorOnly는 빠진다.
- 셸의 레벨 viewport와 Tryout Engine이 같은 원천을 쓴다(37.8절).
- 렌더가 바로 쓸 파생 데이터(텍스처 mip·메시 버퍼·머티리얼 셰이더)를 주는지 확인하고, 주지 못하는 것은 새 선행으로 나눈다.

### 22.1 UE 5.8 확인 사실

경로는 `Engine/Source` 기준이다.
- **PIE는 에디터가 읽은 UObject를 그대로 쓴다.** 에셋을 다시 읽거나 쿠킹하지 않는다([35장](../RocksStrata/35-Tryout.ko.md) 35.1절).
- **에디터 파생 데이터는 로드 때 만든다.**
  - 텍스처: `UTexture::PostLoad`(`Runtime/Engine/Private/Texture.cpp:1292`)에서 시작해 `BeginCachePlatformData`가 DDC에서 찾거나 빌드한다(`TextureDerivedData.cpp:3846`).
  - 비동기 텍스처 컴파일이 켜져 있으면(`Texture2D.cpp:658–664`, `TextureCompiler.cpp:253` `IsAsyncCompilationAllowed`) 빌드는 뒤에서 하고 그동안 기본 텍스처를 쓴다.
  - 머티리얼: 셰이더 맵을 셰이더 컴파일 관리자로 만들고, 필요하면 `FinishCompilation`으로 기다린다(`Runtime/Engine/Private/Materials/MaterialShared.cpp:914–924`).
- **cook-on-the-fly**: 게임 프로세스가 패키지를 요청하면 에디터 쪽 서버가 그때 쿠킹한다.
  - 플랫폼 문맥 `RequestCook`이 `FCookPackageRequest{PlatformName, Filename}`을 큐에 넣는다(`Editor/UnrealEd/Private/Cooker/IoStoreCookOnTheFlyRequestManager.cpp:251`).
  - 네트워크 요청 처리는 `HandleCookPackageRequest`다(같은 파일 `:647`).
  - IoStore 방식은 결과를 Zen 저장소 writer로 쓴다(`:29·516`).

### 22.2 Rocks 사정

- Rocks 런타임 에셋 객체는 쿠킹한 꼴이다. 같은 타입에서 EditorOnly 필드를 빼고, 처리기(`CookProcessor`)가 파생 칸(텍스처 mip·메시 버퍼 등)을 채운 것이다(10절). 에디터 패키지를 그대로 읽어 EditorOnly만 빼면 파생 칸이 빈다.
- 쿠커는 이미 에셋 단위로 돈다:
  - `ComputeCookTargets`는 부분 쿠킹 인자를 받는다.
  - `ComputeCookKeys`·`PlanCookReuse`·`CookPackages`는 출력 sink와 재사용 표지를 받는다.
  - 처리기는 너겟 캐시를 쓴다(9절).
- 로더와 AssetManager는 Initialize 때 받은 쿠킹 매니페스트를 그대로 쓴다. 항목을 배열 위치 번호로 가리킨다:
  - 로더: `AssetLoaderInternal.h`, `AssetLoaderResolve.cpp`, worker의 `job->manifest`
  - AssetManager: `entryPackage`, 티켓·패키지의 `entry` 번호, PrimaryAsset 조회
  - 그래서 항목을 덧붙일 수 없다.
- 쿠킹 패키지·sidecar 경로는 내용 주소다(이름에 SHA가 든다 — `CookedManifest.h` `AppendCookedPackagePath`). 바뀐 내용은 늘 새 파일이다.
- Engine은 저마다 `TypeRegistry`·`NamePool`을 소유하고, 에셋 Registry는 그 Engine의 이름 pool을 같이 쓴다(11.8절 — Name 값을 World로 다시 intern하지 않고 옮긴다).

### 22.3 결정

| ID | 결정 | 근거·버린 대안 |
|---|---|---|
| EPS1 | **에디터 원천은 프로세스 안 cook-on-the-fly다.** 요청한 에셋의 Hard 폐포를 처리기로 쿠킹하고, 그 결과를 기존 로더가 쿠킹 패키지로 읽는다 | 같은 프로필·설정으로 쿠킹한 결과와 같은 byte·같은 객체다(Tryout이 쿠킹 게임과 같은 경로로 읽는다. 원천 프로필은 셸 장치 backend로 줄인 것이라 게임 프로필과 다르다 — EPS11). 처리기·너겟 캐시를 그대로 쓴다. 버린 대안: (a) 에디터 패키지를 에셋 Registry로 읽고 EditorOnly만 빼기 — 파생 칸이 빈다. UE처럼 로드 때 채우려면 타입마다 처리기와 같은 일을 둘째 경로로 해야 한다. (b) Tryout 전에 프로젝트 전체 쿠킹 — STD177이 금한다 |
| EPS2 | **원천은 디스크 상태를 읽는다.** 원천 전용 `EditorPackageSet`(자기 Registry — 셸과 다른 `registryContext`, 저장하지 않음)을 두고 셸의 `AssetIndex`·`ProjectLayout`을 함께 쓴다 | `CookPackages`는 dirty 패키지가 있으면 Busy다(`CookRun.cpp`). 셸 집합은 편집 중이라 dirty가 흔하다. 저장하지 않은 편집이 보이지 않는 것은 35.6절 한계와 같다 |
| EPS3 | **쿠킹 결과는 원천 쿠킹 루트에 파일로 쓴다**: `<Saved>/EditorCooked/<프로파일>/`(프로젝트가 없으면 엔진 Saved). 게시는 기존 게시기 규칙(내용 주소 이름으로 옮기기, 같은 이름이면 크기·SHA 대조 뒤 임시 파일 삭제)이다. 로더·sidecar 스트리밍은 기존 파일 경로를 그대로 쓴다 | 메모리 저장소는 sidecar·선택 sidecar 범위 읽기(20·21장)를 새로 만들어야 한다. 내용 주소라 열린 파일을 덮어쓰지 않는다. 다음 실행에서 다시 쓴다. 게임 쿠킹 루트(`Saved/Cooked`)와 섞지 않는다 |
| EPS4 | **매니페스트 항목은 AssetManager를 거쳐 덧붙인다**(`AssetManager::AddEntries` — 로더 표와 AssetManager 표를 한 묶음으로 늘린다). 로더는 칸 번호 → 항목 포인터 표(덧붙인 항목은 하나씩 할당해 소유 — 주소 고정)와 id 색인을 둔다. 같은 id를 바꾸면 같은 칸을 덮는다(번호 불변) | `Loader()`로 상태를 바꾸면 계약 위반이다(11.7절 1). 둘 중 하나만 늘면 번호가 어긋난다. 원천은 처음에 모든 항목을 알 수 없다(크기·SHA·의존은 쿠킹해야 안다) |
| EPS5 | **준비 단계는 AssetManager에 둔다.** 설정의 `AssetPackagePreparer*`(AssetRuntime 인터페이스)가 있으면, 상주·진행 중이 아닌 에셋 요청은 준비(쿠킹·항목 추가)를 지난 뒤 로더 요청이 된다. Game 스레드 Pump에서 한다 | AssetRuntime이 AssetCooker(Developer)에 의존하지 않는다. 티켓·callback·scope 계약(11.7절)은 그대로이고 상태 Preparing 하나를 더한다 |
| EPS6 | **준비 단위는 요청 에셋의 Hard(+bundle) 폐포 전체다.** 요청마다 대상·키를 다시 계산하고, 재사용은 `PlanCookReuse`로 정한다. 폐포의 의존 목록은 셸 `AssetIndex`가 최신이라는 전제다(셸 색인 감시 `AssetIndexWatch`가 저장·바깥 변경을 Refresh한다) | cookKey가 에디터 패키지 콘텐츠 해시와 Hard SCC 전파를 담으므로(10절, `CookKeys.cpp`) 저장된 변경은 다음 준비에서 저절로 보인다. 대상에서 known을 빼면 전파가 끊겨 참조자를 다시 쿠킹하지 않는다(버린 안) |
| EPS7 | **대상 계산에 원천 모드를 둔다**(`CookTargetRequest::mode = CookTargetMode::EditorSource`) | 게임 쿠킹 규칙 가운데 원천에 맞지 않는 것이 있다. 22.4절 3 |
| EPS8 | **공유하는 것은 원천(준비자·쿠킹 캐시) 하나이고, AssetManager는 Engine마다다.** 셸이 `EditorAssetSource`를 만들어 호스트 서비스(`EditorAssetSourceService`)로 올린다. 그 서비스가 있으면 각 Engine의 EngineAssets가 자기 AssetManager를 원천 모드로 만든다(빈 매니페스트 + 준비자 + 원천 쿠킹 루트). 셸 viewport도 자기 AssetManager를 원천 모드로 만든다 | Engine마다 `TypeRegistry`·`NamePool`이 따로이고 에셋 Registry는 그 pool을 쓴다(22.2절). AssetManager 하나를 나누면 Tryout World와 에셋의 Name 비교·태그 조회가 틀린다. 쿠킹은 한 번이고(디스크 캐시), 같은 에셋을 셸과 Tryout이 각자 읽어 메모리는 두 벌이다(한계 22.6) |
| EPS9 | **머티리얼 셰이더는 SP-AS5 범위 밖이다.** 새 선행 SP-AS6(개발 머티리얼 셰이더 공급 — 머티리얼·렌더 세션)으로 나눈다 | 머티리얼 셰이더는 패키지가 아니라 비에셋 산출물(`Project` 셰이더 라이브러리, 10.3절)이다. 엔진 셰이더의 `DevelopmentShaderProvider`처럼 개발 빌드에서 요청 때 컴파일하는 공급자가 맞다. 셰이더 구현은 이 세션 몫이 아니다 |
| EPS10 | **첫 판의 준비는 Game 스레드 동기 쿠킹이다.** 셸 프레임마다 원천 `Tick`이 준비 하나(그 폐포 전체)를 Engine 프레임 밖에서 쿠킹한다(`LoadBlocking`은 그 자리에서 쿠킹한다). 준비 thread(비동기)는 같은 마일스톤의 마지막 단계 AS5f다 | `CookPackages`는 예산·재개가 없는 한 번 호출이다. 원천 집합의 Registry는 따로 둘 수 있지만, 셸 `AssetIndex`를 다른 스레드에서 읽으려면 색인 스냅숏·잠금 설계가 먼저다(AS5f 설계에서 정한다). UE는 텍스처를 뒤에서 빌드하고 기본 텍스처를 쓰지만 Rocks는 조용한 대체를 하지 않는다 |
| EPS11 | **원천은 SP-AS6에 준비 통지와 항목 변화를 내놓는다**(MaterialSystem 16절 MAS14, 11.6절). 원천의 쿠킹 설정은 렌더 경로 전체이고, 원천 프로필의 backend는 셸 렌더 장치 backend로 줄이며 그 형식은 장치 형식이다(22.4절 5 "SP-AS6 연결"). 통지 문맥은 원천이 쿠킹에 쓴 값 그대로다 | 머티리얼 셰이더 묶음 원천은 쿠킹과 같은 입력(프로필·`CookSettings`·에디터 패키지 집합·`AssetIndex`)으로 묶음을 만든다(MS3g). 머티리얼 처리기도 패키지를 만들 때 프로필 `shaderFormats`를 읽는다(`MaterialCookProcessor.cpp`). 통지 문맥만 바꾸면 패키지·cookKey 입력과 묶음 입력이 어긋난다. 그래서 쿠킹 프로필·설정 자체를 바꾼다. 렌더 경로 전체는 기본 머티리얼 완결 검사(MaterialSystem 11.6절 MDS3)에 필요하다. 장치를 바꾸면 프로필 해시가 달라져 기록을 버린다(한계 22.6) |

### 22.4 구조

**1. AssetRuntime — 로더 항목 표(EPS4).**
- 로더 표는 칸 번호 → 항목 포인터다. Initialize 때는 빌린 매니페스트 항목을 가리키고(주소 고정), 덧붙이거나 바꾼 항목은 로더가 항목마다 따로 할당해 소유한다. 그래서 표가 늘어도 항목 주소와 번호가 바뀌지 않는다. worker job은 항목 포인터를 받는다.
  - 칸마다 소유 표시(소유 포인터가 있는지)를 둔다. 빌린 칸을 덮거나 빼면 포인터만 바꾸고 해제하지 않는다.
  - 덮이거나 빠진 소유 항목은 `CommitAddEntries`에서 해제한다. 그때 그 항목을 쥔 곳이 없다: 바꿀 수 있는 칸(아래 Free)은 공개·진행 중 단위·남은 작업이 없다.
- id 색인(해시)이 `CookedManifest::Find`(이진 탐색)를 대신한다. Hard 의존 해석·`Request`·`AssetType`·`FindPackage`·퇴출이 이것을 쓴다. 경로 힌트 색인도 항목 추가·바꾸기·빼기에 맞춰 고친다.
- `AssetLoader::AddEntries(Span<const CookedManifestEntry> add, Span<const AssetId> remove)`는 AssetManager만 부른다(Game 스레드, 콜백 밖 — 안이면 `WrongContext`).
  - 각 항목은 `ValidateCookedManifest`의 항목 규칙을 지킨다.
  - Hard 의존·bundle 구성원은 표(빼는 것 제외)나 같은 묶음에 있어야 한다(`InvalidArgument`).
  - 같은 id가 있으면 그 칸을 덮는다. 다만 지금 항목과 같은 항목(cookKey·크기·SHA·sidecar·의존·flags·bundle이 모두 같음)은 아무것도 하지 않는다(상주 중이어도 된다).
  - remove는 칸을 빈 칸(tombstone — 번호 유지, 조회는 `NotFound`)으로 만든다. id 색인은 그 칸을 기억해 같은 id를 다시 더하면 그 칸을 쓴다. remove할 id가 표에 없거나 빈 칸이면 `NotFound`, remove의 null id, add와 remove에 같은 id가 있거나 한 목록에 두 번이면 `InvalidArgument`다.
  - 덮거나 빼는 id가 바꿀 수 없으면 묶음 전체가 `Busy`다. 바꿀 수 없는 경우: 공개됨(퇴출 전), 진행 중 단위에 있음(Pending·PostLoading 포함), 그 항목의 작업이 아직 IO·worker에 있음(버린 단위의 작업이 끝나기 전 — worker가 항목 포인터를 읽는다). 퇴출(Retired) 칸은 바꿀 수 있다.
  - 남는 항목(묶음·remove 밖)의 Hard·bundle 대상이 remove에 있으면 `InvalidArgument`다(Hard 대상은 표에 있다는 불변식). 검사는 remove가 있을 때만 표 전체 항목의 Hard·bundle 대상을 훑는다(비용 O(전체 의존 수)). remove는 지움·옮김 때뿐이라 드물고, 역방향 색인은 Initialize 비용과 메모리를 늘리므로 두지 않는다.
  - 경로 키가 다른 id와 겹치면 `AlreadyExists`다(빼는 것과는 겹쳐도 된다).
  - 오류면 아무것도 바뀌지 않는다. 할당은 모두 바꾸기 전에 잡는다. 로더 쪽은 두 단계다: `PrepareAddEntries`(검증·항목 깊은 복사·id·경로 색인 용량을 모두 잡아 로더 안에 준비 묶음 하나로 둔다)와 `CommitAddEntries`(실패 없음)·`AbandonAddEntries`(준비 묶음 버림). `AssetIndex`의 `PrepareRefresh`·`CommitRefresh`와 같은 꼴이다. 준비 묶음이 있는 동안 상태를 바꾸는 다른 로더 호출(`PrepareAddEntries` 다시 부르기 포함)은 계약 위반이라 `platform::Fatal`이다(죽음 시험). 지금 AssetManager 순서(아래)는 Prepare 뒤에 실패 단계가 없어 `AbandonAddEntries`를 부르지 않는다. 시험과, 나중에 Prepare 뒤 실패 단계가 생길 때 쓴다.
  - 오류 판정 순서: 문맥(초기화 전 `InvalidArgument`·`WrongThread`·`WrongContext`·`ShuttingDown`) → 항목 규칙·중복·remove 대상(`InvalidArgument`·`NotFound`) → 같은 항목 걸러내기(상주 중이어도 무동작) → `Busy` → Hard·bundle 대상과 remove 불변식(`InvalidArgument`) → 경로 충돌(`AlreadyExists`) → 확정용 할당. 실패 진단은 `AssetDiagnostic`(asset = 그 항목, related = 대상)이다. `Busy` 진단의 detail은 그 칸의 `AssetEntryReplaceState` 값(Held·Draining)이다.
  - 판정에 쓰는 임시 메모리(항목 키 byte, 정렬한 id 목록, 바뀌는 항목 목록, 묶음 키 순서)의 할당 실패는 그 판정 자리에서 그 오류이고 뒤 판정은 하지 않는다. 그래서 할당 실패 주입에서는 뒤 단계의 `Busy`·`InvalidArgument`·`AlreadyExists` 대신 `OutOfMemory`가 나올 수 있다. 위 순서의 마지막 "확정용 할당"은 항목 깊은 복사·키 byte·표 용량이다.
  - remove가 있는 준비가 표를 훑은 횟수는 `AssetLoaderSnapshot::entryInvariantScans`다(도구·시험 — remove가 없으면 늘지 않는다).
  - 해석기가 빈 칸을 만나면 그 요청은 `MissingDependency`로 실패한다(방어 — 불변식이 지켜지면 닿지 않는다).
- `AssetEntryReplaceState AssetLoader::EntryReplaceState(AssetId)`: 위 Busy 판정을 바꾸지 않고 본다. 값은 셋이다.
  - `Free`: 표에 없거나 빈 칸이거나 바꿀 수 있다.
  - `Held`: 공개(퇴출 전)이거나 진행 중 단위에 있다. 바뀌지 않는다(넘기기에서 빼거나 Busy).
  - `Draining`: 버린 단위의 작업만 IO·worker에 남았다. 로더 Pump가 그 작업을 거두면 `Free`가 된다. 넘기기는 이 항목을 미룬다(22.4절 5).
  - `AddEntries`는 `Held`·`Draining` 모두 `Busy`다(worker가 항목 포인터를 읽는 동안 해제하지 않는다).
- 경로 키 조회는 기존 로더 `FindByPath`다(sink `FindEntryByPathKey`가 그것을 부른다).
- `MakeEditorSourceManifest(context, profile, settings, engineContent, out)`(AssetCooker): 빈 항목과 머리 칸을 만든다. 세 설정 해시는 `HashCookHeader`(AssetCooker `CookHeaderHashes.h`)로 계산한다. asset-cook도 이 함수로 요청 해시를 만들어 두 곳이 어긋나지 않는다. `profile`·`settings`는 22.4절 5 "원천 설정"의 원천 프로필·설정이다(호스트 프로필이 아니다). 머리 칸은 같은 프로필·설정으로 쿠킹할 때 쓰는 값과 같다. 로더가 패키지 Summary의 `profileId`·`profileSettings`·`cookerVersion`을 머리와 대조하기 때문이다(`CheckCookedPackageContents`):
  - `profileId`, `profileSettings`(`HashTargetProfile(원천 프로필)`), `cookerVersion`, `cookSettings` 해시, `engineContentSettings` 해시
  - `backends`·형식(원천 프로필 — 렌더러가 이 머리로 backend 표를 만든다)
  - artifact 없음
- **AssetManager.**
  - `AddEntries` 순서:
    1. AssetManager가 자기 표(`entryPackage` 등)의 용량을 잡는다.
    2. 로더 `PrepareAddEntries`를 부른다.
    3. 둘 다 성공하면 로더 `CommitAddEntries`를 부르고, AssetManager 표 크기를 할당 없이 늘린다.
    4. 2가 실패하면 1에서 잡은 용량만 남고 바뀐 것은 없다.
  - 바꾼 칸의 AssetManager 기록은 비어 있다. 바꿀 수 있는 칸은 상주가 아니고, Discard가 `entryPackage`를 지운다(`AssetManagerUnits.cpp` Discarding 처리).
  - 항목은 `AddEntries`로만 바꾼다. `Loader()`로 로더 표만 바꾸면 AssetManager 진입점(`Pump`·요청 시작·`RunWhenReady`·`AcquireResidentLease`)이 로더 칸 수와 `entryPackage` 크기가 다름을 보고 `platform::Fatal`이다(경계 밖 접근 전에 — 계약 위반, 죽음 시험).

**2. AssetRuntime — 준비자(EPS5).**

```cpp
struct AssetPrepareHandle { uint32 index = 0; uint32 generation = 0; };
// handle의 상태다. Ready = 그 handle의 client sink로 넘기기를 마침(또는 같은 항목이라 넘길 것
// 없음, 또는 handle 에셋이 Held라 지금 항목으로 진행). 쿠킹이 끝났어도 넘기기 전·Draining 미룸
// 동안은 Pending이다(기록의 쿠킹 끝 — OnPrepared — 과 다르다).
enum class AssetPrepareState : uint8 { Pending, Ready, Failed };
struct AssetPrepareStatus { AssetPrepareState state; ErrorCode error; AssetDiagnostic diagnostic; };
// PrimaryAsset 판정(CookSettings 규칙)과 bundle(색인의 bundle 태그 `Bundle.<이름>` = 구성원 —
// 쿠킹 없이 안다)이다. 구성원은 쿠킹하면 매니페스트 bundle과 같다.
struct AssetPrimaryBundle { String name; Array<AssetId> members; };
struct AssetPrimaryInfo { bool primary = false; Array<AssetPrimaryBundle> bundles; };
// AssetManager가 준비자에게 내놓는 창이다(로더를 직접 만지지 않는다).
class AssetEntrySink {
public:
    virtual Result<void> AddEntries(Span<const CookedManifestEntry> add, Span<const AssetId> remove) noexcept = 0;
    // 로더 EntryReplaceState와 같다(Free·Held·Draining — 22.4절 1).
    virtual AssetEntryReplaceState EntryReplaceState(AssetId asset) const noexcept = 0;
    // 그 칸의 지금 항목이다(없거나 빈 칸이면 null — 같은 항목 판정·Warning에 쓴다).
    virtual const CookedManifestEntry* FindEntry(AssetId asset) const noexcept = 0;
    virtual AssetId FindEntryByPathKey(StringView path) const noexcept = 0;
};
// Pump의 일이다: 넘기기만(AssetManager Pump), 또는 쿠킹까지(LoadBlocking 호출 자리 — 프레임 안일 수 있다).
enum class AssetPrepareWork : uint8 { Deliver, CookAndDeliver };

class AssetPackagePreparer {
public:
    // asset을 준비한다. 색인에 없으면 NotFound, EditorOnly 클래스면 InvalidArgument(동기 — 기존
    // RequestAsset 동기 오류 계약과 같다). 아직 쿠킹하지 않은(Pending) 기록 중 그 폐포(색인의 Hard·
    // bundle 구성원 — Begin 때 계산)에 asset이 든 것이 있으면 그것을 함께 쓴다(PrimaryAsset 구성원이
    // 대표 준비 하나로 끝난다). 끝난 기록에는 붙지 않는다(새 기록 — 그사이 저장한 변경을 놓치지
    // 않는다. 대부분 PlanCookReuse로 재사용되어 비용이 작다).
    virtual Result<AssetPrepareHandle> Begin(AssetId asset, LoadPriority priority) noexcept = 0;
    virtual AssetPrepareStatus Status(AssetPrepareHandle handle) const noexcept = 0;
    // 관심을 놓는다. 같은 기록을 기다리는 다른 handle이 있으면 준비는 계속된다.
    virtual void Release(AssetPrepareHandle handle) noexcept = 0;
    // 끝난 준비의 항목을 sink로 넘긴다(work가 CookAndDeliver면 기다리는 준비를 먼저 쿠킹한다).
    virtual Result<void> Pump(AssetEntrySink& sink, AssetPrepareWork work) noexcept = 0;
    // 로드 없이 읽는 조회다(원천 모드에서는 로더 표보다 먼저 본다 — 색인이 권위다).
    virtual Result<AssetId> FindByPath(StringView path) const noexcept = 0;
    virtual Result<TypeId> AssetType(AssetId asset) const noexcept = 0;
    // out은 호출자가 allocator로 만든다(실패하면 비운다). 색인에 없으면 NotFound.
    virtual Result<void> PrimaryInfo(AssetId asset, AssetPrimaryInfo& out) const noexcept = 0;
};
```

- `AssetEntrySink`는 `AddEntries`·`EntryReplaceState`·`FindEntry`·`FindEntryByPathKey`만 내놓는다. 준비자는 로더를 직접 만지지 않는다.
- sink `AddEntries`는 공개 `AssetManager::AddEntries`가 아니라 같은 순서(22.4절 1 AssetManager 1–4)의 내부 경로다. 준비자 `Pump` 동안 AssetManager의 콜백 중 표시가 서 있어 공개 함수는 `WrongContext`이기 때문이다. 그래서 listener 안의 공개 호출은 계속 `WrongContext`다.
- AssetManager:
  - 준비자는 `AssetManagerConfig::preparer`(빌림 — AssetManager보다 오래 산다)다.
  - 준비를 시작하는 때: `RequestAsset`·`LoadPrimaryAsset`·`RunWhenReady`·`LoadBlocking`의 대상이 로더 표에 있고 상주(`entryPackage` — Closing 포함)하거나 `EntryReplaceState`가 Held(공개·진행 중 단위)면 준비하지 않고 지금처럼 로더에 요청한다. 아니면(표에 없음·빈 칸·Free·Draining) `Begin`한다. 동기 오류는 그대로 돌려준다. 티켓은 Preparing이고 요청의 우선순위·취소 토큰을 기억한다.
  - Preparing 티켓은 상태가 Ready가 되면 준비 handle을 놓고 로더에 요청한다(그 뒤는 지금 티켓과 같다). 로더 요청이 동기로 실패하면 그 오류로 끝난다. 취소 토큰이 서면 `Cancelled`로 끝내고 준비 handle을 놓는다.
  - Pump 순서: (1) 해제 큐 다음에 (1a) 준비자 `Pump(sink, Deliver)`를 콜백 중 표시를 세운 채 부르고, (1b) Preparing 티켓을 진행한다(Ready → 로더 요청, Failed → 끝, 취소). 그래서 Ready가 된 티켓은 (2) 로더 Pump 전에 로더 요청이 된다(11.7절 4 순서의 나머지는 그대로). 준비자 `Pump`의 오류는 AssetManager `Pump`의 그 오류다.
  - `LoadBlocking`은 Preparing이면 `Pump(sink, CookAndDeliver)` → 티켓 진행을 되풀이한다. `CookAndDeliver`는 그 client의 Pending 준비를 모두 쿠킹하고 넘긴다(넘기기 미룸은 Draining뿐 — Held는 빼고, 경로 충돌은 고정점, 할당 실패는 Failed). 넘기기가 미뤄지면 로더 `WaitForCompletions`·`Pump`로 남은 작업을 거둔다. Draining 칸에는 IO·worker 작업이 있으므로 그 바퀴의 로더 완료는 1 이상이다. 그래서 한 바퀴에서 로더 완료가 0인데 대상 준비가 Pending이면 준비자 계약 위반이라 `platform::Fatal`이다. AS5f(준비 thread)에서 CookAndDeliver가 thread 결과를 기다리게 되면 이 판정을 그 설계에서 다시 정한다.
  - 준비자 `Pump`의 오류는 준비자 단위의 자원 실패뿐이다(준비 하나의 쿠킹·넘기기·할당 실패는 그 준비의 Failed다). 오류가 나도 AssetManager `Pump`의 나머지 단계는 돌고, 끝에 처음 오류를 돌려준다. `LoadBlocking`에서는 그 티켓이 그 오류로 끝난다.
  - Ready 티켓이 로더에 요청하기 전에 같은 넘기기의 다른 준비가 경로 충돌 전이로 그 에셋을 remove했으면 로더 요청은 동기 `NotFound`이고 티켓은 그 오류로 끝난다(규칙상 맞는 결과).
  - 경계: Closing 단위는 상주라 준비하지 않는다(되살림). Discarding 단위의 구성원은 `entryPackage`가 비고 로더 칸이 Free라 준비·덮기를 한다(11.7절 3·4의 Discarding 중 재요청과 같이 새 판을 로드하고 옛 판은 Discard를 마친다).
  - 준비 실패: 그 티켓의 callback에 그 오류다. `AssetDiagnostic`은 준비자가 채운 것(쿠킹 진단의 코드·asset·related)이다. Error 로그 한 줄도 남긴다.
  - 취소·scope Revoke·Shutdown은 Preparing 티켓도 지금 규칙대로 끝내고 `Release`한다.
  - `FindByPath`·`AssetType`은 준비자를 먼저 본다(지운 에셋·옮긴 경로의 낡은 항목을 돌려주지 않는다).
  - `LoadPrimaryAsset`·`EstimatePrimaryAsset`은 준비자가 있으면 PrimaryAsset 판정·bundle 이름·구성원을 `PrimaryInfo`로 찾는다(로더 표에 아직 없어도 된다). 대표와 구성원 티켓은 각자 위 규칙으로 준비한다.
  - `EstimatePrimaryAsset`은 대표·구성원 중 로더 표에 항목이 없는 것이 있으면 `NotReady`다(크기는 쿠킹해야 안다). 표에 있는 항목의 Hard 대상은 표에 있다(22.4절 1 불변식). Estimate는 준비를 시작하지 않는다 — 먼저 요청(`LoadPrimaryAsset`·`RequestAsset`)한다. 표의 항목이 디스크보다 옛 판이면 옛 크기다(한계).
  - `RunWhenReady`: 준비자가 있으면 로더 표에 없는 id도 받는다(없는 에셋은 `Begin`의 동기 `NotFound`). `NotReadyPolicy::Fail`은 상주가 아니면 `NotReady`다.
  - `LoadBlocking`의 준비 대기는 AssetManager가 센다: `AssetManagerSnapshot::prepareWaits`·`prepareWaitNanoseconds`(로더 시계). 로더 동기 대기 기록(11.6절 11)은 그 뒤 로더 대기만이다.
  - 상태 관측: `AssetManagerSnapshot::preparingTickets`(Preparing 티켓 수). 준비 기록(에셋·폐포 크기·쿠킹 수·걸린 시간)은 원천(`EditorAssetSource`)의 Describe가 싣는다(AS5d).
  - 조회 API: `AssetManager::FindByPath`·`AssetType`을 더한다. 준비자가 있으면 준비자 답이고, 없으면 로더 답이다. 오류: 초기화 전 `InvalidArgument`, `WrongThread`, Shutdown 뒤 `ShuttingDown`, 없으면 `NotFound`. EditorOnly 클래스 에셋도 `AssetType`은 색인 타입을 준다(조회 — 로드 요청만 `InvalidArgument`). 기존 `Loader().FindByPath` 호출자(asset-load-cooked)는 이것으로 바꾼다.
- 준비자가 없으면 지금과 같다(게임 실행 파일).

**3. AssetCooker — 원천 모드(EPS7).** `CookTargetMode::EditorSource`이면:
- 뿌리는 인자 에셋뿐이다. requiredAssets·alwaysCook·PrimaryAsset 규칙은 뿌리가 아니다.
- Hard 의존과 PrimaryAsset bundle 구성원을 게임 쿠킹과 같이 따라간다. PrimaryAsset 판정·bundle은 cookKey 입력이고 매니페스트 검증 대상이라 같게 둔다.
- Soft는 따라가지 않는다(로더가 Soft 대상을 로드하지 않는다 — 6.2절). 나중에 Soft 대상을 요청하면 그것이 새 준비다.
- 역방향 Build 넓히기를 하지 않는다. 원천은 요청한 폐포만 다룬다.
- `/Engine/Editor` 콘텐츠와 프로젝트 `neverCook`은 빼지 않는다. 에디터 프로세스는 그것을 쓴다(10.5절은 게임 쿠킹 규칙이다). 그래서 게임 쿠킹에서 Hard로 닿으면 `NeverCookReferenced` 오류인 대상이 원천 모드에서는 진단 없이 대상이 되고, 쿠킹 키·매니페스트에도 들어간다(원천의 제외 판정은 EditorOnly 클래스만 본다).
- EditorOnly 클래스 에셋은 뺀다. Hard·bundle로 닿거나 인자 뿌리면 `NeverCookReferenced` 오류다(런타임 꼴이 없다 — 게임 쿠킹의 인자 뿌리는 경고지만 원천은 그 에셋을 줄 수 없다).
  - 준비자 `Begin`은 색인으로 EditorOnly 클래스 에셋을 동기 `InvalidArgument`로 먼저 거른다(2). 그래서 인자 뿌리 오류는 `Begin` 뒤 색인이 바뀌어(클래스가 EditorOnly로 바뀜) 쿠킹에서 걸린 경우다. 그 준비는 `NeverCookReferenced` 진단으로 Failed다(`AssetDiagnostic`의 asset = 그 에셋). AS5c 시험은 대상 계산의 오류를, AS5d 시험은 준비가 Failed가 되는 것을 본다.
- 요청: `paths`가 비지 않아야 하고(뿌리가 인자뿐이다) `existing`은 null이다(재사용은 `PlanCookReuse` — 부분 쿠킹의 기존 매니페스트 뿌리·사라진 항목 판정을 하지 않는다). 인자는 에셋 경로뿐이다(준비자 `Begin`은 에셋 하나다 — 디렉터리 인자를 받으면 그 아래 EditorOnly 에셋 하나가 준비 전체를 실패시킨다). 아니면 `InvalidArgument`다. 인자 형식·없음·같은 경로 진단은 게임 부분 쿠킹과 같다(`InvalidPath`·`DuplicatePath` 오류).
- `removed`·`excluded`는 늘 비어 있다(Soft를 따라가지 않으므로 Soft로만 닿은 제외 대상도 없다).

**4. AssetCooker — 루트 종류.**
- `CookRootLock::Acquire`와 `AppendCookedRoot`·`CookPublisher`의 고정 이름 `Cooked`를 인자로 바꾼다: `CookRootKind { Unset, Game, EditorSource }`.
  - API: `AppendCookedRoot(out, saved, kind, profile)`, `CookRootLock::Acquire(allocator, saved, kind, profile, wait)`·`IsHeldFor(saved, kind, profile)`, `CookPublishConfig::rootKind`, 이름은 `CookRootDirectoryName(kind)`. 인자는 기본값 없이 늘 준다(종류를 잊고 게임 루트를 쓰지 않게). 구조체 칸의 기본값은 `Unset`이고 `CookPublisher::Begin`·`Acquire`·`AppendCookedRoot`가 `InvalidArgument`로 거부한다(모르는 값도 같다).
  - 같은 프로필의 두 종류 잠금은 서로 막지 않는다(다른 파일). `IsHeldFor`는 종류까지 대조한다(게시기가 다른 종류 루트의 잠금을 받지 않는다).
  - 폴더: `Cooked`, `EditorCooked`
  - 잠금 파일: `Locks/Cooked-<P>.lock`, `Locks/EditorCooked-<P>.lock`
- 잠금 순서는 그대로다: 에셋 DB 잠금 → 쿠킹 루트 잠금.
- 원천은 셸이 쥔 에셋 DB 잠금(`AssetDatabaseLock`) 안에서만 만든다. 설정에 잠금을 넘겨 쥐었음을 보인다(쥐지 않았으면 `InvalidArgument`).

**5. 새 Developer 모듈 `EditorAssetSource`**(`Engine/Source/Developer/EditorAssetSource` — 의존 AssetRuntime·AssetDatabase·AssetCooker·AssetNugget·TargetProfiles).

`class EditorAssetSource final`(원천 — 쿠킹 캐시·기록·`Tick`을 가진다. 준비자 `AssetPackagePreparer`는 AssetManager마다 만드는 client다, 아래 "client").

설정(모두 빌림):
- `TypeRegistry`·`AssetIndex`·`ProjectLayout`·`FileSystem`·`AssetDatabaseLock`
- `CookProcessorTable`·`AssetTypeHookTable`·`NuggetCache`·`WorkerScheduler`·scratch allocator
- 호스트 프로파일(`ReadHostTargetProfile`)·CookSettings·EngineContentSettings

Initialize(한 번 — 실패면 원천 없음):
- 원천 쿠킹 루트 잠금을 잡는다. 다른 프로세스가 쥐고 있으면 `Busy`와 Error 로그("Another process uses the editor cook cache {Root}")다.
- 원천 전용 `EditorPackageSet`을 만든다.
- `CookClassDefaultsTable`·`HashTypeTable`·프로파일 해시를 만든다. 그 뒤 타입이 바뀌면(모듈 적재) 원천을 다시 만든다(한계).
- 기록 파일 `EditorCookedManifest.rman`을 읽는다(매니페스트 형식). 머리가 지금 프로파일·설정·쿠커 버전과 다르면 버리고 Info 로그를 남긴다. 같으면 재사용 후보다.
- 기록이 가리키지 않는 쿠킹 루트 파일을 지운다(정리 — 아직 아무 AssetManager도 열지 않은 때다).

**client.** `EditorAssetSource::CreateClient()`가 AssetManager마다 client(`EditorAssetSourceClient` — `AssetPackagePreparer` 구현)를 만든다.
- AssetManager 설정에는 client를 넣는다.
- client마다 넘길 기록 큐를 둔다. 준비 기록(쿠킹 결과)은 원천에 하나이고, 그것을 기다린 client마다 넘길 표지를 둔다.
- 넘기기 전에 client가 그 기록의 handle을 모두 놓으면 그 client 몫은 버린다. 모든 client가 놓으면 기록을 버린다.
- 원천은 살아 있는 client 수를 센다. client가 남았는데 원천을 파괴하면 `platform::Fatal`이다(수명 오류).

**쿠킹(원천 `Tick`).** 셸이 셸 프레임마다 `EditorAssetSource::Tick()`을 한 번 부른다(Engine 프레임 밖 — Tryout `RunFrame` 안이 아니다).
- Tick은 기다리는 준비 하나를 쿠킹한다(셸 프레임당 하나). 고르는 순서는 우선순위(기다리는 handle 중 가장 높은 값) → `Begin` 순서다.
- client `Pump(sink, CookAndDeliver)`(`LoadBlocking` 호출 자리 — 게임 코드면 프레임 안일 수 있다)는 그 client가 기다리는 Pending 준비를 모두 쿠킹한다(우선순위 → Begin 순).
- `Tick`을 부르는 호스트가 없으면 `Deliver` Pump만으로는 준비가 끝나지 않는다(시험 호스트는 `Tick`이나 `LoadBlocking`을 부른다).
- 쿠킹 로그는 범주 `EditorAssetSource`다.
1. 대상(원천 모드)·키를 계산한다.
2. `PlanCookReuse`로 재사용을 정한다. 재사용 후보는 기록 항목과 이번 세션 항목이다. 이번 세션에 확인한 파일은 SHA를 다시 재지 않는다.
3. `CookPackages`를 돌린다. 출력은 원천 루트 게시 sink다(EPS3 게시 규칙).
4. 쿠킹 결과 의존이 폐포 밖이면 그 준비는 실패다. `MissingDependency`(asset = 참조자, related = 대상)와 Error 로그("... the asset index is stale")를 남긴다. 색인이 낡은 것이다.
5. 기록 파일을 임시 파일 뒤 교체로 갱신한다.
6. 준비 기록에 항목 묶음(폐포 전체)을 남긴다.

**넘기기(client `Pump` — 그 sink 기준으로 정한다).** 기록의 항목마다 판정한다:
- sink에 같은 항목이 있으면(`FindEntry` — 22.4절 1의 같은 항목) 뺀다. 아무것도 하지 않는다.
- `EntryReplaceState`가 `Draining`이면 그 준비의 넘기기 전체를 미룬다. 그 client 큐에 남겼다가 다음 `Pump`에서 다시 판정한다. Warning도 Failed도 없다. `CookAndDeliver`(`LoadBlocking`)는 AssetManager가 로더 Pump를 되풀이하므로 그 안에서 풀린다. 그래서 IO 완료 시점과 상관없이 결과가 같다.
- `Held`면 키와 상관없이 뺀다. 옛 항목이 남는다. 키가 다르면 Warning을 남긴다("Asset {Path} changed on disk but stays loaded; the change appears after it unloads"). 이 Warning은 (client, 에셋, cookKey)마다 한 번이다.
- 경로 키가 sink의 다른 id와 겹치면(`FindEntryByPathKey` — 지운 에셋·옮긴 경로의 낡은 항목) 처리한다.
  - 그 id가 `Free`면 remove에 넣는다(`Draining`이면 위처럼 넘기기 전체를 미룬다). 그 id를 Hard로 가리키는 남는 항목도 전이적으로 remove한다(22.4절 1 불변식).
  - 바꿀 수 없으면 새 항목을 뺀다. 그것을 Hard로 가리키는 묶음 항목도 전이적으로 뺀다. Warning을 남긴다("Path {Path} is held by loaded asset {Old}").
  - remove 전이와 제외 전이는 둘 다 더 바뀌지 않을 때까지 되풀이한다(고정점). 남는 모순(remove할 항목을 바꿀 수 없음 등)은 `AddEntries`가 `InvalidArgument`로 거부하고 그 준비는 Failed다.
- handle의 에셋이 빠졌을 때(판정은 기록에 붙은 handle마다 그 handle의 에셋으로 한다 — Begin이 폐포 안 에셋으로 붙으므로. 그래서 같은 기록에서도 handle마다 결과가 다를 수 있다. 예: 경로 충돌로 빠진 구성원 handle만 `Busy`로 Failed, 나머지는 Ready):
  - `Held` 때문이면 지금 항목으로 진행한다(위 Warning — 상주 에셋 정책과 같다). 그래서 같은 에셋 요청은 도착 순서와 상관없이 같은 결과다(Held 대상의 새 요청은 준비 없이 지금 항목으로 성공한다).
  - 경로 충돌로 뺐으면(그 경로를 바꿀 수 없는 다른 id가 쥠) 그 handle은 `Busy`로 Failed다. 낡은 판을 조용히 읽지 않는다. 경로를 쥔 상주 에셋이 내려간 뒤 다시 요청한다.
- 남은 묶음을 sink `AddEntries`로 올린다. 실패하면 그 준비(붙은 handle 모두)는 그 오류로 Failed다. 되면 나머지 handle이 Ready다.

그 밖:
- 진단: 쿠킹 진단을 준비 기록에 남긴다. 처음 오류 진단을 `AssetDiagnostic`으로 옮긴다.
- 스레드: 모든 공개 함수는 Game 스레드다(원천 집합 Registry 소유 스레드).

**AS5d 세부.** AS5d는 원천·client·쿠킹·넘기기를 만들고, 서비스·EngineAssets·listener·여러 client 시험은 AS5e다. 나눔:
- AS5d1: 원천 프로필·판정 helper·재사용 표지·정리 공개 함수·모듈과 Initialize(기록 읽기·색인 대조 거르기·정리).
- AS5d2a: 준비 기록 표·client(`Begin`·`Status`·`Release`·조회 셋)·`CreateClient`·`DestroyClient`·`Describe` 틀·공개 함수의 스레드 검사(`WrongThread` — AS5d1은 접근자뿐이라 검사가 없다)·수명 Fatal·bundle 태그 helper·`CookPrimaryAssetJudge`·기록 머리 맞추기. 아래 "AS5d2 세부".
- AS5d2b: `Tick` 쿠킹 한 번(뿌리 다시 찾기·대상·키·재사용·게시·색인 낡음 검사)·기록 병합과 쓰기·고장 상태·`Describe` 누계. 병합의 전이 제외는 역방향 표로 큐 한 번에 돈다(준비마다 부르므로 — AS5d1의 Initialize 거르기는 고정점 반복이라 최악 O(n²·의존 수·log n)이고 한 번뿐이다).
- AS5d3: client `Pump`·넘기기·`CookAndDeliver`·AssetManager 연결 시험.

- **원천 프로필·설정**: `MakeEditorSourceProfile(host, settings, deviceBackend, deviceShaderFormats, outProfile, outSettings)`(EditorAssetSource 공개)가 위 "원천 설정" 규칙으로 복사본을 만든다. `outSettings.renderPaths = ["ForwardPlus", "Deferred"]`이고 나머지 칸은 그대로다. 오류: 장치 backend가 두 목록 어디에도 없음·형식 목록이 빔·형식 id 규칙 위반·같은 형식 둘 `InvalidArgument`, 할당 실패. 원천 프로필 id는 호스트 프로필 id 그대로다(루트 `EditorCooked/<호스트 id>`).
- **판정 helper**(AssetCooker `CookTargets.h` 공개 — 대상 계산과 준비자가 같은 판정을 쓴다):
  - `IsCookEditorOnlyType(types, type)` → `Result<bool>`: 대표 타입이 EditorOnly 클래스인지다. 타입 0·이 프로세스에 없는 타입은 거짓이다(대상 계산 `IsNever`와 같다). 그 밖의 조회 오류는 그 오류다.
  - `IsCookPrimaryAsset(scratch, types, settings, entry)` → `Result<bool>`: PrimaryAsset 규칙(타입 또는 파생, 디렉터리 아래)에 맞는지다. `MarkPrimaryAssets`와 같은 결과다(시험이 대조한다). 대상 계산처럼 모든 규칙의 타입·디렉터리를 본다 — 앞 규칙이 맞아도 뒤 규칙의 미등록 타입·디렉터리 형식 위반은 `InvalidArgument`다(오류까지 같다). scratch는 경로 판정의 임시 저장소다.
  - 색인 bundle 태그 해석(`Bundle.<이름>` = 구성원 AssetId)은 대상 계산 `Process`와 같다. 이름이 비었거나 값이 AssetId가 아니면 client `PrimaryInfo`는 `CorruptData`이고, 쿠킹은 `CorruptPackage` 오류 진단으로 그 준비가 Failed다. 조회와 쿠킹 둘 다 실패로 답한다(조용히 빼지 않는다).
- **재사용 표지**: `CookReuseRequest::verified`(`Span<const uint8>` — existing 항목과 같은 수, 비면 없음)를 더한다. 0이 아닌 항목은 SHA-256을 다시 재지 않는다. cookKey 대조와 패키지·sidecar·선택 sidecar 파일의 존재·크기 확인(stat)은 그대로 한다 — 세션 중 바깥에서 지우거나 크기를 바꾼 파일은 다시 쿠킹한다(같은 크기로 내용만 바꾼 것은 못 본다, 22.6). verified가 비지 않았는데 수가 다르거나 existing이 null이면 `InvalidArgument`다. 원천은 이번 세션에 게시하거나 확인한 항목에 표지를 둔다(22.4절 5 쿠킹 2).
- **정리 함수**: `CookPublisher::RemoveUnreferenced(manifest)`를 공개한다(Begin 뒤 — manifest가 가리키지 않는 `Packages/`·`Shaders/` 파일을 지운다, 못 지우면 경고 진단). 원천 Initialize는 게시기 `Begin`(`.staging` 고아 정리) → `RemoveUnreferenced(기록)`을 부르고 `Finish`하지 않는다. Begin 전 호출은 `InvalidArgument`다.
- **설정 `EditorAssetSourceConfig`**(모두 빌림 — 원천보다 오래 산다): `types`·`files`·`layout`·`index`(셸 색인)·`lock`(셸이 쥔 에셋 DB 잠금 — `IsHeldFor(layout)` 아니면 `InvalidArgument`)·`hooks`·`processors`·`nuggets`·`scheduler`(null 허용)·`scratch`(scheduler가 있으면 필수)·`hostProfile`·`settings`·`engineContent`, `deviceBackend`·`deviceShaderFormats`, `registryContext`(원천 집합 Registry 문맥 — 빈 값이면 `InvalidArgument`. 셸과 달라야 하지만 원천은 셸 집합을 받지 않아 검사할 수 없다 — 셸 계약이고 셸 시험이 확인한다), `engineConfigDirectory`·`projectConfigDirectory`(해시 문맥), `cookedBy`(빈 값이면 지금 엔진 버전), `maxOpenPackages`(기본 `CookMaxOpenPackages`), `recordLimitBytes`(기록 파일 상한 — 시험이 낮춘다), `clock`·`clockContext`(`Describe` 시간 — null이면 `platform::MonotonicNanoseconds`, AS5d2), `allocator`(null이면 모듈 기본 — 시험의 실패 주입). 쿠킹 루트는 `layout.SavedDirectory()` 아래 `EditorCooked/<호스트 id>`다.
- **Initialize 순서**: 인자 검사 → 원천 프로필·설정 → 루트 잠금(대기 0 — `Busy`와 Error 로그) → 원천 집합 Initialize → 클래스 기본값 표·머리 해시·backend 표 → 기록 읽기·거르기 → 게시기 Begin·RemoveUnreferenced(경고 진단은 Warning 로그).
  - 실패하면 그때까지 잡은 것(루트 잠금·원천 집합·표)을 모두 놓고 초기화 전 상태로 돌아간다. 다시 부를 수 있다.
  - 기록 머리 맞추기(AS5d2a): 읽고 거른 뒤 기록의 머리 칸(profileId·세 설정 해시·shaderSettings·cookerVersion·cookedBy·backends)을 원천 머리로 덮는다. `CheckCookedManifestMerge`가 보지 않는 `cookedBy`·`backends`가 파일과 달라도 덮는다. 빈 기록도 같다(AS5d2b가 그대로 쓸 수 있게). 시험: Initialize 뒤 `Record()` 머리 = `Header()`.
  - 성공한 뒤 다시 부르면 `InvalidArgument`다(Initialize는 한 번).
  - 기록 파일은 `<루트>/EditorCookedManifest.rman`(`CookedManifest` 형식 — 머리는 원천 머리 칸)이다. 없으면 빈 기록이다.
  - 깨졌으면(검증 실패·상한 초과) Warning 로그 뒤 빈 기록이다. 머리가 다르면(`CheckCookedManifestMerge`) Info 로그("Editor cook record {Root} was made with another profile or settings; starting over") 뒤 빈 기록이다. 읽기 IO 오류는 Initialize 오류다.
  - 거르기: 셸 색인에 그 id가 없거나, 같은 id 파일이 둘 이상이거나(`FindById` `AlreadyExists` — 어느 파일의 항목인지 정할 수 없다, 파일 복사로 흔히 생긴다), 색인 경로와 기록 경로 힌트의 경로 키가 다른 항목을 뺀다(지움·이름 바꿈의 옛 항목). 색인 조회의 그 밖의 오류는 Initialize 오류다. 뺀 항목을 Hard·bundle로 가리키는 항목도 고정점까지 전이적으로 뺀다(`ValidateCookedManifest`의 Hard 대상 규칙). 뺀 수가 0이 아니면 Info 로그("Editor cook record dropped {Count} stale entries")다.
  - 정리는 거른 기록 기준이다. 빈 기록이면 루트의 모든 패키지 파일을 지운다(다른 프로필·설정의 파일).
- **준비 기록**: 원천은 기록 표(번호·세대 — `AssetPrepareHandle`은 handle 표 칸)를 둔다. 기록은 뿌리 에셋, Begin 때 폐포(색인 Hard + PrimaryAsset이면 bundle 구성원, 전이 — id 오름차순 배열), 우선순위(붙은 handle 최댓값), Begin 순번, 상태(`Pending`·`Cooked`·`Failed`), 쿠킹 결과 항목(폐포 전체, id 오름차순 — 원천 allocator 소유), 진단을 가진다.
  - 붙은 handle이 모두 놓이면 기록을 버린다(Pending이면 쿠킹하지 않는다).
  - `Status`: Pending 기록이나 넘기기 전이면 Pending, Failed면 Failed(error·diagnostic), 넘김을 마쳤으면 Ready다(위 2 계약).
- **쿠킹 한 번**(`Tick`·`CookAndDeliver`가 고른 기록 하나):
  0. 원천이 고장 상태면(아래 6) 쿠킹하지 않고 그 오류다.
  1. 쿠킹 뿌리는 그 기록에 붙은 handle들의 에셋 전부다(Begin 때 폐포로 붙었으므로 — 뿌리만 다시 쓰면 그사이 의존이 끊긴 구성원이 결과에서 빠진다). 경로는 지금 색인의 그 id 경로다(Begin 뒤 이름이 바뀌었어도 따라간다).
     - 색인에 없는 에셋(지움)의 handle은 `NotFound`로 Failed다(진단 `MissingFile`, asset = 그 에셋). 나머지 handle은 계속한다.
     - Begin 뒤 EditorOnly 클래스로 바뀐 에셋(`IsCookEditorOnlyType`)의 handle도 그 handle만 Failed다(`InvalidArgument`, 진단 `NeverCookReferenced`, asset = 그 에셋). 뿌리에서 빼고 나머지는 계속한다. Hard로만 닿은 비뿌리 에셋이 EditorOnly면 대상 계산 오류 진단이라 기록 전체가 Failed다(2).
     - 남은 뿌리가 없으면 쿠킹하지 않고 끝이다.
     - 그래서 쿠킹 결과에는 살아 있는 handle의 에셋이 늘 있다. 폐포에서만 빠진 에셋도 자기 뿌리로 쿠킹된다.
  2. 대상(원천 모드 — 인자 = 남은 뿌리 경로)·키를 계산한다. 함수 오류는 그 기록의 Failed(그 오류)다. 오류 진단이 있으면 Failed다(처음 오류 진단 — `CookDiagnosticBefore` 순).
  3. 재사용 판정(existing = 기록, verified 표지) → 게시기 Begin → 재사용 항목 `Reuse` → `CookPackages`(출력 = 게시기). 함수 오류(IO·할당 실패 등)는 그 기록의 Failed(그 오류)다(22.4절 2 "준비 하나의 실패는 Failed"). 실행 오류 진단이 있으면 Failed다. `CookPackages`가 함수 오류로 끝나 열린 패키지가 남아도 6이 닫는다. 게시기 `Finish`는 부르지 않는다(파일은 Put이 이미 내용 주소로 둔다 — 디렉터리 동기화를 하지 않으므로 전원이 꺼지면 파일이 없을 수 있고, 그러면 다음 세션의 재사용 판정이 다시 쿠킹한다).
  4. 색인 낡음 검사(위 4): 게시기 항목의 Hard 의존이 대상 집합에 없으면 Failed `NotFound`·진단 `MissingDependency`(asset = 참조자, related = 대상)와 Error 로그("Editor source preparation of {Root} failed: {Asset} depends on {Target} outside the closure; the asset index is stale")다.
  5. 기록 병합: 게시기 항목(재사용 포함)을 id로 덮거나 넣는다(오름차순 유지). 이어 정리한다(결과는 고정점과 같다 — 역방향 표로 큐 한 번):
     - 새 항목과 경로 힌트 경로 키가 겹치는 다른 id의 기록 항목을 뺀다(지움·이름 바꿈·경로 재사용의 옛 항목 — `ValidateCookedManifest`는 경로 키 중복을 거부한다).
     - 뺀 항목을 Hard·bundle로 가리키는 기록 항목도 전이적으로 뺀다(Hard 대상은 매니페스트에 있어야 한다).
     - 뺀 항목의 verified 표지도 함께 뺀다(표지 배열은 기록 항목과 같은 순서·수다).
     그 뒤 `WriteCookedManifest` → 임시 파일 뒤 교체(`WriteFileAtomically`)로 쓴다. 쓰기 실패는 Warning 로그이고 준비는 계속된다(기록은 캐시다 — 다음 세션이 다시 쿠킹한다). 이번 폐포 항목에 verified 표지를 둔다. 병합의 할당 실패는 그 기록의 Failed(`OutOfMemory`)이고 메모리 기록은 병합 전 그대로다(새 배열에 만들고 성공하면 바꾼다).
  6. 원천 집합이 이번에 연 패키지를 모두 닫는다(`CloseOpened(빈 목록)` — 원천 집합은 쿠킹 밖에서 패키지를 열지 않는다). 닫지 않으면 다음 준비가 디스크에서 바뀐 패키지를 열린 옛 판으로 쿠킹한다. AS5e의 `OnPrepared`는 닫기 전에 부른다. 실패하든 성공하든 닫는다.
     - 닫기 실패는 원천 단위 오류다(그 `Tick`·`Pump`의 오류, Error 로그 "Editor asset source could not close opened packages: {Error}; the source is broken").
     - 원천은 고장 상태가 된다. 열린 옛 판이 남아 이후 쿠킹이 낡은 판을 쓸 수 있기 때문이다. 그 뒤 `Tick`·client `Begin`·`Pump(CookAndDeliver)`는 같은 오류 코드로 실패한다(`Pump(Deliver)`는 이미 쿠킹한 기록만 넘기므로 된다). 복구는 원천 재생성이다(장치 변경과 같은 순서, 22.6).
  7. 쿠킹 경고 진단은 Warning 로그, 오류 진단은 Error 로그(코드·asset·related)다. 끝에 Info 로그 한 줄("Prepared {Root}: {Targets} assets, {Cooked} cooked, {Reused} reused, {Ms} ms" — Root는 기록 뿌리 id, 실패한 준비도 남긴다)이다. 함수 오류로 실패하면 그 앞에 Error 로그("Editor source preparation of {Root} failed: {Error}")다.
- **client**: `CreateClient()` → `Result<EditorAssetSourceClient*>`(원천이 소유, `DestroyClient(client)`로 놓는다 — AssetManager가 먼저 끝나야 한다). client는 `AssetPackagePreparer`다.
  - `Begin`: 원천이 고장 상태면 그 오류, 색인에 없으면 `NotFound`, `IsCookEditorOnlyType`이면 `InvalidArgument`(동기). 그 client의 다른 handle·다른 client의 Pending 기록 중 폐포에 asset이 든 것에 붙는다(우선순위를 올린다). 없으면 새 기록이다.
  - `FindByPath`·`AssetType`·`PrimaryInfo`는 셸 색인 답이다(`ParseLogicalPath` 실패는 `InvalidArgument`, 같은 경로 둘은 `AlreadyExists`, 같은 id 둘은 `AlreadyExists`).
  - `Pump(sink, Deliver)`는 그 client의 넘길 기록을 위 "넘기기" 규칙으로 넘긴다. `CookAndDeliver`는 그 client handle이 붙은 Pending 기록을 모두(우선순위 → Begin 순) 쿠킹한 뒤 넘긴다.
  - 넘기기의 Held Warning 한 번 기억은 (client, 에셋, cookKey) 집합이다.
- **`Tick()`**: 원천 Pending 기록 하나를 쿠킹한다(없으면 무동작). 기록 하나의 실패는 그 기록의 Failed이고 `Tick` 오류가 아니다. `Tick` 오류는 원천 단위 오류(위 6·고장 상태), Initialize 전 호출 `InvalidArgument`, listener 안 호출 `WrongContext`(AS5e), 다른 스레드 `WrongThread`다.
- **`Describe(out)`**: 기록 수(Pending·Cooked·Failed), 준비 수, 쿠킹·재사용 패키지 누계, 마지막 준비(뿌리·폐포 크기·쿠킹 수·재사용 수·걸린 ns — 로더와 같은 단조 시계)다.
- **스레드·수명**: 공개 함수는 Initialize한 스레드에서만이다(아니면 `WrongThread`). client가 남았는데 원천을 파괴하면 `platform::Fatal`("EditorAssetSource destroyed while {Count} clients remain")이다. client 파괴 때 그 handle이 남아 있으면(AssetManager가 놓지 않음) `platform::Fatal`이다.

**AS5d2 세부.**
- **client 단계.** AS5d2의 `EditorAssetSourceClient`는 아직 `AssetPackagePreparer`를 상속하지 않는다. `Pump`가 AS5d3이고 빈 구현을 두지 않기 때문이다. `Begin`·`Status`·`Release`·`FindByPath`·`AssetType`·`PrimaryInfo`는 2의 서명 그대로인 공개 함수이고, AS5d3이 상속과 `override`·`Pump`를 더한다. AS5d2에서 Cooked 기록의 handle은 넘기기 전이라 `Pending`이다(`Ready`는 AS5d3부터).
- **원천 API(더함).**
  - `CreateClient()` → `Result<EditorAssetSourceClient*>`: 원천이 소유한다. 오류: Initialize 전 `InvalidArgument`, 다른 스레드 `WrongThread`, 할당 실패.
  - `DestroyClient(EditorAssetSourceClient&)`: 그 client의 handle이 남았으면 `platform::Fatal`("EditorAssetSourceClient destroyed while {Count} prepare handles remain"), 이 원천의 client가 아니거나 다른 스레드면 `platform::Fatal`(계약 위반 — 돌려줄 값이 없다).
  - `Tick()` → `Result<void>`(AS5d2b).
  - `Describe(EditorAssetSourceStats& out)` → `Result<void>`: Initialize 전 `InvalidArgument`, 다른 스레드 `WrongThread`.
  - 원천 파괴 때 client가 남았으면 `platform::Fatal`("EditorAssetSource destroyed while {Count} clients remain").
  - 죽음 시험(probe — AS5d2a): 모르는 handle(범위 밖·빈 칸·세대 다름·다른 client), handle이 남은 client 파괴, 다른 원천의 client 파괴, client가 남은 원천 파괴, 다른 스레드의 `Status`·`Release`·`DestroyClient`·접근자·원천 파괴. client 생성자는 원천만 만드는 열쇠(`CreationKey`)를 받는다(바깥에서 client를 만들 수 없다).
- **스레드 검사.** `Result`를 돌려주는 공개 함수(원천·client)는 Initialize한 스레드가 아니면 `WrongThread`다. 값을 돌려주지 않거나 상태 값을 돌려주는 함수(`Release`·`Status`·`DestroyClient`, 접근자, Initialize한 원천의 소멸자)는 다른 스레드면 `platform::Fatal`("EditorAssetSource used from another thread")이다. Initialize 전 원천 함수는 `InvalidArgument`(접근자는 Fatal — AS5d1)다.
- **handle 표.** 원천에 하나다(client마다가 아니다 — 기록이 여러 client의 handle을 가진다). 칸은 세대·client·기록 칸·에셋·우선순위·handle 실패(error·`AssetDiagnostic`)다.
  - `AssetPrepareHandle{index, generation}`의 index는 칸 번호, generation은 칸을 쓸 때마다 1씩 오르는 값이다(1부터 — `{0, 0}`은 어느 handle도 아니다. uint32가 넘치면 0을 건너뛰고 1이다). 놓은 칸은 빈 칸 목록으로 다시 쓴다.
  - client 함수가 받은 handle이 범위 밖이거나 빈 칸이거나 세대가 다르거나 다른 client의 것이면 `platform::Fatal`("EditorAssetSourceClient got an unknown prepare handle")이다(2의 계약 — 오류 상태로 조용히 답하지 않는다).
- **기록 표.** 칸은 뿌리 에셋(처음 Begin의 에셋)·폐포·우선순위·Begin 순번·상태(`Pending`·`Cooked`·`Failed`)·결과 항목·진단·기록 실패(error·`AssetDiagnostic`)·붙은 handle 수다. handle만 기록 칸을 가리키고 기록은 handle이 0이 될 때 버리므로 기록 칸에는 세대가 없다. 버린 칸은 빈 칸 목록으로 다시 쓴다.
  - 폐포(새 기록을 만들 때만): 셸 색인에서 asset부터 Hard 의존과, PrimaryAsset 판정이 참이면 bundle 구성원(`CollectCookBundles`)을 전이적으로 따라간 id 집합(오름차순 배열)이다. 색인에서 찾을 수 없는 대상(없음·같은 id 둘)은 넣지 않는다 — 쿠킹 진단이 답한다. 형식이 틀린 bundle 태그는 건너뛴다(쿠킹이 `CorruptPackage`로 Failed). 판정의 오류는 Begin 오류다.
  - PrimaryAsset 판정은 원천이 Initialize 때 한 번 만든 `CookPrimaryAssetJudge`(AssetCooker 공개)다. `Initialize(types, settings)`가 모든 규칙의 타입(`AcquireByToolName`)과 디렉터리 matcher를 미리 만들고(오류는 `IsCookPrimaryAsset`과 같다 — 미등록 타입·디렉터리 형식 위반 `InvalidArgument`, 할당 실패), `Judge(entry)` → `Result<bool>`은 할당 없이 판정한다(오류는 `IsA`의 `NotFound`·`TypeMismatch` 밖 오류뿐). `IsCookPrimaryAsset`은 판정기를 만들어 한 번 부르는 함수로 바뀐다(결과·오류 같음). 원천 Initialize의 판정기 오류는 Initialize 오류다(AS5d2a가 Initialize 순서의 클래스 기본값 표 뒤에 더한다). 대상 계산 `MarkPrimaryAssets`는 `ListByType`으로 규칙마다 훑으므로 바꾸지 않는다(같은 결과는 시험이 대조한다).
  - 붙기: `Pending` 기록 중 폐포에 asset이 든 것을 Begin 순번이 가장 이른 것부터 찾는다(어느 client의 기록이든). 있으면 handle을 붙이고 기록 우선순위를 `max(기록, priority)`로 올린다. 없으면 새 기록이다(우선순위 = priority, Begin 순번 = 원천 카운터).
  - `Release`: handle 칸을 비우고 기록의 handle 수를 줄인다. 0이면 기록을 버린다(`Pending`이면 쿠킹하지 않는다). 아니면 기록 우선순위를 남은 handle 최댓값으로 다시 정한다.
  - `Status`: handle 실패가 있으면 `Failed`(그 error·diagnostic — 기록도 `Failed`여도 handle 쪽이 이긴다), 기록이 `Failed`면 `Failed`(기록 error·diagnostic), 그 밖(기록 `Pending`·`Cooked`)은 `Pending`이다.
  - 기록이 `Cooked`가 된 뒤 넘기기 전에 `Release`로 handle이 0이 되면 기록을 버린다(넘길 곳이 없다 — client 절과 같은 뜻).
  - AS5d3 자리: 넘기기는 기록에 붙은 handle의 client마다 그 client sink로 한다. AS5d3이 handle 칸에 넘김 끝 표지(`Ready` 판정)와 Held 진행 표지를, client에 넘길 기록 큐를 더한다(표 구조는 그대로).
- **Begin 순서.** 다른 스레드 `WrongThread` → `priority`가 `LoadPriority` 값이 아니면 `InvalidArgument`(범위 밖 값이 우선순위 비교를 흐리지 않게) → 원천 고장 상태(AS5d2b)면 그 오류 → `FindById`(없음 `NotFound`, 같은 id 둘 `AlreadyExists`) → `IsCookEditorOnlyType` 참이면 `InvalidArgument`(그 밖의 조회 오류는 그 오류) → handle 칸 용량 → 붙을 `Pending` 기록 찾기(있으면 붙고 끝) → 없으면 폐포 계산(판정 오류·할당 실패는 이때만 난다)·기록 칸 용량 → 새 기록. 오류면 표는 그대로다(새 칸은 성공할 때만 쓴다 — 용량을 먼저 잡는다).
- **조회.** `FindByPath`: `ParseLogicalPath` 실패 `InvalidArgument`, 색인 `FindByPath`의 `NotFound`·`AlreadyExists`. `AssetType`: `FindById`의 오류, 아니면 색인 대표 타입(EditorOnly 클래스도). `PrimaryInfo(asset, out)`: out을 비우고 `FindById`의 오류 → `IsCookPrimaryAsset` → 거짓이면 `primary = false`·bundle 없음, 참이면 형식이 틀린 bundle 태그(`CookBundleTagsValid` 거짓)에 `CorruptData`, 아니면 bundle(이름 순, 구성원 AssetId 순)을 채운다. 실패하면 out을 비운다.
- **bundle 태그 helper**(AssetCooker `CookTargets.h` 공개 — 대상 계산과 원천이 같이 쓴다): `CollectCookBundles(allocator, entry, out)`은 `Bundle.<이름>` 태그를 bundle로 모은다(형식이 틀린 태그는 건너뛴다 — 대상 계산의 진단이 따로 답한다). `CookBundleTagsValid(entry)`는 `Bundle.` 태그가 모두 이름이 있고 값이 null이 아닌 AssetId인지다. 대상 계산의 `CollectBundles`·`Process` 판정을 이 둘로 옮긴다(결과 같음).
- **`EditorAssetSourceStats`.** `clients`·`handles`(살아 있는 handle 수)·`pendingRecords`·`cookedRecords`·`failedRecords`, 누계 `preparations`(쿠킹 한 번을 돈 수)·`cookedPackages`·`reusedPackages`, 마지막 준비 `lastRoot`(그 기록의 뿌리 = 처음 Begin의 에셋 — 쿠킹 뿌리가 여럿이어도 대표 하나다)·`lastTargets`(대상 수)·`lastCooked`·`lastReused`·`lastNanoseconds`다. 시계는 `EditorAssetSourceConfig::clock`·`clockContext`(null이면 `platform::MonotonicNanoseconds` — 로더 설정과 같은 꼴, 시험은 고정 시계)다.
- **AS5d2b 쿠킹 세부.**
  - `Tick`: 다른 스레드 `WrongThread`, Initialize 전 `InvalidArgument`, 고장 상태면 그 오류. `Pending` 기록이 없으면 무동작이다. 고르는 순서는 기록 우선순위가 높은 것 → Begin 순번이 이른 것이다.
  - 쿠킹 한 번의 1단계 handle 실패는 그 handle만 Failed다. error와 진단(asset = 그 에셋)은 다음과 같다.
    - 색인에 없음: `NotFound`, `MissingFile`.
    - 같은 id 파일 둘: `AlreadyExists`, `DuplicateAssetId`(AS5d2에서 더함).
    - EditorOnly 클래스: `InvalidArgument`, `NeverCookReferenced`.
  - 남은 뿌리가 없으면 기록은 `Failed`이고 기록 실패는 비어 있다(handle마다 실패가 있다).
  - 기록 실패의 error:
    - 함수 오류(2·3단계 — IO·할당 등): 그 오류.
    - 대상·키·실행 오류 진단(2·3단계): 처음 오류 진단(`CookDiagnosticBefore` 순)의 error 칸, 그것이 `None`이면 `InvalidArgument`(이 설정으로 그 에셋을 준비할 수 없음).
    - 색인 낡음(4단계): `NotFound`(진단 `MissingDependency` — 로더의 Hard 대상 해석 실패와 같은 짝).
    - 병합 할당 실패(5단계): `OutOfMemory`.
    - `AssetDiagnostic`은 그 진단의 코드·asset·related다(함수 오류는 코드 `None`, asset = 뿌리 에셋).
  - 고장 상태로 들어갈 때(6단계 닫기 실패) 남은 `Pending` 기록을 모두 `Failed`(그 오류 — 진단 코드 `None`, asset = 그 기록의 뿌리)로 바꾼다. 로그는 원천의 Error 한 줄뿐이다. 그래서 `Deliver` Pump만 받는 Preparing 티켓도 다음 Pump에서 끝난다(조용히 멈추지 않는다). 시험: 닫기 실패 주입 뒤 다른 기록 handle의 `Status`가 `Failed`.
  - 키 요청의 `projectGeneration`은 `nuggets->ProjectGeneration()`, `classDefaults`는 Initialize 표다. 재사용은 verify 쿠킹이 아니므로 늘 `PlanCookReuse`를 부른다.
  - 게시기 설정은 Initialize 정리와 같은 머리 값(원천 머리)이다. 기록 파일 머리도 원천 머리다(Initialize가 기록의 머리 칸을 원천 머리로 맞춘다 — 빈 기록도 쓸 수 있게).
  - 병합의 결과 항목은 게시기 `Entries()`를 id 오름차순으로 정렬한 복사본이고, 기록 칸의 결과 항목이 된다(AS5d3 넘기기 재료).
  - 기록 쓰기: `WriteCookedManifest` → `WriteFileAtomically(루트, EditorCookRecordFileName)`. 어느 쪽이든 실패(할당 실패 포함)는 Warning 로그("Editor cook record {Path} could not be written: {Error}")이고 준비는 계속된다. `notDurable`은 무시한다(캐시).
  - AS5d2b 시험이 맡는 AS5d2a 동작(쿠킹이 있어야 보인다): 낮은 우선순위 기록에 High handle이 붙으면 먼저 쿠킹되고, 그 handle을 놓으면 원래 순서로 돌아가며, 같은 우선순위면 Begin 순번 순이다. `Status`의 Failed 두 경로(handle 실패·기록 실패, 둘 다면 handle 쪽)도 AS5d2b 시험이 본다.
  - `Describe` 누계는 쿠킹 한 번을 돌 때마다(실패 포함) 더한다. `lastCooked`·`lastReused`는 `CookPackages`·재사용 수(실패면 그때까지)다.

**SP-AS6 연결(EPS11, MAS14).**

```cpp
// 원천 준비·항목 변화를 듣는다(머티리얼 셰이더 묶음 공급자 — MaterialSystem 11.6절).
class EditorAssetSourceListener {
public:
    // 준비 기록 하나가 Cooked가 됐다(넘기기 전 — 쿠킹 0, 모두 재사용인 것도 포함).
    virtual void OnPrepared(const CookArtifactRequest& request) noexcept = 0;
    // client의 로더 표가 바뀌었다. client 파괴는 그 client 항목 전부의 removed다.
    virtual void OnEntriesChanged(const EditorAssetSourceClient& client,
                                  Span<const CookedManifestEntry* const> removed,
                                  Span<const CookedManifestEntry* const> added) noexcept = 0;
};
```

- `EditorAssetSource::AddListener(listener)` → token, `RemoveListener(token)`.
  - 첫 `CreateClient` 뒤의 `AddListener`는 `InvalidArgument`와 Error 로그다("EditorAssetSource listeners must be added before the first client"). 이미 넘긴 항목의 `OnPrepared`를 받지 못한 listener가 생기지 않게 한다. 구독자(MaterialCook)는 셸이 원천을 만든 직후, client보다 먼저 붙는다.
  - 원천을 파괴할 때 남은 listener는 `platform::Fatal`이다(client와 같은 수명 규칙).
  - 남은 client보다 먼저 `RemoveListener`하면 그 client들의 파괴 removed는 받지 않는다.
- **원천 설정.** 설정에 `deviceBackend`(셸 렌더 장치 backend 이름)와 `deviceShaderFormats`(그 장치의 형식 id, 1개 이상)를 더한다. 원천은 호스트 프로필과 `CookSettings`를 복사해 바꾼다. 바꾼 둘이 원천의 쿠킹 프로필·설정이다(머리 칸·cookKey·기록 대조 모두).
  - 장치 backend가 호스트 `graphicsBackends`에 있으면: `graphicsBackends = [장치]`, `previewGraphicsBackends = []`, `shaderFormats = {장치: deviceShaderFormats}`. 텍스처·메시 색 형식은 장치 backend 기준으로 쿠킹된다(장치가 쓰는 형식이다).
  - 장치 backend가 호스트 `previewGraphicsBackends`에 있으면: `graphicsBackends`와 그 형식 칸은 그대로 두고(텍스처는 `graphicsBackends`만 본다 — 미리보기 장치가 게임과 같은 텍스처를 읽는 RS8c2 규칙), `previewGraphicsBackends = [장치]`, `shaderFormats[장치] = deviceShaderFormats`. 머티리얼 셰이더 컴파일은 SP-AS6 공급자가 장치 형식만 한다.
  - `renderPaths`는 전체(`ForwardPlus`·`Deferred`)다.
  - 장치 backend가 두 목록 어디에도 없거나, 형식 목록이 비었거나, 형식 id가 규칙(`IsValidShaderFormatId`)을 어기면 Initialize가 `InvalidArgument`와 Error 로그다.
- **재진입.** listener를 부르는 동안 원천·client(`Begin`·`Pump` 등)·`AddListener`·`RemoveListener`는 `WrongContext`다. AssetManager는 준비자 `Pump`를 부르는 동안 콜백 중 표시를 세우므로, listener 안의 AssetManager·로더 상태 변경 API도 `WrongContext`다(11.6절 18 규칙).
- **`OnPrepared`.** 준비 기록이 Cooked가 된 직후(넘기기 전 — handle의 Ready는 넘기기를 마친 상태라 그보다 앞이다), Game 스레드에서 `Tick`(Engine 프레임 밖) 또는 `CookAndDeliver`(`LoadBlocking` 호출 자리 — 게임 코드면 프레임 안일 수 있다)가 부른다.
  - `packages`는 넘기기 후보다. 넘길 때 빠질 수 있다(바꿀 수 없음·경로 충돌·넘기기 전에 모든 client가 놓음). 실제 보유는 `OnEntriesChanged`만 정한다. 어느 로더도 받지 않은 항목으로 만든 결과는 listener가 정리한다.
  - `CookArtifactRequest`의 계약을 그대로 따른다: `editorPackages`에서 listener가 연 패키지는 listener가 `CloseOpened`로 닫는다(`CookArtifacts.h`).
  - `request` 칸:
  - `allocator`(scratch)·`files`·`profile`·`settings`(위 원천 값)·`nuggets`(원천 너겟 캐시)
  - `packages`: 이번 준비의 항목 전부(폐포 — AssetId 엄격 오름차순)
  - `mergedPackages`: 빈 값(원천은 부분 쿠킹 병합이 없다)
  - `editorPackages`: 원천 `EditorPackageSet`(dirty 없음), `index`: 셸 `AssetIndex`
  - `cookedRoot`: 원천 루트(머티리얼은 쓰지 않는다), `stagingDirectory`·`reusable`·`verifyNuggets`: 빈 값
  - 포인터는 호출 동안만 유효하다. listener는 원천을 다시 부르지 않는다(부르면 `WrongContext`).
- **`OnEntriesChanged`.** client가 sink `AddEntries`를 성공한 직후 그 묶음으로 부른다. removed는 덮인 옛 항목과 remove한 항목, added는 새 항목이다. 같은 항목이라 뺀 것은 어느 쪽에도 없다.
  - 호출 문맥: client `Pump` 안이다. `Deliver`면 각 Engine 프레임 안(OnFrameBegin — Tryout `RunFrame` 안), `CookAndDeliver`면 `LoadBlocking` 호출 자리다(게임 코드의 `LoadBlocking`이면 프레임 안). listener는 어느 쪽에서도 같은 일을 해야 한다(프레임 밖이라고 가정하지 않는다). 같은 Game 스레드라 경합은 없지만 오래 걸리면 그 프레임이 늦는다. 무거운 일(snapshot 다시 만들기 등)은 표시만 하고 다음 `OnPrepared`·셸 Tick으로 미루는 것을 권한다.
  - client는 넘긴 항목의 복사본을 둔다. 옛 항목은 같은 칸이 덮인 뒤 로더 표에 없으므로 removed의 유일한 출처다. client를 파괴할 때(AssetManager가 먼저 끝난 뒤) 남은 복사본 전부를 removed로 부른다.
  - 원자성 순서:
    1. 넘길 묶음의 복사본 용량과 깊은 복사를 sink `AddEntries` 전에 잡는다. 실패하면 그 준비는 바뀐 것 없이 그 오류로 Failed다.
    2. sink `AddEntries`(로더·AssetManager commit).
    3. 새 복사본을 client 표에 넣는다(할당 없음 — 1에서 잡음).
    4. listener를 부른다(removed는 옛 복사본, added는 새 복사본).
    5. 옛 복사본을 놓는다.

**6. EngineAssets — 원천 모드(EPS8).**
- `EditorAssetSourceService`(EditorAssetSource 공개, 호스트 서비스 — 원천 포인터·원천 쿠킹 루트·호스트 프로파일)를 셸이 모듈 로더 서비스 표에 올린다. 원천은 Developer 모듈이라 Release 구성에는 없다.
- `EngineAssetsSubsystem::Initialize`가 서비스를 찾고 CVar `asset.editor_source`(기본 참)가 참이면 원천 모드로 만든다. 거짓이면 지금처럼 쿠킹 루트를 읽는다(시험·미리보기 Engine이 빠지는 길).
  - 매니페스트 = `MakeEditorSourceManifest`, 쿠킹 루트 = 원천 루트, 준비자 = `CreateClient()`
  - 서명 봉투 검사는 하지 않는다(원천 매니페스트에는 서명이 없다 — 개발 빌드 전용).
  - `asset.cooked_root`가 설정돼 있으면 무시하고 Info 로그를 남긴다("asset.cooked_root {Root} is ignored in editor package source mode").
  - 나머지(이름 pool·TypeRegistry·PostLoad handler·streamed IO·worker·`inFrame`·Pump·GC)는 지금과 같다. 그래서 Engine마다 계약이 그대로다.
  - Info 로그를 남긴다: "Engine {Name} reads assets from the editor package source".
- `Manifest()`·`CookedRoot()`는 원천 매니페스트(머리만 — 항목은 로더 표에만 있어 entries는 늘 빈다. 매니페스트 항목을 읽는 도구는 원천 모드에서 쓸 수 없다)·원천 루트를 돌려준다. 렌더러는 backend 표를 이 머리에서 만든다. 엔진 셰이더는 `DevelopmentShaderProvider`가 공급한다.
- 셸 viewport의 AssetManager도 같은 생성 함수로 만든다(EngineAssets가 생성 코드를 공개 함수로 나눈다: `CreateEngineAssetManager(config, out)`).
- 서비스는 그것을 쓰는 AssetManager(client)가 모두 끝난 뒤에 내린다.

### 22.5 파생 데이터 확인(37.8절 요청)

| 데이터 | SP-AS5로 오는가 | 근거 |
|---|---|---|
| 텍스처 mip | 온다 | 텍스처 처리기가 쿠킹 패키지·sidecar에 쓴다(12·20·21장). 기존 렌더 업로드 경로가 쓴다 |
| 메시 버퍼(Static·Skeletal·Polyte) | 온다 | 메시 처리기가 쿠킹 패키지·bulk에 쓴다 |
| 머티리얼 상수·텍스처 참조 | 온다 | 머티리얼 패키지 |
| 머티리얼 셰이더 | **오지 않는다** | `Project` 셰이더 라이브러리는 비에셋 산출물이다(10.3절). SP-AS6으로 나눈다(EPS9). 원천은 SP-AS6에 준비 통지·항목 변화를 내놓는다(EPS11). SP-AS6은 `DevelopmentShaderProvider`의 `Project` 묶음으로 공급한다(MaterialSystem 11.6절). 원천 모드에서는 엔진 기본 머티리얼 셰이더도 `Project`에서 오므로, SP-AS6 렌더 연결(MDS-3) 전에는 원천 모드 Engine이 머티리얼을 그릴 수 없다(렌더러 Fatal) |
| 엔진 셰이더 | 원천과 무관 | 개발 빌드는 `DevelopmentShaderProvider`가 공급한다 |

### 22.6 한계·UE와 다른 점

- **저장하지 않은 편집은 보이지 않는다**(EPS2). UE PIE는 메모리 UObject라 보인다. 후속으로 열린 셸 집합의 메모리 상태를 쿠킹 입력으로 받게 넓힐 수 있다(35.6절).
- **첫 준비는 AS5f 전까지 Game 스레드에서 쿠킹한다**(EPS10). 큰 텍스처의 첫 압축이 그 프레임을 늦춘다. 처리기 안 병렬·너겟 캐시·디스크 캐시로 줄어든다. UE는 뒤에서 빌드하며 기본 텍스처를 쓰고, Rocks는 대체를 쓰지 않고 기다린다.
- **상주 중인 에셋은 저장해도 바뀌지 않는다.** Discard 뒤 다음 요청부터 새 것이고, 그 사이 Warning이 (client, 에셋, 버전)마다 한 번 남는다. 그동안 새로 준비한 다른 에셋은 새 버전 기준으로 쿠킹되어 섞인 버전이 될 수 있다(예: 새 S가 옛 T를 가리킴).
- **같은 에셋을 셸과 Tryout이 각자 읽는다**(EPS8). 메모리가 두 벌이다. 쿠킹은 한 번이다.
- **같은 프로젝트를 두 에디터 프로세스가 열면** 둘째의 원천이 시작하지 않는다(원천 루트 잠금).
- **EditorOnly 클래스 에셋은 원천으로 읽을 수 없다**(런타임 꼴이 없다).
- **준비마다 PrimaryAsset 규칙 타입 전체를 훑는다.** 원천 대상 계산도 게임 쿠킹과 같은 PrimaryAsset 판정(규칙 타입의 `ListByType`)을 먼저 하므로 비용이 요청 폐포가 아니라 프로젝트 크기에 비례한다. 재서 문제가 되면 큐에 든 항목만 그 자리에서 판정하게 바꾼다(AS5f 준비 thread 설계 때 함께 본다).
- **세션 중 쌓인 옛 쿠킹 파일**은 다음 Initialize 정리에서 지운다.
- **지운 id의 빈 칸은 남는다.** 같은 id를 다시 더하지 않으면 로더 포인터 칸·id 색인·AssetManager `entryPackage` 칸이 늘기만 한다. 로더 키 byte는 덧붙이기만 해서 덮을 때마다 옛 키가 남는다. 이름 바꾸기가 잦은 긴 세션에서 커지고, Engine(AssetManager)을 다시 만들 때 사라진다.
- **셸 렌더 장치를 바꾸면 기록을 버린다**(EPS11). 프로필 해시가 cookKey 입력이라 다시 쿠킹한다. 처리기 산출물은 너겟 캐시로 재사용되어 비용은 주로 패키지 쓰기다.
- **장치 형식은 원천 Initialize 설정이다.** 장치를 바꾸려면 원천을 다시 만든다. 그 전에 모든 client·AssetManager(Engine)를 끝내야 한다(수명 Fatal 규칙): Tryout을 멈추고 셸 viewport의 AssetManager를 내린 뒤 원천을 파괴·재생성하고 다시 연결한다. 셸이 이 순서를 지원하지 않으면 에디터 재시작이다.
- **확정마다 경로 키 순서 전체를 병합한다**(O(표 크기)). 원천 모드는 빈 표에서 시작해 표가 작다. EngineAssets 원천 모드에서 큰 표에 자주 넘기면 비용이 커질 수 있다. 재서 문제가 되면 증분 색인으로 바꾼다.
- **원천 루트는 디렉터리 동기화를 하지 않는다**(22.4절 5 "AS5d 세부" 쿠킹 3). 전원이 꺼지면 파일이나 기록이 없을 수 있고, 그러면 다음 세션이 다시 쿠킹한다(캐시라 정확성은 그대로다).
- **준비마다 기록 전체를 다시 쓴다.** 비용이 기록 크기(이번 세션까지 쿠킹한 에셋 수)에 비례한다. 재서 문제가 되면 덧붙이기 기록이나 몇 준비마다 쓰기로 바꾼다.
- **세션 중 확인한 항목은 SHA를 다시 재지 않는다.** 바깥에서 `Saved/EditorCooked` 파일을 지우거나 크기를 바꾸면 다시 쿠킹하지만, 같은 크기로 내용만 바꾸면 못 본다(다음 세션은 다시 잰다).
- **UE와 쿠킹 캐시 꼴이 다르다.** UE cook-on-the-fly는 서버(쿠커)가 요청마다 비동기로 쿠킹해 Zen 저장소에 쓴다(22.1절). Rocks는 에디터 프로세스 안에서 Game 스레드로 쿠킹하고(AS5f 전), 기록 파일과 내용 주소 파일을 쓴다.
- **색인이 낡으면 준비가 실패한다**(22.4절 5의 5). 색인은 파일 크기·mtime으로 바뀜을 보므로, 같은 크기·같은 mtime tick으로 바깥에서 바꾼 파일은 놓칠 수 있다(AssetIndex 규칙과 같다).

### 22.7 단계와 시험

모든 단계는 에셋 시험 규칙([14장](14-Verification/README.ko.md) — 완료 조건 넷)을 따른다:
- 요구 대조표에 행을 더한다.
- 새 파일의 분기 coverage를 14.1.1의 방식으로 재고 기록한다.
- 할당·IO 실패 주입을 넣는다.
- 동시성은 gate로 결정적으로 만든다.

| 단계 | 내용 | 시험 |
|---|---|---|
| AS5a | 로더 항목 표(칸 → 항목 포인터·소유 표시·id 색인·경로 색인 갱신)·`PrepareAddEntries`·`CommitAddEntries`·`AbandonAddEntries`·`EntryReplaceState`·`CopyCookedManifestEntry`·`SameCookedManifestEntry`·`MakeEditorSourceManifest`, AssetManager `AddEntries` 묶음(EPS4) | 덧붙인 항목 로드. Hard·bundle 대상 없음 `InvalidArgument`. 같은 항목은 상주 중이어도 무동작. 남는 항목이 가리키는 id remove `InvalidArgument`. 해석기 빈 칸 `MissingDependency`(방어 — 공개 API로 닿지 않는다, coverage 기록). 공개·Pending·PostLoading id `Busy`(detail Held), Retired 칸 바꾸기 성공. tombstone 조회 `NotFound`. 경로 충돌 `AlreadyExists`·빼는 것과 겹침 허용. 콜백 안 `WrongContext`. 할당 실패 주입(로더·AssetManager 표 각각, remove를 섞은 묶음·빈 칸 재사용 묶음 — 무변화). worker가 항목 포인터를 쥔 동안 표 포인터 배열이 다시 할당되는 추가(gate — 진행 중 job의 항목 주소 불변). tombstone 칸 재사용(같은 번호, AssetManager 표 크기 그대로). remove 대상 없음·빈 칸 `NotFound`, remove null id·add·remove 같은 id·한 목록 두 번 `InvalidArgument`. 남는 항목의 bundle 구성원 remove `InvalidArgument`. 준비 묶음 중 다른 로더 호출·두 번째 Prepare Fatal(죽음 시험), Abandon 뒤 표·색인 그대로·두 번째 되풀이부터 산 할당 수 그대로(첫 준비가 늘린 표 용량은 남는다). `Loader()`로 직접 바꾼 뒤 AssetManager `Pump` Fatal(죽음 시험). 오류 우선: 항목 규칙 위반과 Busy가 겹치면 `InvalidArgument`, remove `NotFound`와 Busy가 겹치면 `NotFound`, Busy와 경로 충돌이 겹치면 `Busy`, 불변식 위반과 경로 충돌이 겹치면 `InvalidArgument`. remove 없으면 표를 훑지 않음(`entryInvariantScans` 계수). 버린 단위의 IO를 gate로 붙잡은 동안 `Draining`·덮기·빼기 `Busy`(detail Draining), gate를 풀고 Pump하면 `Free`. worker 단계에서 버린 작업, 실패한 단위의 남은 IO, 버린 IO가 남은 채 재요청(Held → 공개·퇴출 뒤 Draining)도 같다. 고정 seed 무작위 묶음(덧붙이기·덮기·경로 옮기기·빼기·빈 칸 재사용) 수백 번을 단순 모델과 대조(결과·칸·항목·모든 경로 키). `MakeEditorSourceManifest` 머리 칸(`HashCookHeader`·backend 표·쿠커 버전·검증 통과·할당 실패면 빈 매니페스트) — 원천 쿠킹 패키지 Summary와의 대조는 AS5b·AS5d. 빌린 칸 덮기 → 다시 덮기 → remove의 해제 횟수(allocator 계수). 기존 로더·AssetManager 시험 회귀 |
| AS5b | `AssetPackagePreparer`·`AssetEntrySink`·Preparing·조회 순서·PrimaryInfo·Estimate `NotReady`(EPS5) | 손으로 돌리는 준비자로: 준비 뒤 로드·callback 한 번. 상주·진행 중 대상은 준비하지 않음(Begin 0회). 준비 실패 진단·Error 로그. 취소 토큰·Cancel·Revoke·Shutdown 중 Preparing(준비 handle 놓음). 겹치는 폐포의 두 티켓 중 하나 취소. 동기 NotFound·InvalidArgument. Ready 뒤 로더 요청 동기 실패. `LoadBlocking` 준비 포함(CookAndDeliver, Draining 미룸 뒤 성공, 진전 없음 Fatal 죽음 시험, 대기 계수). 이미 상주한 의존. 지운 에셋 `FindByPath`·`AssetType`(준비자 우선). PrimaryAsset·bundle 구성원 준비, Estimate `NotReady`. `RunWhenReady` 표 밖 id. 준비자 Pump 중 공개 API `WrongContext`, sink `AddEntries`는 됨. 준비자 Pump 오류(나머지 단계는 돎·처음 오류). Ready 뒤 같은 넘기기의 remove로 동기 `NotFound`. 쿠킹이 끝났지만 Draining으로 미룬 handle은 Pending(티켓이 옛 항목을 로드하지 않음). 같은 기록의 handle 중 경로 충돌로 빠진 구성원만 `Busy`, 나머지 Ready. Discarding 중 재요청 → 새 판 로드·옛 판 Discard 완료. Estimate는 Begin하지 않음. 할당 실패(티켓·sink 넘기기). 준비자 없음 회귀 |
| AS5c | `CookTargetMode::EditorSource`, `CookRootKind`(EPS7, 22.4절 4) | 뿌리·Hard·bundle 폐포. Soft 안 따라감. 역방향 Build 없음. 에디터 콘텐츠·neverCook 포함(neverCook 에셋을 Hard로 가리키는 뿌리 → 원천은 둘 다 대상, 게임은 오류). EditorOnly 클래스 오류(Hard·인자 뿌리). 원천 디렉터리 인자 `InvalidArgument`. 루트·잠금 이름, `Unset` 거부. 게임 쿠킹 시험 회귀 |
| AS5d | `EditorAssetSource` 모듈(EPS1–EPS3, EPS6), 원천 프로필·설정(EPS11 — `deviceShaderFormats`·렌더 경로 전체) | 원천 프로필 `shaderFormats`·`renderPaths` 값과 빈 목록 `InvalidArgument`. 판정 helper가 대상 계산 `primary`·EditorOnly 판정과 같음. verified 재사용(SHA 생략·지운 파일과 크기 바뀐 파일은 다시 쿠킹·수 불일치 `InvalidArgument`). `RemoveUnreferenced` Begin 전 `InvalidArgument`. Initialize 거르기(지운 id·바뀐 경로·전이)와 실패 뒤 잠금 해제·재호출, 성공 뒤 재호출 `InvalidArgument`. 기록 병합의 경로 재사용·전이 제외(쓰기가 계속 성공). Begin 뒤 의존이 끊긴 구성원 handle도 Ready, 지운 구성원 handle만 `NotFound`. 닫기 실패 주입 → 고장 상태(`Tick`·`Begin` 실패, `Deliver`는 됨). 깨진 bundle 태그 `PrimaryInfo` `CorruptData`. 에디터 패키지 텍스처를 요청해 mip·`OpenStreamedBulk` sidecar 읽기. 두 번째 실행 쿠킹 0(기록 재사용). 저장 뒤 Discard·재요청이 새 내용. 상주 중 변경 Warning·옛 항목. 지움·이름 바꿈·경로 재사용. 처리기 실패 진단·Error 로그. `Begin` 뒤 클래스가 EditorOnly로 바뀐 뿌리의 handle만 Failed(`NeverCookReferenced`, asset = 그 에셋)·같은 기록의 다른 handle은 Ready, Hard로만 닿은 에셋이 바뀌면 기록 전체 Failed. 색인 낡음 실패. 루트 잠금 Busy. 시작 정리. 기록 머리 불일치 버림. 쿠킹 결과가 같은 원천 프로필·설정으로 `CookPackages`를 직접 부른 결과와 byte가 같음. 장치 backend가 graphics·preview 목록일 때 각각의 원천 프로필, 목록에 없는 장치 `InvalidArgument` |
| AS5e | `EditorAssetSourceService`·client·EngineAssets 원천 모드·`asset.editor_source`·`CreateEngineAssetManager`(EPS8), listener(EPS11, MAS14) | 버린 단위의 IO를 gate로 붙잡은 채 재요청하면 넘기기 보류(Warning·Failed 없음), gate를 풀면 넘김 성공. `OnPrepared` 칸(packages 폐포·오름차순, 재사용만인 준비도 부름, listener 재진입 `WrongContext`). `OnEntriesChanged` 덮기·remove·같은 항목 없음·client 파괴 때 전부 removed. 복사본 할당 실패 주입이면 그 준비 Failed·로더 표 무변화. 첫 client 뒤 `AddListener` `InvalidArgument`. listener 안 AssetManager `RequestAsset`·원천 `Begin`·`AddListener` `WrongContext`. 남은 listener로 원천 파괴 Fatal(죽음 시험). Engine 둘이 같은 원천으로 각자 로드(이름 pool 각자). 쿠킹은 한 번. 같은 기록을 상주 상태가 다른 두 client가 받음(한쪽은 Warning·옛 항목). 넘기기 전에 한쪽이 놓음. 한쪽에만 낡은 경로. 상주 공용 머티리얼에 기대는 새 메시(Busy 아님). `asset.editor_source` 거짓이면 쿠킹 루트. 종료 순서. client가 남았는데 원천 파괴하면 Fatal(죽음 시험). `Manifest()` backend 머리 |
| AS5f | 준비 thread(EPS10): 원천 집합을 준비 스레드가 소유하고, 색인은 스냅숏으로 넘긴다(설계는 이 단계 시작 때 이 장에 더한다) | gate로 Game 스레드가 기다리지 않음을 단언, 취소·종료 경합, 고정 seed 퍼징 |

AS5e 뒤 Rocks Studio와 머티리얼 세션(MDS-2 시작)에 알린다(셸 연결, 35·37장 서술 — AssetManager는 Engine마다·원천 공유). 셸이 원천 모드로 그리는 일(ST9b4·Tryout 화면)은 SP-AS6 MDS-3 뒤다. 그 전의 AS5 시험은 렌더러 없이 돈다.

### 22.8 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-15 | 설계: UE 사실, EPS1–EPS9, 구조, 파생 데이터 확인, 한계, 단계 AS5a–AS5e |
| 2 | 2026-12-15 | 리뷰 1차 반영:<br>- 항목 추가는 AssetManager를 거친다(로더·AssetManager 표 한 묶음, 같은 칸 덮기, id 색인).<br>- 대상은 늘 폐포 전체이고 재사용은 `PlanCookReuse`다.<br>- 상주 변경은 묶음에서 빼고 Warning을 남긴다.<br>- 내용 주소 게시 규칙과 시작 정리를 넣었다.<br>- `CookRootKind`·잠금 순서를 정했다.<br>- PrimaryAsset·bundle 규칙을 넣었다.<br>- AssetManager는 Engine마다·원천 공유로 바꿨다(이름 pool·TypeRegistry 계약).<br>- 준비는 동기이고 AS5f에서 thread로 옮긴다.<br>- 지움·이름 바꿈과 색인 우선 조회를 넣었다.<br>- 시험 기준을 보강했다.<br>- UE 인용을 바로잡았다. |
| 3 | 2026-12-15 | 리뷰 2차 반영:<br>- AssetManager마다 client를 두고, 쿠킹은 셸 `Tick`(프레임 밖)이나 `CookAndDeliver`에서 한다.<br>- 넘길 때 그 sink 기준으로 정한다(같은 항목 무동작, 바꿀 수 없으면 키와 상관없이 뺌, 경로 겹침 처리).<br>- remove 불변식 검사와 해석기 방어를 넣었다.<br>- AddEntries 두 단계 순서를 정했다.<br>- 원천 모드 서명·`asset.cooked_root`·`asset.editor_source`를 정했다.<br>- 시험을 보강했다. |
| 4 | 2026-12-15 | 리뷰 3차(필수 없음) 권장 반영:<br>- 기록은 Pending일 때만 공유한다.<br>- 요청 에셋이 빠지면 같은 항목일 때만 진행한다.<br>- 경로 충돌 처리는 고정점으로 정했다.<br>- Tick 순서·`CookAndDeliver` 우선·Tick 없는 호스트를 적었다.<br>- 역방향 Hard 색인을 두었다. |
| 5 | 2026-12-15 | SP-AS6 요청(MaterialSystem 16절 MAS14) 반영과 리뷰:<br>- EPS11, listener `OnPrepared`·`OnEntriesChanged`(호출 문맥·후보 packages·`CloseOpened`·재진입·늦은 구독 거부·복사본 원자성 순서).<br>- 원천 프로필은 장치 backend로 줄이고 `renderPaths` 전체.<br>- 22.5 머티리얼 셰이더 행, 장치 변경 한계·방법, AS5d byte 대조를 같은 원천 프로필·설정의 `CookPackages` 결과로 정정, 매니페스트 머리는 원천 프로필.<br>- AS5a 구현 세부: 항목별 할당·소유 표시, tombstone 칸 재사용과 누적 한계, `EntryReplaceState`(Free·Held·Draining — Draining은 넘기기를 미룸), remove 불변식은 표 훑기, 오류 순서, 준비 묶음 계약 위반 Fatal, `AbandonAddEntries`.<br>- MDS-3 전 원천 모드 화면 불가. |
| 6 | 2026-12-15 | AS5a 구현 리뷰 반영:<br>- 판정용 임시 할당 실패는 그 자리 오류, `Busy` detail, remove null id `InvalidArgument`, `entryInvariantScans`.<br>- `Loader()` 직접 변경 Fatal, sink는 내부 경로(AS5b).<br>- `MakeEditorSourceManifest` 서명과 `HashCookHeader` 공유.<br>- 한계: id 색인·키 byte 누적, 확정 병합 비용.<br>- AS5a 시험 보강. |
| 7 | 2026-12-15 | AS5b 세부(리뷰 반영 — 요청 에셋 Held면 지금 항목으로 진행·Busy는 경로 충돌만, CookAndDeliver는 client의 Pending 전부, 준비자 Pump 오류는 나머지 단계 진행, Pending 폐포에 Begin이 붙음, Discarding 경계, Estimate는 Begin 안 함·옛 크기 한계, LoadBlocking은 프레임 안일 수 있음, 조회 오류, AS5f 판정 재설계 메모, handle의 Ready = 넘기기 마침, 넘기기 판정은 handle마다):<br>- 준비 시작 조건(상주·Held면 준비 안 함), Preparing 티켓 진행(Ready → 로더 요청, 취소 토큰).<br>- `AssetPrimaryInfo`에 bundle 구성원(색인 bundle 태그), out 인자.<br>- `LoadBlocking` 준비 반복과 진전 없음 Fatal, 준비 대기 계수는 AssetManager snapshot.<br>- `RunWhenReady` 표 밖 id, `AssetManager::FindByPath`·`AssetType`, 준비 기록은 원천 Describe(AS5d). |
| 8 | 2026-12-15 | AS5c 세부: 원천 모드 요청 조건(`paths` 필수·`existing` null), 인자 뿌리 EditorOnly 오류, `removed`·`excluded` 빔, `CookRootKind` API(기본값 없는 인자, 종류까지 대조하는 `IsHeldFor`). 리뷰 반영: `rootKind` 기본값 `Unset`·거부, `Begin` 뒤 EditorOnly로 바뀐 뿌리의 Failed, 원천 모드는 neverCook·`/Engine/Editor`에 진단 없음, 원천 인자는 에셋 경로뿐(디렉터리 `InvalidArgument`), PrimaryAsset 판정 비용 한계. |
| 9 | 2026-12-15 | AS5d 세부: 원천 프로필 함수, 판정 helper(`IsCookEditorOnlyType`·`IsCookPrimaryAsset`), 재사용 verified 표지, `RemoveUnreferenced` 공개, 설정 칸, Initialize 순서·기록 파일, 준비 기록 표, 쿠킹 한 번의 순서(뿌리 경로 다시 찾기·Finish 없음·색인 낡음·기록 갱신·연 패키지 닫기), client·`Tick`·`Describe`, 스레드·수명. AS5d1–AS5d3 나눔. 리뷰 반영: 원천은 준비자가 아니고 client가 준비자, 기록 병합·Initialize 거르기(경로 키 겹침·전이 제외), 쿠킹 뿌리는 붙은 handle 에셋 전부(지운 것만 `NotFound`), 3단계 함수 오류 Failed, 닫기 실패 뒤 고장 상태, verified는 SHA만 생략(존재·크기 확인 유지), `PrimaryInfo` 깨진 bundle 태그 `CorruptData`, Initialize 실패 정리·재호출, `Tick` 오류 목록, `OnPrepared` 용어(기록 Cooked), 22.6 한계 넷, 나눔 경계 조정. AS5d1 코드 리뷰 반영: `IsCookPrimaryAsset`은 모든 규칙의 타입·디렉터리를 검사(오류는 `MarkPrimaryAssets`와 같음), Initialize 거르기는 같은 id 파일 둘(`AlreadyExists`)도 빼고 그 밖의 색인 오류는 Initialize 오류, verified는 존재·크기를 `Stat`으로 확인, AS5d2에 소유 스레드 검사(`WrongThread`)·병합 전이 제외는 역표·대기열로. |
| 10 | 2026-12-15 | AS5d2 세부: AS5d2a·AS5d2b 나눔, client는 AS5d3까지 `AssetPackagePreparer`를 상속하지 않음, `CreateClient`·`DestroyClient`·`Describe`·`EditorAssetSourceStats`·시계 설정, 스레드 검사 규칙(Result는 `WrongThread`, 그 밖 Fatal), handle 표(원천 하나·세대 1부터)·기록 표, 폐포 계산·붙기·Release·Status, Begin 오류 순서, 조회 셋, bundle 태그 helper (`CollectCookBundles`·`CookBundleTagsValid`), 쿠킹 세부(handle 실패 `AlreadyExists`, 진단 실패의 error, 기록 머리, 쓰기 실패 Warning). 리뷰 반영: 고장 상태 진입 때 남은 Pending 기록 Failed, 기록 실패 error 표(색인 낡음 `MissingDependency`)·handle 실패 error 표, 폐포는 새 기록 때만, `CookPrimaryAssetJudge`, AS5d3 넘김 표지 자리·Cooked 뒤 handle 0이면 버림, 기록 머리 맞추기(AS5d2a), 설정 칸 목록, 세대 넘침, 죽음 시험 목록, Status 우선, `lastRoot` 뜻. AS5d2a 코드 리뷰 반영: `priority` 범위 검사, 원천 소멸자 스레드 검사, client 생성 열쇠, AS5d2b 시험이 맡는 우선순위·Failed 경로, PrimaryInfo `CorruptData` 문장. |
| 11 | 2026-12-15 | AS5d2b 구현 맞춤: 색인 낡음의 error는 `NotFound`(진단 `MissingDependency` — `ErrorCode`에 MissingDependency가 없다, 로더 Hard 대상 해석 실패와 같은 짝), 쿠킹 로그의 뿌리 표기는 기록 뿌리 id(`{Root}`), 함수 오류 Error 로그 한 줄. |
