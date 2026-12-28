#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <PoseRetarget/RetargetBindIssue.h>
#include <PoseRetarget/RetargetGameValue.h>
#include <PoseRetargetTools/ClipRetargetItem.h>
#include <PoseRetargetTools/RetargetSlot.h>

namespace rocks {

// PlanClipRetarget이 만들고 RunClipRetarget이 따르는 표다(Docs/Design/PoseRetarget 6.3절). 요청의
// 설정을 복사해 가지므로 요청이 사라져도 실행할 수 있다.
struct ClipRetargetPlan {
    explicit ClipRetargetPlan(Allocator& allocator) noexcept
        : profiles(allocator), gameValues(allocator), bindIssues(allocator), items(allocator),
          newSlots(allocator) {
    }

    AssetId retarget;
    AssetId sourceMesh;
    AssetId targetMesh;
    bool usesDefaultProfiles = true;
    Array<Name> profiles;
    Array<RetargetGameValue> gameValues;
    bool keepsOnlyMovedBones = true;

    // 이 메시 짝에서 쓰지 못하는 사슬과 step이다. 새 클립은 모두 그만큼 덜 움직인다.
    Array<RetargetBindIssue> bindIssues;

    // 기준 클립이 그것을 쓰는 클립보다 앞에 있고 컴포지션은 모든 클립의 뒤에 있다. 나머지는 고른
    // 차례다.
    Array<ClipRetargetItem> items;

    // 새 클립의 AnimationClip::retargetSource다. 대상 메시의 비율이 뼈대와 같으면 비어 있다.
    Name retargetSource;
    // retargetSource의 pose가 대상 뼈대에 없어 실행할 때 더한다. 더하고 나면 거짓이 된다.
    bool addsRetargetSource = false;
    // 만들 컴포지션이 쓰는데 대상 뼈대에 없어 실행할 때 더할 슬롯이다. 더하고 나면 뺀다.
    Array<RetargetSlot> newSlots;
};

} // namespace rocks
