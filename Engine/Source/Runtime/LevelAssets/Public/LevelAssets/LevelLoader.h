#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Function.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/TypeKey.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelAsset.h>
#include <World/World.h>

// 쿠킹 레벨 런타임 로더다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.3절 — LP5b, UE
// LoadPackageAsync + ULevel 편입 대응). World Subsystem이며 쿠킹 LevelAsset을 AssetManager로
// 요청하고(Hard 의존 assetReferences가 먼저 상주), 본문 bulk(sidecar면 범위 읽기 한 번, 패키지
// 안이면 Package bulk)를 풀어 World registry로 해석·검증한 뒤 편입한다.
//
// 호스트가 World Subsystem 목록에 넣는다:
//   config.worldSubsystems.TryPushBack(LevelLoader::Type());
// 엔진 Subsystem EngineAssetsSubsystem이 있으면 그 AssetManager에 묶인다. 없으면 BindManager로
// 묶는다(도구·시험).
//
// 사용 예:
//   auto* loader = world.GetSubsystem<LevelLoader>();
//   auto callback = LevelLoadCallback::TryCreate(allocator, [](Result<LoadedLevel> loaded) noexcept
//   {
//       if (loaded) { keep = Move(loaded.Value()); }
//   });
//   auto ticket = loader->RequestLevel(levelRef, LevelLoadOptions{}, Move(callback.Value()));
//   // ... 프레임이 진행하면 callback이 Game에서 정확히 한 번 온다(티켓을 놓으면 취소 — 오지
//   않는다). (void)loader->UnloadLevel(Move(keep));
//
// 진행: tickable Subsystem의 OnTick(LateUpdate 시작)이 단계를 넘긴다 — 에셋 준비 → 본문 읽기 →
// 해석 시작(Cooked) → 검증(World::GcScheduler()가 있으면 그 worker, 없으면 OnTick 안) → 편입.
// 편입은 World Tick 안이면 엔진 단계 EngineStage::LevelStreaming(PreRender 끝 — Docs/Design/
// EngineRuntime 15.4절 ERD169, UE가 World Tick 뒤 UpdateLevelStreaming으로 편입하는 자리)에서
// 한다: Initialize가 그 자리를 등록하고, OnTick에서 검증까지 끝난 요청은 그 자리의 Advance가
// 편입한다(callback도 거기서 온다).
// 쿠킹 componentData 행(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.6절)은 본문과 같은
// 단계에서 읽고, 검증 자리에서 풀고, 편입 전(등록 전)에 그 노드의 ReadCookedLevelData hook에 넘긴다
// — 적용이 실패하면 편입하지 않는다. 틱 없는 도구는 Advance를 부른다.
//
// 편입 없는 준비: RequestPreparedLevel은 같은 단계를 거쳐 편입 전 PreparedLevel을 callback으로
// 준다. options.streamingCell을 주면 주 본문 대신 스트리밍 셀 하나의
// 본문이다(Docs/Design/WorldStreaming 4.3.1절). 셀은 본문을 읽기 전에 셀이 쓰는
// 에셋(StreamingCellRecord::assets)을 상주시키고, 그 lease는 레벨 lease와 함께 Level이 지워질 때
// 놓인다. FinishRequest는 걸린 요청 하나를 그 자리에서 끝낸다.
//
// 동기 준비: PrepareLevelNow는 같은 단계(에셋 준비 → 본문 읽기 → 해석 → 검증 → componentData
// 적용)를 호출 스레드에서 끝까지 돌려 편입 전 PreparedLevel을 준다(맵 열기 — UE LoadMap이 맵
// 패키지를 동기로 읽는 것과 같다, Docs/Design/WorldSettings 4.4절). 편입은 호출자가
// AdoptPreparedLevel로 한다.
//
// 스레드: World의 게임 스레드(AssetManager 소유 스레드와 같다) 전용이다. 읽기 완료 callback과 검증
// task는 worker에서 돌고 완료 표지만 세운다(검증은 task 끝 상태). worker 검증이 Subsystem
// allocator로 할당하므로 그 allocator(World allocator)는 동시 사용을 지원해야 한다. 본문
// 풀기(Zstd)와 해석 시작은 Game OnTick에서 돈다 — 큰 레벨의 프레임 비용은 LP5c 측정으로 본다. 쿠킹
// componentData 행 풀기는 검증 task에서 돈다(worker가 있으면 worker — 행 decoded를 Subsystem
// allocator로 할당하고, 패키지 안 행은 lease가 쥐는 동안 바뀌지 않는 Package bulk 메모리를 읽는다).
namespace rocks {

class LevelLoader;
class LevelStreamingDriver;

namespace detail {

// 티켓이 loader를 찾는 공유 창이다(loader가 Deinitialize하면 owner가 null — 늦은 티켓 해제는
// 무동작).
struct LevelLoaderLink {
    LevelLoader* owner = nullptr;
};

} // namespace detail

// 레벨 요청 옵션이다.
struct LevelLoadOptions {
    // 비면 단독 편입, 있으면 레벨 인스턴스 편입이다(WE-D15 — Entity ID를 이 값으로 다시 매긴다).
    Guid levelInstanceGuid{};
    LoadPriority priority = LoadPriority::Normal;
    // 주 Level로 편입한다(LevelAdoptOptions::main — Docs/Design/WorldSettings 2.4절, 맵 열기).
    // 스트리밍 레벨(LevelAsset::streaming)은 주 Level로만 읽는다(Docs/Design/WorldStreaming 2.1절)
    // — 거짓이면 요청이 Unsupported로 실패한다(Error 로그). 셀이 있는 레벨은 World에 스트리밍
    // driver(SetStreamingDriver — WorldStreamingSubsystem)가 있어야 한다. 없으면 Unsupported다.
    bool main = false;
    // 편입할 때 레벨 전체에 적용하는 Transform이다(LevelAdoptOptions::levelTransform — Docs/Design/
    // Prefab 16.42절 T1). 기본은 항등이다. 유효하지 않은 값·0 scale, main과 항등 아닌 값을 함께
    // 주면 RequestLevel·PrepareLevelNow가 InvalidArgument다.
    Transform levelTransform{};
    // 스트리밍 셀 번호다(LevelAsset::streamingCells의 자리 — Docs/Design/WorldStreaming 4.3.1절).
    // 주면 주 본문 대신 그 셀의 본문·navigation 자료·구운 조명 몫(Docs/Design/Ignis 14.17.6절)을
    // 읽는다. main·levelInstanceGuid·항등이 아닌 levelTransform과 함께 주면 요청이
    // InvalidArgument이고, 셀 표 밖의 번호면 결과가 InvalidArgument다.
    int32 streamingCell = NoStreamingCell;
};

// Advance 한 번이 요청 준비(본문 Commit·검사)에 쓰는 시간의 한도다(SetPrepareBudget).
struct LevelPrepareBudget {
    // 한도(ns)다. 0이면 한도가 없다.
    uint64 nanoseconds = 0;
    // 시계다(ns, 단조). null이면 platform::MonotonicNanoseconds다.
    uint64 (*clock)(void* context) noexcept = nullptr;
    void* clockContext = nullptr;
};

// 편입한 레벨이다(move-only — Level handle과 수). LevelAsset lease는 World Level 레코드의
// keepAlive가 쥔다(6.8절 LP-W13 — 소속 Actor가 모두 정리되고 레코드를 지운 뒤 놓인다).
// UnloadLevel에 넘겨 내린다 — 넘기지 않고 소멸하면 Level은 World에 남는다(World 종료가 정리한다).
// World가 lease를 쥐므로 World를 AssetManager보다 먼저 파괴한다(EngineAssets 종료 계약).
class ROCKS_LEVELASSETS_API LoadedLevel {
public:
    LoadedLevel() noexcept = default;
    LoadedLevel(LoadedLevel&&) noexcept = default;
    LoadedLevel& operator=(LoadedLevel&&) noexcept = default;
    LoadedLevel(const LoadedLevel&) = delete;
    LoadedLevel& operator=(const LoadedLevel&) = delete;

