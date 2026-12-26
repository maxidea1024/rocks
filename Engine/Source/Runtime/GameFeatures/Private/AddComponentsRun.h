#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <GameFeatures/GameFeatureActionRun.h>
#include <GameFeatures/GameFeatureComponentEntry.h>
#include <ModularGameplay/ComponentRequestHandle.h>

namespace rocks::detail {

// GameFeatureActionAddComponents의 실행 객체다(Docs/Design/ModularGameplay 6.8절). 게임마다 넣은
// 컴포넌트 요청을 쥔다.
class AddComponentsRun final : public GameFeatureActionRun {
public:
    explicit AddComponentsRun(Allocator& allocator) noexcept
        : allocator_(allocator), feature_(allocator), entries_(allocator), games_(allocator) {
    }

    Result<void> Prepare(StringView feature,
                         Span<const GameFeatureComponentEntry> entries) noexcept;

    Result<void> OnInstanceAdded(GameFeatureInstance& instance) noexcept override;
    void OnInstanceRemoved(GameFeatureInstance& instance) noexcept override;
    void OnInstanceNetModeChanged(GameFeatureInstance& instance) noexcept override;

private:
    struct Game {
        explicit Game(Allocator& allocator) noexcept : requests(allocator) {
        }

        GameFeatureInstance* instance = nullptr;
        // 항목마다 하나다. 이 네트워크 모드에서 붙이지 않는 항목은 비어 있다.
        Array<ComponentRequestHandle> requests;
    };

    // entries_[index]의 요청을 넣는다.
    Result<void> Ask(Game& game, usize index) noexcept;

    Allocator& allocator_;
    String feature_;
    Array<GameFeatureComponentEntry> entries_;
    Array<Game> games_;
};

} // namespace rocks::detail
