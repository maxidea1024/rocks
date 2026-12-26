#pragma once

#include <Abilities/AbilityInputUse.h>
#include <Abilities/AbilityTemplateLease.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <InputActions/ActionBindingHandle.h>
#include <InputActions/ActionEventData.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>
#include <World/WorldTypes.h>

namespace rocks {

class AbilityTemplateSet;
class InputComponent;

namespace detail {

class AbilitySystemState;

// 컴포넌트의 AbilityInputMap을 InputComponent 하나에 잇는다(Docs/Design/Abilities 6.7절).
class AbilityInputBinder {
public:
    AbilityInputBinder(AbilitySystemState& owner, Allocator& allocator) noexcept;

    AbilityInputBinder(const AbilityInputBinder&) = delete;
    AbilityInputBinder& operator=(const AbilityInputBinder&) = delete;

    // 앞의 이음을 풀고, 표를 다 읽으면 input에 잇는다. 읽지 못하면 Error를 남기고 잇지 않는다.
    // 오류: 닫혔으면 NotReady, 할당 실패.
    Result<void> Bind(ObjectHandle input, AssetId map, AbilityTemplateLease&& lease) noexcept;

    // 이음을 풀고, 이것이 누른 입력을 모두 뗀다. 이은 것이 없으면 아무 일도 하지 않는다.
    void Unbind() noexcept;

    // 이은 액션 가운데 시작해서 아직 끝나지 않은 것이 있는지다. 그동안 프레임마다 ReleaseSilent를
    // 부른다.
    bool IsFollowing() const noexcept;

    // 앞의 부르기 뒤로 이벤트가 오지 않은 액션은 끝난 것으로 본다. 층이 막히거나 입력 컴포넌트가
    // 사라지면 끝났다는 이벤트가 오지 않는다.
    void ReleaseSilent() noexcept;

    // 이은 표를 다시 저장했으면 새 표로 다시 잇는다(3.7절). 눌려 있던 것은 뗀 것으로 듣는다. 게임
    // 코드를 부른다. 다시 잇지 못하면 Error를 남기고 옛 표로 남는다.
    void FollowTemplates() noexcept;

    // 입력 컴포넌트가 다시 만들어졌으면 새것에 바인딩을 다시 건다. 게임 코드를 부르지 않는다.
    uint32 RemapHandles(ActorRegenerationRemap remap, void* user) noexcept;

    // 컴포넌트가 World를 떠난다. 누른 입력은 능력 목록이 닫히며 사라진다.
    void Close() noexcept;

private:
    // 표가 쓰는 액션 하나다. 입력 컴포넌트는 시작된 액션의 바인딩을 건 순서의 거꾸로 부르므로, 한
    // 액션의 항목이 여럿이어도 바인딩은 하나만 건다.
    struct Action {
        Guid id{};
        // 비었으면 걸지 않았다.
        input::ActionBindingHandle binding{};
        // Started를 받았다. 잇기 전부터 누르고 있던 액션이면 다시 눌러야 받는다.
        bool started = false;
        // 이번 누름을 처리했다.
        bool pressed = false;
        // 앞의 ReleaseSilent 뒤로 이벤트가 왔다.
        bool heard = false;
    };

    // 표의 항목 하나다.
    struct Entry {
        // actions의 번호다.
        usize action = 0;
        AbilityInputUse use = AbilityInputUse::Ability;
        tags::TagId tag{};
        // tag를 눌렀다.
        bool held = false;
    };

    // 한 번의 이음이다. 풀면 콜백이 이것을 찾지 못한다.
    struct Link {
        explicit Link(Allocator& allocator) noexcept : actions(allocator), entries(allocator) {
        }

        ObjectHandle input{};
        AssetId map{};
        AbilityTemplateLease lease{};
        // 이을 때 읽은 표다. 아직 읽고 있으면 null이다.
        SharedPtr<const AbilityTemplateSet> templates{};
        // 이은 뒤에는 늘거나 줄지 않는다.
        Array<Action> actions;
        // 확인, 취소, 표의 항목의 순서다.
        Array<Entry> entries;
    };

    // link를 새 표로 다시 만들어 건다. lease는 새것으로 옮긴다. 오류면 link는 그대로다.
    Result<SharedPtr<Link>> Relink(const SharedPtr<Link>& link) noexcept;
    void OnRead(const SharedPtr<Link>& link, ErrorCode error) noexcept;
    // 읽은 표를 link에 옮긴다. 오류: 할당 실패.
    static Result<void> FillLink(Link& link) noexcept;
    // link의 액션을 link가 가리키는 입력 컴포넌트에 건다. 하나라도 못 걸면 모두 푼다.
    Result<void> BindActions(const SharedPtr<Link>& link) noexcept;
    Result<input::ActionBindingHandle> BindAction(const SharedPtr<Link>& link, usize index,
                                                  InputComponent& input) noexcept;
    void OnAction(const SharedPtr<Link>& link, usize index,
                  const input::ActionEventData& data) noexcept;
    // 액션 index를 눌렀다. 확인이나 취소를 들은 조준이 있으면 능력에는 가지 않는다.
    void Press(const SharedPtr<Link>& link, usize index) noexcept;
    // 확인이나 취소다. 반환: 들은 조준이 있는지다.
    bool Answer(const Link& link, AbilityInputUse use) noexcept;
    // 액션 index의 누름이 끝났다. 누른 것을 뗀다.
    void EndPress(Link& link, usize index) noexcept;
    // entry가 누른 것을 뗀다.
    void Release(Entry& entry) noexcept;
    // link_가 아니게 된 link의 바인딩을 풀고 누른 것을 뗀다. 게임 코드를 부른다.
    void Drop(Link& link) noexcept;
    void RemoveBindings(Link& link) noexcept;
    static void ForgetBindings(Link& link) noexcept;
    // 멈춘 프레임이나 다시 움직이는 첫 프레임이다. 이때 시작된 액션은 듣지 않는다.
    bool IsAroundPause() const noexcept;
    void Report(const char* problem, AssetId map, ErrorCode error) const noexcept;

    AbilitySystemState& owner_;
    Allocator* allocator_;
    SharedPtr<Link> link_{};
    bool closed_ = false;
};

} // namespace detail
} // namespace rocks
