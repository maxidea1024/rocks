#include <TextCatalog/HostTextService.h>
#include "HostTextSource.h"
#include "TextCatalogLog.h"
#include <Base/Compiler.h>
#include <Core/FileError.h>
#include <Core/Text/String.h>
#include <Localization/TextMemory.h>
#include <Platform/File.h>
#include <TextCatalog/CatalogFiles.h>
#include <TextCatalog/StartupCulture.h>

// 엔진 호스트의 TextService 시작 구현이다(Docs/Design/Localization 8.3절, LZ3d4).
namespace rocks {

namespace {

// 엔진·프로젝트 루트의 최대 수다.
constexpr usize MaxHostTextRoots = 2;

// directory(비어 있지 않음) 아래 relative를 out에 만든다(끝 구분자는 하나로 맞춘다).
Result<void> MakeHostTextPath(StringView directory, StringView relative, String& out) noexcept {
    if (auto assigned = out.TryAssign(directory); !assigned) {
        return assigned;
    }

    const char last = directory.Data()[directory.ByteCount() - 1];
    if (last != '/' && last != '\\') {
        if (auto appended = out.TryAppend("/"); !appended) {
            return appended;
        }
    }

    return out.TryAppend(relative);
}

// 매니페스트가 묶은 문구에 원문 파일(`en`)이 있는지다.
bool HasHostSourceText(Span<const CookedTextFile> texts) noexcept {
    for (const CookedTextFile& text : texts) {
        if (text.culture == SourceCultureFolder) {
            return true;
        }
    }

    return false;
}

// 엔진 디렉터리에 번역 파일 폴더가 있는지 본다(엔진 디렉터리가 없으면 거짓). 오류: 경로 만들기
// 실패, IO 오류.
Result<bool> HasHostEngineTexts(StringView engineDir) noexcept {
    if (engineDir.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    String folder(TextAllocator());
    if (auto made = MakeHostTextPath(engineDir, LocalizationContentPath, folder); !made) {
        return Result<bool>::Failure(made.Error());
    }

    bool exists = false;
    if (const platform::FileStatus looked = platform::PhysicalFileSystem().DirectoryExists(
            folder.CStr(), folder.View().ByteCount(), exists);
        !looked) {
        return Result<bool>::Failure(FileErrorCode(looked));
    }

    return Result<bool>::Success(exists);
}

} // namespace

Result<UniquePtr<TextService>> StartHostTextService(const HostTextServiceDesc& desc) noexcept {
    const bool previewsGame = desc.role == HostTextServiceRole::GamePreview;
    // 미리보기는 고치는 중인 번역 파일을 본다. 쿠킹한 문구를 조용히 무시하지 않고, 출시 빌드에는
    // 읽을 것이 없다.
    if (previewsGame && (desc.release || !desc.cookedTexts.IsEmpty())) {
        Log::Error(textcatalog::LogTextCatalog,
                   "The game preview text service reads translation files; it needs a development "
                   "build and no cooked texts");
        return Result<UniquePtr<TextService>>::Failure(ErrorCode::InvalidArgument);
    }

    // 출시 규칙은 번역 파일을 보지 않으므로 폴더도 찾지 않는다(찾기 실패로 시작이 막히지 않게).
    bool hasEngineTexts = false;
    if (!desc.release) {
        auto looked = HasHostEngineTexts(desc.engineDir);
        if (!looked) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The translation files under '{Engine}' could not be looked up ({Error})",
                       desc.engineDir, ErrorCodeName(looked.Error()));
            return Result<UniquePtr<TextService>>::Failure(looked.Error());
        }

        hasEngineTexts = looked.Value();
    }

