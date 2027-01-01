#pragma once

#include "../../../Developer/LevelAssetsEditor/Tests/RecordingNavigation.h"

#include <World/World.h>
#include <World/WorldSubsystemCatalog.h>

// 편집 World에 RecordingNavigation을 다는 시험 도구다(Docs/Design/Navigation 15.7절). 편집기 코드가
// 보는 상태는 시험이 정한다.
namespace rocks::editor_navigation_test {

class RecordingNavigationSubsystem final : public WorldSubsystem {
public:
    Result<void> Initialize(World& world) noexcept override {
        return world.SetNavigationSystem(&navigation);
    }

    void Deinitialize(World& world) noexcept override {
        (void)world.SetNavigationSystem(nullptr);
    }

    level_navigation_test::RecordingNavigation navigation;
};

// 예:
//   RecordingNavigationCatalog catalog(env.allocator);
//   REQUIRE((catalog.ready && scene.Start(env, &catalog.catalog)));
//   REQUIRE(scene.levels->Open(id));
//   catalog.In(*scene.levels->GetWorld())->status.pending = true;
struct RecordingNavigationCatalog {
    explicit RecordingNavigationCatalog(Allocator& allocator) noexcept
        : type(MakeSubsystemType<WorldSubsystem, RecordingNavigationSubsystem>(
              "RecordingNavigation")),
          catalog(allocator) {
        auto added = catalog.Add("EditorNavigationTests", Span<const WorldSubsystemType>(&type, 1));
        ready = added.IsOk();
        if (ready) {
            token = added.Value();
        }
    }

    ~RecordingNavigationCatalog() {
        if (ready) {
            catalog.Remove(token);
        }
    }

    // world에 단 것이다. 달지 않은 World면 null이다.
    static level_navigation_test::RecordingNavigation* In(World& world) noexcept {
        RecordingNavigationSubsystem* found = world.GetSubsystem<RecordingNavigationSubsystem>();
        return found == nullptr ? nullptr : &found->navigation;
    }

    WorldSubsystemType type;
    WorldSubsystemCatalog catalog;
    SubsystemCatalogToken token{};
    bool ready = false;
};

} // namespace rocks::editor_navigation_test
