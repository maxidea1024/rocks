#pragma once

#include "IkRigRequests.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class IkRigSnapshot;

enum class IkRigItemKind : uint8 {
    Bone,
    Goal,
    // 솔버에 적힌 목표의 설정과 본의 설정이다.
    GoalSettings,
    BoneSettings,
};

// Hierarchy와 뷰포트에서 고르는 것 하나다. 번호가 아니라 이름으로 가리킨다.
struct IkRigItem {
    IkRigItemKind kind = IkRigItemKind::Bone;
    // 본이나 목표의 이름이다. 설정이면 그것이 가리키는 목표나 본이다.
    Name name{};
    // 설정이 적힌 솔버다. 본과 목표는 비운다.
    ObjectHandle solver{};

    bool operator==(const IkRigItem&) const noexcept = default;
};

// 마지막으로 만진 목록이다. 세부 창이 보일 것과 뷰포트가 강조할 본을 정한다.
enum class IkRigFocus : uint8 {
    Asset,
    Items,
    Solvers,
    Chains
};

// IK Rig 창의 탭들이 함께 쓰는 고른 것이다(Docs/Design/IkRig 6.9–6.11절). 목록 셋을 따로 들고
// 있어서, 솔버를 고른 채 목표를 고르고 둘을 이을 수 있다. 고른 차례를 지킨다. 겹친 것은 하나만
// 둔다. 소유 스레드 전용이다.
//
// 사용 예:
//   selection.SetItems(picked);             // Hierarchy에서 고름
//   selection.ToggleItem(goal);             // 뷰포트에서 Ctrl+클릭
//   if (selection.Revision() != shown) { ... 세부 창을 다시 짓는다 ... }
class IkRigSelection final {
public:
    explicit IkRigSelection(Allocator& allocator) noexcept;

    // 고른 것이나 Focus가 바뀔 때마다 는다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    IkRigFocus Focus() const noexcept {
        return focus_;
    }

    Span<const IkRigItem> Items() const noexcept {
        return items_.View();
    }

    Span<const ObjectHandle> Solvers() const noexcept {
        return solvers_.View();
    }

    Span<const Name> Chains() const noexcept {
        return chains_.View();
    }

    bool IsSelected(const IkRigItem& item) const noexcept {
        return items_.Contains(item);
    }

    bool IsSolverSelected(ObjectHandle solver) const noexcept {
        return solvers_.Contains(solver);
    }

    bool IsChainSelected(Name chain) const noexcept {
        return chains_.Contains(chain);
    }

    // kind인 것의 이름을 고른 차례대로 준다. 할당에 실패하면 비어 있다.
    Array<Name> Names(IkRigItemKind kind) const noexcept;
    // kind인 설정을 고른 차례대로 준다.
    Array<IkRigSettingKey> Settings(IkRigItemKind kind) const noexcept;
    // 세부 창이 함께 보일 것이다: 첫째와 같은 종류만이다. Focus가 Items일 때 쓴다.
    Array<IkRigItem> ShownItems() const noexcept;

    // 고른 것을 바꾸고 그 목록을 Focus로 한다. items가 비면 Focus는 Asset이다. 오류: 할당
    // 실패(그대로다).
    Result<void> SetItems(Span<const IkRigItem> items) noexcept;
    Result<void> ToggleItem(const IkRigItem& item) noexcept;
    Result<void> SetSolvers(Span<const ObjectHandle> solvers) noexcept;
    Result<void> SetChains(Span<const Name> chains) noexcept;
    // 고른 것은 두고 세부 창에 에셋을 보이게 한다.
    void ShowAsset() noexcept;
    void Clear() noexcept;

    // 에셋이 바뀐 뒤에 부른다. 없어진 것만 뺀다. 이름이 바뀐 목표와 사슬은 같은 자리의 새 이름으로
    // 이어진다. 그래서 이름 바꾸기와 그 실행 취소 뒤에도 고른 것이 남는다. 본은 메시의 것이라
    // 그대로 둔다.
    void Follow(const IkRigSnapshot& snapshot) noexcept;

private:
    template <class Item>
    Result<void> Replace(Array<Item>& target, Span<const Item> items, IkRigFocus focus) noexcept;
    void SetFocus(IkRigFocus focus) noexcept;

    Array<IkRigItem> items_;
    Array<ObjectHandle> solvers_;
    Array<Name> chains_;
    // 마지막 Follow 때 에셋에 적힌 이름이다.
    Array<Name> goalNames_;
    Array<Name> chainNames_;
    IkRigFocus focus_ = IkRigFocus::Asset;
    uint64 revision_ = 1;
};

} // namespace rocks::editor