    bool IsValid() const noexcept {
        return !level_.IsNull();
    }

    // World registry의 Level handle이다.
    ObjectHandle Level() const noexcept {
        return level_;
    }

    // 레벨 패키지 AssetId다.
    AssetId Asset() const noexcept {
        return asset_;
    }

    // 편입한 Actor 수와 편입하지 못한 Actor 수다(AdoptLevel — 한 Actor 실패는 오류가 아니다).
    uint32 Actors() const noexcept {
        return actors_;
    }

    uint32 FailedActors() const noexcept {
        return failedActors_;
    }

    // 펼치지 못한 배치 기록 원소 수다(LevelAdoption::failedPlacements — Docs/Design/Prefab 14.7절,
    // 배치 실패는 로드 실패가 아니다).
    uint32 FailedPlacements() const noexcept {
        return failedPlacements_;
    }

    // 되살리지 못해 null로 둔 펼친 노드 참조 행 수다(LevelAdoption::orphanedReferences —
    // Docs/Design/Prefab 14.8절, 고아는 로드 실패가 아니다).
    uint32 OrphanedReferences() const noexcept {
        return orphanedReferences_;
    }

    // 모르는 타입이라 건너뛴 객체 수다(2.5절 LP9 — 0이 아니면 패키징에서 모듈이 빠진 것이다).
    uint32 SkippedObjects() const noexcept {
        return skippedObjects_;
    }

