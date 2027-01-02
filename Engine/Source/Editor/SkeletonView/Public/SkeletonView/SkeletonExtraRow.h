#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <SkeletonView/SkeletonItemRef.h>

namespace rocks::editor {

// 트리의 본 아래에 더하는 행 하나다. 예: IK rig의 목표와 본 설정(Docs/Design/IkRig 6.7절).
// SkeletonModel::SetExtras가 복사한다.
struct SkeletonExtraRow {
    // 쓰는 쪽이 나눠 준 번호다. 모델 안에서 겹치지 않고, 같은 것을 가리키는 동안 바뀌지 않아야
    // 한다. 그래야 고른 것과 펼친 것이 남는다.
    uint32 number = 0;
    // 부모 행이다. 본, 가상 본이거나 앞에 적은 Extra다. 이름이 비었거나 모델에 없으면 맨 위에 둔다.
    SkeletonItemRef parent{};
    StringView text{};
};

} // namespace rocks::editor
