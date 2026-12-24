#pragma once

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <LevelAssets/LevelBody.h>
#include <World/World.h>

// 해석한 레벨 본문을 World에 편입한다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.3절 5단계 —
// LevelLoader·편집기 열기가 쓴다). BeginLevelBody(world.Objects() 대상)·ValidateWorldBody를 마친
// stage를 받아, World 생성 허가(3.5절)가 만든 문맥으로 CommitLevelBody를 하고 World::AdoptLevel로
// 장부에 넣는다. 허가는 이 호출 안에서만 쥔다. Commit 전에 World::JoinLevelCluster로 Level을 GC
// 클러스터에 넣고(06-World 6.9절 — 결과는 options.clustered로 간다), 쿠킹 본문이면 편입 전에
// ValidateLevelForSave(CookedLoad — 6.4절 LD5)를 돌린다. 편입 뒤(허가를 놓은 뒤) 배치 기록을
// World::SpawnLevelPlacements로 펼치고 펼치지 못한 수를 LevelAdoption::failedPlacements에 둔다
// (Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 — 배치 실패·그 오류는 편입 실패가 아니다: 오류면
// Error 로그 뒤 배치 전부가 실패 수다). 이어서 펼친 노드 참조 행으로 weak 값을
// World::ApplyLevelExpandedReferences(level, checks.cookedLoad)로 되살리고 고아 수를
// LevelAdoption::orphanedReferences에 둔다(14.8절 — 고아·그 오류도 편입 실패가 아니다: 오류면 Error
// 로그 뒤 남은 행 전부가 고아 수다).
//
// 스레드: World 소유 스레드(Game) 전용이다.
//
// 사용 예:
//   auto stage = BeginLevelBody(allocator, world.Objects(), types, world.Access(), bytes, tables,
//                               options);
//   if (auto valid = ValidateWorldBody(*stage.Value()); !valid) { return valid; }   // worker 가능
//   LevelAdoptOptions options;
//   options.levelAsset = levelId;                       // World::GetLevelAsset
//   options.keepAlive = Move(leaseKeepAlive);           // Level이 있는 동안 산다(6.8절)
//   auto adopted = AdoptLevelBody(allocator, world, *stage.Value(), Move(options));
namespace rocks {

// 편입 전 검사 구성이다.
struct LevelBodyAdoptChecks {
    // 쿠킹 본문(LevelLoader)이면 참이다: Commit 뒤·편입 전에 ValidateLevelForSave(CookedLoad)를
    // 돌리고 위반이면 위반마다 Error 로그 뒤 CorruptData다(출시 빌드도 끄지 않는다 — 6.4절).
    bool cookedLoad = false;
    // 편집 World의 레벨 열기면 참이다: 쿠킹 검사 뒤·편입 전에 World::RepairLevelWorldSettings로
    // 본문 Level의 WorldSettings를 고친다(Docs/Design/WorldSettings 2.5·4.3절 — 수리 결과는
    // PreparedLevel::WorldSettingsRepair, 고칠 때마다 Warning). 편집 World가 아니면 수리가
    // InvalidArgument로 실패한다.
    bool repairWorldSettings = false;
    // cookedLoad와 함께 참이면 스트리밍 셀의 본문이다: WorldSettings와 레벨 스크립트가 없는지 본다
    // (LevelCheckPoint::CookedCell — 주 Level에 이미 있다).
    bool cell = false;
    // 로그에 쓰는 레벨 패키지 id다.
    AssetId level{};
};

// 본문을 Commit하고 쿠킹 본문 검사를 마친 뒤·World::AdoptLevel(장부·등록·FinishSpawning) 전에
// 부르는 콜백이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.8절 5 — Tryout 복제가 리플렉션
// 밖 native 편집 데이터를 등록 전에 읽는다, UE PIE 복제 뒤 RegisterAllComponents 순서). level은
// world.Objects()에 만든 아직 편입하지 않은 Level이다. 실패하면 AdoptLevelBody가 편입하지 않고 그
// 오류를 돌려준다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.6절 — 레벨 로드의 쿠킹 데이터
// 적용 실패. 만든 객체는 root를 놓아 GC가 회수한다). 자기 실패를 기록하고 편입을 막지 않을
// 콜백(에디터 열기 대조·Tryout 복제)은 성공을 돌려준다. 콜백 안에서 World 구조(Spawn·파괴·부착)를
// 바꾸지 않는다. Commit·검사가 실패하면 부르지 않는다. function이 null이면 부르지 않는다.
//
// 사용 예:
//   LevelBodyLoaded loaded{+[](void* user, ObjectHandle level) noexcept -> Result<void> { ... },
//                          &state};
//   auto adopted = AdoptLevelBody(allocator, world, stage, Move(options), checks, loaded);
struct LevelBodyLoaded {
    Result<void> (*function)(void* user, ObjectHandle level) noexcept = nullptr;
    void* user = nullptr;
};

class PreparedLevel;

// 편입 전 본문 하나를 준비한다(Docs/Design/WorldSettings 4.4절 1 — AdoptLevelBody의 앞 절반):
// 생성 허가 → World::JoinLevelCluster → CommitLevelBody → 쿠킹 본문 검사(checks.cookedLoad) →
// WorldSettings 수리(checks.repairWorldSettings) → 허가 놓기 → loaded 콜백. 성공하면 options·
// checks를 PreparedLevel로 옮긴다(실패하면 options는 그대로 호출자에게 남는다). stage는 이 호출
// 뒤 필요 없다. 오류는 AdoptLevelBody의 편입 전 오류(허가·Commit·클러스터·쿠킹 검사 CorruptData·
// loaded)와 수리의 오류다. 그때 만든 객체는 GC가 회수한다.
//
// 사용 예(맵 열기 — Director가 맵 WorldSettings를 보게 편입 전에 예약한다):
//   auto prepared = PrepareLevelBody(allocator, world, *stage.Value(), Move(options));
//   (void)world.ReserveMainLevel(prepared.Value().Level());
//   ... Director spawn ...
//   auto adopted = AdoptPreparedLevel(world, Move(prepared.Value()));
ROCKS_LEVELASSETS_API Result<PreparedLevel> PrepareLevelBody(Allocator& allocator, World& world,
                                                             WorldBodyStage& stage,
                                                             LevelAdoptOptions&& options = {},
                                                             LevelBodyAdoptChecks checks = {},
                                                             LevelBodyLoaded loaded = {}) noexcept;

// 준비한 본문을 편입한다(AdoptLevelBody의 뒤 절반): World::AdoptLevel → 배치 기록 펼치기 → 펼친
// 노드 참조 되살리기 → navigation 편입 끝 알림. 성공하면 Level·keepAlive는 World의 Level 레코드가
// 쥐고 prepared는 비워진다. 오류: prepared가 비었거나 다른 World의 것이면
// InvalidArgument, 엔진 동기 구간(EngineBlockingSection) 안이면 WrongContext(둘 다 prepared는
// 그대로), AdoptLevel의 오류(같은 Entity ID AlreadyExists, 주 편입 규칙
// — WorldSettings 2.4절 등. 그때 root는 World::AdoptLevel이 가져가 그 안에서 놓고 prepared에는
// keepAlive만 남아 prepared와 함께 놓인다 — 주 예약은 AdoptLevel이 푼다. 만든 객체는 GC가
// 회수한다).
//
// 사용 예:
//   auto adopted = AdoptPreparedLevel(world, Move(prepared.Value()));
//   if (!adopted) { return adopted.Error(); }   // 편입 전 객체는 prepared 소멸 뒤 GC가 회수
//   ObjectHandle level = adopted.Value().level;
ROCKS_LEVELASSETS_API Result<LevelAdoption> AdoptPreparedLevel(World& world,
                                                               PreparedLevel&& prepared) noexcept;

// stage(world.Objects()로 시작한 검증 끝난 본문)를 world에 편입한다. options는 World::AdoptLevel의
// 편입 옵션이다(인스턴스 Guid — WE-D15, 레벨 패키지 AssetId, keepAlive — 편입이 성공하면 Level
// 레코드로 옮기고 실패하면 options에 남는다). 오류: 생성 허가 발급의 오류(Created World
// InvalidArgument, 종료 ShuttingDown 등), CommitLevelBody의 오류(stage가 다른 Registry면
// WrongContext 등), JoinLevelCluster의 오류, 쿠킹 본문 검사 위반 CorruptData, AdoptLevel의
// 오류(같은 Entity ID AlreadyExists 등 — 그때 만든 객체는 장부 밖에 남아 GC가 회수한다), loaded의
// 오류(편입하지 않는다 — 객체는 같은 꼴로 GC가 회수한다), 할당 실패. loaded가 있으면 Commit·검사
// 뒤·편입 전에 한 번 부른다. PrepareLevelBody와 AdoptPreparedLevel을 잇달아 부르는 것과 같다(수리가
// 켜져 있으면 그 결과는 버린다 — 수리 결과가 필요하면 두 함수를 직접 부른다).
ROCKS_LEVELASSETS_API Result<LevelAdoption> AdoptLevelBody(Allocator& allocator, World& world,
                                                           WorldBodyStage& stage,
                                                           LevelAdoptOptions&& options = {},
                                                           LevelBodyAdoptChecks checks = {},
                                                           LevelBodyLoaded loaded = {}) noexcept;

// Commit했고 검사를 마친 편입 전 본문 하나다(move-only — Docs/Design/WorldSettings 4.4절 1). Level
// root와 편입 옵션(keepAlive lease 포함)·검사 구성·수리 결과를 쥔다. 편입하지 않고 소멸하면 자기
// Level에 걸린 주 예약을 풀고(World::ReservedMainLevel이 그 Level일 때 — 회수될 Level의
// WorldSettings가 유효 것으로 남지 않게) root·lease를 놓으며 객체는 GC가 회수한다. 이동 대입도
// 먼저 쥔 것을 같은 꼴로 놓는다. World 생성 허가는 쥐지 않는다(World Shutdown이 Busy가 되지
// 않는다).
//
// 수명: World의 게임 스레드에서만 만들고 놓으며, World를 파괴하기 전에 놓는다(Level root가 World
// registry를 가리킨다). 빈 값(IsValid 거짓)은 언제 놓아도 된다.
//
// 사용 예:
//   auto prepared = PrepareLevelBody(allocator, world, *stage.Value(), Move(options));
//   if (!prepared) { return prepared.Error(); }
//   (void)world.ReserveMainLevel(prepared.Value().Level());
//   if (directorFailed) { return; }   // prepared 소멸이 예약을 풀고 객체는 GC가 회수한다
class ROCKS_LEVELASSETS_API PreparedLevel {
public:
    explicit PreparedLevel(Allocator& allocator) noexcept : navigation_(allocator) {
    }

