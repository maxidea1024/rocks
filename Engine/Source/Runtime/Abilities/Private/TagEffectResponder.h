#pragma once

#include <Abilities/AbilityTemplateLease.h>
#include <Abilities/TagEffectTemplate.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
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

    // 테이블을 다시 저장했으면 건 효과를 모두 떼고 새 테이블로 센다(3.7절). 게임 코드를 부른다.
    void FollowTemplates() noexcept;

    // serial번 효과가 이 표가 건 것인지다.
    bool Owns(uint64 serial) const noexcept;

    // 건 효과를 다른 쪽이 모두 뗐다. 다음 Review에서 처음부터 센다.
    void Restart() noexcept;

    // 컴포넌트가 바뀐 것을 처리하기 시작한다. 그 처리가 끝날 때까지 Review를 되풀이한다.
    void BeginFlush() noexcept;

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
        // 이 처리(flush_)에서 걸거나 떼지 못했다. 0이면 없다. 같은 일을 되풀이하지 않는다. 확률을
        // 다시 굴리거나 넘침 효과를 거듭 부르기 때문이다.
        uint64 failedFlush = 0;
        // 그때 하려던 레벨이다. 0이면 떼려 했다.
        uint32 failedLevel = 0;
        // 효과의 규칙이 거절했으면 그때의 TagCountMap::Revision이다. 가진 태그가 바뀌면 다시 건다.
        Optional<uint64> refusedTags;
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
    // 한쪽의 효과를 모두 뗀다. 반환: 남은 것이 없는지다.
    bool Remove(Array<Response>& responses) noexcept;
    // 한쪽의 효과를 level로 걸거나 맞춘다.
    void Apply(const SharedPtr<const AbilityTemplateSet>& templates,
               const TagEffectTemplate::Side& side, Array<Response>& responses,
               uint32 level) noexcept;
    void ApplyOne(const SharedPtr<const AbilityTemplateSet>& templates, uint32 effect,
                  Response& response, uint32 level) noexcept;
    // 이 처리에서 이미 실패한 일인지다.
    bool Failed(const Response& response, uint32 level) const noexcept;
    void MarkFailed(Response& response, uint32 level) noexcept;
    // templates의 항목마다 빈 자리를 out에 만든다. 오류: 할당 실패.
    static Result<void> MakeEntries(const AbilityTemplateSet& templates,
                                    Array<Entry>& out) noexcept;
    // 건 효과를 모두 떼고 next_로 바꾼다. 떼지 못한 것이 있으면 다음 처리에 다시 한다. 반환: 이제
    // 세어도 되는지다.
    bool SwitchTable() noexcept;
    // 세는 것이 마지막으로 본 뒤 바뀌었는지다. 지금 것을 본 것으로 적는다.
    bool TakeChange() noexcept;

    AbilitySystemState& owner_;
    AssetId asset_{};
    AbilityTemplateLease lease_;
    // 시작한 뒤부터 떠날 때까지 있다.
    SharedPtr<const AbilityTemplateSet> templates_;
    // 다시 저장한 테이블이다. 다음 Review가 이것으로 바꾼다.
    SharedPtr<const AbilityTemplateSet> next_;
    Array<Entry> entries_;
    uint64 seenTags_ = 0;
    uint64 seenStacks_ = 0;
    // 바뀐 것이 없어도 센다. 처음이거나 앞의 처리에서 오류가 있었다.
    bool mustCount_ = false;
    // 이 처리에서 오류가 있었다. 다음 처리에 다시 한다.
    bool retry_ = false;
    // 지금 처리의 번호다.
    uint64 flush_ = 0;
};

} // namespace detail
} // namespace rocks
