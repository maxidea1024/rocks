#include <TextCatalog/StartupCulture.h>
#include "TextCatalogLog.h"
#include <Base/Compiler.h>
#include <Localization/CultureTag.h>

// 처음 언어 고르기 구현이다(Docs/Design/Localization 8.2절, LZ3d2).
namespace rocks {

namespace {

// 쓸 수 없는 언어를 남기고 다음으로 간다(8.2절). OS 목록의 언어는 게임이 그 언어를 내지 않은 것이
// 정상이라 Info이고(표에 없는 언어·catalog 없음), 설정 값과 확장형이 너무 긴 값은 Warning이다.
void LogUnavailableCulture(StringView culture, StartupCultureSource source,
                           ErrorCode error) noexcept {
    if (source == StartupCultureSource::Os &&
        (error == ErrorCode::NotFound || error == ErrorCode::Unsupported)) {
        Log::Info(textcatalog::LogTextCatalog,
                  "The culture '{Culture}' from the {Source} is not available ({Error}); trying "
                  "the next choice",
                  culture, StartupCultureSourceName(source), ErrorCodeName(error));
        return;
    }

    Log::Warning(textcatalog::LogTextCatalog,
                 "The culture '{Culture}' from the {Source} is not available ({Error}); trying "
                 "the next choice",
                 culture, StartupCultureSourceName(source), ErrorCodeName(error));
}

// 설정·OS 값 하나를 써 본다. 성공이면 참, 쓸 수 없는 언어면 로그 뒤 거짓, catalog 문제면 그
// 오류다.
Result<bool> TryStartupCandidate(TextService& service, StringView culture,
                                 StartupCultureSource source) noexcept {
    auto tag = CultureTag::Parse(culture);
    if (!tag) {
        Log::Warning(textcatalog::LogTextCatalog,
                     "The culture '{Culture}' from the {Source} is not a culture tag ({Error}); "
                     "trying the next choice",
                     culture, StartupCultureSourceName(source), ErrorCodeName(tag.Error()));
        return Result<bool>::Success(false);
    }

    // pseudo 언어는 CLDR 표에 없고 폴더 없이 쓴다. 출시 빌드에는 없으므로 쓸 수 없는 언어다(8.5절).
    if (IsPseudoCulture(tag.Value())) {
        if (IsReleaseBuild) {
            LogUnavailableCulture(culture, source, ErrorCode::Unsupported);
            return Result<bool>::Success(false);
        }
    } else if (auto expanded = ExpandCultureTag(tag.Value()); !expanded) {
        // 언어 값의 문제(CLDR 표에 없음, 확장형이 너무 김)는 catalog를 읽기 전에 가른다 —
        // SetCulture의 CapacityExceeded는 catalog 한도와 섞이기 때문이다.
        LogUnavailableCulture(culture, source, expanded.Error());
        return Result<bool>::Success(false);
    }

    auto changed = service.SetCulture(culture);
    if (changed) {
        return Result<bool>::Success(true);
    }

    if (changed.Error() == ErrorCode::NotFound) {
        LogUnavailableCulture(culture, source, changed.Error());
        return Result<bool>::Success(false);
    }

    Log::Error(textcatalog::LogTextCatalog,
               "The culture '{Culture}' from the {Source} could not be loaded ({Error})", culture,
               StartupCultureSourceName(source), ErrorCodeName(changed.Error()));
    return Result<bool>::Failure(changed.Error());
}

// 고른 결과를 Info로 남긴다.
Result<StartupCultureSource> ChooseStartupSource(const TextService& service,
                                                 StartupCultureSource source) noexcept {
    Log::Info(textcatalog::LogTextCatalog, "Culture '{Culture}' was chosen from the {Source}",
              service.Culture(), StartupCultureSourceName(source));
    return Result<StartupCultureSource>::Success(source);
}

} // namespace

StringView StartupCultureSourceName(StartupCultureSource source) noexcept {
    switch (source) {
    case StartupCultureSource::CommandLine:
        return "command line";
    case StartupCultureSource::Setting:
        return "setting";
    case StartupCultureSource::Os:
        return "OS";
    case StartupCultureSource::Source:
        return "source language";
    }

    return "unknown";
}

Result<bool> FindCultureArgument(Span<const StringView> arguments, StringView& value) noexcept {
    value = StringView();
    bool found = false;
    for (const StringView argument : arguments) {
        if (!argument.StartsWith(CultureArgumentPrefix, StringComparison::CaseSensitive)) {
            continue;
        }

        if (found) {
            value = StringView();
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        found = true;
        value = StringView(argument.Data() + CultureArgumentPrefix.ByteCount(),
                           argument.ByteCount() - CultureArgumentPrefix.ByteCount());
    }

    return Result<bool>::Success(found);
}

void ReadOsUiLanguages(OsUiLanguages& out) noexcept {
    out.count = 0;
    const platform::FileStatus read = platform::GetPreferredUiLanguages(out.raw);
    if (!read) {
        Log::Warning(textcatalog::LogTextCatalog,
                     "The OS UI languages could not be read (code {Code}, native error "
                     "{NativeError}); they are not used to choose the culture",
                     static_cast<uint32>(read.code), read.nativeError);
        return;
    }

    if (out.raw.skipped != 0) {
        Log::Warning(textcatalog::LogTextCatalog,
                     "{Count} OS UI languages were skipped (unreadable, empty, longer than "
                     "{Limit} bytes, or beyond the first {Max})",
                     out.raw.skipped, platform::MaxUiLanguageTagBytes,
                     platform::MaxPreferredUiLanguages);
    }

    for (usize index = 0; index < out.raw.count; ++index) {
        out.views[index] = StringView(out.raw.tags[index], out.raw.bytes[index]);
    }

    out.count = out.raw.count;
}

Result<StartupCultureSource> ApplyStartupCulture(TextService& service,
                                                 const StartupCultureRequest& request) noexcept {
    StringView commandLine;
    auto found = FindCultureArgument(request.arguments, commandLine);
    if (!found) {
        Log::Error(textcatalog::LogTextCatalog, "{Prefix} is given more than once",
                   CultureArgumentPrefix);
        return Result<StartupCultureSource>::Failure(found.Error());
    }

    if (found.Value()) {
        if (commandLine.IsEmpty()) {
            Log::Error(textcatalog::LogTextCatalog, "{Prefix} has no culture tag",
                       CultureArgumentPrefix);
            return Result<StartupCultureSource>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto changed = service.SetCulture(commandLine); !changed) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The culture '{Culture}' given with {Prefix} could not be used ({Error})",
                       commandLine, CultureArgumentPrefix, ErrorCodeName(changed.Error()));
            return Result<StartupCultureSource>::Failure(changed.Error());
        }

        return ChooseStartupSource(service, StartupCultureSource::CommandLine);
    }

    if (!request.setting.IsEmpty()) {
        auto tried = TryStartupCandidate(service, request.setting, StartupCultureSource::Setting);
        if (!tried) {
            return Result<StartupCultureSource>::Failure(tried.Error());
        }

        if (tried.Value()) {
            return ChooseStartupSource(service, StartupCultureSource::Setting);
        }
    }

    for (const StringView language : request.osLanguages) {
        auto tried = TryStartupCandidate(service, language, StartupCultureSource::Os);
        if (!tried) {
            return Result<StartupCultureSource>::Failure(tried.Error());
        }

        if (tried.Value()) {
            return ChooseStartupSource(service, StartupCultureSource::Os);
        }
    }

    if (auto changed = service.SetCulture(SourceCultureFolder); !changed) {
        Log::Error(textcatalog::LogTextCatalog,
                   "The source language '{Culture}' could not be loaded ({Error})",
                   SourceCultureFolder, ErrorCodeName(changed.Error()));
        return Result<StartupCultureSource>::Failure(changed.Error());
    }

    return ChooseStartupSource(service, StartupCultureSource::Source);
}

} // namespace rocks
