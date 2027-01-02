# 4. 런타임

새 Runtime 모듈 `WorldStreaming`의 World Subsystem `WorldStreamingSubsystem`이 맡는다. 게임 World 전용(`WorldSubsystemGameOnly`)이고 `LevelLoader`에 의존한다. 주 Level이 스트리밍 레벨이 아니면 아무 일도 하지 않는다.

모듈 의존은 `WorldStreaming → LevelAssets → World`다. Gameplay(`PlayerController`)와 컴포넌트 모듈은 `WorldStreaming`에 의존하지 않는다. 그래서 소스 데이터 형과 제공자 목록은 World에 둔다(4.2절).

## 4.1 구성과 시작

### 4.1.1 셀 공급자(`StreamingCellSource`)

정책은 셀을 어디서 읽는지 모른다. 셀 표와 준비는 `StreamingCellSource`가 준다. 구현은 둘이다: 쿠킹 레벨(`LevelLoader` — 4.3절)과 Tryout(4.12절). 시험은 완료 시점을 직접 정하는 가짜 공급자를 쓴다(타이밍에 기대지 않는다). 쿠킹 레벨이 아닌 공급자는 주 Level을 편입하기 전에 `WorldStreamingSubsystem::UseCellSource`로 준다.

```cpp
// 스트리밍 셀의 표와 본문 준비를 주는 쪽이다(정책은 이 창으로만 셀을 읽는다).
class StreamingCellSource {
public:
    virtual ~StreamingCellSource() = default;
    // 셀 표를 만든다. 시작할 때 한 번 불린다.
    virtual Result<Array<StreamingCellInfo>> MakeCells(Allocator& allocator) noexcept = 0;
    // WorldStreamingSettings::layers와 같은 순서의 층 종류다. 시작할 때 한 번 불린다.
    virtual Result<Array<WorldLayerType>> MakeLayerTypes(Allocator& allocator) noexcept = 0;
    // HLOD 셀의 격자. 설정의 격자 뒤에 이어진다(HLOD 5.3절). 기본은 빈 표.
    virtual Result<Array<StreamingGrid>> MakeHlodGrids(Allocator& allocator) noexcept;
    // 디버그 그리기에 쓸 층 색이다. 모르면(쿠킹 레벨) 빈 값이다.
    virtual Optional<Color> DebugLayerColor(uint16 layer) const noexcept;
    // cell 준비를 건다. 우선순위가 같으면 건 순서대로 준비한다.
    virtual Result<void> StartPrepare(uint32 cell, LoadPriority priority) noexcept = 0;
    // 걸린 준비의 우선순위를 바꾼다(걸리지 않았으면 아무것도 하지 않는다).
    virtual void SetPreparePriority(uint32 cell, LoadPriority priority) noexcept = 0;
    // 걸린 준비를 취소하고 끝난 결과를 놓는다.
    virtual void CancelPrepare(uint32 cell) noexcept = 0;
    // 끝났으면 결과를 out에 옮기고 참이다. 아직이면 거짓이다.
    virtual bool TakePrepared(uint32 cell, Result<PreparedLevel>& out) noexcept = 0;
    // 걸린 준비를 호출 스레드에서 끝낸다. 동기 구간(4.7.2절)은 구현이 안에서 연다.
    virtual Result<void> FinishPrepare(uint32 cell) noexcept = 0;
    // 다음 진행부터 Game 스레드 준비에 쓸 시간이다(0이면 한도 없음 — 4.6절).
    virtual void SetPrepareBudget(uint64 nanoseconds) noexcept = 0;
    // 마지막 진행이 Game 스레드 준비에 쓴 시간이다.
    virtual uint64 LastPrepareNanoseconds() const noexcept = 0;
};
```

`StreamingCellInfo`는 `StreamingCellRecord`(3.6절)에서 판정에 쓰지 않는 칸(본문·의존·칸 번호)을 뺀 값이다. `hlod`와 `hlodSources`는 든다. `StreamingCellIndex::Build`는 HLOD 셀이 HLOD 격자에만 있는지와 소스 셀이 자기보다 앞의 셀인지를 본다.

### 4.1.2 시작

1. Subsystem은 레벨 listener(`World::AddLevelListener`)를 단다. `Adopted`에서 그 Level이 `MainLevel()`이고 `streaming.enabled`면 "시작 대기"로 적는다. listener 안에서는 World 구조를 바꾸지 않는다.
2. World의 BeginPlay(`OnWorldBeginPlay` — Actor의 BeginPlay보다 먼저), 다음 판정(4.4절), 동기 구간(4.7.2절) 가운데 먼저 오는 것이 시작을 처리한다. 그래서 Actor는 BeginPlay에서 층을 바꿀 수 있다. Subsystem끼리는 BeginPlay 순서가 없으므로, 자기 BeginPlay에서 층을 만지는 Subsystem은 먼저 `OpenMap(World&)`을 부른다(이미 열렸으면 아무 일도 하지 않는다). `World::GetLevelAsset(주 Level)`의 lease를 `AssetManager::AcquireResidentLease`로 얻고(주 Level의 keepAlive가 상주를 보장한다) 셀 표를 복사한다.
3. 셀 표 검사: `layers`·`grid` 번호 범위, bounds 유한·크기 0 이상, 이름 중복 없음. 어기면 Error 한 줄과 상태 `Failed`이고 셀을 하나도 읽지 않는다. 주 Level은 그대로 남는다.
4. 격자·단계마다 셀 좌표 → 셀 번호 목록 색인을 만든다(4.4.2절 질의).
5. 층 상태를 `initialState`로 채운다(4.4.4절). 이때의 상태는 listener에 알리지 않는다.
6. 공급자를 주지 않은 Tryout World는 셀로 나누지 않은 레벨을 편입한 것이라 스트리밍하지 않는다.

주 Level이 스트리밍 레벨인데 셀 표가 비면(모든 Actor가 항상 로드) 할 일이 없는 정상 상태다.

## 4.2 소스 제공자 등록

제공자 목록은 World가 가진다. Subsystem이 생기기 전이나 스트리밍을 쓰지 않는 World에서도 등록이 성공하고, 의존 방향도 지킨다.

```cpp
// 셀 스트리밍 소스 제공자를 더한다·뺀다(UE UWorldPartitionSubsystem::RegisterStreamingSourceProvider).
// provider는 뺄 때까지 살아 있어야 한다. 주인 객체(StreamingSourceOwner)가 있으면 그 객체가 끝난
// 뒤에는 부르지 않고 목록에서 뺀다. hook 안에서도 된다.
// 오류: 이미 있음 AlreadyExists, 없음 NotFound, 소스를 모으는 중(AppendStreamingSources 안) Busy,
// 할당 실패 OutOfMemory.
//
// 사용 예(컴포넌트 등록 hook):
//   (void)GetWorld()->AddStreamingSourceProvider(*this);
Result<void> World::AddStreamingSourceProvider(IStreamingSourceProvider& provider) noexcept;
Result<void> World::RemoveStreamingSourceProvider(IStreamingSourceProvider& provider) noexcept;
// 등록된 제공자의 지금 소스를 등록 순으로 out 끝에 더한다. 플레이어를 대신하는 제공자가 있으면
// 플레이어 제공자는 건너뛴다(2.6.2절). 하나가 실패하면 이번에 더한 것을 모두
// 뺀다. 모으는 중에 부르면 Busy다.
Result<void> World::CollectStreamingSources(Array<StreamingSource>& out) noexcept;
```

