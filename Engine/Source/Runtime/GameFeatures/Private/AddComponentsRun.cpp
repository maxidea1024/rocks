#include "AddComponentsRun.h"
#include "GameFeaturesLog.h"

#include <Core/Error.h>
#include <GameFeatures/GameFeatureInstance.h>
#include <ModularGameplay/ActorExtensionSubsystem.h>

namespace rocks::detail {
namespace {

// 이 모드의 게임에 항목을 붙이는지다. Standalone과 ListenServer는 양쪽이다.
bool AppliesTo(const GameFeatureComponentEntry& entry, NetMode mode) noexcept {
    return (entry.onClient && mode != NetMode::DedicatedServer) ||
           (entry.onServer && mode != NetMode::Client);
}

} // namespace

Result<void> AddComponentsRun::Prepare(StringView feature,
                                       Span<const GameFeatureComponentEntry> entries) noexcept {
    if (auto named = feature_.TryAssign(feature); !named) {
        return named;
    }

    return entries_.TryAppend(entries);
}

Result<void> AddComponentsRun::Ask(Game& game, usize index) noexcept {
    const GameFeatureComponentEntry& entry = entries_[index];
    // GameFeatureInstance의 필수 의존이라 언제나 있다.
    auto request = game.instance->GetSubsystem<ActorExtensionSubsystem>()->AddComponentRequest(
        entry.actorClass.Id(), entry.componentClass.Id(), entry.flags);
    if (!request) {
        Log::Error(LogGameFeatures, "{Feature}: component entry {Entry} cannot be used ({Error})",
                   feature_.View(), index, ErrorCodeName(request.Error()));
        return Result<void>::Failure(request.Error());
    }

    game.requests[index] = Move(request.Value());
    return Result<void>::Success();
}

Result<void> AddComponentsRun::OnInstanceAdded(GameFeatureInstance& instance) noexcept {
    // 실패하면 이 객체가 사라지면서 넣은 요청도 놓인다.
    Game game(allocator_);
    game.instance = &instance;
    if (auto sized = game.requests.TryResize(entries_.Size()); !sized) {
        return sized;
    }

    // 요청을 넣기 전에 자리를 잡는다. 넣은 뒤의 실패가 컴포넌트를 붙였다 떼지 않게 한다.
    if (auto reserved = games_.TryReserve(games_.Size() + 1); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        if (!AppliesTo(entries_[index], instance.GetNetMode())) {
            continue;
        }

        if (auto asked = Ask(game, index); !asked) {
            return asked;
        }
    }

    return games_.TryPushBack(Move(game));
}

void AddComponentsRun::OnInstanceRemoved(GameFeatureInstance& instance) noexcept {
    for (usize index = games_.Size(); index-- > 0;) {
        if (games_[index].instance == &instance) {
            (void)games_.TryRemoveAt(index);
        }
    }
}

void AddComponentsRun::OnInstanceNetModeChanged(GameFeatureInstance& instance) noexcept {
    for (Game& game : games_) {
        if (game.instance != &instance) {
            continue;
        }

        // 놓기를 먼저 한다. 양쪽에서 다른 컴포넌트를 쓰는 항목이 잠깐이라도 함께 있지 않게 한다.
        for (usize index = 0; index < entries_.Size(); ++index) {
            if (!AppliesTo(entries_[index], instance.GetNetMode())) {
                game.requests[index].Reset();
            }
        }

        for (usize index = 0; index < entries_.Size(); ++index) {
            if (AppliesTo(entries_[index], instance.GetNetMode()) &&
                !game.requests[index].IsValid()) {
                // 실패는 Ask가 알렸다. 나머지 항목은 계속한다.
                (void)Ask(game, index);
            }
        }
    }
}

} // namespace rocks::detail
