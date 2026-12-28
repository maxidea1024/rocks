#include "LocalizationInternal.h"
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/LocalizationLog.h>
#include <Localization/TextContractOverride.h>

// Format의 pattern·인자 대조다(Docs/Design/Localization 4.6절). 처리는 pattern의 출처로 나눈다:
// 코드 문구(intern한 Loc·Invariant, Invariant·FromValue를 pattern으로 쓴 것)는 코드 버그라 계약
// 위반(Fatal — Release는 Error 로그 뒤 계속, "LZ21b 구현 규칙"), 데이터(에셋 Localized)는
// 디자이너의 편집이 에디터를 죽이지 않도록 Error 로그와 pattern 그대로다.
namespace rocks {

namespace {

thread_local constinit TextContractMode textContractMode =
    IsReleaseBuild ? TextContractMode::Report : TextContractMode::Stop;

} // namespace

ScopedTextContractOverride::ScopedTextContractOverride(TextContractMode mode) noexcept
    : previous_(textContractMode) {
    textContractMode = mode;
}

ScopedTextContractOverride::~ScopedTextContractOverride() noexcept {
    textContractMode = previous_;
}

} // namespace rocks

namespace rocks::detail {

namespace {

// 자세한 Error 로그를 이미 남긴 코드 pattern 위반이다. Stop이면 돌아오지 않는다.
void StopOnTextContract(const char* message) noexcept {
    if (textContractMode == TextContractMode::Stop) {
        platform::Fatal(message);
    }
}

// pattern을 진단에 적을 이름이다(키·TextId·Invariant).
void ReportPatternProblem(const TextNode& pattern, StringView problem, StringView name) noexcept {
    if (pattern.codeLiteral) {
        Log::Error(LogLocalization,
                   "Text format arguments do not match the source of '{Key}': {Problem} {Name}",
                   pattern.key.View(), problem, name);
    } else if (pattern.kind == TextKind::Localized) {
        Log::Error(LogLocalization,
                   "Text format arguments do not match the source of text {Id}: {Problem} {Name}",
                   pattern.id, problem, name);
    } else {
        Log::Error(LogLocalization,
                   "Text format arguments do not match an Invariant pattern \"{Pattern}\": "
                   "{Problem} {Name}",
                   pattern.source.View(), problem, name);
    }
}

bool IsCodePattern(const TextNode& pattern) noexcept {
    return pattern.interned || pattern.kind == TextKind::Invariant;
}

// 불일치 처리다. 코드 pattern은 계약 위반이고, 계속하면 false다(호출자가 pattern 그대로를 낸다).
bool Mismatch(const TextNode& pattern, StringView problem, StringView name) noexcept {
    ReportPatternProblem(pattern, problem, name);
    if (IsCodePattern(pattern)) {
        StopOnTextContract("Text format arguments do not match the pattern");
    }

    return false;
}

} // namespace

void ReportTextContract(const char* message) noexcept {
    Log::Error(LogLocalization, "{Problem}", message);
    StopOnTextContract(message);
}

bool FormatArgumentsMatchPattern(const TextNode& pattern, Span<const TextArgument> arguments,
                                 Span<const TextArgumentUse> provided,
                                 Span<bool> dropped) noexcept {
    if (pattern.kind != TextKind::Localized && pattern.kind != TextKind::Invariant) {
        ReportTextContract("Text::Format received a pattern that is not source text");
        return false;
    }

    // 메타데이터 문구(패턴 표지 없는 Localized — 6.2절)는 서식 문법을 따르지 않는다.
    if (pattern.kind == TextKind::Localized && !pattern.patternSyntax) {
        ReportTextContract("Text::Format received a metadata text as its pattern");
        return false;
    }

    // 원문의 인자 목록이다. intern한 Loc은 미리 모아 둔 것을, 그 밖은 지금 읽는다.
    TextPatternArgumentSet parsed;
    const TextPatternArgument* cached = nullptr;
    usize count = 0;
    if (pattern.interned && pattern.kind == TextKind::Localized) {
        cached = pattern.patternArguments.Data();
        count = pattern.patternArguments.Size();
    } else {
        const TextPatternFailure failure = CheckTextPattern(pattern.source.View(), parsed);
        if (failure.Failed()) {
            char offset[24];
            FixedStringBuilder where{Span<char>(offset)};
            (void)where.TryAppendFormat("at byte {}", failure.offset);
            ReportPatternProblem(pattern, TextPatternErrorName(failure.error), where.View());
            if (IsCodePattern(pattern)) {
                StopOnTextContract("Text::Format received a pattern with invalid format syntax");
            }

            return false;
        }

        count = parsed.count;
    }

    auto nameAt = [&](usize index) noexcept {
        return cached ? cached[index].name : parsed.Name(static_cast<uint32>(index));
    };
    auto useAt = [&](usize index) noexcept {
        return cached ? cached[index].use : parsed.Use(static_cast<uint32>(index));
    };

    // 원문의 인자는 모두 넘겨야 하고, 숫자 자리에는 숫자를, date·time에는 시각을, duration에는
    // 기간을, currency에는 금액을, select에는 Text를 넘긴다.
    for (usize index = 0; index < count; ++index) {
        const StringView name = nameAt(index);
        usize found = IndexNone;
        for (usize candidate = 0; candidate < arguments.Size(); ++candidate) {
            if (arguments[candidate].name == name) {
                found = candidate;
                break;
            }
        }

        if (found == IndexNone) {
            return Mismatch(pattern, "missing", name);
        }

        const TextArgumentUse use = useAt(index);
        if (use != TextArgumentUse::Any && use != provided[found]) {
            StringView problem = "a Text is needed for";
            if (use == TextArgumentUse::Number) {
                problem = "a number is needed for";
            } else if (use == TextArgumentUse::DateTime) {
                problem = "a DateTime is needed for";
            } else if (use == TextArgumentUse::Duration) {
                problem = "a TimeSpan is needed for";
            } else if (use == TextArgumentUse::Currency) {
                problem = "a TextCurrency is needed for";
            }

            return Mismatch(pattern, problem, name);
        }
    }

    // 원문에 없는 인자는 넘기지 않는다(오타·옛 이름이 조용히 무시되지 않게).
    for (usize candidate = 0; candidate < arguments.Size(); ++candidate) {
        bool used = false;
        for (usize index = 0; index < count && !used; ++index) {
            used = nameAt(index) == arguments[candidate].name;
        }

        if (used) {
            continue;
        }

        (void)Mismatch(pattern, "unused", arguments[candidate].name);
        if (!IsCodePattern(pattern)) {
            return false;
        }

        // 계속하는 처리(Release)다. 남는 인자는 문구를 바꾸지 않으므로 빼고 만든다.
        dropped[candidate] = true;
    }

    return true;
}

} // namespace rocks::detail