순서는 등록 순이다. 판정 결과는 순서와 무관하다(4.4절 — 셀마다 최솟값·OR로 합친다).

## 4.3 LevelLoader 확장

### 4.3.1 편입하지 않는 비동기 준비

```cpp
// 레벨 본문 하나를 읽어 편입 전 PreparedLevel까지 만든다(RequestLevel에서 편입만 뺀 것).
// options.streamingCell이 있으면 주 본문 대신 그 셀의 본문이다(3.6절).
// callback은 World::CanAdoptLevelNow()인 자리에서 정확히 한 번 온다(Tick 안이면 LevelStreaming 자리).
Result<LevelLoadTicket> LevelLoader::RequestPreparedLevel(const SoftObjectRef<LevelAsset>& level,
                                                          const LevelLoadOptions& options,
                                                          PreparedLevelCallback&& callback) noexcept;
// 걸린 요청을 호출 스레드에서 끝낸다(에셋은 LoadBlocking으로 합류, 읽기·검증은 완료를 기다린다).
// 결과는 callback으로 온다. 프레임 실행 중이면 WrongContext다(4.7.2절 동기 구간 안은 된다).
Result<void> LevelLoader::FinishRequest(const LevelLoadTicket& ticket) noexcept;
```

- `LevelLoadOptions`에 `int32 streamingCell = NoStreamingCell(−1)`을 더한다. 셀 요청은 `main`·`levelInstanceGuid`·항등이 아닌 `levelTransform`과 함께 쓸 수 없다(`InvalidArgument`). 번호가 셀 표 밖이면 `InvalidArgument`(callback으로 온다).
- 단계는 지금 상태 기계 그대로다: 에셋 준비 → 본문 읽기 → 해석 → worker 검증 → `PrepareLevelBody`. 셀 요청은 에셋 준비 단계에서 레벨 lease 뒤에 셀 `assets`를 모두 요청하고 다 준비될 때까지 기다린다. 하나라도 실패하면 셀 실패다(주 본문의 Hard 의존 실패와 같다).
- `PreparedLevel`의 keepAlive는 레벨 lease와 셀 `assets` lease 모두를 쥔다. 셀 Level이 World에서 지워질 때 함께 놓인다.
- 셀 요청은 그 셀의 조명 몫(`lightingPart`)을 본문과 함께 읽고, 그 텍스처를 셀 에셋과 같은 때에 요청한다(3.6절 규칙 5, Ignis 14.17.6절). 몫을 읽지 못하면 Warning을 남기고 조명 없이 편입한다. 전용 서버는 읽지 않는다. navigation 자료는 NV9b부터 셀 칸의 것을 본문과 함께 읽는다([내비게이션](../Navigation/08-StreamingCells.ko.md) 8.5절). 그 전에는 주 Level이 가진다.
- `RequestLevel`은 `RequestPreparedLevel`의 준비 결과를 그 자리에서 편입하는 것과 같게 다시 짠다(길 하나).
- 스트리밍 레벨을 `main` 없이 요청하면 `Unsupported`다(2.1절 규칙 1 — `LevelAsset::streaming` 칸으로 안다). 셀 요청은 예외다.
- 셀이 있는 레벨을 스트리밍 driver(4.3.2절)가 없는 World에서 `main`으로 요청하면 `Unsupported`다. 셀을 읽을 쪽이 없어 셀 Actor가 조용히 빠진 맵이 열리기 때문이다. 호스트는 World Subsystem 목록에 `WorldStreamingSubsystem::Type()`을 넣는다. 셀 요청은 driver 없이도 된다(셀을 직접 다루는 도구).
- 셀 본문은 셀용 검증(3.6절 — WorldSettings 0개·레벨 스크립트 0개)을 쓴다(`LevelBodyAdoptChecks::cell`).
- `LevelAdoptOptions::streamingCell`도 같은 조건을 편입에서 다시 본다. 셀은 `levelAsset`이 있어야 한다.
- `RequestLevel`의 요청은 편입까지 하므로 동기 구간 안에서 끝낼 수 없다(`WrongContext`). `AdoptPreparedLevel`도 구간 안에서는 `WrongContext`다.
- `FinishRequest`는 시작하기 전에 자리를 본다: `World::CanAdoptLevelNow()`와 `AssetManager::CheckBlocking()`(지금 `LoadBlocking`을 부를 수 있는지). 거절하면 `WrongContext`이고 요청은 그대로 걸려 있다. 결과는 요청의 callback으로 온다 — 요청이 실패해도 `FinishRequest`는 성공이다. 결과 callback 안에서 다른 요청에 불러도 된다. 시작하면 요청의 우선순위를 `Critical`로 올린다(남은 읽기가 큐의 다른 읽기를 기다리지 않게). 레벨 준비 중에 부른 hook(`ReadCookedLevelData` 등) 안에서도 `WrongContext`다 — 같은 요청을 두 번 준비하지 않는다. 같은 자리의 `Advance`는 아무것도 하지 않는다.
- 결과 callback은 성공이든 실패든 `World::CanAdoptLevelNow()`인 자리에서 온다(`RequestLevel`도 같다). World Tick 안(`OnTick`)에서 실패한 요청은 정리와 로그를 바로 하고 결과만 `LevelStreaming` 자리로 미룬다(`LevelLoaderStats::deferredFailures`). World가 끝날 때 오는 결과만 예외다: 미뤄 둔 실패는 그 오류로, 나머지는 `ShuttingDown`으로 한 번 온다.
- 준비나 편입 중에 부른 hook이 티켓을 놓으면 결과는 오지 않는다. 준비한 레벨은 버리고, 이미 편입했으면 내린다.
- 동기 `PrepareLevelNow`도 `streamingCell`을 받는다.
- **우선순위 바꾸기**: `AssetManager::SetPriority(const LoadTicket&, LoadPriority)`와 `LevelLoader::SetPriority(const LevelLoadTicket&, LoadPriority)`를 더한다. 지금은 `AssetLoader::SetPriority`에만 있고 밖에서 로더를 직접 부르는 것은 계약 위반이다. 로더의 단위 우선순위는 올라가기만 하고 읽기 요청에는 이미 시작한 것이 있으므로, 내리는 것은 아직 시작하지 않은 단계에만 듣는다. 끝난 요청이면 아무 일도 하지 않는다. 로더의 값은 셀 에셋 요청과, 아직 제출하지 않은 본문 읽기(`BulkReadHandle::SetPriority`)에도 간다. 에디터 원천 모드에서는 쿠킹 준비 순서도 바꾼다(`AssetPackagePreparer::SetPriority`).
- **준비 시간 한도**: 지금 `Advance`는 검증이 끝난 요청을 한 번에 모두 준비한다. `LevelLoader::SetPrepareBudget(LevelPrepareBudget{nanoseconds, clock})`을 더해 `Advance` 한 번이 `PrepareLevelBody`에 쓰는 시간을 제한한다. 넘으면 나머지는 검증 끝 상태로 다음 `Advance`를 기다린다. 한 번에 적어도 하나는 준비한다. 순서는 우선순위, 같으면 요청 순이다. `main` 요청과 `FinishRequest`에는 적용하지 않는다. 한도 때문에 요청을 남긴 횟수는 `LevelLoaderStats::budgetStops`다. 기본은 한도 없음이고 스트리밍 Subsystem이 시작할 때 정하고 끝날 때 되돌린다.

