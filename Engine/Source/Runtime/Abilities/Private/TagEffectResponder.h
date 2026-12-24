#pragma once

#include <Abilities/AbilityTemplateLease.h>
#include <Abilities/TagEffectTemplate.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class AbilitySystemComponent;
class AbilityTemplateSet;
class AbilityWorldSubsystem;
class TagEffectTable;

namespace detail {

class AbilitySystemState;

// 컴포넌트가 고른 TagEffectTable대로 효과를 걸고 뗀다(Docs/Design/Abilities 5.7절). 등록될 때 읽기
// 시작하고 컴포넌트가 시작한 뒤부터 센다. 읽지 못하면 Error를 남기고 아무 일도 하지 않는다.
class TagEffectResponder {
public:
    TagEffectResponder(AbilitySystemState& owner, Allocator& allocator) noexcept;

    void Load(const AbilitySystemComponent& component, AbilityWorldSubsystem& abilities,
              const SoftObjectRef<TagEffectTable>& table) noexcept;

    // 읽기가 끝났는지다. 실패했거나 고르지 않은 것도 끝난 것이다.
    bool IsFinished() const noexcept;

    // 이제부터 센다. 처음 세는 것은 다음 Review다.
    void Start(const AbilitySystemComponent& component) noexcept;

    // 태그의 수나 효과의 쌓인 수가 바뀌었으면 다시 세어 효과를 한 번 맞춘다. 게임 코드를 부른다.
    // passes는 다시 세어도 되는 횟수이고 셀 때마다 줄인다. 0이면 다음에 바뀔 때까지 세지 않는다.
    // 반환: 세었는지다. 그 일로 또 바뀌었을 수 있으므로 참이면 다시 부른다.
    bool Review(uint32& passes) noexcept;

    // 컴포넌트가 World를 떠난다. 건 효과는 컴포넌트와 함께 떨어진다.
    void Close() noexcept;

private:
    // 항목 한쪽의 효과 하나다.
    struct Response {
        // 건 효과의 번호다. 걸지 않았거나 거절되었으면 0이다. 다른 쪽이 지웠어도 남는다.
        uint64 serial = 0;
        uint32 level = 0;
    };

    // 항목 하나의 두 쪽이다. 효과와 같은 차례다.
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : positive(allocator), opposing(allocator) {
        }

        Array<Response> positive;
        Array<Response> opposing;
    };

    // 태그를 받은 수다. 효과가 준 태그는 쌓인 수만큼 센다.
    uint32 CountOf(const TagEffectTemplate::Side& side) const noexcept;
    // 한쪽의 효과를 모두 뗀다.
    void Remove(Array<Response>& responses) noexcept;
    // 한쪽의 효과를 level로 걸거나 맞춘다.
    void Apply(const SharedPtr<const AbilityTemplateSet>& templates,
               const TagEffectTemplate::Side& side, Array<Response>& responses,
               uint32 level) noexcept;
    void ApplyOne(const SharedPtr<const AbilityTemplateSet>& templates, uint32 effect,
                  Response& response, uint32 level) noexcept;
    // 세는 것이 마지막으로 본 뒤 바뀌었는지다. 지금 것을 본 것으로 적는다.
    bool TakeChange() noexcept;

    AbilitySystemState& owner_;
    AssetId asset_{};
    AbilityTemplateLease lease_;
    // 시작한 뒤부터 떠날 때까지 있다.
    SharedPtr<const AbilityTemplateSet> templates_;
    Array<Entry> entries_;
    uint64 seenTags_ = 0;
    uint64 seenStacks_ = 0;
    // 아직 한 번도 세지 않았다.
    bool isNew_ = false;
};

} // namespace detail
} // namespace rocks
