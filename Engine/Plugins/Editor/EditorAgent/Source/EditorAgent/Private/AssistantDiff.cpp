#include "AssistantDiff.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

constexpr usize ContextLines = 2;
// 가운데의 줄 수가 이보다 많으면 견주지 않는다(표의 칸 수가 곱으로 커진다).
constexpr usize MaxComparedLines = 600;

Result<void> SplitLines(StringView text, Array<StringView>& lines) noexcept {
    usize begin = 0;
    const usize size = text.ByteCount();
    for (usize index = 0; index < size; ++index) {
        if (text.Data()[index] != '\n') {
            continue;
        }

        if (auto added = lines.TryPushBack(text.SliceBytes(begin, index - begin)); !added) {
            return added;
        }

        begin = index + 1;
    }

    return begin < size ? lines.TryPushBack(text.SliceBytes(begin, size - begin))
                        : Result<void>::Success();
}

StringView WithoutReturn(StringView line) noexcept {
    return line.EndsWith("\r") ? line.SliceBytes(0, line.ByteCount() - 1) : line;
}

bool IsSameLine(StringView left, StringView right) noexcept {
    return WithoutReturn(left) == WithoutReturn(right);
}

// 이어진 줄은 받은 글에서도 이어져 있으므로 첫 줄의 처음부터 끝 줄의 끝까지가 그 글이다.
Result<void> AddRun(AssistantDiffKind kind, Span<const StringView> lines,
                    Array<AssistantDiffRun>& out) noexcept {
    if (lines.IsEmpty()) {
        return Result<void>::Success();
    }

    const char* const begin = lines[0].Data();
    const StringView last = lines[lines.Size() - 1];
    const usize size = static_cast<usize>(last.Data() + last.ByteCount() - begin);
    return out.TryPushBack({.kind = kind,
                            .text = StringView(begin, size),
                            .lines = lines.Size()});
}

Result<void> AddSkipped(usize lines, Array<AssistantDiffRun>& out) noexcept {
    return lines == 0 ? Result<void>::Success()
                      : out.TryPushBack({.kind = AssistantDiffKind::Skipped, .lines = lines});
}

// 같은 줄에서 바뀐 자리에 붙은 것만 남긴다.
Result<void> AddSame(Span<const StringView> lines, bool followsChange, bool leadsToChange,
                     Array<AssistantDiffRun>& out) noexcept {
    const usize head = followsChange ? math::Min(ContextLines, lines.Size()) : 0;
    const usize tail = leadsToChange ? math::Min(ContextLines, lines.Size() - head) : 0;
    const usize skipped = lines.Size() - head - tail;
    auto added = AddRun(AssistantDiffKind::Same, lines.Left(head), out);
    if (added) {
        added = AddSkipped(skipped, out);
    }

    return added ? AddRun(AssistantDiffKind::Same, lines.RightChop(head + skipped), out)
                 : static_cast<Result<void>&&>(added);
}

} // namespace

Result<void> MakeAssistantDiff(StringView before, StringView after,
                               Array<AssistantDiffRun>& out) noexcept {
    out.Clear();
    Allocator& allocator = out.GetAllocator();
    Array<StringView> oldLines(allocator);
    Array<StringView> newLines(allocator);
    auto made = SplitLines(before, oldLines);
    if (made) {
        made = SplitLines(after, newLines);
    }

    if (!made) {
        return made;
    }

    // 앞뒤의 같은 줄을 먼저 뗀다. 보통 바뀐 곳은 몇 줄이다.
    const usize shorter = math::Min(oldLines.Size(), newLines.Size());
    usize head = 0;
    while (head < shorter && IsSameLine(oldLines[head], newLines[head])) {
        ++head;
    }

    usize tail = 0;
    while (tail < shorter - head && IsSameLine(oldLines[oldLines.Size() - 1 - tail],
                                               newLines[newLines.Size() - 1 - tail])) {
        ++tail;
    }

    const auto removed = oldLines.View().Slice(head, oldLines.Size() - head - tail);
    const auto added = newLines.View().Slice(head, newLines.Size() - head - tail);
    const bool changed = !removed.IsEmpty() || !added.IsEmpty();
    made = AddSame(oldLines.View().Left(head), false, changed, out);
    if (!made) {
        return made;
    }

    if (removed.IsEmpty() || added.IsEmpty() || removed.Size() > MaxComparedLines ||
        added.Size() > MaxComparedLines) {
        made = AddRun(AssistantDiffKind::Removed, removed, out);
        if (made) {
            made = AddRun(AssistantDiffKind::Added, added, out);
        }
    } else {
        // common[i * width + j]는 removed[i..]와 added[j..]의 가장 긴 공통 줄 수다.
        const usize width = added.Size() + 1;
        Array<uint16> common(allocator);
        made = common.TryResize((removed.Size() + 1) * width);
        if (!made) {
            return made;
        }

        for (usize i = removed.Size(); i-- > 0;) {
            for (usize j = added.Size(); j-- > 0;) {
                common[i * width + j] =
                    IsSameLine(removed[i], added[j])
                        ? static_cast<uint16>(common[(i + 1) * width + j + 1] + 1)
                        : math::Max(common[(i + 1) * width + j], common[i * width + j + 1]);
            }
        }

        usize i = 0;
        usize j = 0;
        while (made && (i < removed.Size() || j < added.Size())) {
            const usize sameFrom = i;
            while (i < removed.Size() && j < added.Size() && IsSameLine(removed[i], added[j])) {
                ++i;
                ++j;
            }

            // 앞뒤의 같은 줄은 이미 뗐으므로 가운데의 같은 줄은 늘 바뀐 자리 사이에 있다.
            made = AddSame(removed.Slice(sameFrom, i - sameFrom), true, true, out);
            const usize oldFrom = i;
            const usize newFrom = j;
            while ((i < removed.Size() || j < added.Size()) &&
                   !(i < removed.Size() && j < added.Size() && IsSameLine(removed[i], added[j]))) {
                const bool drops =
                    j == added.Size() ||
                    (i < removed.Size() &&
                     common[(i + 1) * width + j] >= common[i * width + j + 1]);
                if (drops) {
                    ++i;
                } else {
                    ++j;
                }
            }

            if (made) {
                made = AddRun(AssistantDiffKind::Removed, removed.Slice(oldFrom, i - oldFrom), out);
            }

            if (made) {
                made = AddRun(AssistantDiffKind::Added, added.Slice(newFrom, j - newFrom), out);
            }
        }
    }

    return made ? AddSame(oldLines.View().RightChop(oldLines.Size() - tail), changed, false, out)
                : static_cast<Result<void>&&>(made);
}

AssistantDiffCounts CountAssistantDiff(Span<const AssistantDiffRun> runs) noexcept {
    AssistantDiffCounts counts;
    for (const AssistantDiffRun& run : runs) {
        counts.added += run.kind == AssistantDiffKind::Added ? run.lines : 0;
        counts.removed += run.kind == AssistantDiffKind::Removed ? run.lines : 0;
    }

    return counts;
}

} // namespace rocks::editor