### 4.3.2 스트리밍 자리의 순서

엔진 단계 `EngineStage::LevelStreaming`의 콜백은 자리마다 하나이고 `LevelLoader`가 쥔다. 정책은 그 앞뒤에 낀다.

```cpp
class LevelStreamingDriver {
public:
    // 로더가 요청을 진행하기 전이다: 판정·요청·취소·내림.
    virtual void BeforeAdvance(World& world, const TickContext& context) noexcept = 0;
    // 로더가 요청을 진행한 뒤다: 준비된 셀 편입.
    virtual void AfterAdvance(World& world, const TickContext& context) noexcept = 0;
protected:
    ~LevelStreamingDriver() = default;
};
Result<void> LevelLoader::SetStreamingDriver(LevelStreamingDriver* driver) noexcept;   // 하나, null이면 뗀다
```

- 이미 다른 정책이 있으면 `AlreadyExists`, World가 끝나는 중이면 `ShuttingDown`이다. World가 끝나면 로더가 뗀다.
- 정책이 `BeforeAdvance` 안에서 자기를 떼면 그 프레임의 `AfterAdvance`는 불리지 않는다.
- 선언은 `LevelAssets/LevelStreamingDriver.h`에 있다.

이미 준비된 셀은 원하는 상태가 된 그 프레임에 편입된다. UE는 판정이 World Tick 안, 편입이 World Tick 뒤다. Rocks는 둘을 이 자리에서 잇달아 한다. 소스 위치가 같은 프레임의 이동·카메라 갱신 뒤 값이라는 점은 UE와 같다.

## 4.4 판정

### 4.4.1 셀 상태

| 상태 | 뜻 | UE |
| --- | --- | --- |
| `Unloaded` | 아무것도 없다 | Unloaded |
| `Loading` | 공급자에 준비가 걸려 있다 | 로드 중 streaming level |
| `Loaded` | `PreparedLevel`을 쥐고 있다. 객체는 있지만 World에 편입하지 않았다(수명 hook 없음) | Loaded(보이지 않음) |
| `Activated` | 편입했다 | Activated |
| `Failed` | 준비나 편입이 실패했다(4.6절) | FailedToLoad |

셀마다 "원하는 상태"(Unloaded·Loaded·Activated)와 "지금 상태"를 따로 가진다. 판정은 원하는 상태만 정하고, 진행 단계가 지금 상태를 옮긴다.

내리는 중인 옛 Level도 셀에 적는다. `World::DestroyLevel`은 다음 프레임 정리에서 끝난다. Actor의 Entity ID는 파괴를 요청할 때 빠지지만, prefab 추적 장부의 열쇠는 펼친 Actor가 정리될 때까지 남아 같은 배치를 다시 펼치면 `AlreadyExists`다. 그래서 그동안 다시 원하면 준비는 바로 걸고, 편입은 옛 Level이 `World::HasLevel`에서 사라진 뒤에 한다. 막고 기다리기에서는 정리가 저절로 돌지 않으므로 편입 앞에 `World::Settle`을 부른다(4.7.3절).

### 4.4.2 프레임 판정

`BeforeAdvance`에서 한다. pause 중이면 새 판정을 하지 않는다(UE `LevelTick.cpp:1861`). 걸린 준비는 계속 진행한다.

1. **소스 모으기.** 제공자마다 `AppendStreamingSources`. 실패하면 이번 판정을 버리고 앞 판정을 유지한다(Warning은 연속 실패의 첫 번째만). 위치·회전·속도가 유한하지 않거나 회전이 단위 quaternion이 아닌 소스는 Warning 뒤 뺀다. 반지름이나 각이 0 이하이거나 유한하지 않은 모양은 아무것도 고르지 않는다(UE `FSphericalSector::IsValid`와 같다 — 소스의 다른 모양은 그대로 쓴다).
2. **건너뛰기.** 소스(위치 400 cm, 회전 10도로 양자화 — UE 값)와 층 상태 번호가 앞 판정과 같고 처리할 셀이 남지 않았으면 끝낸다. 바라는 상태에 이르지 못한 셀이 있으면(`Failed` 제외) 조금만 움직여도 우선순위와 등급(4.7.4절)이 달라지므로 다시 고른다. 막고 기다리기(4.7.3절)도 늘 다시 고른다(UE `bCanOptimizeUpdate`). 비교 상대는 마지막으로 셀을 고를 때 쓴 소스라서, 조금씩 움직여도 그 자리에서 400 cm를 넘으면 다시 고른다. 회전 차이는 pitch·yaw·roll 차이의 합이다. 이름은 보지 않고, 속도는 0인지만 본다(UE도 속도 값을 해시에 넣지 않는다).
3. **셀 고르기.**
   - 공간 밖 셀은 늘 본다. 원하는 상태는 층 상태(4.4.4절)만큼이다.
   - 공간 셀은 소스 모양마다 고른다. 모양 반지름은 `useGridLoadingRange`면 격자 `loadingRange × loadingRangeScale`, 아니면 `radius`다. 모양이 없으면 격자 로드 범위 구 하나다. 소스가 고르지 않은 격자(`targetBehavior`·`targetGrids`)는 뺀다.
   - 색인에서 구가 덮는 좌표 칸의 셀을 찾고, 셀 `contentBounds`와 구(부채꼴이면 부채꼴)의 교차를 본다. 내용은 셀 칸 밖으로 나갈 수 있으므로(3.3절) 색인은 `contentBounds`가 닿는 모든 칸에 셀을 적는다. 여러 칸에서 같은 셀이 나오면 한 번만 본다. 덮는 칸 수가 그 단계의 셀 수보다 많으면 셀을 모두 훑는다. `is2D`나 `force2D`면 Z를 보지 않고, 소스와 모양의 yaw만 쓴다. 부채꼴의 각은 3D 격자에서도 XY 평면에서 상자 네 모서리로 본다(UE `FSphericalSector::IntersectsBox` — `WorldPartitionStreamingSource.cpp:226`).
   - 원하는 상태 = 소스 `targetState`와 셀 층 상태 가운데 낮은 것. 여러 소스가 고르면 높은 것이다(UE — 활성이 로드를 이긴다).