    PreparedLevel(PreparedLevel&&) noexcept = default;
    PreparedLevel& operator=(PreparedLevel&& other) noexcept;
    PreparedLevel(const PreparedLevel&) = delete;
    PreparedLevel& operator=(const PreparedLevel&) = delete;
    ~PreparedLevel();

    // 편입할 본문을 쥐고 있는지다(편입·이동 뒤 거짓).
    bool IsValid() const noexcept {
        return world_ != nullptr && !root_.Handle().IsNull();
    }

    // 편입 전 Level handle이다(World::ReserveMainLevel에 넘긴다).
    ObjectHandle Level() const noexcept {
        return root_.Handle();
    }

    // 주 Level로 편입하는지다(LevelAdoptOptions::main).
    bool IsMain() const noexcept {
        return options_.main;
    }

    // 레벨 패키지 AssetId다(비면 패키지 없는 Level).
    AssetId Asset() const noexcept {
        return options_.levelAsset;
    }

    // 스트리밍 셀 번호다(LevelAdoptOptions::streamingCell — 셀이 아니면 NoStreamingCell).
    int32 StreamingCell() const noexcept {
        return options_.streamingCell;
    }

    // 편입할 때 navigation system에 넘길 데이터를 옮겨 받는다(LevelAdoptOptions::navigationData를
    // 바꾼다). 편입하거나 놓을 때까지 이 객체가 byte를 쥔다. 빈 배열이면 데이터가 없는 레벨이다.
    // 예:
    //   prepared.Value().SetNavigationData(Move(bytes));
    //   auto adopted = AdoptPreparedLevel(world, Move(prepared.Value()));
    void SetNavigationData(Array<uint8>&& bytes) noexcept {
        navigation_ = Move(bytes);
        options_.navigationData = navigation_.View();
    }

