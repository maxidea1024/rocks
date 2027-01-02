#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 새 목표 하나다(Docs/Design/IkRig 6.10절). 이름이 겹치면 번호를 센다.
struct IkRigGoalRequest {
    StringView name{};
    Name bone{};
    // 만든 목표를 적을 사슬이다. 없으면 비운다.
    Name chain{};
};

// 새 사슬 하나다. 이름이 겹치면 번호를 센다.
struct IkRigChainRequest {
    StringView name{};
    Name startBone{};
    Name endBone{};
    // 이어 둘 목표다. 없으면 비운다.
    Name goal{};
    // `{사슬}_Goal`을 끝 본에 새로 만들어 잇는다. goal은 쓰지 않는다.
    bool addsGoal = false;
    // 새로 만드는 목표를 이 목표가 이어진 솔버에 잇는다. 목표가 하나뿐인 솔버는 이 목표를 잃게
    // 되므로 잇지 않는다. 비우면 IkRigGoalTargets의 솔버에 잇는다.
    Name goalLike{};
};

// 새로 만드는 목표를 이을 솔버다.
struct IkRigGoalTargets {
    Span<const ObjectHandle> solvers{};
    // 이 종류의 솔버를 먼저 더하고 거기에도 잇는다. 없으면 비운다.
    TypeId newSolver{};
};

// 솔버와 이름으로 가리키는 설정 하나다. 목표 설정이면 목표의 이름, 본 설정이면 본의 이름이다.
struct IkRigSettingKey {
    ObjectHandle solver{};
    Name name{};
};

// 한 번에 지울 것이다. 비운 목록은 지우지 않는다.
struct IkRigRemoval {
    Span<const Name> goals{};
    // 잇기를 풀 목표 설정이다.
    Span<const IkRigSettingKey> goalSettings{};
    Span<const IkRigSettingKey> boneSettings{};
};

} // namespace rocks::editor
