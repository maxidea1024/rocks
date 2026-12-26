#pragma once

namespace rocks {

// 행동 정의의 불변 실행 몫이다(Docs/Design/SmartObject 3.3절). SmartObjectTemplate이 가지고 만든 뒤
// const로만 부른다. 자리를 쓰는 쪽(예: AI task)이 자기가 아는 파생으로 바꿔 쓴다. 자리를 쓰는 동안
// 바뀌는 값은 그쪽이 가진다.
class ROCKS_SMARTOBJECTS_API SmartObjectRuntimeBehavior {
public:
    SmartObjectRuntimeBehavior(const SmartObjectRuntimeBehavior&) = delete;
    SmartObjectRuntimeBehavior& operator=(const SmartObjectRuntimeBehavior&) = delete;
    virtual ~SmartObjectRuntimeBehavior() noexcept;

protected:
    SmartObjectRuntimeBehavior() noexcept = default;
};

} // namespace rocks
