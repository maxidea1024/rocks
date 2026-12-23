#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <GameFeatures/GameFeatureActionRun.h>
#include <GameFeatures/GameFeatureScriptEntry.h>
#include <Object/ObjectRefs.h>

namespace rocks::detail {

// GameFeatureActionAddScripts의 실행 객체다(Docs/Design/ModularGameplay 7.4절). World마다 만든
// 객체를 쥔다.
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
        RootRef<Object> object;
    };

    Result<RootRef<Object>> Create(World& world, TypeId scriptClass) noexcept;
    // world에 만든 것을 역순으로 끝낸다.
    void DestroyIn(World& world) noexcept;

    String feature_;
    Array<GameFeatureScriptEntry> entries_;
    Array<Made> made_;
};

} // namespace rocks::detail
