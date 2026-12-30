#include <TextCatalog/StartupCulture.h>
#include "FormatCulture.h"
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

// 화면 언어와 함께 게시할 서식 언어다(8.8절). 뷰는 요청의 것이다.
struct StartupFormats {
    // 명령줄이나 설정이 고른 값이다(빈 뷰면 없음).
    StringView chosen;
    // OS 지역 서식이다(빈 뷰면 없음). 처음 쓸 때 쓸 수 있는지 보고, 쓸 수 없으면 비운다 — 쓰지 않을
    // 값 때문에 언어 폴더를 읽거나 로그를 남기지 않는다.
    StringView os;
    bool osChecked = false;
    OsFormatCultureUse use = OsFormatCultureUse::Translated;

    // culture를 source에서 골랐을 때의 선택이다. 오류(Error 로그 뒤): 언어 폴더 찾기의 오류.
    Result<TextCultureSelection> Select(const TextService& service, StringView culture,
                                        StartupCultureSource source) noexcept {
        TextCultureSelection selection;
        selection.culture = culture;
        selection.cultureIsDefault =
            source == StartupCultureSource::Os || source == StartupCultureSource::Source;
        if (!chosen.IsEmpty()) {
            selection.formatCulture = chosen;
            return Result<TextCultureSelection>::Success(selection);
        }

        if (!selection.cultureIsDefault && use != OsFormatCultureUse::Any) {
            return Result<TextCultureSelection>::Success(selection);
        }

        if (!osChecked) {
            auto usable = textcatalog::ChooseOsFormatCulture(service, os, use);
            if (!usable) {
                Log::Error(textcatalog::LogTextCatalog,
                           "The translations of the OS format culture could not be looked up "
                           "({Error})",
                           ErrorCodeName(usable.Error()));
                return Result<TextCultureSelection>::Failure(usable.Error());
            }

            os = usable.Value();
            osChecked = true;
        }

        selection.formatCulture = os;
        selection.formatIsDefault = !os.IsEmpty();
        return Result<TextCultureSelection>::Success(selection);
    }
};

// arguments에서 prefix로 시작하는 인자의 값을 찾는다(두 번이면 InvalidArgument).
Result<bool> FindStartupArgument(Span<const StringView> arguments, StringView prefix,
                                 StringView& value) noexcept {
    value = StringView();
    bool found = false;
    for (const StringView argument : arguments) {
        if (!argument.StartsWith(prefix, StringComparison::CaseSensitive)) {
            continue;
        }

        if (found) {
            value = StringView();
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        found = true;
        value = StringView(argument.Data() + prefix.ByteCount(),
                           argument.ByteCount() - prefix.ByteCount());
    }

    return Result<bool>::Success(found);
}

// 명령줄에서 prefix의 태그를 찾는다. 두 번 나오거나 값이 비면 Error 로그와 InvalidArgument다.
Result<bool> ReadStartupArgument(Span<const StringView> arguments, StringView prefix,
                                 StringView& value) noexcept {
    auto found = FindStartupArgument(arguments, prefix, value);
    if (!found) {
        Log::Error(textcatalog::LogTextCatalog, "{Prefix} is given more than once", prefix);
        return found;
    }

    if (found.Value() && value.IsEmpty()) {
        Log::Error(textcatalog::LogTextCatalog, "{Prefix} has no culture tag", prefix);
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    return found;
}

// 서식 언어 후보를 정한다(8.8절 순서 — cultureGiven은 명령줄에 `--culture=`가 있는지).
Result<StartupFormats> ReadStartupFormats(const StartupCultureRequest& request,
                                          bool cultureGiven) noexcept {
    StartupFormats formats;
    formats.use = request.osFormats;
    StringView commandLine;
    auto found = ReadStartupArgument(request.arguments, FormatCultureArgumentPrefix, commandLine);
    if (!found) {
        return Result<StartupFormats>::Failure(found.Error());
    }

    if (found.Value()) {
        if (auto tag = textcatalog::ParseFormatCulture(commandLine); !tag) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The culture '{Culture}' given with {Prefix} could not be used ({Error})",
                       commandLine, FormatCultureArgumentPrefix, ErrorCodeName(tag.Error()));
            return Result<StartupFormats>::Failure(tag.Error());
        }

        formats.chosen = commandLine;
        return Result<StartupFormats>::Success(formats);
    }

    if (cultureGiven) {
        return Result<StartupFormats>::Success(formats);
    }

    if (!request.formatSetting.IsEmpty()) {
        auto tag = textcatalog::ParseFormatCulture(request.formatSetting);
        if (tag) {
            formats.chosen = request.formatSetting;
            return Result<StartupFormats>::Success(formats);
        }

        Log::Warning(textcatalog::LogTextCatalog,
                     "The format culture '{Culture}' from the setting cannot be used ({Error}); "
                     "trying the next choice",
                     request.formatSetting, ErrorCodeName(tag.Error()));
    }

    formats.os = request.osFormatLanguage;
    return Result<StartupFormats>::Success(formats);
}

