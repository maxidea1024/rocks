#pragma once

#include <Core/Containers/Array.h>
#include <GameFeatures/GameFeatureAction.h>
#include <GameFeatures/GameFeatureScriptEntry.h>

namespace rocks {

// 기능이 켜진 동안 게임 World마다 Sparks 객체를 두는 action이다(UE에서는 Blueprint로 만든
// UGameFeatureAction이 하는 일이다 — Docs/Design/ModularGameplay 7.4절). 이미 연 World와 나중에
// 여는 World에 모두 만들고, 기능을 끄거나 World가 끝나면 없앤다.
//
// 만들지 못하면(스크립트가 없는 게임, 생성 hook의 오류) 켤 때는 켜기가 실패하고, 나중에 연
// World에서는 그 게임에서만 기능이 빠진다. 이유는 로그에 있다.
//
// 사용 예(기능 데이터를 C++로 만들 때):
//   GameFeatureScriptEntry entry;
//   entry.scriptClass = ClassRef<GameFeatureScript>(fishingRulesClass);
//   entry.onClient = false;
//   if (auto added = action.scripts.TryPushBack(entry); !added) { return added; }
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Add Scripts")
class ROCKS_GAMEFEATURES_API GameFeatureActionAddScripts final : public GameFeatureAction {
    ROCKS_GENERATED_BODY()

public:
    explicit GameFeatureActionAddScripts(Allocator& allocator) noexcept : scripts(allocator) {
    }

    Result<UniquePtr<GameFeatureActionRun>>
    CreateRun(const GameFeatureActionInit& init) const noexcept override;

    // 빈 클래스, GameFeatureScript 자신, 양쪽 모두 꺼진 항목, 두 번 적은 클래스가 문제다.
    Result<void> Validate(ObjectRegistry& registry,
                          StringBuilderBase& problem) const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Scripts") Array<GameFeatureScriptEntry> scripts;
};

} // namespace rocks
