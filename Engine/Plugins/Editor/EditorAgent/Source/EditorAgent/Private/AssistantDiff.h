#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

enum class AssistantDiffKind : uint8 {
    Same,
    Removed,
    Added,
    Skipped // 보이지 않은 같은 줄들이다. text는 비어 있다
};

// 이어진 같은 종류의 줄들이다. text는 받은 글을 가리킨다(끝의 줄바꿈은 없다).
struct AssistantDiffRun {
    AssistantDiffKind kind = AssistantDiffKind::Same;
    StringView text{};
    usize lines = 0;
};

// before를 after로 바꾸는 줄들이다. 바뀐 자리 둘레는 ContextLines줄만 남긴다. 너무 길어 견줄 수
// 없으면 가운데를 통째로 지우고 넣은 것으로 본다. 실패는 할당 오류다.
//
// 사용 예:
//   Array<AssistantDiffRun> runs(allocator);
//   (void)MakeAssistantDiff("a\nb\n", "a\nc\n", runs);   // 같음 a, 지움 b, 넣음 c
Result<void> MakeAssistantDiff(StringView before, StringView after,
                               Array<AssistantDiffRun>& out) noexcept;

struct AssistantDiffCounts {
    usize added = 0;
    usize removed = 0;
};

AssistantDiffCounts CountAssistantDiff(Span<const AssistantDiffRun> runs) noexcept;

} // namespace rocks::editor
