#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacementSupply.h>
#include <Prefab/PrefabSpawn.h>
#include <World/World.h>

// World의 prefab 상태다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e3): 원형
// 캐시(Discard 통지), PrefabWorld 게임 형태(Cooked 구성·장부 lease), 배치 서비스(상주 lease 공급 —
// MakeResidentPrefabArchetypes)를 쥐어 쿠킹 레벨을 로드하면(LevelLoader) 배치가 펼쳐진다. UE 5.8의
// Level Instance 액터가 로드 때 world asset을 펼치는 자리다.
//
// 편집 World에서는 UseSupply를 부를 때까지 아무것도 묶지 않는다(Docs/Design/Prefab 16.45.16절).
// 미리보기 World처럼 부르지 않는 World의 배치는 펼치지 않는다.
//
// 사용 예(엔진 — EngineAssetsSubsystem이 있으면 Initialize가 붙는다):
//   const WorldSubsystemType types[] = {LevelLoader::Type(), PrefabSubsystem::Type()};
//   desc.subsystems = types;
//   ... world.GetSubsystem<PrefabSubsystem>()->Prefabs() ...
//
// 사용 예(편집 World — 레벨을 넣기 전에):
//   if (auto used = world.GetSubsystem<PrefabSubsystem>()->UseSupply(Move(supply)); !used) { ... }
//
// 사용 예(EngineAssets 없는 호스트·시험):
//   if (auto bound = world.GetSubsystem<PrefabSubsystem>()->BindManager(manager); !bound) { ... }
//
// 스레드: World 소유 스레드(Game) 전용이다. 수명: AssetManager는 World보다 오래 산다(PrefabWorld가
// lease를 쥔다 — LevelLoader와 같은 전제). World 초기화·종료(그리고 BindManager)는 AssetManager
// callback 밖에서 한다: callback 안에서는 Discard 통지 등록·해제가 WrongContext라 붙기는 실패하고
// 내리기(Deinitialize)는 관찰자를 풀지 못해 Fatal이다.
namespace rocks {

class AssetManager;

class ROCKS_PREFAB_API PrefabSubsystem final : public WorldSubsystem {
public:
    explicit PrefabSubsystem(Allocator& allocator) noexcept;
    ~PrefabSubsystem() override;
    PrefabSubsystem(const PrefabSubsystem&) = delete;
    PrefabSubsystem& operator=(const PrefabSubsystem&) = delete;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "Prefab", Game·Editor World).
    static WorldSubsystemType Type() noexcept;

    // 엔진 Subsystem EngineAssetsSubsystem이 있으면 그 AssetManager로 붙는다(아래 BindManager와
    // 같다 — 실패는 World 초기화 실패). 없으면 BindManager를 기다린다. Editor World는 쿠킹한
    // prefab을 쓰지 않으므로 붙지 않고 UseSupply를 기다린다.
    Result<void> Initialize(World& world) noexcept override;
    // 배치 서비스 → 공급 → PrefabWorld(남은 lease 반납) → 캐시 Clear·Detach 순으로 없앤다.
    void Deinitialize(World& world) noexcept override;

    // manager로 붙는다: 원형 캐시 Discard 통지 → PrefabWorld(Cooked, manager) → 배치 서비스
    // (MakeResidentPrefabArchetypes) 순이고 실패하면 만든 것을 거꾸로 없앤다. 같은 manager는
    // 무동작이다. 붙기 전에 편입한 레벨의 배치는 hook이 없어 실패로 센다. 오류: Initialize 전·
    // Deinitialize 뒤 ShuttingDown, 다른 manager에 이미 붙음 AlreadyExists, AttachDiscardObserver·
    // PrefabWorld::Create(World 장부를 다른 PrefabWorld가 이미 묶음 AlreadyExists 등)·
    // PrefabLevelPlacements::Create의 오류.
    Result<void> BindManager(AssetManager& manager) noexcept;

    // 배치의 원형을 supply에서 얻게 한다. 레벨을 넣기 전에 부른다. 아직 붙은 것이 없으면 supply의
    // 구성으로 PrefabWorld(AssetManager 없음)와 배치 서비스를 만들고, 있으면 그대로 두고 원형
    // 공급만 바꾼다. 이 객체가 supply를 소유하고 앞 공급은 없앤다. 실패하면 supply만 없애고
    // 아무것도 바뀌지 않는다.
    //
    // 오류: 빈 supply·PrefabWorld와 다른 구성 InvalidArgument, Initialize 전·Deinitialize 뒤
    // ShuttingDown, 펼친 추적 인스턴스나 보관한 배치가 있음·배치를 펼치는 중 Busy, supply의 Bind
    // 오류, PrefabWorld::Create·PrefabLevelPlacements::Create의 오류.
    Result<void> UseSupply(UniquePtr<PrefabPlacementSupply> supply) noexcept;

    // 붙기 전에는 null이다.
    PrefabWorld* Prefabs() const noexcept {
        return prefabs_.Get();
    }

    PrefabLevelPlacements* Placements() const noexcept {
        return placements_.Get();
    }

    PrefabArchetypeCache& Cache() noexcept {
        return cache_;
    }

    // BindManager로 붙은 AssetManager다(Editor World는 늘 null).
    AssetManager* Manager() const noexcept {
        return manager_;
    }

    // UseSupply로 받은 공급이다(없으면 null — AssetManager에 상주한 prefab을 쓴다).
    PrefabPlacementSupply* Supply() const noexcept {
        return supply_.Get();
    }

private:
    // prefabs_와 placements_를 만든다. 실패하면 둘 다 없다. archetypes가 null이면 상주 공급이다.
    Result<void> Attach(const PrefabWorldDesc& desc,
                        const PrefabPlacementArchetypes* archetypes) noexcept;
    void Detach() noexcept;

    Allocator& allocator_;
    PrefabArchetypeCache cache_;
    UniquePtr<PrefabWorld> prefabs_;
    // placements_가 가리키므로 먼저 선언한다.
    UniquePtr<PrefabPlacementSupply> supply_;
    UniquePtr<PrefabLevelPlacements> placements_;
    World* world_ = nullptr;
    AssetManager* manager_ = nullptr;
    bool closed_ = false;
};

} // namespace rocks

// ScriptPrefab과 WorldSave가 GetSubsystem<PrefabSubsystem>()으로 찾으므로 모듈 사이에 같은 키를
// export한다(World/Subsystem.h SubsystemKeyOf).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PrefabSubsystem, ROCKS_PREFAB_API)
