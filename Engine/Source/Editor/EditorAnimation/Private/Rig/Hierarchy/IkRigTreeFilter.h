#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Hierarchy 탭에 보일 종류다(UE SIKRigHierarchy의 Show All Types와 Show Only 셋).
enum class IkRigTreeKinds : uint8 {
    All,
    Bones,
    Goals,
    BoneSettings,
};

// Hierarchy 탭의 거르기다(Docs/Design/IkRig 6.10절). 찾는 글은 따로다.
struct IkRigTreeFilter {
    IkRigTreeKinds kinds = IkRigTreeKinds::All;
    // 어느 솔버도 움직이지 않는 본을 숨긴다.
    bool hidesUnaffectedBones = false;

    bool operator==(const IkRigTreeFilter&) const noexcept = default;
};

} // namespace rocks::editor
