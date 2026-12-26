#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <World/Debug/DebugDrawSource.h>

namespace rocks {

class World;

namespace detail {

// 가진 쪽이 사는 동안 World의 디버그 그리기 목록에 드는 공급자다(Docs/Design/SmartObject 8장).
// packet마다 draw(world, owner, out)을 부른다. owner는 그대로 넘길 뿐이고 비어도 된다.
class SmartObjectDrawSource final : public DebugDrawSource {
public:
    using DrawFunction = void (*)(World& world, ObjectHandle owner, LineBatcher& out) noexcept;

    SmartObjectDrawSource(World& world, ObjectHandle owner, DrawFunction draw) noexcept;
    ~SmartObjectDrawSource();

    SmartObjectDrawSource(const SmartObjectDrawSource&) = delete;
    SmartObjectDrawSource& operator=(const SmartObjectDrawSource&) = delete;

    // 만들어 목록에 넣는다. 그리기를 뺀 빌드에서는 빈 값이다. 그리는 Subsystem이 없는 World에서는
    // 불리지 않는다. 오류: 할당 실패. 목록에 넣지 못하면 Warning이고 그리지 않는다.
    static Result<UniquePtr<SmartObjectDrawSource>>
    Attach(World& world, ObjectHandle owner, DrawFunction draw, Allocator& allocator) noexcept;

    void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept override;

private:
    World& world_;
    ObjectHandle owner_;
    DrawFunction draw_;
    bool attached_ = false;
};

} // namespace detail

} // namespace rocks
