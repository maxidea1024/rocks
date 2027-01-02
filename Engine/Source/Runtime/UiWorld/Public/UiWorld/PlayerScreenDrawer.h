#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>
#include <UiWorld/ScreenDrawContext.h>

namespace rocks::ui {

// 위젯 없이 프레임마다 게임 화면에 그리는 기능이 구현하는 인터페이스다(Docs/Design/ScreenCanvas
// 3장). World 하나에 하나를 WorldWidgetSubsystem::SetScreenDrawer로 건다. 호스트가 부르는
// ShowPlayerScreens가 시점이 있는 플레이어마다 한 번 부른다.
//
// 사용 예:
//   Result<SharedPtr<Element>> DrawPlayerScreen(const ScreenDrawContext& context) noexcept override
//   {
//       auto& layer = LayerOf(context.player);
//       ... context.view로 그릴 것을 layer에 기록한다 ...
//       return Result<SharedPtr<Element>>::Success(layer);
//   }
//   (void)world.GetSubsystem<WorldWidgetSubsystem>()->SetScreenDrawer(this);
//
// 스레드: World의 게임 스레드에서 불린다.
class PlayerScreenDrawer {
public:
    // 그 플레이어의 화면에 보일 Element를 돌려준다. 플레이어마다 다른 Element여야 하고, 같은 것을
    // 돌려주면 자리를 바꾸지 않는다. null이면 화면을 비운다. 실패해도 화면을 비운다. 이 안에서
    // 게임 코드를 불러도 된다: 플레이어를 더하거나 빼거나 이 인터페이스를 뗄 수 있다.
    virtual Result<SharedPtr<Element>>
    DrawPlayerScreen(const ScreenDrawContext& context) noexcept = 0;

protected:
    // 거는 쪽이 지운다.
    ~PlayerScreenDrawer() = default;
};

} // namespace rocks::ui
