#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class GameFeatureDeactivation;
class GameFeatureInstance;
class World;

namespace game_feature_fixture {

// TestFeatureAction의 실행 객체가 알리는 때다.
enum class TestFeatureHook : uint8 {
    Create,
    Registering,
    Unregistering,
    Loading,
    Unloading,
    Activating,
    Deactivating,
    InstanceAdded,
    InstanceRemoved,
    InstanceNetModeChanged,
    WorldAdded,
    WorldRemoved,
    PlayerJoined,
    ActorsRegenerated,
    // 실행 객체가 사라졌다.
    Gone
};

// TestFeatureAction의 hook을 받아 기록하고, 실패시키거나 끄기를 붙잡는 시험 쪽 객체다. 한 번에
// 하나만 둔다.
//
// 사용 예:
//   class Recorder final : public TestFeatureProbe { ... };
//   Recorder recorder;
//   SetTestFeatureProbe(&recorder);
//   // 기능을 켜고 끈다.
//   SetTestFeatureProbe(nullptr);
class TestFeatureProbe {
public:
    virtual ~TestFeatureProbe() = default;

    // hook에 딸린 것이다. 없는 hook에서는 null이다.
    struct Context {
        // Deactivating에서만 있다.
        GameFeatureDeactivation* deactivation = nullptr;
        // Instance·World·Player·Actors로 시작하는 hook에서만 있다.
        GameFeatureInstance* instance = nullptr;
        // World·Player·Actors로 시작하는 hook에서만 있다.
        World* world = nullptr;
        // PlayerJoined에서만 있다.
        ObjectHandle playerController{};
    };

    // feature의 action label이 hook에 왔다. 들어가는 hook(Create·Registering·Loading·Activating·
    // InstanceAdded·WorldAdded)의 실패는 그대로 기능에 돌려준다. 나머지의 결과는 버린다.
    virtual Result<void> OnFeatureHook(TestFeatureHook hook, StringView feature, StringView label,
                                       const Context& context) noexcept = 0;
};

// probe를 둔다. null이면 hook이 아무것도 하지 않는다. 기능이 있는 엔진보다 먼저 두고 나중에 치운다.
ROCKS_GAMEFEATURESTESTFIXTURES_API void SetTestFeatureProbe(TestFeatureProbe* probe) noexcept;

} // namespace game_feature_fixture
} // namespace rocks
