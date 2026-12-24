#pragma once

#include <Core/Memory/UniquePtr.h>
#include <ToolElements/Curves/CurveViewCommands.h>

namespace rocks::ui {

// 곡선 화면 하나의 명령 목록이다. 앱이 명령 셋과 단축키를 주지 않으면 기본값으로 만든 것을 함께
// 갖는다(CurveView만 쓴다).
class CurveCommandBinding {
public:
    CurveCommandBinding(Allocator& allocator, const CommandSet* set,
                        const BindingManager* bindings) noexcept
        : ownSet(allocator), ownBindings(allocator),
          list(allocator, set ? *set : ownSet, bindings ? *bindings : ownBindings) {
    }

    static Result<UniquePtr<CurveCommandBinding>> Make(Allocator& allocator, CurveView& view,
                                                       const CommandSet* set,
                                                       const BindingManager* bindings) noexcept {
        auto made = UniquePtr<CurveCommandBinding>::TryMake(allocator, allocator, set, bindings);
        if (!made) {
            return made;
        }

        auto ready = set ? Result<void>::Success() : DefineCurveViewCommands(made.Value()->ownSet);
        if (ready) {
            ready = MapCurveViewCommands(made.Value()->list, view);
        }

        return ready ? Move(made) : Result<UniquePtr<CurveCommandBinding>>::Failure(ready.Error());
    }

    // list가 가리키므로 먼저 만든다.
    CommandSet ownSet;
    BindingManager ownBindings;
    CommandList list;
};

} // namespace rocks::ui
