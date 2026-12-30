#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <GameFeatures/GameFeatureActionRun.h>
#include <GameFeatures/GameFeatureInputContextEntry.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AssetManager;
class Engine;
class PlayerController;

namespace detail {

// GameFeatureActionAddInputContexts의 실행 객체다(Docs/Design/ModularGameplay 7.3절). 넣은 것만
// 뺀다.
class AddInputContextsRun final : public GameFeatureActionRun {
public:
    AddInputContextsRun(Allocator& allocator, Engine& engine) noexcept
        : allocator_(allocator), engine_(engine), feature_(allocator), entries_(allocator),
          added_(allocator) {
    }

    Result<void> Prepare(StringView feature,
                         Span<const GameFeatureInputContextEntry> entries) noexcept;

    void OnPlayerJoined(GameFeatureInstance& instance, World& world,
                        ObjectHandle playerController) noexcept override;
    void OnWorldRemoved(GameFeatureInstance& instance, World& world) noexcept override;

private:
    struct Entry {
        AssetId context;
        int32 priority = 0;
        bool registerWithSettings = true;
    };

    // 플레이어 하나에 넣은 항목 하나다.
    struct Added {
        const World* world = nullptr;
        ObjectHandle controller;
        // 넣은 에셋이다. 언어별 판이면 항목의 것과 다르다.
        AssetId context;
        bool registerWithSettings = true;
    };

    // 넣었으면 참이다. 플레이어가 이미 가진 것이라 넣지 않았으면 거짓이다.
    Result<bool> Give(PlayerController& player, const Entry& entry, AssetId& given) noexcept;

    Allocator& allocator_;
    Engine& engine_;
    String feature_;
    Array<Entry> entries_;
    Array<Added> added_;
};

} // namespace detail
} // namespace rocks
