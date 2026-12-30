#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Platform/UiLanguages.h>
#include <TextCatalog/TextService.h>

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

// 처음 언어 고르기다(Docs/Design/Localization 8.2절, LZ3d2): 명령줄 → 사용자 설정 → OS UI 언어
// 목록 → 원문 언어 순으로 고르고, 서식 언어(숫자·날짜 표기 — 8.8절 LZ10c)도 함께 정한다.
namespace rocks {

// 명령줄 인자 앞부분이다(`--culture=ko-KR`).
inline constexpr StringView CultureArgumentPrefix = "--culture=";

// 처음 서식 언어의 명령줄 인자 머리다(`--format-culture=<태그>` — 8.8절, UE `-LOCALE=`).
inline constexpr StringView FormatCultureArgumentPrefix = "--format-culture=";

// 사용자 설정 이름과 그 콘솔 이름 영역이다(실행 중 바꿀 수 있는 CVar — 빈 값은 없음). 영역은 기본
// 표에 없어 TextCatalog 모듈이 RegisterSettings에서 더한다.
inline constexpr StringView CultureSettingName = "internationalization.culture";
// 서식 언어의 사용자 설정이다(8.8절 — 빈 값이면 OS 지역 서식, 그다음 화면 언어).
inline constexpr StringView FormatCultureSettingName = "internationalization.format_culture";
inline constexpr StringView CultureSettingRegion = "internationalization";

// 처음 언어를 고른 출처다.
enum class StartupCultureSource : uint8 {
    CommandLine,
    Setting,
    Os,
    Source
};

// 출처의 영어 이름이다("command line", "setting", "OS", "source language").
ROCKS_TEXTCATALOG_API StringView StartupCultureSourceName(StartupCultureSource source) noexcept;

// arguments에서 `--culture=<값>`을 찾는다. 있으면 참이고 value는 arguments 안의 값을 빌린다(빈 값일
// 수 있다 — ApplyStartupCulture가 InvalidArgument로 거부한다). 없으면 거짓이다. 오류: 두 번 이상
// 나옴 InvalidArgument(어느 쪽을 쓸지 고르지 않는다).
//
// 사용 예:
//   StringView culture;
//   auto found = FindCultureArgument(arguments, culture);
ROCKS_TEXTCATALOG_API Result<bool> FindCultureArgument(Span<const StringView> arguments,
                                                       StringView& value) noexcept;

// FindCultureArgument와 같되 `--format-culture=<값>`을 찾는다(빈 값·쓸 수 없는 값은
// ApplyStartupCulture가 거부한다).
//
// 사용 예:
//   StringView format;
//   auto found = FindFormatCultureArgument(arguments, format);
ROCKS_TEXTCATALOG_API Result<bool> FindFormatCultureArgument(Span<const StringView> arguments,
                                                             StringView& value) noexcept;

// 사용자 설정 internationalization.culture의 값이다(빈 뷰면 없음 — 이 스레드에 묶인 설정 snapshot의
// 값). 설정 문맥이 시작을 마친 뒤(HostSettings::CompleteStartup — TextCatalog 모듈의
// RegisterSettings가 등록한 뒤) 게임 스레드에서 부른다. 실행 중 바뀌면
// TextService::FollowCultureSettings가 따른다. 묶인 설정이 없거나 등록 전이면 CVar 계약대로
// Fatal이다(Docs/Design/CVarSystem). 반환 뷰는 다음 설정 Sync·Register까지
// 유효하므로 바로 ApplyStartupCulture에 넘긴다.
//
// 사용 예(엔진 부트 — 설정 시작 뒤):
//   StartupCultureRequest request;
//   request.setting = ReadCultureSetting();
ROCKS_TEXTCATALOG_API StringView ReadCultureSetting() noexcept;

// config에서 콘솔 이름이 name인 문자열 사용자 설정의 지금 값이다(빈 뷰면 없음 — Docs/Design/
// Localization 8.4절 LZ5e5a1). CVar와 설정 struct 필드의 ConsoleName이 한 이름 공간이다. 호스트가
// 처음 언어 고르기 값을 읽는 데 쓴다(Strata 에디터 UI는 internationalization.editor_culture).
// 설정 문맥이 시작을 마친 뒤 그 소유 스레드에서 부른다. 반환 뷰는 그 문맥의 다음 Sync까지 산다.
//
// 오류: 빈 이름 InvalidArgument, 등록되지 않은 이름 NotFound, 문자열이 아닌 설정 TypeMismatch,
// 다른 스레드 WrongThread.
//
// 사용 예(Strata — 설정 시작 뒤):
//   auto setting = ReadCultureSetting(settings, EditorCultureSettingName);
//   if (!setting) { ... }
//   desc.setting = setting.Value();
ROCKS_TEXTCATALOG_API Result<StringView> ReadCultureSetting(const config::ConfigContext& config,
                                                            StringView name) noexcept;

// OS UI 언어 목록과 그 뷰다. views는 raw를 가리키므로 복사·이동하지 않는다.
struct OsUiLanguages {
    OsUiLanguages() noexcept = default;
    OsUiLanguages(const OsUiLanguages&) = delete;
    OsUiLanguages& operator=(const OsUiLanguages&) = delete;