4. **정렬 값**을 셀마다 모은다(4.5절).
5. 고르지 않은 셀의 원하는 상태는 `Unloaded`다. **hysteresis는 없다**(UE와 같다 — WSD5).

### 4.4.3 진행

| 지금 → 원함 | 하는 일 |
| --- | --- |
| Unloaded → Loaded·Activated | 예산(4.5절) 안에서 `StartPrepare` → Loading |
| Loading → Unloaded | `CancelPrepare` → Unloaded |
| Loaded → Unloaded | `PreparedLevel`을 놓는다(객체는 GC가 회수) |
| Loaded → Activated | 편입(4.6절) |
| Activated → Unloaded | `World::DestroyLevel` |
| Activated → Loaded | 준비를 다시 건 뒤 `World::DestroyLevel` → Loading |

마지막 행은 UE와 다르다. UE는 레벨을 숨기기만 하고 같은 Actor를 다시 보이게 한다. Rocks에는 편입을 되돌리는 길이 없고, 끝난 Actor를 되살리는 것은 수명 계약(EndPlay 뒤 재사용 없음)을 깬다. 그래서 다시 읽은 새 Actor로 시작한다(WSD6). 준비를 먼저 거는 까닭은 에셋 lease가 이어져 다시 읽지 않게 하기 위해서다.

**내리기 미루기.** 편입한 셀을 내리거나 준비 상태로 낮추기 전에 `IStreamingCellHold`에 묻는다([HLOD](../Hlod/README.ko.md) 6.4절). 참이면 셀은 `Activated`로 남고 다음 판정에서 다시 묻는다. 다시 바라게 되면 그대로 쓴다.

- `WorldStreamingSubsystem::SetCellHold`로 하나를 단다. 스트리밍이 도는 동안에는 달 수 없다(`Busy`). 시작 알림을 놓치기 때문이다.
- 묻지 않는 때: 게임이 부탁한 기다리기(`AllCells`), 스트리밍 멈춤, 다시 올리기를 부탁받은 셀. 늦은 셀 때문에 거는 기다리기(`SlowCells`)에서는 묻는다.
- 같은 창으로 맵의 시작과 끝, 프레임마다의 진행(`AfterAdvance`의 편입 다음)도 알린다.
- 쥔 셀은 동시 준비 한도를 쓰지 않는다. `IsCellHeld`로 본다.

셀을 내리면 실행 중 바뀐 Actor 상태는 사라지고, 다시 올리면 저장된 처음 상태다(UE와 같다). 셀 밖으로 나간 셀 Actor도 그 셀과 함께 내려간다(EIP 10.4절). 실행 중 `SpawnActor`한 Actor는 지금 규칙대로 지정한 Level(기본 persistent Level)에 든다.

### 4.4.4 층 상태

```cpp
// layer의 실행 상태를 정한다(UE UDataLayerManager::SetDataLayerRuntimeState). recursive면 자식 층도 바꾼다.
// 다음 판정에 반영된다. 오류: 스트리밍하는 맵이 없음 Unsupported, World의 BeginPlay 전(4.1.2절) NotReady, 맵에 없는 층 NotFound,
// Editor 종류 층 InvalidArgument, 범위 밖 상태 InvalidArgument.
Result<void> SetLayerState(AssetId layer, WorldLayerState state, bool recursive) noexcept;
// 정한 상태와 실효 상태(부모 사슬의 최솟값)다. 오류는 위와 같다.
Result<WorldLayerState> GetLayerState(AssetId layer) const noexcept;
Result<WorldLayerState> GetEffectiveLayerState(AssetId layer) const noexcept;
```

- 셀의 층 상태: 층이 없으면 `Activated`. 있으면 실효 상태를 `layerOperator`로 합친다(`Or`는 최댓값, `And`는 최솟값).
- 실효 상태가 바뀐 층마다 listener(`AddLayerListener`)에 (층, 앞 상태, 새 상태)를 알린다(UE `OnDataLayerInstanceRuntimeStateChanged`). listener 안의 `SetLayerState`는 받는다. 그 알림은 지금 알림이 끝난 뒤 순서대로 나간다. listener 안에서 listener를 더하거나 빼면 `Busy`다.
- 실효 상태가 하나도 바뀌지 않으면 셀을 다시 고르지 않는다. `Editor` 종류의 층은 부모 사슬에서 없는 것처럼 건너뛴다.
- 권한 검사와 복제는 네트워크 단계 몫이다(4.9절).

## 4.5 정렬과 예산

정렬 비교 순서(UE `WorldPartitionRuntimeCellData.cpp:109-134`):

1. 셀을 고른 소스 `priority`의 최솟값. 작을수록 먼저다.
2. 계층 단계. 높을수록 먼저다(큰 물체 먼저).
3. 셀 `priority`. 작을수록 먼저다.
4. 공간 값의 최솟값. 작을수록 먼저다. 공간 값 = `clamp(거리² / 반지름², 0, 1) × (cos + 1) / 2`이고, `cos`는 소스 축과 (셀 내용 bounds의 가장 가까운 점 → 소스) 방향의 내적이다. 소스가 bounds 안이면 −1이다(값 0).
5. 셀 번호(결정적 동률 처리 — UE에는 없다).

공간 밖 셀의 정렬 값: 소스 `priority`는 `Normal`(128), 계층 단계는 255, 공간 값은 0이다. 보통 소스의 공간 셀보다 먼저이고, `High` 소스의 셀보다는 나중이다.

`velocity`가 0이 아니면 소스 축 = `normalize(전방 + velocity)`다. UE는 이것을 소스 칸 `bUseVelocityContributionToCellsSorting`(기본 거짓)으로 켠다. Rocks는 `velocity`를 채우는 것이 곧 켜는 것이다(2.6.1절 — 기본 0).

예산:

- 동시에 걸린 준비 수 상한은 CVar `world_streaming.max_loading_cells`(기본 4 — UE)다. 0 이하면 상한이 없다. 동기 구간(4.7.2절)과 서버(4.9절)에는 적용하지 않는다.
- 활성 후보를 먼저, 로드 후보를 나중에 채운다(UE).
- 준비는 정렬 순서대로 건다. 새로 고를 때마다 걸린 준비의 우선순위를 다시 정한다(`SetPreparePriority`): 소스 `priority`가 `High`(64) 이하인 활성 후보는 High, 나머지 활성 후보는 Normal, 로드 후보는 Low다. Critical은 막고 기다리기만 쓴다. 이미 `Activated`인 셀을 `Loaded`로 낮출 때의 다시 준비는 상한을 보지 않는다(편입한 셀을 상한이 빌 때까지 붙들지 않게).

## 4.6 편입과 시간 예산

`AfterAdvance`에서 한다.

