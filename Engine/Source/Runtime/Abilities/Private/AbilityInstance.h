#pragma once

#include "AbilitySignal.h"
#include "AbilitySignalKey.h"
#include "AbilityWatchList.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <GameplayTasks/GameplayTask.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class AbilityActivationReasons;
class AbilityEffectSpecObject;

} // namespace rocks

namespace rocks::detail {

class AbilityList;
struct AbilityGrant;
struct AbilityObjectRecord;
struct AbilityWaitRecord;

// 능력 객체 하나의 상태다. AbilityGrant가 쥐고, 객체는 약하게 가리킨다.
struct AbilityInstance : EnableSharedFromThis<AbilityInstance> {
    enum class Phase : uint8 {
        Idle,
        // 조건을 지나 시작하는 중이다. OnActivate는 아직 부르지 않았다.
        Starting,
        // OnActivate를 불렀다.
        Running,
        // OnEnd를 부르고 정리하는 중이다.
        Ending,
    };

    AbilityInstance(Allocator& allocator, AbilityList& owner, AbilityGrant& given,
                    ObjectHandle ability) noexcept
        : list(owner), grant(&given), object(ability), tasks(allocator), signals(allocator),
          scriptObjects(allocator), scriptWaits(allocator) {
    }

    bool IsActive() const noexcept {
        return phase == Phase::Starting || phase == Phase::Running;
    }

    AbilityList& list;
    // 객체를 놓으면 null이다.
    AbilityGrant* grant;
    ObjectHandle object{};
    // 이번 시작이 쥔 task다(7.1절). 시작한 순서다. 돌지 않을 때는 비었다.
    Array<SharedPtr<GameplayTask>> tasks;
    // task가 듣는 능력의 일이다(7.2절).
    AbilityWatchList<AbilitySignalKey, AbilitySignal> signals;
    // 시작할 때마다 오른다. 끝내려던 시작인지 가른다.
    uint64 run = 0;
    // 이 객체를 시작하거나 끝내거나 부르는 깊이다. 0이 아니면 새로 시작하지 않는다.
    uint32 calls = 0;
    Phase phase = Phase::Idle;
    // OnActivate를 부르기 직전부터 OnEnd가 돌아올 때까지다. 이때만 비용을 낸다.
    bool commits = false;
    // 이번 시작을 Activated로 알렸다.
    bool announced = false;
    bool cancelled = false;
    bool cancelable = true;
    // task를 끝내고 OnEnd를 부르는 일이 남았다.
    bool endDue = false;
    // 능력이 마지막에 들은 입력이다. 시작할 때는 그때 눌려 있는지다(6.7절).
    bool heardPress = false;
    // ownedTags와 blockAbilities를 걸어 두었다.
    bool holdsTags = false;
    bool holdsBlocks = false;

    // --- Sparks 클래스의 객체(9.1절) ---

    bool isScript = false;
    // 도는 스크립트가 모두 돌아온 뒤에 다시 시작한다. 그 스크립트가 이 객체의 것일 수 있다.
    bool waitsForScripts = false;
    // 답하지 못한 Receive 함수를 이미 알렸다.
    bool reportedScript = false;
    // ReceiveCanActivate를 부르는 동안 까닭을 더하는 곳이다.
    AbilityActivationReasons* reasons = nullptr;
    // 이번 시작이 스크립트에 만들어 준 값이다. commits가 참인 동안만 있다.
    Array<SharedPtr<AbilityObjectRecord>> scriptObjects;
    // 스크립트가 기다리는, 아직 끝나지 않은 것이다. tasks의 것보다 오래 남지 않는다.
    Array<SharedPtr<AbilityWaitRecord>> scriptWaits;
    // ReceivePrepareCost와 ReceivePrepareCooldown에 빌려 주는 객체다. 처음 부를 때 만든다.
    RootRef<AbilityEffectSpecObject> priceObject;
};

} // namespace rocks::detail
