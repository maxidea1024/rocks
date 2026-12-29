#pragma once

#include <Base/Types.h>

namespace rocks {

// 에셋 하나를 만들지 않는 까닭이다(Docs/Design/PoseRetarget 6.3절의 표).
enum class ClipRetargetIssue : uint8 {
    None,
    NotFound,
    Unreadable,
    UnsupportedType,
    OtherSkeleton,
    InvalidPath,
    IsSource,
    SameTarget,
    PathTaken,
    AlreadyExists,
    Imported,
    TargetSkeleton,
    UnsavedEdits,
    NotWritable,
    TargetOpen,
    BaseClipCycle,
    DependencyFailed,
    RetargetFailed,
    WriteFailed
};

// 까닭의 이름이다(예: PathTaken → "PathTaken"). 로그와 commandlet이 쓴다.
ROCKS_POSERETARGETTOOLS_API const char* ClipRetargetIssueName(ClipRetargetIssue issue) noexcept;

} // namespace rocks