    // 건너뛴 객체(LP9)의 것이라 버린 쿠킹 componentData 행 수다(Docs/Design/LevelPackage/
    // 07-ComponentData.ko.md 7.6절 — 행마다 Warning).
    uint32 SkippedComponentData() const noexcept {
        return skippedComponentData_;
    }

private:
    friend class LevelLoader;

    ObjectHandle level_{};
    AssetId asset_{};
    uint32 actors_ = 0;
    uint32 failedActors_ = 0;
    uint32 failedPlacements_ = 0;
    uint32 orphanedReferences_ = 0;
    uint32 skippedObjects_ = 0;
    uint32 skippedComponentData_ = 0;
};

// 결과 callback이다(Game에서 정확히 한 번 — 티켓을 먼저 놓으면 오지 않는다). 성공이든 실패든
// World::CanAdoptLevelNow()인 자리에서 온다(World Tick 안에서 끝난 요청은 LevelStreaming 자리로
// 미룬다). World가 끝날 때 오는 결과만 예외다 — 그 안에서는 loader의 요청이 모두 ShuttingDown이다.
using LevelLoadCallback = Function<void(Result<LoadedLevel>)>;

// RequestPreparedLevel의 결과 callback이다(LevelLoadCallback과 같은 규칙). 받은 PreparedLevel은
// World를 파괴하기 전에 편입하거나 놓는다.
using PreparedLevelCallback = Function<void(Result<PreparedLevel>)>;

// 요청 하나의 손잡이다(move-only). 결과 전에 놓으면(소멸·Release) 요청을 취소한다 — callback은
// 오지 않는다. 결과가 온 뒤 놓는 것은 무동작이다.
class ROCKS_LEVELASSETS_API LevelLoadTicket {
public:
    LevelLoadTicket() noexcept = default;
    LevelLoadTicket(LevelLoadTicket&& other) noexcept;
    LevelLoadTicket& operator=(LevelLoadTicket&& other) noexcept;
    LevelLoadTicket(const LevelLoadTicket&) = delete;
    LevelLoadTicket& operator=(const LevelLoadTicket&) = delete;
    ~LevelLoadTicket();

    bool IsValid() const noexcept {
        return static_cast<bool>(link_);
    }

    // 취소한다(결과 전이면). 손잡이는 빈다.
    void Release() noexcept;

private:
    friend class LevelLoader;

    LevelLoadTicket(SharedPtr<detail::LevelLoaderLink> link, uint64 serial) noexcept
        : link_(Move(link)), serial_(serial) {
    }

