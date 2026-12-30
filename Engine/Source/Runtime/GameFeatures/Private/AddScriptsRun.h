#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <GameFeatures/GameFeatureActionRun.h>
#include <GameFeatures/GameFeatureScriptEntry.h>
#include <Object/ObjectHandle.h>

namespace rocks::detail {

// GameFeatureActionAddScripts의 실행 객체다(Docs/Design/ModularGameplay 7.4절). 만든 객체의 주인은
// World의 GameFeatureScriptSubsystem이고, 여기에는 끌 때 뺄 handle만 둔다.
class AddScriptsRun final : public GameFeatureActionRun {
public:
    explicit AddScriptsRun(Allocator& allocator) noexcept
        : feature_(allocator), entries_(allocator), made_(allocator) {
    }

    Result<void> Prepare(StringView feature, Span<const GameFeatureScriptEntry> entries) noexcept;

    Result<void> OnWorldAdded(GameFeatureInstance& instance, World& world) noexcept override;
    void OnWorldRemoved(GameFeatureInstance& instance, World& world) noexcept override;

private:
    struct Made {
        World* world = nullptr;
        ObjectHandle script;
    };

    // world에 만든 것을 역순으로 끝낸다.
    void RemoveFrom(World& world) noexcept;

    String feature_;
    Array<GameFeatureScriptEntry> entries_;
    Array<Made> made_;
};

} // namespace rocks::detail
