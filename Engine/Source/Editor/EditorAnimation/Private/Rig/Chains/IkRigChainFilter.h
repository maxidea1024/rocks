#pragma once

namespace rocks::editor {

// IK Retargeting 탭에서 보일 사슬을 고르는 거르기다(Docs/Design/IkRig 6.10절 — UE
// FChainFilterOptions). 켠 것을 모두 지나야 보인다.
struct IkRigChainFilter {
    // 시작 본과 끝 본이 같은 사슬을 감춘다.
    bool hidesSingleBone = false;
    // 목표가 있는 사슬만 보인다.
    bool showsOnlyIk = false;
    // 시작 본이나 끝 본을 적지 않은 사슬만 보인다.
    bool showsOnlyMissingBone = false;

    bool operator==(const IkRigChainFilter&) const noexcept = default;
};

} // namespace rocks::editor