    SharedPtr<detail::LevelLoaderLink> link_;
    uint64 serial_ = 0;
};

// 관측 값이다(시험·진단).
struct LevelLoaderStats {
    // requests·loaded는 RequestLevel·RequestPreparedLevel·PrepareLevelNow를 함께 센다(뒤 둘의
    // loaded는 준비 성공이다).
    uint64 requests = 0;
    uint64 loaded = 0;
    uint64 failed = 0;
    uint64 cancelled = 0;
    // 준비한 레벨에서 모르는 타입이라 건너뛴 객체 누적 수다(2.5절 LP9).
    uint64 skippedObjects = 0;
    // 준비한 레벨에서 건너뛴 객체의 것이라 버린 쿠킹 componentData 행 누적 수다(07-ComponentData
    // 7.6절).
    uint64 skippedComponentData = 0;
    // 준비한 레벨 본문의 Soft 값 가운데 의존 목록(assetReferences·softReferences)에 없는 것의 누적
    // 수다(02 2.4절 — 레벨마다 Warning 한 줄).
    uint64 outsideSoftReferences = 0;
    // RequestLevel로 편입한 레벨에서 펼치지 못한 배치 기록 원소 누적 수다(Prefab 14.7절 —
    // PrepareLevelNow의 것은 호출자의 AdoptPreparedLevel 결과가 준다).
    uint64 failedPlacements = 0;
    // RequestLevel로 편입한 레벨에서 되살리지 못한 펼친 노드 참조 행 누적 수다(Prefab 14.8절).
    uint64 orphanedReferences = 0;
    // World Tick 안에서 검증까지 끝나 편입을 LevelStreaming 자리로 미룬 요청의 누적 수다(3.3절 —
    // 요청마다 한 번 센다, Docs/Design/EngineRuntime 15.4절 ERD169).
    uint64 deferredAdoptions = 0;
    // World Tick 안에서 실패해 결과를 LevelStreaming 자리로 미룬 요청의 누적 수다.
    uint64 deferredFailures = 0;
    // 준비 시간 한도를 넘어 준비할 요청을 남긴 Advance의 누적 수다(SetPrepareBudget).
    uint64 budgetStops = 0;
    // 마지막 Advance가 요청 준비(SetPrepareBudget이 제한하는 일)에 쓴 시간(ns)이다.
    uint64 lastPrepareNanoseconds = 0;
    // 아직 끝나지 않은 요청 수(취소했지만 비동기 일이 남은 것 포함)다.
    uint32 live = 0;
};

class ROCKS_LEVELASSETS_API LevelLoader final : public WorldSubsystem {
public:
    explicit LevelLoader(Allocator& allocator) noexcept;
    ~LevelLoader() override;
    LevelLoader(const LevelLoader&) = delete;
    LevelLoader& operator=(const LevelLoader&) = delete;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "LevelLoader", 모든 World 종류).
    static WorldSubsystemType Type() noexcept;

    // 엔진 Subsystem EngineAssetsSubsystem이 있으면 그 AssetManager에 묶는다. 없어도 성공이다.
    Result<void> Initialize(World& world) noexcept override;
    // 남은 요청을 끝낸다: 취소하지 않은 요청은 ShuttingDown callback, 걸린 읽기는 취소하고 완료를,
    // 걸린 검증은 worker 완료를 기다린 뒤 놓는다.
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    // 로드는 pause 중에도 진행한다(UE 비동기 로드와 같다).
    bool TickWhenPaused() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

    // EngineAssets 없는 호스트가 manager를 묶는다(이 World보다 오래 산다). 오류: 이미 다른
    // manager에 묶였으면 AlreadyExists(같은 manager는 성공).
    Result<void> BindManager(AssetManager& manager) noexcept;

    // level(레벨 패키지 대표 에셋 — 객체 경로 없음)을 읽어 이 World에 편입한다. 오류(callback을
    // 부르지 않는다): null·객체 경로 있음·빈 callback InvalidArgument, 묶인 manager 없음
    // Unsupported, World 종료 뒤 ShuttingDown, AssetManager RequestAsset·OnReady의
    // 오류(매니페스트에 없는 id NotFound 등), 할당 실패. 그 뒤 실패는 callback으로 온다: 에셋 로드
    // 오류(타입이 LevelAsset이 아님 TypeMismatch 포함), 주 Level이 아닌 스트리밍 레벨 Unsupported
    // (LevelLoadOptions::main), 본문 읽기 오류, 본문 손상 CorruptData, 지문
    // 다름 UnsupportedVersion·모르는 타입 NotFound(BeginLevelBody), 쿠킹 componentData 오류(표
    // 위반· 노드 없음·형 다름·hook 없음 CorruptData, 행 읽기·풀기 오류, hook 오류 — 편입하지
    // 않는다), 편입 오류(같은 Entity ID AlreadyExists 등), World·loader 종료 ShuttingDown.
    Result<LevelLoadTicket> RequestLevel(const SoftObjectRef<LevelAsset>& level,
                                         const LevelLoadOptions& options,
                                         LevelLoadCallback&& callback) noexcept;

