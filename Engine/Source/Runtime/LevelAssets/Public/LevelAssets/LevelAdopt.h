#pragma once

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

// stage(world.Objects()로 시작한 검증 끝난 본문)를 world에 편입한다. options는 World::AdoptLevel의
// 편입 옵션이다(인스턴스 Guid — WE-D15, 레벨 패키지 AssetId, keepAlive — 편입이 성공하면 Level
// 레코드로 옮기고 실패하면 options에 남는다). 오류: 생성 허가 발급의 오류(Created World
// InvalidArgument, 종료 ShuttingDown 등), CommitLevelBody의 오류(stage가 다른 Registry면
// WrongContext 등), JoinLevelCluster의 오류, 쿠킹 본문 검사 위반 CorruptData, AdoptLevel의
// 오류(같은 Entity ID AlreadyExists 등 — 그때 만든 객체는 장부 밖에 남아 GC가 회수한다), loaded의
// 오류(편입하지 않는다 — 객체는 같은 꼴로 GC가 회수한다), 할당 실패. loaded가 있으면 Commit·검사
// 뒤·편입 전에 한 번 부른다.
ROCKS_LEVELASSETS_API Result<LevelAdoption> AdoptLevelBody(Allocator& allocator, World& world,
                                                           WorldBodyStage& stage,
                                                           LevelAdoptOptions&& options = {},
                                                           LevelBodyAdoptChecks checks = {},
                                                           LevelBodyLoaded loaded = {}) noexcept;

} // namespace rocks