// 설정·OS 값 하나를 써 본다. 성공이면 참, 쓸 수 없는 언어면 로그 뒤 거짓, catalog 문제면 그
// 오류다.
Result<bool> TryStartupCandidate(TextService& service, StringView culture,
                                 StartupCultureSource source, StartupFormats& formats) noexcept {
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

    auto selection = formats.Select(service, culture, source);
    if (!selection) {
        return Result<bool>::Failure(selection.Error());
    }

    auto changed = service.SetCultures(selection.Value());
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
    if (service.FormatCulture() != service.Culture()) {
        Log::Info(textcatalog::LogTextCatalog, "Numbers and dates use the culture '{Culture}'",
                  service.FormatCulture());
    }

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
    return FindStartupArgument(arguments, CultureArgumentPrefix, value);
}

Result<bool> FindFormatCultureArgument(Span<const StringView> arguments,
                                       StringView& value) noexcept {
    return FindStartupArgument(arguments, FormatCultureArgumentPrefix, value);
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

void ReadOsFormatLanguage(OsUiLanguages& out) noexcept {
    out.count = 0;
    const platform::FileStatus read = platform::GetPreferredFormatLanguage(out.raw);
    if (!read) {
        Log::Warning(textcatalog::LogTextCatalog,
                     "The OS format language could not be read (code {Code}, native error "
                     "{NativeError}); numbers and dates follow the text culture",
                     static_cast<uint32>(read.code), read.nativeError);
        return;
    }

    if (out.raw.count == 0) {
        Log::Warning(textcatalog::LogTextCatalog,
                     "The OS format language is empty or not usable; numbers and dates follow the "
                     "text culture");
        return;
    }

    out.views[0] = StringView(out.raw.tags[0], out.raw.bytes[0]);
    out.count = 1;
}

Result<StartupCultureSource> ApplyStartupCulture(TextService& service,
                                                 const StartupCultureRequest& request) noexcept {
    StringView commandLine;
    auto found = ReadStartupArgument(request.arguments, CultureArgumentPrefix, commandLine);
    if (!found) {
        return Result<StartupCultureSource>::Failure(found.Error());
    }

    auto read = ReadStartupFormats(request, found.Value());
    if (!read) {
        return Result<StartupCultureSource>::Failure(read.Error());
    }

    StartupFormats formats = read.Value();
    if (found.Value()) {
        auto selection = formats.Select(service, commandLine, StartupCultureSource::CommandLine);
        if (!selection) {
            return Result<StartupCultureSource>::Failure(selection.Error());
        }

        auto changed = service.SetCultures(selection.Value());
        if (!changed) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The culture '{Culture}' given with {Prefix} could not be used ({Error})",
                       commandLine, CultureArgumentPrefix, ErrorCodeName(changed.Error()));
            return Result<StartupCultureSource>::Failure(changed.Error());
        }

        return ChooseStartupSource(service, StartupCultureSource::CommandLine);
    }

    if (!request.setting.IsEmpty()) {
        auto tried =
            TryStartupCandidate(service, request.setting, StartupCultureSource::Setting, formats);
        if (!tried) {
            return Result<StartupCultureSource>::Failure(tried.Error());
        }

        if (tried.Value()) {
            return ChooseStartupSource(service, StartupCultureSource::Setting);
        }
    }

    for (const StringView language : request.osLanguages) {
        auto tried = TryStartupCandidate(service, language, StartupCultureSource::Os, formats);
        if (!tried) {
            return Result<StartupCultureSource>::Failure(tried.Error());
        }

        if (tried.Value()) {
            return ChooseStartupSource(service, StartupCultureSource::Os);
        }
    }

    auto selection = formats.Select(service, SourceCultureFolder, StartupCultureSource::Source);
    if (!selection) {
        return Result<StartupCultureSource>::Failure(selection.Error());
    }

    auto changed = service.SetCultures(selection.Value());
    if (!changed) {
        Log::Error(textcatalog::LogTextCatalog,
                   "The source language '{Culture}' could not be loaded ({Error})",
                   SourceCultureFolder, ErrorCodeName(changed.Error()));
        return Result<StartupCultureSource>::Failure(changed.Error());
    }

    return ChooseStartupSource(service, StartupCultureSource::Source);
}

} // namespace rocks
