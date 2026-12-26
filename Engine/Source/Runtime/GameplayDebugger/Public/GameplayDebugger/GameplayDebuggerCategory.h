#pragma once

#include <Base/Types.h>
#include <GameplayDebugger/GameplayDebuggerContext.h>

namespace rocks {

class GameplayDebuggerReport;

// 디버거 화면의 항목 하나다(Docs/Design/GameplayDebugger 1.3절, UE FGameplayDebuggerCategory).
// 시스템의 모듈이 구현하고 GameplayDebuggerCategoryOffer로 올린다. 객체는 플레이어마다 하나이므로
// 고른 줄, 펼침 같은 화면 상태를 가져도 된다.
//
// 사용 예:
//   class HealthCategory final : public GameplayDebuggerCategory {
//       void Collect(const GameplayDebuggerContext& context,
//                    GameplayDebuggerReport& out) noexcept override {
//           (void)context.world.With<Hero>(context.target, [&](Hero& hero) noexcept {
//               out.Line().Text("Health: ").Value(hero.health);
//           });
//       }
//   };
//
// 스레드: World의 게임 스레드에서 불린다.
class GameplayDebuggerCategory {
public:
    virtual ~GameplayDebuggerCategory() = default;

    // 빈 보고서를 채운다. 항목이 켜져 있을 때 설명의 간격마다 불린다. World가 멈춰 있어도 불린다.
    // 값을 읽기만 한다.
    virtual void Collect(const GameplayDebuggerContext& context,
                         GameplayDebuggerReport& out) noexcept = 0;

    // 설명의 keys 가운데 key번째를 눌렀다. 이 항목은 바로 다시 모은다.
    virtual void OnKey(const GameplayDebuggerContext& context, usize key) noexcept {
        static_cast<void>(context);
        static_cast<void>(key);
    }

    // 대상이 바뀌었다. 앞 대상에 딸린 화면 상태를 버리는 자리다. 새 대상은 다음 Collect에 온다.
    virtual void OnTargetChanged() noexcept {
    }
};

} // namespace rocks
