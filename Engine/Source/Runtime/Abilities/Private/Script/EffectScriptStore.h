#pragma once

#include "EffectScriptSetup.h"

#include <Base/Types.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class World;

namespace detail {

class EffectScriptRunner;

// World 하나의 Sparks 규칙 객체들이다(Docs/Design/Abilities 9.7절). 효과의 사본을 아무도 쥐지 않는
// 규칙은 다음에 다른 규칙을 더할 때 치운다.
class EffectScriptStore {
public:
    EffectScriptStore(World& world, Allocator& allocator) noexcept;
    ~EffectScriptStore();

    EffectScriptStore(const EffectScriptStore&) = delete;
    EffectScriptStore& operator=(const EffectScriptStore&) = delete;

    // setup을 부를 것이다. 없으면 만든다. 부르는 동안 쥔다. 오류: 닫혔으면 ShuttingDown, 할당
    // 실패.
    Result<SharedPtr<EffectScriptRunner>>
    Open(const SharedPtr<const EffectScriptSetup>& setup) noexcept;

    // World가 끝난다. 객체를 모두 놓고 더 만들지 않는다.
    void Close() noexcept;

    usize Count() const noexcept {
        return entries_.Count();
    }

private:
    struct Entry {
        // 놓을 때까지 주소가 다시 쓰이지 않게 약하게 쥔다.
        WeakPtr<const EffectScriptSetup> setup{};
        SharedPtr<EffectScriptRunner> runner{};
    };

    World& world_;
    Allocator* allocator_;
    // 열쇠는 setup의 주소다.
    HashMap<usize, Entry> entries_;
    bool closed_ = false;
};

} // namespace detail
} // namespace rocks