1. 끝난 준비를 `TakePrepared`로 받아 `Loaded`로 옮긴다. 실패면 `Failed`다.
2. 활성을 원하는 `Loaded` 셀을 4.5절 순서로 `AdoptPreparedLevel`한다.
3. 편입에 쓴 시간이 CVar `world_streaming.adopt_budget_ms`(기본 5 — UE `s.LevelStreamingActorsUpdateTimeLimit`)를 넘으면 나머지는 다음 프레임이다. 한 프레임에 적어도 하나는 편입한다. 0 이하면 한도가 없다. 시계는 Subsystem 설정으로 바꿀 수 있다(시험은 가짜 시계를 쓴다).

레벨 로드 시간 분할(LP-D12)은 여기서 정한다. **나누는 단위는 셀**이고, 한 셀은 준비(`PrepareLevelBody` — 객체 생성·적용)와 편입(`AdoptLevel` — 등록·Awake·Enable)의 두 조각으로 갈라져 다른 프레임에 돌 수 있다. 편입 하나를 더 잘게 나누지는 않는다(편입은 전부 되거나 전부 안 되는 계약이다 — 엔진 런타임 29장). 두 조각은 예산 하나를 나눠 쓴다. `BeforeAdvance`가 공급자에 예산 전체를 준비 한도로 주고(`SetPrepareBudget`), `AfterAdvance`의 편입은 예산에서 `LastPrepareNanoseconds()`를 뺀 만큼 쓴다. 남은 것이 없어도 편입할 셀이 있으면 하나는 편입한다. 편입할 셀이 이미 있으면 준비 한도는 예산의 절반이다(준비가 편입을 굶기지 않게). WS5에서 셀 하나의 두 조각 시간을 잰다. 예산을 넘는 셀이 실제 콘텐츠에서 흔하면 셀 크기를 줄이는 것이 먼저이고, 그래도 모자라면 편입 분할을 새 결정으로 연다.

실패:

- 준비나 편입이 실패하면 Error 한 줄(셀 이름·오류)과 `Failed`다. 다른 셀은 그대로 진행한다.
- `Failed` 셀은 원하는 상태가 `Unloaded`가 됐다가 다시 원해질 때만 다시 시도한다. 매 프레임 되풀이하지 않는다.
- Actor 하나의 `FinishSpawning` 실패는 셀 실패가 아니다(`LevelAdoption::failedActors` — 지금 규칙).

스크립트 재생성(reload): 준비만 하고 편입하지 않은 셀은 World 장부 밖이라 재생성이 닿지 않는다. 더구나 재생성 기록은 World 장부 밖 객체를 만나면 reload 전체를 `Unsupported`로 끝낸다(`ScriptWorldRegeneration::CaptureOne`). 그래서 재생성 대상을 모으기 **앞에** `Loading`·`Loaded` 셀을 버린다.

- World에 재생성 준비 listener(`World::AddRegenerationPrepareListener`)를 더한다. `ScriptSession::ApplyPendingReload`가 `ReloadModules` 호출 바로 앞에서(요청 검사와 `@cvar` 등록 뒤, 묶인 World가 있을 때) `World::NotifyRegenerationPrepare()`를 부른다. listener가 놓은 것이 있다고 돌려주면 World가 그 자리에서 전체 수집과 회수를 끝낸다. 실패하면 reload를 거부한다. 앞의 검사에서 거부된 reload는 셀을 버리지 않는다. `ReloadModules` 안에서 거부되거나 제자리 교체뿐인 reload는 셀을 버린 뒤에 알게 되지만, 다음 판정이 다시 거므로 동작은 맞다. 지금 있는 `AddRegenerationHandleListener`는 다시 매기기 끝에 불려 늦다.
- Subsystem은 그 알림에서 걸린 준비를 취소하고 `PreparedLevel`을 놓는다. 놓은 객체는 회수되기 전까지 살아 있는 객체 목록에 남으므로 회수까지 끝내야 한다. 게임 World의 적용은 `ScriptWorldSubsystem::RunFrameEnd`(World Tick 단계 안)에서 돌지만, 그 자리에서도 회수할 수 있다(reload의 기본값 탐침이 이미 같은 자리에서 `Collect`를 부른다).
- `Failed` 셀도 `Unloaded`로 되돌린다. 클래스가 바뀌면 읽을 수 있게 될 수 있다. 놓은 객체가 없으므로 회수를 부르지는 않는다.
- 다음 판정에서 다시 건다. 셀 진행(`EngineStage::LevelStreaming`)은 `ScriptFrameEnd` 뒤라, 게임 World에서는 reload를 적용한 바로 그 프레임이다. `Activated` 셀은 보통 Level처럼 재생성된다.

셀 Level의 편입 옵션은 `levelAsset` = 주 레벨 AssetId, `main` = 거짓, 인스턴스 Guid 없음, 항등 Transform이다. 어느 셀인지는 새 옵션 `LevelAdoptOptions::streamingCell`(기본 −1)로 Level 레코드에 적고 `World::GetLevelStreamingCell(level)`로 읽는다.

## 4.7 완료 질의와 막고 기다리기

### 4.7.1 완료 질의

```cpp
// sources가 고르는 셀이 모두 목표 상태에 이르렀는지다(UE IsStreamingCompleted). Loaded가 목표이면
// Activated도 만족한다. 공간 밖 셀은 층 상태만큼 늘 본다. 등록된 제공자는 보지 않는다.
//
// 사용 예(순간 이동 전 목적지 준비):
//   StreamingSource target(allocator);
//   target.location = destination;
//   auto ready = streaming->IsStreamingCompleted(Span<const StreamingSource>(&target, 1));
//   if (ready && ready.Value()) { ... }
// 오류: 위치·회전·속도가 잘못된 소스 InvalidArgument, 할당 실패.
Result<bool> IsStreamingCompleted(Span<const StreamingSource> sources) const noexcept;
// 같은 질의를 셀 수로 답한다: 고른 셀 수, 이른 셀 수, 그 자리에서 실패한 셀 수와 첫 오류, 실패한 공간 밖 셀 수.
// IsWaiting이 거짓인데 IsCompleted도 거짓이면 더 기다려도 이르지 못한다(실패).
Result<StreamingReadiness> QueryStreaming(Span<const StreamingSource> sources) const noexcept;
// layer에 든 셀이 지금 바라는 상태인지다. 고르지 않은 셀은 다 내려갔는지만 본다. 층이나 방식을 바꾼 뒤 다음
// 판정까지는 selecting이 참이다. 오류: SetLayerState와 같다.
Result<StreamingReadiness> QueryLayer(AssetId layer) const noexcept;
// 지금 스트리밍 방식(4.9절)과 등록된 제공자의 소스로 같은 질의를 한다(UE IsAllStreamingCompleted).
// 잘못된 소스는 판정처럼 뺀다. 오류: 소스를 모으는 중 Busy, 제공자의 오류, 할당 실패.
Result<bool> IsAllStreamingCompleted() const noexcept;
```

