#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Function.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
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
// 쿠킹 componentData 행(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.6절)은 본문과 같은
// 단계에서 읽고, 검증 자리에서 풀고, 편입 전(등록 전)에 그 노드의 ReadCookedLevelData hook에 넘긴다
// — 적용이 실패하면 편입하지 않는다. 틱 없는 도구는 Advance를 부른다.
//
// 스레드: World의 게임 스레드(AssetManager 소유 스레드와 같다) 전용이다. 읽기 완료 callback과 검증
// task는 worker에서 돌고 완료 표지만 세운다(검증은 task 끝 상태). worker 검증이 Subsystem
// allocator로 할당하므로 그 allocator(World allocator)는 동시 사용을 지원해야 한다. 본문
// 풀기(Zstd)와 해석 시작은 Game OnTick에서 돈다 — 큰 레벨의 프레임 비용은 LP5c 측정으로 본다. 쿠킹
// componentData 행 풀기는 검증 task에서 돈다(worker가 있으면 worker — 행 decoded를 Subsystem
// allocator로 할당하고, 패키지 안 행은 lease가 쥐는 동안 바뀌지 않는 Package bulk 메모리를 읽는다).
namespace rocks {

class LevelLoader;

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

// 결과 callback이다(Game에서 정확히 한 번 — 티켓을 먼저 놓으면 오지 않는다).
using LevelLoadCallback = Function<void(Result<LoadedLevel>)>;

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
    uint64 requests = 0;
    uint64 loaded = 0;
    uint64 failed = 0;
    uint64 cancelled = 0;
    // 편입한 레벨에서 모르는 타입이라 건너뛴 객체 누적 수다(2.5절 LP9).
    uint64 skippedObjects = 0;
    // 편입한 레벨에서 건너뛴 객체의 것이라 버린 쿠킹 componentData 행 누적 수다(07-ComponentData
    // 7.6절).
    uint64 skippedComponentData = 0;
    // 편입한 레벨 본문의 Soft 값 가운데 의존 목록(assetReferences·softReferences)에 없는 것의 누적
    // 수다(02 2.4절 — 레벨마다 Warning 한 줄).
    uint64 outsideSoftReferences = 0;
    // 편입한 레벨에서 펼치지 못한 배치 기록 원소 누적 수다(Prefab 14.7절).
    uint64 failedPlacements = 0;
    // 편입한 레벨에서 되살리지 못한 펼친 노드 참조 행 누적 수다(Prefab 14.8절).
    uint64 orphanedReferences = 0;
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
    // 오류(타입이 LevelAsset이 아님 TypeMismatch 포함), 본문 읽기 오류, 본문 손상 CorruptData, 지문
    // 다름 UnsupportedVersion·모르는 타입 NotFound(BeginLevelBody), 쿠킹 componentData 오류(표
    // 위반· 노드 없음·형 다름·hook 없음 CorruptData, 행 읽기·풀기 오류, hook 오류 — 편입하지
    // 않는다), 편입 오류(같은 Entity ID AlreadyExists 등), World·loader 종료 ShuttingDown.
    Result<LevelLoadTicket> RequestLevel(const SoftObjectRef<LevelAsset>& level,
                                         const LevelLoadOptions& options,
                                         LevelLoadCallback&& callback) noexcept;

    // 편입한 레벨을 내린다(World::DestroyLevel — lease는 Level 레코드가 지워진 뒤 놓인다). 오류: 빈
    // 값 InvalidArgument, DestroyLevel의 오류.
    Result<void> UnloadLevel(LoadedLevel&& level) noexcept;

    // 끝난 단계를 다음으로 넘긴다(OnTick과 같다 — 틱 없는 도구·시험).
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

    // 준비 callback(AssetManager Pump — Game)이다.
    void OnAssetReady(uint64 serial, Result<AssetLease> lease) noexcept;
    Request* Find(uint64 serial) noexcept;
    // 단계 하나를 진행한다(끝나면 참 — 지워도 된다).
    bool Step(Request& request) noexcept;
    void StartRead(Request& request) noexcept;
    // navigation 데이터 읽기를 건다(Navigation 5.6절 — 본문과 같은 배치, 실패는 Warning 뒤 데이터
    // 없음).
    void StartNavigationRead(Request& request, ObjectHandle package) noexcept;
    // 쿠킹 componentData 행 읽기를 건다(07-ComponentData.ko.md 7.6절 — sidecar 행은 범위 읽기,
    // 패키지 안 행은 Package bulk span). 오류는 그 오류다(Error 로그).
    ErrorCode StartRowReads(Request& request, ObjectHandle package) noexcept;
    // 끝난 행 읽기의 결과를 받는다(읽기 오류는 Error 로그 뒤 그 오류).
    ErrorCode FinishRowReads(Request& request) noexcept;
    void StartBody(Request& request) noexcept;
    void FinishAdopt(Request& request) noexcept;
    void Fail(Request& request, ErrorCode error) noexcept;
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
    LevelLoaderStats stats_{};
};

} // namespace rocks
