#pragma once

#include <Core/Containers/Array.h>
#include <GameFeatures/GameFeatureAction.h>
#include <GameFeatures/GameFeatureInputContextEntry.h>

namespace rocks {

// 기능이 켜진 동안 이 컴퓨터의 플레이어에게 입력 컨텍스트를 주는 action이다(Lyra
// UGameFeatureAction_AddInputContextMapping — Docs/Design/ModularGameplay 7.3절). 이미 있는
// 플레이어와 나중에 들어오는 플레이어에 모두 넣고, 기능을 끄면 뺀다. 접속한 사람의 입력은 그 사람의
// 컴퓨터에서 넣으므로 서버에서는 하는 일이 없다.
//
// 플레이어가 이미 가진 컨텍스트면 컨텍스트의 registrationTracking을 따른다. CountRegistrations면
// 횟수를 더하고, Untracked면 Warning을 남기고 넣지 않는다(끌 때 남이 넣은 것까지 빠지지 않게).
//
// 사용 예(기능 데이터를 C++로 만들 때):
//   GameFeatureInputContextEntry entry(allocator);
//   if (auto named = entry.context.TryAssign(fishingContextAsset, ""); !named) { return named; }
//   entry.priority = 10;
//   if (auto added = action.contexts.TryPushBack(Move(entry)); !added) { return added; }
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Add Input Contexts")
class ROCKS_GAMEFEATURES_API GameFeatureActionAddInputContexts final : public GameFeatureAction {
    ROCKS_GENERATED_BODY()

public:
    explicit GameFeatureActionAddInputContexts(Allocator& allocator) noexcept
        : contexts(allocator) {
    }

    Result<UniquePtr<GameFeatureActionRun>>
    CreateRun(const GameFeatureActionInit& init) const noexcept override;

    // 빈 컨텍스트, 에셋 안의 객체를 가리키는 참조, 두 번 적은 컨텍스트가 문제다.
    Result<void> Validate(ObjectRegistry& registry,
                          StringBuilderBase& problem) const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Input") Array<GameFeatureInputContextEntry> contexts;
};

} // namespace rocks
