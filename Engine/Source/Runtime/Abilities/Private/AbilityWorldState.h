#pragma once

#include "AttributeDefaultsGroup.h"
#include "EffectSchedule.h"
#include "Script/AbilityScriptFunctions.h"
#include "Script/AttributeScriptFunctions.h"
#include "Script/EffectScriptStore.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>

namespace rocks {

class IAbilityCueSink;
class World;

namespace detail {

class AbilityConsole;
class AbilitySystemState;
class AbilityTemplateStore;
struct AbilityInstance;

// World의 능력 컴포넌트들이 함께 쓰는 것이다. AbilityWorldSubsystem이 만들고 컴포넌트마다 쥔다.
struct AbilityWorldState {
    // 효과를 적용하거나 고치는 일이 서로를 부르는 깊이의 한도다(Docs/Design/Abilities 4.1절).
    static constexpr uint32 MaxDepth = 16;

    AbilityWorldState(World& owner, Allocator& allocator) noexcept
        : world(owner), schedule(allocator), inputUsers(allocator), attributeDefaults(allocator),
          effectScripts(owner, allocator), scriptWaiters(allocator) {
    }

    World& world;
    // 능력 체계가 센 프레임이다.
    uint64 frame = 0;

    EffectSchedule schedule;
    // 일정의 일을 하는 동안 그 일의 시각이다. 그동안 능력 체계의 지금은 이것이다(4.4절).
    Optional<double> itemTime;
    // 마지막으로 처리한 프레임이 멈춤이었다. 다시 움직이는 첫 프레임의 입력은 이것으로 안다(6.7절).
    bool wasPaused = false;
    // 입력이 눌려 있는 컴포넌트다. 눌린 순서다(6.7절).
    Array<WeakPtr<AbilitySystemState>> inputUsers;
    // 묶음을 붙일 때 클래스에 적힌 처음 값을 덮는 것이다(11.2.2절). 등록한 순서다. 놓은 것은 다음에
    // 등록할 때 치운다.
    Array<WeakPtr<const AttributeDefaultsGroup>> attributeDefaults;
    // 지금 하고 있는 적용과 고치기의 깊이다. 컴포넌트를 건너가며 불러도 이어 센다.
    uint32 depth = 0;
    // 연출 신호를 받는 곳이다. 없으면 신호는 사라진다.
    IAbilityCueSink* cueSink = nullptr;
    // 받는 곳이 없다고 이미 알렸다.
    bool reportedNoCueSink = false;

    // 읽은 에셋의 사본 목록이다. World가 끝나면 null이다.
    const AbilityTemplateStore* templates = nullptr;

    // 읽기를 기다리는 효과를 넣은 콘솔이다(11.1.2절). 다 건 뒤에도 World를 놓을 때까지 남는다.
    // 넣은 적이 없으면 null이다.
    AbilityConsole* console = nullptr;

    // --- Sparks 능력(9.1절) ---

    // 첫 Sparks 능력의 객체를 만들 때 찾는다.
    Optional<AbilityScriptFunctions> scriptFunctions;
    // 첫 Sparks 수치 묶음을 만들 때 찾는다(9.6절).
    Optional<AttributeScriptFunctions> attributeFunctions;
    // Sparks로 쓴 효과 조건과 계산의 객체다(9.7절).
    EffectScriptStore effectScripts;
    // 도는 스크립트가 돌아오기를 기다리는 능력 객체다.
    Array<WeakPtr<AbilityInstance>> scriptWaiters;
    // 스크립트가 돌아오면 부르도록 World에 부탁했다.
    bool asksWorld = false;
    // World가 끝난다. 새로 기다리지 않는다.
    bool closing = false;
};

} // namespace detail
} // namespace rocks
