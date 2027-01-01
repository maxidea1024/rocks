#include "FontFaceIssueText.h"

namespace rocks::editor {

TextLiteral FontFaceIssueText(FontFaceIssue issue) noexcept {
    // 종류가 늘면 여기서 빠지지 않게 default를 두지 않는다.
    switch (issue) {
    case FontFaceIssue::AscentOutOfRange:
        return Loc("FontFaceEditor.Issue.AscentOutOfRange",
                   "The ascent override must be between -100 and 100.");
    case FontFaceIssue::DescentOutOfRange:
        return Loc("FontFaceEditor.Issue.DescentOutOfRange",
                   "The descent override must be between -100 and 100.");
    case FontFaceIssue::StrikeHeightOutOfRange:
        return Loc("FontFaceEditor.Issue.StrikeHeightOutOfRange",
                   "The strikethrough height must be between 0 and 100 percent.");
    case FontFaceIssue::InvalidDistanceField:
        return Loc("FontFaceEditor.Issue.InvalidDistanceField",
                   "Every distance field resolution must be between 8 and 256 px/em.");
    }

    return Loc("FontFaceEditor.Issue.Unknown", "This font face has an invalid setting.");
}

} // namespace rocks::editor
