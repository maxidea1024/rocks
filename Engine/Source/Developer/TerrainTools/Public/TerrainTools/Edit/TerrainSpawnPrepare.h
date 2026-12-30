#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 변경 sink의 SpawnActor가 Actor를 만든 뒤 FinishSpawning 전에 부르는 준비 단계다(Docs/Design/
// Terrain 8.5절 TN2d3 — 새 지형은 등록이 FinishSpawning 때 한 번이라 proxy 값·component·하위
// 객체를 그 전에 채운다).
//
// 사용 예:
//   class OwnerPrepare final : public TerrainSpawnPrepare {
//       Result<void> Prepare(World& world, ObjectHandle actor) noexcept override {
//           return world.With<TerrainProxy>(actor, [](TerrainProxy& proxy) noexcept { ... });
//       }
//   };
//
// Prepare: actor는 SpawnActorDeferred가 만든 Actor다. World API(With·AddComponent·Registry
// 생성)로 직접 채우고 sink의 기록 함수는 부르지 않는다(에디터 sink는 Spawn과 준비를 한 생성
// 기록으로 남긴다 — Strata TNR22). 실패를 돌려주면 sink가 Actor를 파괴 요청하고 그 오류를 돌려준다.
//
// 수명: sink.SpawnActor 호출 동안만 쓰인다. 같은 스레드에서만 불린다.
class TerrainSpawnPrepare {
public:
    virtual ~TerrainSpawnPrepare() = default;

    virtual Result<void> Prepare(World& world, ObjectHandle actor) noexcept = 0;
};

} // namespace rocks
