#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class World;

namespace detail {
struct AbilityInstance;
struct AbilityObjectRecord;
struct AbilityScriptValues;
} // namespace detail

// 능력 체계가 Sparks에 객체로 주는 값의 기반이다(Docs/Design/Abilities 9.2절 ABD17). C++는
// AbilityEffectSpec과 AbilityTargetData를 바로 쓴다. 게임 코드는 만들지 않는다.
//
// 스크립트의 참조는 객체를 붙잡지 않는다. 능력이 도는 동안 그 능력의 함수가 만든 것은 그 시작이
// 끝날 때까지 값을 갖는다. 그 밖의 것은 다음 프레임의 스크립트 단계까지다. 그 뒤에는 비고, 빈
// 객체의 함수는 Warning을 남기고 아무 일도 하지 않는다. 더 오래 쓰려면 KeepWith를 부른다.
//
// 스레드: World의 게임 스레드 전용이다. 저장·복제되지 않는다.
ROCKS_CLASS(ScriptType, Abstract)
class ROCKS_ABILITIES_API AbilityScriptObject : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityScriptObject(Allocator& allocator) noexcept;
    ~AbilityScriptObject() noexcept;

    // owner가 World에 있는 동안 값을 갖고 있게 한다. 투사체가 맞을 때 쓸 피해를 들고 가는 경우다.
    // 여러 번 부르면 부른 것이 모두 사라질 때까지다. owner가 이미 사라졌거나 빌려 준 값이면
    // Warning을 남기고 아무 일도 하지 않는다.
    //
    // 사용 예(Sparks):
    //   let spec = MakeEffectSpec("Burn");
    //   spec?.KeepWith(bolt);
    ROCKS_FUNCTION(ScriptCallable) void KeepWith(WeakObjectRef<Object> owner) const noexcept;

    // 값을 갖고 있는지다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsUsable() const noexcept {
        return HasValue();
    }

protected:
    virtual bool HasValue() const noexcept = 0;
    // 값을 놓는다. 아무도 붙잡지 않을 때 한 번 부른다.
    virtual void DropValue() noexcept = 0;
    // 빌려 준 값이라 붙잡을 수 없는지다.
    virtual bool IsBorrowed() const noexcept {
        return false;
    }

    // 만든 World다. 값이 있는 동안만 쓴다.
    World& BoundWorld() const noexcept {
        return *world_;
    }

    // 값이 있으면 참이다. 없으면 function의 이름으로 Warning을 남긴다.
    bool CheckValue(StringView function) const noexcept;
    // result가 성공이면 참이다. 아니면 function의 이름으로 Warning을 남긴다.
    bool Check(StringView function, const Result<void>& result) const noexcept;
    void Warn(StringView function, ErrorCode error) const noexcept;

    // 부르는 게임 코드가 능력을 끝내도 그동안 값을 갖고 있게 한다. 빌려 준 값이면 비었다.
    SharedPtr<detail::AbilityObjectRecord> Hold() const noexcept {
        return record_.Lock();
    }

    // 이 값을 만든 능력이다. 능력 밖에서 만들었거나 능력이 사라졌으면 비었다.
    SharedPtr<detail::AbilityInstance> Maker() const noexcept {
        return maker_.Lock();
    }

private:
    friend struct detail::AbilityObjectRecord;
    friend struct detail::AbilityScriptValues;

    // 만든 때부터 값을 놓을 때까지 있다.
    ROCKS_NATIVE() World* world_ = nullptr;
    // 붙잡은 곳들이 함께 쥔다. 모두 놓으면 값도 놓는다.
    ROCKS_NATIVE() WeakPtr<detail::AbilityObjectRecord> record_;
    ROCKS_NATIVE() WeakPtr<detail::AbilityInstance> maker_;
};

} // namespace rocks
