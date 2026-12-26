#pragma once

#include <Core/Memory/SharedPtr.h>

namespace rocks {

class AbilityWorldSubsystem;

namespace detail {
struct AttributeDefaultsGroup;
} // namespace detail

// World에 등록한 수치의 처음 값이다(AbilityWorldSubsystem::AddAttributeDefaults —
// Docs/Design/Abilities 11.2.2절). 이동만 되고, 사라지거나 Reset하면 그 뒤에 붙는 묶음에는 쓰지
// 않는다. 이미 붙은 묶음의 값은 그대로다. World보다 오래 살아도 된다. 다만 World가 쓰는 allocator의
// 메모리를 쥐므로 그 allocator보다는 먼저 놓는다.
//
// 스레드: 게임 스레드에서만 놓는다.
class ROCKS_ABILITIES_API AttributeDefaultsHandle {
public:
    AttributeDefaultsHandle() noexcept = default;
    ~AttributeDefaultsHandle();
    AttributeDefaultsHandle(AttributeDefaultsHandle&& other) noexcept;
    AttributeDefaultsHandle& operator=(AttributeDefaultsHandle&& other) noexcept;
    AttributeDefaultsHandle(const AttributeDefaultsHandle&) = delete;
    AttributeDefaultsHandle& operator=(const AttributeDefaultsHandle&) = delete;

    // 등록한 것을 가졌는지다.
    bool IsValid() const noexcept;

    // 등록을 내린다. 비어 있으면 아무것도 하지 않는다.
    void Reset() noexcept;

private:
    friend class AbilityWorldSubsystem;

    SharedPtr<const detail::AttributeDefaultsGroup> group_;
};

} // namespace rocks