- 스트리밍 레벨이 아니면 참이다. 시작 대기(4.1.2절)이거나 맵이 `Failed`면 거짓이다. `IsAllStreamingCompleted`는 스트리밍 방식을 바꾼 뒤 다음 판정까지도 거짓이다.
- `Failed` 셀은 목표에 이르지 못한 것이다(거짓 — UE와 같다). 로딩 화면이 끝나지 않는 원인은 `CellState`와 `CellError`, `world_streaming.dump`(4.13절)로 본다.
- 읽지 못한 HLOD 셀은 세지 않는다. 먼 그림 하나 때문에 순간 이동이 끝나지 않으면 안 된다. 실패는 `CellError`와 Error 로그로 남는다.
- `QueryLayer`는 `IStreamingCellHold`가 쥔 셀을 다 내려간 것으로 본다.
- 질의는 읽기만 한다. 목적지를 미리 읽으려면 그 위치의 소스를 내는 제공자를 등록한다. `Owner.Teleport`(Sparks EI4e2, [52.3절](../ScriptRuntime/52-EI4e.ko.md))가 "목적지 소스 등록 → `QueryStreaming`으로 대기 → `Actor::TeleportTo` → 두 프레임 뒤 소스 해제"로 그렇게 한다.

### 4.7.2 엔진 동기 구간

동기 로드(`AssetManager::LoadBlocking`)는 프레임 안에서 `WrongContext`다(AssetSystem 11.1절). 그런데 다음 두 경우는 프레임 안에서 기다려야 한다.

- 막고 기다리기. UE는 `UGameEngine::Tick`의 World Tick 뒤에서 한다(`GameEngine.cpp:1945-1949`).
- 실행 중 맵 이동. 지금 `GameInstance::RunPendingOpen`은 `OnEngineTick`에서 맵을 열고, 레벨 패키지 맵의 `prepare`는 `PrepareLevelNow`(→ `LoadBlocking`)를 부른다. 프레임 안이라 `WrongContext`로 실패하는 길이다. WS4에서 시험으로 먼저 재현하고 고친다.

그래서 Engine에 명시 동기 구간을 둔다.

```cpp
// 프레임 안에서 동기 로드를 허락하는 구간이다. 살아 있는 동안 Engine::IsBlockingAllowed()가 참이다.
// IsInFrame()은 바뀌지 않는다. 수명 hook·게임 코드를 부르는 일은 구간 밖에서 한다.
// World Tick 안(4단계)·다른 구간 안에서 열면 IsOpen()이 거짓이고 아무것도 바뀌지 않는다.
// 맵 열기와 스트리밍 막고 기다리기만 쓴다. 게임 코드의 에셋 로드는 RequestAsset을 쓴다.
class EngineBlockingSection {
public:
    EngineBlockingSection(Engine& engine, const char* reason) noexcept;
    ~EngineBlockingSection();
    bool IsOpen() const noexcept;
};
```

`IsInFrame()`을 거짓으로 바꾸지 않는 까닭: `GameInstance::OpenWorld`는 `IsInFrame()`으로 맵 열기를 미룬다. 거짓이 되면 구간 안의 hook이 부른 `OpenWorld`가 편입 중인 World를 그 자리에서 닫는다. 그래서 에셋 쪽 판정만 바꾼다: EngineAssets의 `FrameRunning`이 `IsInFrame() && !IsBlockingAllowed()`를 돌려준다.

구간이 열려 있는 동안 `Engine::RunFrame`·`Run`·`Shutdown`은 `Busy`다. `Run`은 엔진을 `Stopping`으로 바꾸기 전에 거절한다.

구간은 **기다리는 일만** 감싼다.

| 여는 쪽 | 감싸는 것 | 밖에 두는 것 |
| --- | --- | --- |
| `GameInstance::OpenWorldNow` | `map.prepare` 호출 | World 생성, 편입, Login, `BeginPlay` |
| `WorldStreamingSubsystem`의 막고 기다리기 | `StreamingCellSource::FinishPrepare` 호출 | 판정, 편입, `Settle` |

그래서 편입 hook(OnAwake·OnEnable)의 `LoadBlocking`은 지금처럼 `WrongContext`다. hook이 부른 `OpenWorld`도 그대로다: 맵을 여는 도중이면 `Busy`(EngineRuntime 18.5절), 스트리밍 편입이면 다음 `OnEngineTick`으로 미뤄진다. 프레임 밖(첫 맵 열기)에서 열면 `IsOpen()`은 참이고 바뀌는 것이 없다.

구간이 열린 동안 `Engine::RunFrame`과 `Shutdown`은 `Busy`다. 구간 안에서 프레임이 돌면 게임 코드까지 동기 로드가 되기 때문이다. 게임 스레드가 아니면 구간은 열리지 않는다.

구간이 닫힐 때 걸린 시간을 Trace 표지와 Debug 로그(이유·ms)로 남긴다.

### 4.7.3 막고 기다리기

World가 요청 표시와 처리 함수 자리를 가진다(Engine은 `WorldStreaming`을 모른다).

- `World::RequestStreamingBlock(scope)` — 표시를 세운다(UE `bRequestedBlockOnAsyncLoading`). 여러 번 부르면 넓은 범위가 남는다. 범위 `StreamingBlockScope`는 `SlowCells`(`blockOnSlowStreaming` 격자의 셀만)와 `AllCells`다.
- `World::SetStreamingBlocker(function, user)` — `WorldStreamingSubsystem`이 단다.
- `World::BlockTillStreamed(scope)` — 표시를 지우고 처리 함수를 부른다. 기다리는 동안 새로 온 요청은 다음 프레임 몫이다. 함수가 없으면 표시만 지운다. 끝에 `NavigationSystem::OnStreamingBlocked()`를 불러 나눠 붙이던 셀의 navigation tile을 마저 붙인다([내비게이션](../Navigation/08-StreamingCells.ko.md) 8.6.1절). Tick·hook 안이면 `Busy`다.

부르는 자리:

1. Engine `RunFrame`의 World Tick(4단계) 바로 뒤, World 파괴 미루기(`deferWorldDestroy_`)를 풀기 전. 표시가 선 World마다 부른다. 동기 구간은 처리 함수가 안에서 연다(4.7.2절).
2. `GameInstance::OpenWorldNow`의 Login 뒤·`BeginPlay` 앞. 처음 보이는 셀이 모두 편입된 채 시작한다(UE `GameMode.cpp:218` — RestartPlayer 뒤, 시작 알림 앞). `prepare`처럼 `ObjectAccessScope access(world->Access())` 안에서 부른다(바깥 Engine Registry 접근 문맥이 남지 않게). 이때 카메라 갱신 전이라 소스 위치는 view target의 눈 위치로 정한다(2.6.3절).

맵 열기(2)는 `AllCells`로 기다린다. 서버의 시작을 기다리는 클라이언트 World는 맵을 열 때가 아니라 `GameInstance`가 미룬 시작을 처리할 때 `BeginPlay` 바로 앞에서 기다린다([엔진 런타임](../EngineRuntime/44-NetworkWorld.ko.md) 44.12절). 맵을 열 때는 소스인 PlayerController가 아직 복제되지 않았다.