    // level을 읽어 편입하지 않고 준비만 한다(Docs/Design/WorldStreaming 4.3.1절 — RequestLevel에서
    // 편입만 뺀 것). 스트리밍이 셀을 미리 준비해 두고 원하는 때에 편입하는 데 쓴다.
    // options.streamingCell이 있으면 그 셀의 본문이다. callback은 World::CanAdoptLevelNow()인
    // 자리에서 정확히 한 번 온다(Tick 안이면 LevelStreaming 자리). 오류는 RequestLevel과 같고,
    // 셀이면 셀 표 밖 번호 InvalidArgument와 셀 에셋 로드 오류가 callback으로 온다.
    //
    // 사용 예:
    //   LevelLoadOptions options;
    //   options.streamingCell = cell;
    //   auto ticket = loader->RequestPreparedLevel(mapRef, options, Move(callback.Value()));
    //   // callback이 받은 값을 둔다: prepared_ = Move(result.Value());
    //   auto adopted = AdoptPreparedLevel(world, Move(prepared_));
    Result<LevelLoadTicket> RequestPreparedLevel(const SoftObjectRef<LevelAsset>& level,
                                                 const LevelLoadOptions& options,
                                                 PreparedLevelCallback&& callback) noexcept;

    // 걸린 요청 하나를 그 자리에서 끝낸다(에셋·읽기·검증을 기다린다 — 결과는 요청의 callback으로
    // 이 호출 안에서 온다). 요청의 우선순위를 Critical로 올리고, 준비 시간 한도를 받지 않는다. 끝난
    // 요청이면 아무것도 하지 않는다. 오류(요청은 그대로 걸려 있다): 빈·다른 loader의 티켓
    // StaleHandle, World 종료 뒤 ShuttingDown, 편입할 수 없는 자리(World::CanAdoptLevelNow)·프레임
    // 실행 중(열린 EngineBlockingSection 밖)·AssetManager callback 안·레벨 준비 중에 부른 hook 안
    // (ReadCookedLevelData 등) WrongContext. RequestLevel의 요청은 편입까지 하므로 동기 구간
    // 안에서도 WrongContext다. 프레임 안에서 끝낼 레벨은 RequestPreparedLevel로 건다.
    //
    // 사용 예(플레이어가 이미 들어선 셀을 기다린다):
    //   EngineBlockingSection section(engine, "WorldStreaming.Block");
    //   if (auto finished = loader->FinishRequest(ticket); !finished) { return finished; }
    Result<void> FinishRequest(const LevelLoadTicket& ticket) noexcept;

    // 끝나지 않은 요청의 우선순위를 바꾼다. 아직 시작하지 않은 단계(에셋 로드·본문 읽기·준비
    // 순서)에 듣는다. 끝난 요청이면 아무것도 하지 않는다. 오류: 범위 밖 priority InvalidArgument,
    // 빈·다른 loader의 티켓 StaleHandle, World 종료 뒤 ShuttingDown, AssetManager::SetPriority의
    // 오류.
    //
    // 사용 예:
    //   (void)loader->SetPriority(ticket, LoadPriority::High);
    Result<void> SetPriority(const LevelLoadTicket& ticket, LoadPriority priority) noexcept;

    // Advance 한 번이 준비에 쓰는 시간을 제한한다(기본은 한도 없음). 넘으면 남은 요청은 다음
    // Advance가 준비한다. 한 번에 적어도 하나는 준비하고, 순서는 우선순위, 같으면 요청 순이다.
    // main 요청과 FinishRequest에는 적용하지 않는다. {}를 주면 한도를 없앤다.
    //
    // 사용 예(프레임마다 5 ms):
    //   loader->SetPrepareBudget(LevelPrepareBudget{5'000'000});
    void SetPrepareBudget(const LevelPrepareBudget& budget) noexcept;

