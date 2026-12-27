#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <InputActions/InputBinding.h>

namespace rocks::editor {

// 매핑 목록을 액션마다 묶은 것이다(Docs/Design/InputActions 9.4절 1 — UE RebuildGroupedMappings).
// 묶음 순서는 그 액션이 처음 나온 차례이고, 묶음 안은 배열 순서다. 액션이 빈(0) 바인딩도 묶음
// 하나다. 바인딩은 번호로 가리키므로 목록을 바꾸면 다시 짓는다.
//
// 사용 예:
//   InputBindingGroups groups(allocator);
//   if (auto built = groups.TryBuild(context.data.bindings.View()); !built) {
//       return built;
//   }
//
//   for (usize group = 0; group < groups.Count(); ++group) {
//       for (const uint32 binding : groups.Bindings(group)) { ... }
//   }
class InputBindingGroups final {
public:
    explicit InputBindingGroups(Allocator& allocator) noexcept;

    // 오류: 할당 실패 OutOfMemory(전에 지은 묶음은 그대로다).
    Result<void> TryBuild(Span<const input::InputBinding> bindings) noexcept;

    usize Count() const noexcept {
        return groups_.Size();
    }

    // group은 Count()보다 작아야 한다.
    const Guid& Action(usize group) const noexcept {
        return groups_[group].action;
    }

    // group의 바인딩 번호다(배열 순서). group은 Count()보다 작아야 한다.
    Span<const uint32> Bindings(usize group) const noexcept;

    // action의 묶음이다. 없으면 Count()다.
    usize Find(const Guid& action) const noexcept;

private:
    struct Group {
        Guid action;
        // order_에서 이 묶음의 자리다.
        uint32 first = 0;
        uint32 count = 0;
    };

    static usize FindIn(Span<const Group> groups, const Guid& action) noexcept;

    Array<Group> groups_;
    Array<uint32> order_;
};

} // namespace rocks::editor
