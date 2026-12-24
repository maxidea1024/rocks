#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabSpawn.h>
#include <World/World.h>

// 게임 World의 prefab 상태다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e3): 원형
// 캐시(Discard 통지), PrefabWorld 게임 형태(Cooked 구성·장부 lease), 배치 서비스(상주 lease 공급 —
// MakeResidentPrefabArchetypes)를 쥐어 쿠킹 레벨을 로드하면(LevelLoader) 배치가 펼쳐진다. UE 5.8의
// Level Instance 액터가 로드 때 world asset을 펼치는 자리다.
//
// 사용 예(엔진 — EngineAssetsSubsystem이 있으면 Initialize가 붙는다):
//   const WorldSubsystemType types[] = {LevelLoader::Type(), PrefabSubsystem::Type()};
//   desc.subsystems = types;
//   ... world.GetSubsystem<PrefabSubsystem>()->Prefabs() ...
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

    // World Subsystem 목록에 넣을 생성 정보다(이름 "Prefab", Game World만 — 편집 World는 편집기가
    // PrefabEditorArchetypes로 묶고 Tryout은 PF5g다).
    static WorldSubsystemType Type() noexcept;

    // 엔진 Subsystem EngineAssetsSubsystem이 있으면 그 AssetManager로 붙는다(아래 BindManager와
    // 같다 — 실패는 World 초기화 실패). 없으면 BindManager를 기다린다.
    Result<void> Initialize(World& world) noexcept override;
    // 배치 서비스 → PrefabWorld(남은 lease 반납) → 캐시 Clear·Detach 순으로 없앤다.
    void Deinitialize(World& world) noexcept override;

    // manager로 붙는다: 원형 캐시 Discard 통지 → PrefabWorld(Cooked, manager) → 배치 서비스
    // (MakeResidentPrefabArchetypes) 순이고 실패하면 만든 것을 거꾸로 없앤다. 같은 manager는
    // 무동작이다. 붙기 전에 편입한 레벨의 배치는 hook이 없어 실패로 센다. 오류: Initialize 전·
    // Deinitialize 뒤 ShuttingDown, 다른 manager에 이미 붙음 AlreadyExists, AttachDiscardObserver·
    // PrefabWorld::Create(World 장부를 다른 PrefabWorld가 이미 묶음 AlreadyExists 등)·
    // PrefabLevelPlacements::Create의 오류.
    Result<void> BindManager(AssetManager& manager) noexcept;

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

    AssetManager* Manager() const noexcept {
        return manager_;
    }

private:
    void Detach() noexcept;

    Allocator& allocator_;
    PrefabArchetypeCache cache_;
    UniquePtr<PrefabWorld> prefabs_;
    UniquePtr<PrefabLevelPlacements> placements_;
    World* world_ = nullptr;
    AssetManager* manager_ = nullptr;
    bool closed_ = false;
};

} // namespace rocks

// ScriptPrefab과 WorldSave가 GetSubsystem<PrefabSubsystem>()으로 찾으므로 모듈 사이에 같은 키를
// export한다(World/Subsystem.h SubsystemKeyOf).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PrefabSubsystem, ROCKS_PREFAB_API)