    // 레벨의 구운 조명을 읽을지다(Docs/Design/Ignis 14.17.6절 — 기본은 읽는다). 거짓이면 조명
    // 자료와 셀 몫, 그 텍스처를 읽지 않고, 편입한 Level에는 조명 자료가 없다. 화면을 그리지 않는
    // 전용 서버가 끈다(GameInstance가 맵을 열 때 정한다). 본문을 아직 열지 않은 요청부터 듣는다.
    //
    // 사용 예:
    //   loader->SetLoadLighting(false);
    void SetLoadLighting(bool load) noexcept {
        loadLighting_ = load;
    }

    bool LoadsLighting() const noexcept {
        return loadLighting_;
    }

    // LevelStreaming 엔진 단계에서 Advance 앞뒤에 부를 정책을 단다(하나 — World 스트리밍
    // Subsystem). null이면 뗀다. driver는 뗄 때까지 산다. 오류: 다른 driver가 있으면
    // AlreadyExists, World 종료 뒤 ShuttingDown.
    Result<void> SetStreamingDriver(LevelStreamingDriver* driver) noexcept;

    // level을 호출 스레드에서 끝까지 준비한다(Docs/Design/WorldSettings 4.4절 1 — RequestLevel과
    // 같은 단계를 동기로: AssetManager::LoadBlocking → 본문·navigation·componentData 행 읽기를
    // 기다림 → 해석 → 검증(inline) → PrepareLevelBody(쿠킹 검사·componentData 적용)). 편입하지
    // 않는다 — 돌려준 PreparedLevel을 AdoptPreparedLevel에 넘긴다(lease와 navigation byte는
    // PreparedLevel이 쥔다). options.main이면 주 Level로 편입한다. World의 게임 스레드에서,
    // AssetManager callback 밖에서 부르고, 프레임 실행 중이면 열린 EngineBlockingSection 안에서만
    // 부른다(LoadBlocking 계약 — GameInstance의 맵 prepare는 구간 안에서 불린다). 오류: null·객체
    // 경로 있음 InvalidArgument, 묶인 manager 없음 Unsupported, World 종료 뒤 ShuttingDown,
    // LoadBlocking의 오류(구간 밖 프레임 실행 중 WrongContext, 에셋 로드 오류 — 타입이 LevelAsset이
    // 아님 TypeMismatch 포함), 주 Level이 아닌 스트리밍 레벨 Unsupported, 본문 읽기 오류, 본문 손상
    // CorruptData, 지문 다름 UnsupportedVersion·모르는 타입 NotFound, 쿠킹 componentData 오류,
    // PrepareLevelBody의 오류(쿠킹 검사 위반 CorruptData 등), 할당 실패. 실패는 Error 로그를
    // 남긴다.
    //
    // 사용 예(맵 열기):
    //   LevelLoadOptions options;
    //   options.main = true;
    //   auto prepared = loader->PrepareLevelNow(mapRef, options);
    //   (void)world.ReserveMainLevel(prepared.Value().Level());
    //   auto adopted = AdoptPreparedLevel(world, Move(prepared.Value()));
    Result<PreparedLevel> PrepareLevelNow(const SoftObjectRef<LevelAsset>& level,
                                          const LevelLoadOptions& options) noexcept;

    // 편입한 레벨을 내린다(World::DestroyLevel — lease는 Level 레코드가 지워진 뒤 놓인다). 오류: 빈
    // 값 InvalidArgument, DestroyLevel의 오류.
    Result<void> UnloadLevel(LoadedLevel&& level) noexcept;

    // 끝난 단계를 다음으로 넘긴다(OnTick과 같다 — 틱 없는 도구·시험). World Tick 밖이면 편입까지
    // 하고, Tick 안의 LevelStreaming 자리가 아닌 곳이면 편입은 그 자리로 미룬다(World::
    // CanAdoptLevelNow — 3.3절). 결과 callback과 레벨 준비 중에 부른 hook 안에서는 아무것도 하지
    // 않는다.
    void Advance() noexcept;

    AssetManager* Manager() const noexcept {
        return manager_;
    }

    LevelLoaderStats Stats() const noexcept;

    // 티켓 해제가 부른다(구현 세부).
    void Cancel(uint64 serial) noexcept;

private:
    struct Request;

    // 검증 결과다(ended가 거짓이면 아직 걸려 있다).
    struct ValidationResult {
        bool ended = false;
        ErrorCode error = ErrorCode::None;
    };