처리는 다음을 되풀이한다: 판정(예산 없음) → 원하는 셀을 정렬 순서대로 `StartPrepare`·`FinishPrepare`(동기 구간 안) → 편입할 셀 가운데 옛 Level이 아직 있는 것이 있으면 `World::Settle` → 시간 한도 없이 편입. `Settle`이 실패하면 그 셀만 다음 프레임으로 넘기고 Error 한 줄을 남긴다. 새로 편입한 셀이 소스나 층을 바꿀 수 있어, 처리할 셀이 없을 때까지 돈다. 상한은 `MaxStreamingBlockPasses`(16)이고 넘으면 Error 한 줄 뒤 끝낸다(나머지는 다음 프레임 판정 몫). `Failed` 셀은 기다리지 않는다.

같은 모양의 자리가 하나 더 있다. `World::SetStreamingCellLocator`로 `WorldStreamingSubsystem`이 자리에서 셀을 찾는 쪽(`IStreamingCellLocator`)을 달고, `World::AppendStreamingCellLevels(place, out)`가 그 자리에 선 것의 바닥이 있을 수 있는 셀의 Level을 더한다. 게임 네트워킹이 셀을 올리지 않은 접속에 Actor를 보내지 않는 데 쓴다. 셀을 고르는 규칙은 [게임 네트워킹](../GameNetworking/07c-InterestExtensions.ko.md) 7.29절에 있다.

### 4.7.4 느린 스트리밍 판정

UE `GetStreamingPerformanceForCell`(`WorldPartitionRuntimeHash.cpp:246-290`)과 같다. 활성을 원하지만 아직 편입되지 않은 셀마다 비율 = (소스에서 셀 내용 bounds까지 거리) / 모양 반지름의 최솟값을 둘 구한다.

- **일반 비율**: 셀을 고른 모든 소스의 최솟값.
- **막는 비율**: `blockOnSlowLoading`이 참인 소스만의 최솟값. 셀 격자의 `blockOnSlowStreaming`이 거짓이거나 그런 소스가 없으면 등급은 `Good`이다.

각 비율을 자기 기준(`slow_ratio`·`block_ratio`)으로 아래 표의 등급으로 바꾼다. 셀 등급은 둘 가운데 나쁜 것이다. 막는 쪽 등급이 일반 쪽보다 나쁘거나 같고 `Critical` 이상일 때만 막는다. 막지 않는 소스가 더 가까워도 그것 때문에 막지 않는다.

| 등급 | 조건 |
| --- | --- |
| `Immediate` | 비율 ≤ 0(소스가 셀 안) |
| `Critical` | 비율 < 기준(CVar `world_streaming.slow_ratio`·`world_streaming.block_ratio`, 기본 둘 다 0.25) |
| `Slow` | 비율 < 기준 × `SlowStreamingWarningFactor`(2) |
| `Good` | 그 밖 |

- 등급이 바뀌면 Info 한 줄이다. `Performance()`로 읽는다.
- 막아야 하는 셀이 있고 CVar `world_streaming.block_on_slow`(기본 참)면 `World::RequestStreamingBlock(SlowCells)`이다. 격자 기본값이 거짓이라 기본 설정에서는 막지 않는다.
- 이 까닭으로 막을 때는 `blockOnSlowStreaming` 격자의 셀만 기다린다(UE `CanAddCellToWorld`).
- `Failed` 셀은 등급에 넣지 않는다. 다시 읽지 않는 셀 때문에 매 프레임 막지 않기 위해서다. 일시정지 중에는 등급을 바꾸지 않는다.

## 4.8 셀 사이 참조

- 셀은 단독 편입(인스턴스 Guid 없음)이라 Actor의 World 안 Entity ID가 저장한 `entityGuid` 그대로다. 그래서 다른 셀을 가리키는 `SoftEntityId`는 지금 `World::Resolve`가 그대로 푼다(같은 Level 먼저, 없으면 World 전체 Entity ID — `WorldActors.cpp:1164`).
- 대상 셀이 편입되지 않았으면 null이다. 다시 편입되면 같은 Entity ID라 다시 풀린다. 풀린 handle을 오래 쥐지 않고 쓸 때마다 푼다.
- 강한·weak 객체 참조로 이어진 Actor는 쿠킹 묶음 규칙(3.2절)으로 늘 같은 셀이거나 주 본문이다.
- 레벨 스크립트는 주 본문에 있다. 레벨 스크립트가 weak 참조로 가리키는 Actor도 같은 묶음이라 주 본문으로 간다(항상 로드). 셀에 두려면 `SoftEntityId`로 가리킨다.
- 펼친 노드 참조 행(Prefab 14.8절)의 대상이 다른 셀이면 그 값은 weak가 아니라 `SoftEntityId`다. 되살리기 행으로 남지 않는다. 쿠킹이 그런 weak 행을 만나면 묶음 규칙이 이미 두 쪽을 합쳤어야 하므로 `CorruptData`다.

## 4.9 서버

- 전용 서버는 셀을 거리로 스트리밍하지 않는다. 층 상태가 허락하는 셀을 모두 활성으로 원한다(UE 서버 스트리밍 기본 끔). `clientOnlyVisible` 격자의 셀은 읽지 않는다.
- `World::SetStreamingMode(WorldStreamingMode)`: `BySources`(기본) · `AllCellsWithoutClientOnly`(전용 서버). `GameInstance::OpenWorldNow`가 `NetMode`로 정한다. World는 네트워크 종류를 모른다. 소스를 보지 않는 전용 서버의 방식은 동시에 준비하는 셀 수에 한도를 두지 않는다(모든 셀이 필요하다). 제공자도 부르지 않는다. 그래서 제공자의 실패나 플레이어의 움직임으로 셀을 다시 고르지 않는다.
- 층 상태 복제, 클라이언트가 가진 셀 목록, 서버 스트리밍은 네트워크 단계다(5.2절).

## 4.10 다른 기능이 보는 셀 Level

- `Loaded` 셀은 World에 편입하지 않으므로 `ForEachLevel`, Actor 찾기, 태그 찾기(엔진 런타임 31.5절)에 나오지 않는다. 그래서 31.5절이 미뤄 둔 "보이지 않는 Level 거르기"는 따로 더할 것이 없다. 파괴 대기 Actor는 이미 뺀다.
- 레벨 listener는 셀마다 `Adopted`·`Removing`을 받는다. 셀은 `lightingData`가 비어 있다. 셀의 구운 조명은 `LevelAdoptOptions::lightingPayload`로 넘긴다(Ignis 14.17.6절). 조명 등록부는 셀의 구운 자료를 그 셀의 몫에서 먼저, 없으면 주 Level에서 찾는다. 구움 lookup의 키는 Actor `entityGuid`라 그대로 맞는다. navigation 자료는 NV9b부터 셀마다 있고, 그 전에는 비어 있다.
- 셀의 Actor를 모두 보아야 하는 쪽(게임 네트워킹의 `LevelBlock`)은 `LevelChange::AdoptionFinished`를 쓴다. `Adopted`는 배치된 prefab을 펼치기 전이라 펼친 Actor가 아직 없다. `AdoptPreparedLevel`이 배치 펼치기, 참조 되살리기, 레벨 스크립트 깨우기를 마친 뒤, 그 Level Actor의 BeginPlay 전에 `World::NotifyLevelAdoptionFinished(level)`로 알린다. 내비게이션 `OnLevelAdopted`와 같은 자리다.
  - `Adopted`를 알린 Level만, 한 번만 알린다. 그 사이 hook이 파괴를 요청한 Level에는 알리지 않는다. 그 Level은 `Adopted`와 `Removing`만 받는다.
  - 배치나 Actor가 일부 실패해도 알린다(편입은 성공이다). 셀이 아닌 Level(주 Level·레벨 인스턴스)도 같다.
  - `World::AdoptLevel`을 직접 쓰는 쪽은 펼칠 것을 마친 뒤 스스로 부른다. 부르지 않으면 이 통지가 없다.
  - 내리는 쪽은 `Removing`이다. 그때 Actor·`GetEntityId`·`GetLevelStreamingCell`을 모두 쓸 수 있다. World의 `EndPlay`·`Shutdown` 정리는 알리지 않는다.
