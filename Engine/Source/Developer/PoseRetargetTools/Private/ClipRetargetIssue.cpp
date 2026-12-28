#include <PoseRetargetTools/ClipRetargetIssue.h>

namespace rocks {

const char* ClipRetargetIssueName(ClipRetargetIssue issue) noexcept {
    switch (issue) {
    case ClipRetargetIssue::None:
        return "None";
    case ClipRetargetIssue::NotFound:
        return "NotFound";
    case ClipRetargetIssue::Unreadable:
        return "Unreadable";
    case ClipRetargetIssue::UnsupportedType:
        return "UnsupportedType";
    case ClipRetargetIssue::OtherSkeleton:
        return "OtherSkeleton";
    case ClipRetargetIssue::InvalidPath:
        return "InvalidPath";
    case ClipRetargetIssue::IsSource:
        return "IsSource";
    case ClipRetargetIssue::SameTarget:
        return "SameTarget";
    case ClipRetargetIssue::PathTaken:
        return "PathTaken";
    case ClipRetargetIssue::AlreadyExists:
        return "AlreadyExists";
    case ClipRetargetIssue::Imported:
        return "Imported";
    case ClipRetargetIssue::TargetSkeleton:
        return "TargetSkeleton";
    case ClipRetargetIssue::UnsavedEdits:
        return "UnsavedEdits";
    case ClipRetargetIssue::NotWritable:
        return "NotWritable";
    case ClipRetargetIssue::TargetOpen:
        return "TargetOpen";
    case ClipRetargetIssue::BaseClipCycle:
        return "BaseClipCycle";
    case ClipRetargetIssue::DependencyFailed:
        return "DependencyFailed";
    case ClipRetargetIssue::RetargetFailed:
        return "RetargetFailed";
    case ClipRetargetIssue::WriteFailed:
        return "WriteFailed";
    }

    return "Unknown";
}

} // namespace rocks