    Span<const StringView> View() const noexcept {
        return Span<const StringView>(views, count);
    }

    // 첫 언어다(비었으면 빈 뷰).
    StringView First() const noexcept {
        return count != 0 ? views[0] : StringView();
    }

    platform::PreferredUiLanguages raw;
    StringView views[platform::MaxPreferredUiLanguages];
    usize count = 0;
};

// OS UI 언어 목록을 out에 읽는다(platform::GetPreferredUiLanguages). 읽지 못하면 Warning 로그를
// 남기고 빈 목록이다(다음 순서인 원문으로 간다 — 8.2절). 뺀 항목(skipped)이 있으면 그 수를
// Warning으로 남긴다. 어느 스레드에서 불러도 된다.
//
// 사용 예:
//   OsUiLanguages os;
//   ReadOsUiLanguages(os);
//   for (const StringView language : os.View()) { ... }
ROCKS_TEXTCATALOG_API void ReadOsUiLanguages(OsUiLanguages& out) noexcept;

// OS 지역 서식 언어를 out에 읽는다(platform::GetPreferredFormatLanguage — 많아야 하나). 읽지
// 못하거나 쓸 수 없는 값이면 Warning 로그 뒤 비어 있다. 어느 스레드에서 불러도 된다.
//
// 사용 예:
//   OsUiLanguages format;
//   ReadOsFormatLanguage(format);
//   request.osFormatLanguage = format.First();
ROCKS_TEXTCATALOG_API void ReadOsFormatLanguage(OsUiLanguages& out) noexcept;

// 처음 언어 고르기의 입력이다. 뷰는 ApplyStartupCulture 호출 동안만 빌린다.
struct StartupCultureRequest {
    // 호스트 명령줄 인자다(`--culture=`를 FindCultureArgument로 찾는다).
    Span<const StringView> arguments;
    // 사용자 설정 값이다(ReadCultureSetting — 빈 뷰면 없음).
    StringView setting;
    // OS UI 언어 목록이다(ReadOsUiLanguages — 앞이 먼저).
    Span<const StringView> osLanguages;
    // 서식 언어 설정 값이다(FormatCultureSettingName — 빈 뷰면 없음).
    StringView formatSetting;
    // OS 지역 서식 언어다(ReadOsFormatLanguage의 First — 빈 뷰면 없음).
    StringView osFormatLanguage;
    // OS 지역 서식을 어디까지 쓸지다(게임 Translated, 에디터 Any).
    OsFormatCultureUse osFormats = OsFormatCultureUse::Translated;
};

// 명령줄 → 설정 → OS → 원문 순으로 service.SetCultures를 불러 처음 성공한 출처를 돌려준다. 고른
// 언어와 출처를 Info 로그로 남긴다. 게시는 한 번이다. 게임 스레드에서 부른다.
//
// - 명령줄(명시 요청): 빈 값·두 번·SetCulture의 모든 실패는 Error 로그와 그 오류다(시작 실패).
// - 설정·OS(플레이어 환경): 태그 문법이 틀리거나 너무 김(확장형이 MaxCultureTagBytes를 넘음
//   포함), CLDR 표에 없는 언어, SetCulture의 NotFound는 로그 뒤 다음이다 — OS 목록의 표에 없는
//   언어·NotFound는 게임이 그 언어를 내지 않은 것이 정상이라 Info, 나머지는 Warning. 그 밖의
//   SetCulture 실패(catalog 문제 — AlreadyExists, 대소문자만 다른 폴더 InvalidArgument, IO, 한도,
//   할당 실패)는 다음 언어에서도 되풀이되므로 Error 로그와 그 오류다.
// - 원문: SetCulture("en")이다. 그 실패도 Error 로그와 그 오류다.
// - 서식 언어(8.8절)는 다음 순서로 정하고 화면 언어와 함께 게시한다: 명령줄 `--format-culture=`(빈
//   값·두 번·쓸 수 없는 값은 Error 로그와 그 오류) → `--culture=`가 있으면 화면 언어를 따름 →
//   formatSetting(쓸 수 없으면 Warning 뒤 다음) → osFormats가 Translated이고 화면 언어를 설정이
//   정했으면 화면 언어를 따름 → osFormatLanguage(Translated면 그 언어의 번역이 있을 때만) → 화면
//   언어를 따름.
//
// 사용 예(엔진 부트):
//   OsUiLanguages os;
//   ReadOsUiLanguages(os);
//   StartupCultureRequest request;
//   request.arguments = arguments;
//   request.setting = ReadCultureSetting();
//   request.osLanguages = os.View();
//   OsUiLanguages format;
//   ReadOsFormatLanguage(format);
//   request.osFormatLanguage = format.First();
//   if (auto chosen = ApplyStartupCulture(*service, request); !chosen) { return StartupFailed; }
ROCKS_TEXTCATALOG_API Result<StartupCultureSource>
ApplyStartupCulture(TextService& service, const StartupCultureRequest& request) noexcept;

} // namespace rocks
