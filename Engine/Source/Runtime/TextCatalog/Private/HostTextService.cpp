#include <TextCatalog/HostTextService.h>
#include "TextCatalogLog.h"
#include <Base/Compiler.h>
#include <Core/Text/String.h>
#include <Localization/TextMemory.h>
#include <TextCatalog/StartupCulture.h>

// 엔진 호스트의 TextService 시작 구현이다(Docs/Design/Localization 8.3절, LZ3d4).
namespace rocks {

namespace {

// 엔진·프로젝트 루트의 최대 수다.
constexpr usize MaxHostTextRoots = 2;

// directory 아래 LocalizationContentPath를 out에 만든다(끝 구분자는 하나로 맞춘다).
Result<void> MakeLocalizationRoot(StringView directory, String& out) noexcept {
    if (auto assigned = out.TryAssign(directory); !assigned) {
        return assigned;
    }

    const char last = directory.Data()[directory.ByteCount() - 1];
    if (last != '/' && last != '\\') {
        if (auto appended = out.TryAppend("/"); !appended) {
            return appended;
        }
    }

    return out.TryAppend(LocalizationContentPath);
}

} // namespace

Result<UniquePtr<TextService>> StartHostTextService(const HostTextServiceDesc& desc) noexcept {
    String engineRoot(TextAllocator());
    String projectRoot(TextAllocator());
    StringView roots[MaxHostTextRoots];
    usize rootCount = 0;
    if (desc.engineDir.IsEmpty()) {
        // 엔진 폴더 없이 코드 기본값으로 도는 호스트(Sandbox)다. 엔진 번역은 없다.
        Log::Warning(textcatalog::LogTextCatalog,
                     "The text service has no engine directory; engine translations are not "
                     "available");
    } else {
        if (auto made = MakeLocalizationRoot(desc.engineDir, engineRoot); !made) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The engine localization folder path could not be built ({Error})",
                       ErrorCodeName(made.Error()));
            return Result<UniquePtr<TextService>>::Failure(made.Error());
        }

        roots[rootCount++] = engineRoot.View();
    }

    if (!desc.projectDir.IsEmpty()) {
        if (auto made = MakeLocalizationRoot(desc.projectDir, projectRoot); !made) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The project localization folder path could not be built ({Error})",
                       ErrorCodeName(made.Error()));
            return Result<UniquePtr<TextService>>::Failure(made.Error());
        }

        roots[rootCount++] = projectRoot.View();
    }

    TextServiceDesc serviceDesc;
    serviceDesc.roots = Span<const StringView>(roots, rootCount);
    auto service = TextService::Create(serviceDesc);
    if (!service) {
        Log::Error(textcatalog::LogTextCatalog, "The text service could not be created ({Error})",
                   ErrorCodeName(service.Error()));
        return service;
    }

    const bool previewsGame = desc.role == HostTextServiceRole::GamePreview;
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
    // 감시가 Poll되지 않는 일이 없게 한다. 감시는 개발 편의라 실패해도 시작은 계속한다.
    if (desc.config != nullptr && !IsReleaseBuild) {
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
