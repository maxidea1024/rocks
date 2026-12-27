#include "AnimationDebuggerCategories.h"

#include <Core/Module/ModuleEntry.h>
#include <GameplayDebugger/GameplayDebuggerCategoryOffer.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks {

namespace {

// 게임플레이 디버거에 Animation 항목을 올린다.
class AnimationDebugModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        return debugger_.Offer(context.Services(), "AnimationDebug",
                               animation_debug::AnimationDebuggerCategories());
    }

    void Shutdown() noexcept override {
        debugger_.Withdraw();
    }

private:
    GameplayDebuggerCategoryOffer debugger_;
};

} // namespace

} // namespace rocks

// AnimationDebug 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::AnimationDebugModule, AnimationDebug)
