#pragma once

#include <LevelAssets/LevelBody.h>
#include <World/World.h>

// 해석한 레벨 본문을 World에 편입한다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.3절 5단계 —
// LevelLoader·편집기 열기가 쓴다). BeginLevelBody(world.Objects() 대상)·ValidateLevelBody를 마친
// stage를 받아, World 생성 허가(3.5절)가 만든 문맥으로 CommitLevelBody를 하고 World::AdoptLevel로
// 장부에 넣는다. 허가는 이 호출 안에서만 쥔다.
//
// 스레드: World 소유 스레드(Game) 전용이다.
//
// 사용 예:
//   auto stage = BeginLevelBody(allocator, world.Objects(), types, world.Access(), bytes, tables,
//                               options);
//   if (auto valid = ValidateLevelBody(*stage.Value()); !valid) { return valid; }   // worker 가능
//   LevelAdoptOptions options;
//   options.levelAsset = levelId;                       // World::GetLevelAsset
//   options.keepAlive = Move(leaseKeepAlive);           // Level이 있는 동안 산다(6.8절)
//   auto adopted = AdoptLevelBody(allocator, world, *stage.Value(), Move(options));
namespace rocks {

// stage(world.Objects()로 시작한 검증 끝난 본문)를 world에 편입한다. options는 World::AdoptLevel의
// 편입 옵션이다(인스턴스 Guid — WE-D15, 레벨 패키지 AssetId, keepAlive — 편입이 성공하면 Level
// 레코드로 옮기고 실패하면 options에 남는다). 오류: 생성 허가 발급의 오류(Created World
// InvalidArgument, 종료 ShuttingDown 등), CommitLevelBody의 오류(stage가 다른 Registry면
// WrongContext 등), AdoptLevel의 오류(같은 Entity ID AlreadyExists 등 — 그때 만든 객체는 장부 밖에
// 남아 GC가 회수한다), 할당 실패.
ROCKS_LEVELASSETS_API Result<LevelAdoption>
AdoptLevelBody(Allocator& allocator, World& world, LevelBodyStage& stage,
               LevelAdoptOptions&& options = {}) noexcept;

} // namespace rocks
