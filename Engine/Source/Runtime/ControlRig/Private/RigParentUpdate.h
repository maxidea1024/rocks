#pragma once

#include <ControlRig/RigHierarchy.h>

// 부모를 바꾸는 두 소스(RigHierarchyParents.cpp, RigHierarchyBuilder.cpp)가 함께 쓰는 본문이다.
namespace rocks {

template <class Edit>
void RigHierarchy::ChangeParents(uint32 element, uint32 pose, RigParentChange change,
                                 Edit&& editWeights) noexcept {
    // 가중만 바뀌고 따르는 부모가 그대로면 차례도 그대로다. 섞는 비율은 매 프레임 바뀐다.
    const auto edit = [&]() noexcept {
        bool wasFollowed[MaxParents];
        uint32 count = 0;
        for (uint32 link = elements_[element].firstParent; link != NoElement;
             link = links_[link].nextParent) {
            wasFollowed[count++] = links_[link].weights[pose].AffectsAny();
        }

        editWeights();
        areRanksValid_[pose] = areRanksValid_[pose] && elements_[element].parentCount == count;
        count = 0;
        for (uint32 link = elements_[element].firstParent;
             areRanksValid_[pose] && link != NoElement; link = links_[link].nextParent) {
            areRanksValid_[pose] = links_[link].weights[pose].AffectsAny() == wasFollowed[count++];
        }
    };
    ElementPose& state = elements_[element].poses[pose];
    if (change == RigParentChange::KeepGlobal) {
        UpdateGlobal(element, pose);
        // 되구할 수 없는 축에 쓸 앞 local이다.
        UpdateLocal(element, pose);
        edit();
        // global이 맞는 요소는 새 부모의 global도 맞아야 한다.
        UpdateParents(element, pose);
        state.isLocalValid = false;
        return;
    }

    UpdateLocal(element, pose);
    InvalidateFollowers(element, pose);
    edit();
    state.isGlobalValid = false;
}

} // namespace rocks
