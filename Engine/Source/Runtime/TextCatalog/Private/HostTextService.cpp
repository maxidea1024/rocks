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

// 호스트의 쿠킹한 문구 폴더를 정한 결과다.
struct HostCookedTexts {
    // 쿠킹한 문구 폴더다(`<cookedRoot>/Localization` — 쿠킹 루트가 없으면 빈 값).
    String folder{TextAllocator()};
    // 쿠킹한 문구를 읽을지다.
    bool chosen = false;
    // 쿠킹한 원문 catalog가 있는지다.
    bool hasSource = false;
};

// 쿠킹한 문구를 읽을지 정한다. 오류: 경로 만들기 실패, 있는지 볼 수 없음(IO 오류).
Result<void> FindHostCookedTexts(const HostTextServiceDesc& desc, HostCookedTexts& out) noexcept {
    if (desc.cookedRoot.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto made = MakeHostTextPath(desc.cookedRoot, CookedTextFolderName, out.folder); !made) {
        return made;
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    String source(TextAllocator());
    if (auto made = MakeHostTextPath(out.folder.View(), SourceCultureFolder, source); !made) {
        return made;
    }

    if (auto named = source.TryAppend(CookedTextCatalogExtension); !named) {
        return named;
    }

    if (const platform::FileStatus looked =
            files.FileExists(source.CStr(), source.View().ByteCount(), out.hasSource);
        !looked) {
        return Result<void>::Failure(FileErrorCode(looked));
    }

    bool hasEngineTexts = false;
    if (!desc.engineDir.IsEmpty()) {
        String engine(TextAllocator());
        if (auto made = MakeHostTextPath(desc.engineDir, LocalizationContentPath, engine); !made) {
            return made;
        }

        if (const platform::FileStatus looked =
                files.DirectoryExists(engine.CStr(), engine.View().ByteCount(), hasEngineTexts);
            !looked) {
            return Result<void>::Failure(FileErrorCode(looked));
        }
    }

    textcatalog::HostTextSourceInput input;
    input.release = IsReleaseBuild;
    input.hasCookedRoot = true;
    input.configured = desc.cookedRootConfigured;
    input.hasCookedSource = out.hasSource;
    input.hasEngineTexts = hasEngineTexts;
    out.chosen = textcatalog::ReadsCookedTexts(input);
    return Result<void>::Success();
}

} // namespace

Result<UniquePtr<TextService>> StartHostTextService(const HostTextServiceDesc& desc) noexcept {
    const bool previewsGame = desc.role == HostTextServiceRole::GamePreview;
    // 미리보기는 고치는 중인 번역 파일을 본다. 쿠킹한 문구를 조용히 무시하지 않는다.
    if (previewsGame && !desc.cookedRoot.IsEmpty()) {
        Log::Error(textcatalog::LogTextCatalog,
                   "The game preview text service reads translation files; the host must leave the "
                   "cooked root empty");
        return Result<UniquePtr<TextService>>::Failure(ErrorCode::InvalidArgument);
    }

    HostCookedTexts cooked;
    if (auto looked = FindHostCookedTexts(desc, cooked); !looked) {
        Log::Error(textcatalog::LogTextCatalog,
                   "The cooked texts under '{Root}' could not be looked up ({Error})",
                   desc.cookedRoot, ErrorCodeName(looked.Error()));
        return Result<UniquePtr<TextService>>::Failure(looked.Error());
    }

    if (cooked.chosen && cooked.hasSource) {
        Log::Info(textcatalog::LogTextCatalog, "Texts are read from the cooked folder '{Folder}'",
                  cooked.folder.View());
    } else if (cooked.chosen) {
        // 출시 빌드만 여기 온다. 번역 파일로 대신하지 않는다.
        Log::Error(textcatalog::LogTextCatalog,
                   "The cooked folder '{Folder}' has no source text catalog; translations may be "
                   "missing (cook the content again with asset-cook)",
                   cooked.folder.View());
    } else if (!desc.cookedRoot.IsEmpty()) {
        Log::Info(textcatalog::LogTextCatalog,
                  "Texts are read from the translation files, not from the cooked folder "
                  "'{Folder}' (cooked texts there: {Cooked})",
                  cooked.folder.View(), cooked.hasSource);
    }

    String engineRoot(TextAllocator());
    String projectRoot(TextAllocator());
    StringView roots[MaxHostTextRoots];
    usize rootCount = 0;
    if (cooked.chosen) {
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

    if (!cooked.chosen && !desc.projectDir.IsEmpty()) {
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
    if (cooked.chosen) {
        serviceDesc.cookedFolder = cooked.folder.View();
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
        if (desc.cultureSettingName.IsEmpty()) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The text service has a settings context but no culture setting name to "
                       "follow");
            return Result<UniquePtr<TextService>>::Failure(ErrorCode::InvalidArgument);
        }

        // 처음 값도 따르는 설정에서 읽는다 — 호스트가 따로 넘긴 값과 어긋나지 않게(LZ5e5a1).
        if (!desc.setting.IsEmpty()) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The text service reads its first culture from the setting '{Setting}'; "
                       "the host must leave the setting value empty",
                       desc.cultureSettingName);
            return Result<UniquePtr<TextService>>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto followed = service.Value()->FollowCultureSetting(
                *desc.config, desc.cultureSettingName, desc.useOsLanguages);
            !followed) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The culture setting '{Setting}' could not be followed ({Error})",
                       desc.cultureSettingName, ErrorCodeName(followed.Error()));
            return Result<UniquePtr<TextService>>::Failure(followed.Error());
        }
    }

    // 감시는 첫 읽기 전에 연다(그 사이 저장도 첫 sync에서 다시 읽는다). hook을 먼저 걸어 열린
    // 감시가 Poll되지 않는 일이 없게 한다. 감시는 개발 편의라 실패해도 시작은 계속한다. 쿠킹한
    // 문구는 감시하지 않는다(다시 쿠킹하면 다시 실행한다).
    if (desc.config != nullptr && !IsReleaseBuild && !cooked.chosen) {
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
    StartupCultureRequest request;
    request.arguments = desc.arguments;
    request.setting = desc.setting;
    // 따르는 설정의 지금 값이다(FollowCultureSetting이 방금 읽었다 — 다음 Sync까지 산다).
    if (followsSetting) {
        auto current = ReadCultureSetting(*desc.config, desc.cultureSettingName);
        if (!current) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The culture setting '{Setting}' could not be read ({Error})",
                       desc.cultureSettingName, ErrorCodeName(current.Error()));
            return Result<UniquePtr<TextService>>::Failure(current.Error());
        }

        request.setting = current.Value();
    }

    if (desc.useOsLanguages) {
        ReadOsUiLanguages(os);
        request.osLanguages = os.View();
    }

    // 고르기가 실패 원인을 Error로 남겼다(명령줄 값, catalog 문제).
    if (auto chosen = ApplyStartupCulture(*service.Value(), request); !chosen) {
        return Result<UniquePtr<TextService>>::Failure(chosen.Error());
    }

    return service;
}

} // namespace rocks