    // prepare의 WorldSettings 수리 결과다(수리하지 않았으면 모두 거짓·0).
    const LevelWorldSettingsRepair& WorldSettingsRepair() const noexcept {
        return repair_;
    }

private:
    friend ROCKS_LEVELASSETS_API Result<PreparedLevel>
    PrepareLevelBody(Allocator&, World&, WorldBodyStage&, LevelAdoptOptions&&, LevelBodyAdoptChecks,
                     LevelBodyLoaded) noexcept;
    friend ROCKS_LEVELASSETS_API Result<LevelAdoption> AdoptPreparedLevel(World&,
                                                                          PreparedLevel&&) noexcept;
    friend ROCKS_LEVELASSETS_API Result<LevelAdoption>
    AdoptLevelBody(Allocator&, World&, WorldBodyStage&, LevelAdoptOptions&&, LevelBodyAdoptChecks,
                   LevelBodyLoaded) noexcept;
    friend class LevelLoader;

    // 자기 Level이 World의 주 예약이면 푼다(편입하지 않고 놓을 때).
    void ReleaseReservation() noexcept;

    World* world_ = nullptr;
    RootRef<Object> root_;
    LevelAdoptOptions options_;
    LevelBodyAdoptChecks checks_;
    LevelWorldSettingsRepair repair_;
    // options_.navigationData가 가리키는 사본이다(SetNavigationData와 LevelLoader가 채운다. 비면
    // options_.navigationData는 호출자 byte이고 편입까지 살아 있어야 한다).
    Array<uint8> navigation_;
};

} // namespace rocks
