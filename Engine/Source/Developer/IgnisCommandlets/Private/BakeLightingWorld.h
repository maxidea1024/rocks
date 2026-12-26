#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabEditorArchetypes.h>
#include <World/World.h>

namespace rocks::commandlet_host {

struct EditSession;

// 레벨을 굽기 위해 여는 편집 World다. 에디터가 레벨을 여는 길(LevelEditing)을 그대로 쓰고, 레벨에
// 놓은 prefab을 에디터 패키지에서 펼친다. 굽기는 컴포넌트의 값만 읽으므로 World subsystem은 만들지
// 않는다.
//
// 예:
//   BakeLightingWorld world(allocator);
//   if (auto opened = world.Open(session, settings, worldSettingsType); !opened) { ... }
//   auto level = world.OpenLevel(levelId, true, diagnostic);
class ROCKS_IGNISCOMMANDLETS_API BakeLightingWorld {
public:
    explicit BakeLightingWorld(Allocator& allocator) noexcept;
    ~BakeLightingWorld();
    BakeLightingWorld(const BakeLightingWorld&) = delete;
    BakeLightingWorld& operator=(const BakeLightingWorld&) = delete;

    // 빈 World를 만든다. session과 settings(null이어도 된다)는 이 객체보다 오래 산다.
    Result<void> Open(EditSession& session, config::ConfigContext* settings,
                      TypeId worldSettingsType) noexcept;

    // 레벨 하나를 연다. isMain이면 주 Level이다. 오류는 rocks::OpenLevel과 같다.
    Result<LevelOpenResult> OpenLevel(AssetId level, bool isMain,
                                      AssetDiagnostic& diagnostic) noexcept;

    World& Get() noexcept {
        return *world_;
    }

    // 이 World의 prefab 배치다. Open이 성공한 뒤에 쓴다.
    PrefabLevelPlacements& Placements() noexcept {
        return *placements_;
    }

private:
    Allocator& allocator_;
    EditorPackageSet* packages_ = nullptr;
    UniquePtr<World> world_;
    PrefabArchetypeCache archetypes_;
    PrefabEditorArchetypes archetypeSource_;
    UniquePtr<PrefabWorld> prefabs_;
    UniquePtr<PrefabLevelPlacements> placements_;
};

} // namespace rocks::commandlet_host