- 조명을 다시 구우면 주 Level이 `LevelChange::LightingDataChanged`를 받는다. 스트리밍은 이것에 반응하지 않는다. 멈추는 것은 `Removing`에서만이다.

## 4.11 끝

- 주 Level `Removing` 알림에서 "멈춤 대기"로 적고, 다음 판정이나 `Deinitialize`가 걸린 준비를 취소하고 준비된 셀을 놓고 편입한 셀을 내린다. 알림 안에서는 `DestroyLevel`이 `Busy`다.
- `Deinitialize`: driver·listener·blocker를 떼고, 준비 취소 → `PreparedLevel` 놓기 → lease 놓기 순이다. 편입한 셀 Level은 World 종료가 정리한다. `LevelLoader`에 의존하므로 `LevelLoader`보다 먼저 내려간다. `PreparedLevel`은 World 파괴 전에 놓인다(LevelAdopt 계약).

## 4.12 Tryout

UE PIE는 셀을 메모리에서 만들어 스트리밍한다. Rocks Tryout도 스트리밍한다. 그래야 편집기에서 본 동작이 쿠킹 게임과 같다.

1. **뜨기.** 셸은 `EncodeLevelForTryout` 뒤에 `EncodeLevelStreamingForTryout`을 부른다. 주 Level이 스트리밍 레벨이면 기술자를 지금 편집 상태로 다시 계산하고(저장과 같은 함수 — 2.5절), 층 에셋의 종류와 색을 편집기 패키지 집합에서 읽는다. 저장하지 않은 층 편집도 보인다. 없는 층은 Warning 뒤 쿠킹처럼 뺀다.
2. **나누기.** 세션이 주 본문을 준비할 때 `PrepareTryoutStreamingLevel`이 레벨을 나눈다. 나누는 코드는 쿠킹과 같다(`LevelStreamingSplit`). 그래서 셀 표가 쿠킹과 같고, 쿠킹이 멈출 레벨(격자에 놓을 수 없는 묶음 등)은 Tryout 시작도 같은 오류로 실패한다. 통째 편입으로 바꾸지 않는다.
3. **셀 읽기.** 셀 공급자 `TryoutCellSource`(EditorBackend)는 떠 둔 셀 본문을 쥔다. Tryout 중의 편집은 섞이지 않는다. 걸린 셀은 다음 World 프레임부터 한 프레임에 하나씩, 우선순위와 건 순서대로 해석한다. worker와 시계를 쓰지 않아 결정적이다. 막고 기다리기(4.7.3절)는 그 자리에서 해석한다.
4. **리플렉션 밖 데이터.** native 편집 데이터는 노드마다 한 블록이고, 노드의 Actor가 간 본문과 함께 읽힌다. 읽지 못하면 Error 한 줄이고 셀은 편입된다(주 본문과 같다).
5. **에셋.** 셀의 에셋을 먼저 읽고 기다리지 않는다. 편입한 객체가 스스로 읽는다. 주 본문의 Tryout과 같다.
6. **Sparks reload.** Cooked 본문은 클래스 schema가 바뀌면 읽을 수 없다. 재생성 준비 알림(4.6절)을 받으면 다음에 셀을 해석하기 전에 편집 본문에서 셀을 다시 뜬다. 다시 뜨지 못하면 그 오류로 셀이 `Failed`가 되고, 다음 reload 때 다시 해 본다. 셀 진행은 reload를 적용한 바로 그 프레임이므로, 임시 Registry에 합류하는 `ScriptProgramHost::OpenJoined`는 적용을 마친 세대로 먼저 옮긴 뒤 빌린다.
7. **끄기.** 편집기 설정 `tryout.world_streaming`(`TryoutPlaySettings::worldStreaming`, 기본 참)을 끄면 나누지 않고 모두 편입한다. World에 `WorldStreamingSubsystem`이 없어도 같고 Warning 한 줄을 남긴다. 이때 스트리밍은 Idle이다(4.1.2절 6).
8. **HLOD.** 뜰 때 마지막으로 구운 HLOD를 함께 읽고, 나눌 때 쿠킹과 같은 코드로 보통 셀 뒤에 잇는다. 공급자는 `MakeHlodGrids`로 그 격자를 준다([HLOD](../Hlod/README.ko.md) 7.8절).

## 4.13 진단

- Trace 구간: 판정, 편입, 막고 기다리기. 동기 구간(4.7.2절)은 걸린 시간을 적은 표지다. 계수: `world_streaming.loading_cells`·`loaded_cells`·`activated_cells`·`failed_cells`·`held_cells`(프로세스의 모든 World 합), `reused_selections`(건너뛴 판정), `adopt_us`(앞 프레임 뒤로 편입에 쓴 시간. 막고 기다리는 동안의 편입과 실패한 편입도 든다. 편입이 없으면 0).
- 콘솔 명령 `world_streaming.dump`: 상태별 셀 수, 소스 목록, 층 상태, 바라거나 읽은 셀마다 이름·지금·원함·정렬 값. World가 여럿이면 `WorldStreamingSubsystem`이 있는 World 가운데 가장 나중에 만든 것이다. 그 맵이 스트리밍하지 않으면 `Idle`로 나온다. 같은 글은 `WorldStreamingSubsystem::Describe`가 준다.
- 디버그 그리기 CVar `world_streaming.draw`: 0 끔 · 1 셀 경계 · 2 셀 내용 상자와 소스 범위를 더함. 색은 상태별이다. 2에서 층이 있는 셀은 공급자가 층 색(`debugColor` — EditorOnly)을 알면 내용 상자를 그 색으로 그린다(Tryout). World 디버그 선 API로 그린다.
- 정렬 값 글자는 그리지 않는다. World에 글자 디버그 그리기가 아직 없다. 값은 dump로 본다. 글자 그리기가 생기면 2에 더한다.
- 모든 CVar 이름은 `world_streaming.` 아래에 둔다.
