#pragma once

#include <Base/Types.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <RenderData/SceneChangeList.h>

namespace rocks {

// 선택 외곽선 묶음에 번호를 준다(Docs/Design/Renderer 45.2.13절 — UE
// FEditorSelectionMeshProcessor의 고유 id). 렌더러는 번호가 같은 것끼리 사이에 외곽선을 그리지
// 않는다. 묶음은 소유 Actor나 직접 고른 컴포넌트의 handle이다.
//
// 번호는 render::RenderInstanceEditorOutlineCount(28)개뿐이다. 묶음이 28개 이하면 번호가 겹치지
// 않는다. 그보다 많으면 여러 묶음이 번호를 같이 쓰고, 그 묶음들이 화면에서 맞닿으면 사이에 외곽선이
// 없다(UE도 같다).
//
// 번호는 선택이 모두 바뀐 뒤 Assign에서 한꺼번에 정한다. 하나씩 바꾸는 도중에 정하면 곧 비는 번호를
// 보지 못해, 묶음이 적어도 번호가 겹친 채 남는다. 되도록 앞 번호를 지키므로 선택이 조금 바뀔 때
// 다시 보낼 것이 적다.
//
// 사용 예:
//   ids.AddUser(actor);          // 표시가 생긴 컴포넌트마다 한 번
//   ids.RemoveUser(previous);    // 표시를 없앤 컴포넌트마다 한 번
//   ids.Assign();                // packet을 만들 때 한 번
//   flags |= ids.OutlineOf(actor) << render::RenderInstanceEditorOutlineShift;
class ROCKS_WORLDINTEGRATION_API EditorSelectionOutlineIds {
public:
    explicit EditorSelectionOutlineIds(Allocator& allocator) noexcept : groups_(allocator) {
    }

    // group의 사용자를 하나 더한다. 오류: 할당 실패(아무것도 바뀌지 않는다).
    Result<void> AddUser(ObjectHandle group) noexcept;

    // 사용자를 하나 뺀다. 마지막 사용자면 번호를 놓는다. 모르는 묶음이면 아무 일도 하지 않는다.
    void RemoveUser(ObjectHandle group) noexcept;

    // 번호가 없는 묶음에 가장 적게 쓰는 번호를 주고, 빈 번호가 있으면 번호를 같이 쓰는 묶음을
    // 그리로 옮긴다. 바뀐 것이 없으면 번호도 그대로다.
    void Assign() noexcept;

    // 묶음의 번호다. 모르는 묶음이나 아직 Assign하지 않은 묶음이면 0이다.
    uint32 OutlineOf(ObjectHandle group) const noexcept;

    // 묶음 수다(시험·진단).
    usize GroupCount() const noexcept {
        return groups_.Count();
    }

private:
    // 아직 번호를 받지 않은 묶음의 outline 값이다.
    static constexpr uint32 Unassigned = render::RenderInstanceEditorOutlineCount;

    struct Group {
        uint32 outline = Unassigned;
        uint32 users = 0;
    };

    // 쓰는 묶음이 가장 적은 번호다.
    uint32 LeastUsed() const noexcept;

    HashMap<ObjectHandle, Group> groups_;
    // 번호마다 그 번호를 쓰는 묶음 수다.
    uint32 groupsOf_[render::RenderInstanceEditorOutlineCount] = {};
};

} // namespace rocks