    textcatalog::HostTextSourceInput input;
    input.release = desc.release;
    input.configured = desc.cookedRootConfigured;
    input.hasCookedSource = HasHostSourceText(desc.cookedTexts);
    input.hasEngineTexts = hasEngineTexts;
    const bool readsCooked = textcatalog::ReadsCookedTexts(input);
    if (readsCooked && input.hasCookedSource) {
        Log::Info(textcatalog::LogTextCatalog,
                  "Texts are read from the cooked content ({Count} cultures)",
                  desc.cookedTexts.Size());
    } else if (readsCooked) {
        // 출시 빌드만 여기 온다. 묶이지 않은 파일로 대신하지 않는다.
        Log::Error(textcatalog::LogTextCatalog,
                   "The cooked content has no source texts; only the texts in the code are shown "
                   "(cook the content again with asset-cook)");
    } else if (desc.cookedRootConfigured || !desc.cookedTexts.IsEmpty()) {
        Log::Info(textcatalog::LogTextCatalog,
                  "Texts are read from the translation files, not from the cooked content "
                  "({Count} cultures there)",
                  desc.cookedTexts.Size());
    }

    String engineRoot(TextAllocator());
    String projectRoot(TextAllocator());
    StringView roots[MaxHostTextRoots];
    usize rootCount = 0;
    if (readsCooked) {
        // 쿠킹한 문구에는 엔진·프로젝트의 게임 문구가 모두 들어 있다(루트를 함께 줄 수 없다).
    } else if (desc.engineDir.IsEmpty()) {
        // 엔진 폴더 없이 코드 기본값으로 도는 호스트(Sandbox)다. 엔진 번역은 없다.
        Log::Warning(textcatalog::LogTextCatalog,
                     "The text service has no engine directory; engine translations are not "
                     "available");
    } else {
        if (auto made = MakeHostTextPath(desc.engineDir, LocalizationContentPath, engineRoot);
            !made) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The engine localization folder path could not be built ({Error})",
                       ErrorCodeName(made.Error()));
            return Result<UniquePtr<TextService>>::Failure(made.Error());
        }

        roots[rootCount++] = engineRoot.View();
    }

    if (!readsCooked && !desc.projectDir.IsEmpty()) {
        if (auto made = MakeHostTextPath(desc.projectDir, LocalizationContentPath, projectRoot);
            !made) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The project localization folder path could not be built ({Error})",
                       ErrorCodeName(made.Error()));
            return Result<UniquePtr<TextService>>::Failure(made.Error());
        }

        roots[rootCount++] = projectRoot.View();
    }

    TextServiceDesc serviceDesc;
    serviceDesc.roots = Span<const StringView>(roots, rootCount);
    // 원문 파일이 없는 쿠킹은 쓰지 않는다(번역만 있고 원문이 없으면 온전한 쿠킹이 아니다).
    if (readsCooked && input.hasCookedSource) {
        serviceDesc.cookedTexts = desc.cookedTexts;
    }

    auto service = TextService::Create(serviceDesc);
    if (!service) {
        Log::Error(textcatalog::LogTextCatalog, "The text service could not be created ({Error})",
                   ErrorCodeName(service.Error()));
        return service;
    }

    const bool followsSetting = desc.config != nullptr && !previewsGame;
    // 설정을 따른다(8.3절 "설정 따르기" — 출시 빌드 포함). 이름 오류·복사 실패는 시작 실패다. 게임
    // 미리보기는 따르지 않는다(8.4절 — Tryout 시작 때 셸이 고른다).
    if (followsSetting) {
        // 따를 설정을 조용히 고르지 않는다(게임 설정과 에디터 설정이 다르다 — 8.4절 LZ5e5a1).
        if (desc.cultureSettingName.IsEmpty() || desc.formatCultureSettingName.IsEmpty()) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The text service has a settings context but no culture setting name to "
                       "follow");
            return Result<UniquePtr<TextService>>::Failure(ErrorCode::InvalidArgument);
        }

        // 처음 값도 따르는 설정에서 읽는다 — 호스트가 따로 넘긴 값과 어긋나지 않게(LZ5e5a1).
        if (!desc.setting.IsEmpty() || !desc.formatSetting.IsEmpty()) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The text service reads its first cultures from the settings '{Setting}' "
                       "and '{Format}'; the host must leave both setting values empty",
                       desc.cultureSettingName, desc.formatCultureSettingName);
            return Result<UniquePtr<TextService>>::Failure(ErrorCode::InvalidArgument);
        }

        TextCultureSettings names;
        names.culture = desc.cultureSettingName;
        names.formatCulture = desc.formatCultureSettingName;
        names.useOsLanguages = desc.useOsLanguages;
        names.osFormats = desc.osFormats;
        if (auto followed = service.Value()->FollowCultureSettings(*desc.config, names);
            !followed) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The culture settings '{Setting}' and '{Format}' could not be followed "
                       "({Error})",
                       desc.cultureSettingName, desc.formatCultureSettingName,
                       ErrorCodeName(followed.Error()));
            return Result<UniquePtr<TextService>>::Failure(followed.Error());
        }
    }

    // 감시는 첫 읽기 전에 연다(그 사이 저장도 첫 sync에서 다시 읽는다). hook을 먼저 걸어 열린
    // 감시가 Poll되지 않는 일이 없게 한다. 감시는 개발 편의라 실패해도 시작은 계속한다. 쿠킹한
    // 문구는 감시하지 않는다(다시 쿠킹하면 다시 실행한다).
    if (desc.config != nullptr && !IsReleaseBuild && !readsCooked) {
        auto watched = service.Value()->ReloadAtConfigSync(*desc.config);
        if (watched) {
            watched = service.Value()->StartWatching();
        }

        if (!watched) {
            Log::Warning(textcatalog::LogTextCatalog, "Translation files are not watched ({Error})",
                         ErrorCodeName(watched.Error()));
        }
    }

    // 저장된 CodeLiteral이 지금 원문을 보이게 등록부를 채운다(7.3절). 원문 파일 문제는
    // FillCodeTextRegistry가 Error로 남겼고 시작은 계속한다(언어 고르기와 같은 규칙). 소유 서비스
    // 둘은 호스트 구성 오류다.
    if (desc.fillsCodeTextRegistry) {
        if (auto filled = service.Value()->FillCodeTextRegistry();
            !filled && filled.Error() == ErrorCode::AlreadyRegistered) {
            Log::Error(textcatalog::LogTextCatalog,
                       "Another text service already fills the code text registry; only one "
                       "host text service may set fillsCodeTextRegistry");
            return Result<UniquePtr<TextService>>::Failure(filled.Error());
        }
    }

    if (previewsGame) {
        return service;
    }

    OsUiLanguages os;
    OsUiLanguages osFormat;
    StartupCultureRequest request;
    request.arguments = desc.arguments;
    request.setting = desc.setting;
    request.formatSetting = desc.formatSetting;
    request.osFormats = desc.osFormats;
    // 따르는 설정의 지금 값이다(FollowCultureSettings가 방금 읽었다 — 다음 Sync까지 산다).
    if (followsSetting) {
        struct Followed {
            StringView name;
            StringView* value;
        };

        const Followed settings[] = {{desc.cultureSettingName, &request.setting},
                                     {desc.formatCultureSettingName, &request.formatSetting}};
        for (const Followed& setting : settings) {
            auto current = ReadCultureSetting(*desc.config, setting.name);
            if (!current) {
                Log::Error(textcatalog::LogTextCatalog,
                           "The culture setting '{Setting}' could not be read ({Error})",
                           setting.name, ErrorCodeName(current.Error()));
                return Result<UniquePtr<TextService>>::Failure(current.Error());
            }

            *setting.value = current.Value();
        }
    }

    if (desc.useOsLanguages) {
        ReadOsUiLanguages(os);
        ReadOsFormatLanguage(osFormat);
        request.osLanguages = os.View();
        request.osFormatLanguage = osFormat.First();
    }

    // 고르기가 실패 원인을 Error로 남겼다(명령줄 값, catalog 문제).
    if (auto chosen = ApplyStartupCulture(*service.Value(), request); !chosen) {
        return Result<UniquePtr<TextService>>::Failure(chosen.Error());
    }

    return service;
}

} // namespace rocks
