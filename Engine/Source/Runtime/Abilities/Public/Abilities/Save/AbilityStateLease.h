#pragma once

#include <Abilities/AbilityTemplateLease.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class AbilitySystemComponent;
class AbilityWorldSubsystem;
struct AbilitySaveState;

namespace detail {
class AbilityStateRestorer;
} // namespace detail

// AbilitySaveState가 가리키는 효과와 능력, AbilityKit 에셋을 쥔다(Docs/Design/Abilities
// 10.3절).
// AbilitySystemComponent::PreloadState가 준다. RestoreState를 부른 뒤에는 놓아도 된다.
//
// 스레드와 수명은 AbilityTemplateLease와 같다.
class ROCKS_ABILITIES_API AbilityStateLease {
public:
    // 에셋이 없는 상태의 lease다.
    explicit AbilityStateLease(Allocator& allocator) noexcept;
    ~AbilityStateLease();
    AbilityStateLease(AbilityStateLease&& other) noexcept;
    AbilityStateLease& operator=(AbilityStateLease&& other) noexcept;
    AbilityStateLease(const AbilityStateLease&) = delete;
    AbilityStateLease& operator=(const AbilityStateLease&) = delete;

    // 읽기가 모두 끝났는지다. 읽지 못한 것도 끝난 것이다.
    bool IsFinished() const noexcept;

private:
    friend class AbilitySystemComponent;
    friend class detail::AbilityStateRestorer;

    struct Entry {
        AssetId asset{};
        // AbilityEffect나 AbilityDefinition, AbilityKit이다.
        TypeId type{};
        // 읽기를 시작하지 못했으면 비었다.
        AbilityTemplateLease lease{};
        ErrorCode error = ErrorCode::None;
    };

    // 오류: 할당 실패.
    static Result<AbilityStateLease> Load(AbilityWorldSubsystem& abilities,
                                          const AbilitySaveState& state,
                                          Allocator& allocator) noexcept;
    // reference를 읽기 시작한다. 이미 있으면 아무 일도 하지 않는다. 오류: 할당 실패.
    template <class T>
    Result<void> Add(AbilityWorldSubsystem& abilities, const SoftObjectRef<T>& reference) noexcept;
    // 없으면 null이다.
    const Entry* Find(AssetId asset, TypeId type) const noexcept;

    Array<Entry> entries_;
};

} // namespace rocks