    static ValidationResult ValidationEnded(const Request& request) noexcept;
    // 본문 해석을 시작하고 검증을 건다(실패면 Fail). inlined면 호출 스레드에서 검증한다.
    void StartValidation(Request& request, bool inlined) noexcept;
    // 등록되지 않은 PropertyBag 배치 때문에 멈춘 검증을, 배치를 등록해 쥔 뒤 다시 건다(참). 다시
    // 걸 까닭이 없으면 아무것도 하지 않는다(거짓).
    bool RetryValidation(Request& request) noexcept;
    // worker 검증의 error가 등록되지 않은 PropertyBag 배치 때문이면 RetryValidation이 보게 적는다.
    // 첫 검증이면 본문의 배치를 모은다. 검증의 오류를 돌려준다(모으지 못하면 그 오류).
    ErrorCode NoteMissingLayouts(Request& request, ErrorCode error) const noexcept;

    // 엔진 단계 LevelStreaming 콜백이다(user = 이 loader — 편입 대기 요청을 편입한다).
    static Result<void> RunLevelStreamingStage(World& world, const TickContext& context,
                                               void* user) noexcept;

    // 요청 인자와 loader 상태의 공통 확인이다.
    Result<void> CheckRequest(const SoftObjectRef<LevelAsset>& level,
                              const LevelLoadOptions& options) const noexcept;
    // 비동기 요청을 목록에 넣는다(callback은 부르는 쪽이 채운다).
    Result<Request*> StartRequest(const SoftObjectRef<LevelAsset>& level,
                                  const LevelLoadOptions& options) noexcept;
    // ticket의 요청이다. 끝나 지워졌으면 null이다. 오류: StaleHandle·ShuttingDown.
    Result<Request*> FindTicket(const LevelLoadTicket& ticket) noexcept;
    // 준비 callback(AssetManager Pump — Game)이다.
    void OnAssetReady(uint64 serial, Result<AssetLease> lease) noexcept;
    // 셀 에셋 하나의 준비 callback이다.
    void OnCellAssetReady(uint64 serial, usize index, Result<AssetLease> lease) noexcept;
    // 레벨 조명 자료 준비 callback이다(Docs/Design/Ignis 14.6.7절 — 실패는 Warning 뒤 자료 없음).
    void OnLightingReady(uint64 serial, Result<AssetLease> lease) noexcept;
    // 조명 몫 텍스처 하나의 준비 callback이다(Docs/Design/Ignis 14.17.6절).
    void OnLightingTextureReady(uint64 serial, usize index, Result<AssetLease> lease) noexcept;
    // 조명 몫이 쓰는 텍스처를 모두 요청한다. 편입 전에 기다린다.
    void StartLightingTextures(Request& request) noexcept;
    // 레벨 조명 자료를 요청한다(비동기는 준비 callback, 동기는 바로 읽는다).
    void StartLightingRequest(Request& request) noexcept;
    // 레벨 조명 자료를 쓰지 못한다는 Warning을 남기고 id를 비운다.
    void DropLighting(Request& request, ErrorCode error) noexcept;
    Request* Find(uint64 serial) noexcept;
    // 단계 하나를 진행한다(끝나면 참 — 지워도 된다).
    bool Step(Request& request) noexcept;
    // LevelAsset에서 주 본문이나 셀 본문의 정보를 옮기고 셀 에셋 요청이나 읽기를 시작한다.
    void OpenBody(Request& request) noexcept;
    ErrorCode CopyMainBody(Request& request, const LevelAsset& level,
                           ObjectRegistry& registry) const noexcept;
    ErrorCode CopyCellBody(Request& request, const LevelAsset& level) const noexcept;
    // 셀이 쓰는 에셋을 모두 요청한다(WaitingCellAssets가 된다).
    void StartCellAssets(Request& request) noexcept;
    // 셀 에셋 하나의 결과를 받는다(실패면 Error 로그 뒤 cellError).
    static void FinishCellAsset(Request& request, usize index, Result<AssetLease> lease) noexcept;
    // 남은 셀 에셋을 호출 스레드에서 기다린다.
    void BlockCellAssets(Request& request) noexcept;
    // 본문·navigation·행 읽기를 건다.
    void StartReads(Request& request) noexcept;
    // 걸린 읽기가 모두 끝나기를 기다린다(취소하지 않는다).
    static void WaitReads(Request& request) noexcept;
    // 지금 단계가 기다리는 일을 호출 스레드에서 끝낸다(FinishRequest).
    void BlockStage(Request& request) noexcept;
    // navigation 데이터 읽기를 건다(Navigation 5.6절 — 본문과 같은 배치, 실패는 Warning 뒤 데이터
    // 없음).
    void StartNavigationRead(Request& request, ObjectHandle package) noexcept;
    // 쿠킹 componentData 행 읽기를 건다(07-ComponentData.ko.md 7.6절 — sidecar 행은 범위 읽기,
    // 패키지 안 행은 Package bulk span). 오류는 그 오류다(Error 로그).
    ErrorCode StartRowReads(Request& request, ObjectHandle package) noexcept;
    // 끝난 행 읽기의 결과를 받는다(읽기 오류는 Error 로그 뒤 그 오류).
    ErrorCode FinishRowReads(Request& request) noexcept;
    // navigation 데이터를 버리고 편입함을 알린다. step은 실패한 단계("read", "decoded")다.
    static void WarnNavigationDropped(const Request& request, const char* step,
                                      ErrorCode error) noexcept;
    // 끝난 읽기의 결과를 받아 본문 해석을 시작한다(실패면 Fail).
    void FinishReads(Request& request) noexcept;
    // 걸린 읽기(본문·navigation·행)를 취소하고 완료 callback까지, 검증 작업은 끝까지 기다린다
    // (요청을 놓기 전 — 종료·동기 준비의 모든 반환 길).
    void SettleRequest(Request& request) noexcept;
    void StartBody(Request& request) noexcept;
    // 검증 끝난 요청을 편입 전까지 준비한다(PrepareLevelBody — 본문 버퍼를 놓는다). 건너뛴 객체·
    // componentData 행 수를 돌려준다. 오류는 Fail 하지 않고 돌려준다.
    Result<PreparedLevel> PrepareValidated(Request& request, uint32& skippedObjects,
                                           uint32& skippedRows) noexcept;
    // 준비할 수 있는 요청을 우선순위 순으로 시간 한도 안에서 준비한다.
    void PrepareReadyRequests() noexcept;
    // 검증 끝난 요청을 준비해 결과를 낸다(RequestLevel이면 그 자리에서 편입한다).
    void FinishPrepare(Request& request) noexcept;
    void AdoptPrepared(Request& request, PreparedLevel&& prepared, uint32 skippedObjects,
                       uint32 skippedRows) noexcept;
    // 끝나고 걸린 일이 없는 요청을 지운다.
    void RemoveFinished() noexcept;
    uint64 BudgetNow() const noexcept;
    // 요청을 실패로 끝낸다. 결과를 알릴 수 없는 자리면 Failed로 두고 Step이 알린다.
    void Fail(Request& request, ErrorCode error) noexcept;
    // 실패 결과(failure)를 알리고 요청을 끝낸다.
    void DeliverFailure(Request& request) noexcept;
    // 걸린 비동기 일이 없는지다.
    static bool Quiet(const Request& request) noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    AssetManager* manager_ = nullptr;
    SharedPtr<detail::LevelLoaderLink> link_;
    Array<UniquePtr<Request>> requests_;
    uint64 nextSerial_ = 1;
    bool closed_ = false;
    // Advance 안인지다(callback 안의 RequestLevel·Cancel은 지우지 않는다 — 다음 정리에서).
    bool advancing_ = false;
    // PrepareValidated 안인지다(그 안의 hook이 FinishRequest·Advance로 다시 들어오지 못한다).
    bool preparing_ = false;
    bool loadLighting_ = true;
    LevelPrepareBudget budget_{};
    LevelStreamingDriver* driver_ = nullptr;
    LevelLoaderStats stats_{};
};

} // namespace rocks

// WorldStreaming이 필수 의존으로 적으므로 모듈 사이에 같은 키를 export한다(World/Subsystem.h
// SubsystemKeyOf). 키가 다르면 의존을 찾지 못해 World 초기화가 실패한다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::LevelLoader, ROCKS_LEVELASSETS_API)
