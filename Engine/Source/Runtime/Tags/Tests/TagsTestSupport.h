#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>
#include <TestSupport/Test.h>

// Tags 시험이 나눠 쓰는 도우미다(Docs/Design/TagDictionary.ko.md TD1).
namespace rocks::tags::tagstest {

// 원천 글자 하나로 사전을 빌드한다. report에 오류 줄이 붙는다.
inline Result<void> TryBuildFromText(Allocator& allocator, StringView text, TagDictionary& out,
                                     StringBuilderBase& report) noexcept {
    TagDictionaryBuilder builder(allocator);
    if (auto added = builder.TryAddText(text, "Main.json5"); !added) {
        return added;
    }

    return builder.TryBuild(out, report);
}

// report의 줄 수다(오류마다 한 줄).
inline usize CountReportLines(StringView report) noexcept {
    usize lines = 0;
    for (const char character : report) {
        if (character == '\n') {
            ++lines;
        }
    }

    return lines;
}

inline bool ReportContains(StringView report, StringView needle) noexcept {
    return report.Contains(needle, StringComparison::CaseSensitive);
}

} // namespace rocks::tags::tagstest
