#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <TextCatalog/TextService.h>

// 엔진 호스트의 TextService 시작이다(Docs/Design/Localization 8.3절 "호스트 연결", LZ3d4). Sandbox·
// UiDemo·Strata가 설정·로그 뒤 시작 화면 전에 불러 기본 공급자로 설치한다.
namespace rocks {

// 엔진·프로젝트 디렉터리 아래 catalog 폴더(Localization 루트)다.
inline constexpr StringView LocalizationContentPath = "Content/Localization";

// 호스트 서비스의 쓰임이다(Docs/Design/Localization 8.4절).
enum class HostTextServiceRole : uint8 {
    // 화면 UI 언어다(게임·Sandbox·UiDemo, Strata 에디터 UI): 처음 언어를 고르고
    // cultureSettingName의 설정을 따른다.
    Ui,
    // 에디터의 게임 미리보기 언어다(Strata Tryout — LZ3f3): 원문 언어로 시작하고 처음 언어
    // 고르기와 설정 따르기를 하지 않는다(arguments·setting·useOsLanguages는 보지 않는다). 언어는
    // Tryout을 시작할 때 셸이 internationalization.preview_culture로 고른다. 감시는 Ui와 같다.
    GamePreview
};

// StartHostTextService의 입력이다. 뷰는 호출 동안만 빌린다(서비스가 루트를 복사한다).
struct HostTextServiceDesc {
    // 서비스의 쓰임이다.
    HostTextServiceRole role = HostTextServiceRole::Ui;
    // 엔진 디렉터리다(Projects FindEngineDirectory — Config·Content의 부모). 비면 Warning을
    // 남기고 엔진 루트 없이 시작한다(엔진 폴더 없이 코드 기본값으로 도는 호스트 — 엔진 번역 없음).
    // 쿠킹한 문구를 고르면 루트를 쓰지 않으므로 Warning도 없다.
    StringView engineDir;
    // 프로젝트 디렉터리다. 비어 있으면 엔진 루트만 쓴다.
    StringView projectDir;
    // 쿠킹한 게임의 매니페스트가 묶은 문구 파일이다(EngineAssets HostCookedTexts — 쿠킹하지
    // 않았거나 매니페스트를 열지 못했으면 빈 목록). 다음 차례로 이것을 고른다(7.6절 "LZ5b2c3 구현
    // 규칙"): 출시 빌드, cookedRootConfigured이고 원문 파일(`en`)이 있음, 엔진의
    // LocalizationContentPath 폴더가 없고 원문 파일이 있음(원본 없이 묶은 개발 빌드). 그 밖은 번역
    // 파일(JSON5)이다. GamePreview 역할은 비워야 한다(InvalidArgument — 미리보기는 고치는 중인 번역
    // 파일을 본다).
    Span<const CookedTextFile> cookedTexts;
    // cookedTexts의 쿠킹 루트가 사용자가 정한 값(`asset.cooked_root`)인지다. 그 쿠킹의 에셋과 같은
    // 문구를 쓴다.
    bool cookedRootConfigured = false;
    // 출시 빌드 규칙을 쓸지다: 번역 파일은 절대 읽지 않고 cookedTexts만 읽는다(ContentSigning 1절
    // — 출시한 게임은 매니페스트가 묶지 않은 파일을 읽지 않는다). 제품 호스트는 바꾸지 않는다.
    // 시험만 두 규칙을 한 빌드에서 보려고 바꾼다.
    bool release = IsReleaseBuild;
    // 호스트 명령줄 인자다(`--culture=`·`--format-culture=` — ApplyStartupCulture).
    Span<const StringView> arguments;
    // 처음 언어 고르기의 사용자 설정 값이다. 설정 문맥이 없는 호스트(UiDemo·시험)만 쓴다. config가
    // 있는 Ui 역할은 따르는 설정(cultureSettingName)의 지금 값을 직접 읽으므로 비워 둔다(값이
    // 있으면 InvalidArgument — 두 값이 어긋나지 않게, LZ5e5a1).
    StringView setting;
    // Ui 역할이 따르는 사용자 설정의 콘솔 이름이다(Docs/Design/Localization 8.4절 LZ5e5a1 — 게임
    // 호스트 CultureSettingName, Strata 에디터 UI EditorCultureSettingName). config가 있는 Ui
    // 역할은 비울 수 없다(InvalidArgument). config가 없거나 GamePreview 역할이면 보지 않는다.
    StringView cultureSettingName;
    // Ui 역할이 따르는 서식 언어 설정의 콘솔 이름이다(8.8절 LZ10c — 게임 호스트
    // FormatCultureSettingName, Strata 에디터 UI EditorFormatCultureSettingName). 규칙은
    // cultureSettingName과 같다.
    StringView formatCultureSettingName;
    // 처음 서식 언어의 설정 값이다. setting처럼 설정 문맥이 없는 호스트만 쓴다.
    StringView formatSetting;
    // OS 지역 서식을 어디까지 쓸지다(useOsLanguages일 때 — 에디터 UI만 Any).
    OsFormatCultureUse osFormats = OsFormatCultureUse::Translated;
    // OS UI 언어 목록과 지역 서식을 쓸지다. 사람 없는 실행(self-test·snapshot)은 거짓으로 둔다 —
    // 화면과 로그가 기계의 OS 언어에 따라 달라지지 않게.
    bool useOsLanguages = true;
    // 설정 문맥이다. 있으면 Ui 역할은 FollowCultureSettings(두 이름의 설정이 바뀌면 다시
    // 고른다 — 8.3절 "설정 따르기")을 걸고, 두 역할 모두 번역 파일을 읽으면(출시 빌드는 읽지
    // 않는다) StartWatching과 ReloadAtConfigSync를 부른다(엔진 프레임 sync 지점에서 재게시 — "파일
    // 감시와 재게시"). 쿠킹한 문구는 감시하지 않는다.
    // 프레임마다 설정을 sync하지 않는 호스트(UiDemo)는 비워 둔다. 서비스보다 오래 살아야 한다.
    config::ConfigContext* config = nullptr;
    // 원문 언어 파일로 코드 문구 등록부를 채울지다(TextService::FillCodeTextRegistry — Docs/Design/
    // Localization 7.3절 "코드 문구 등록부 채우기"). 소유 서비스는 프로세스에 하나이고 게임 문구의
    // 원문이 있어야 하므로 프로젝트 루트를 가진 서비스가 채운다. Strata는 게임 미리보기 서비스가
    // 채우고 에디터 UI 서비스(엔진 루트만)는 거짓으로 둔다.
    bool fillsCodeTextRegistry = true;
};

// 쿠킹한 문구(cookedTexts를 고른 때 — 고른 쪽을 Info 로그로 남긴다) 또는 루트(엔진, 그다음
// 프로젝트의 LocalizationContentPath — 폴더가 없어도 된다)로 TextService를 만들고,
// fillsCodeTextRegistry면 감시를 연 뒤 코드 문구 등록부를 채우고(원문 파일 문제는 Error 로그만
// 남기고 계속한다), Ui 역할이면 ApplyStartupCulture로 처음 언어를 고른다(명령줄 → 설정 → OS →
// 원문). GamePreview 역할은 원문 언어 그대로 돌려준다. 출시 빌드의 cookedTexts에 원문 파일이
// 없으면 Error 로그를 남기고 코드의 원문만으로 시작한다(번역 파일로 대신하지 않는다). 게임
// 스레드에서 부른다.
//
// 오류(모두 Error 로그를 남긴다 — 호스트는 다시 남기지 않고 시작 실패로 끝낸다): 루트 경로를
// 만들 수 없음(할당 실패 — 기본 문구 allocator면 Fatal), cookedTexts를 준 GamePreview 역할과
// 출시 빌드의 GamePreview 역할 InvalidArgument, 엔진 번역 폴더가 있는지 볼 수 없음(IO 오류),
// TextService::Create의 오류, config가 있는 Ui 역할의 빈 cultureSettingName·
// formatCultureSettingName이나 비지 않은 setting·formatSetting InvalidArgument,
// FollowCultureSettings의 오류(등록되지 않은 이름 NotFound, 문자열이 아닌 설정 TypeMismatch, 다른
// 스레드 WrongThread, 복사 실패), 등록부를 다른 서비스가 소유 중 AlreadyRegistered(호스트 구성 오류
// — fillsCodeTextRegistry인 서비스 둘), ApplyStartupCulture의 오류(명령줄 값을 쓸 수 없음, catalog
// 문제).
//
// 사용 예(엔진 부트 — 설정·로그 뒤, 시작 화면 전):
//   HostTextServiceDesc desc;
//   desc.engineDir = engineDir;
//   desc.arguments = arguments;
//   desc.cultureSettingName = CultureSettingName;   // 처음 값도 이 설정에서 읽는다
//   desc.formatCultureSettingName = FormatCultureSettingName;
//   desc.config = &settings;
//   auto text = StartHostTextService(desc);
//   if (!text) { return StartupFailedExitCode; }
//   TextContextProviderScope installed(text.Value().Get());   // 서비스보다 먼저 닫힌다
ROCKS_TEXTCATALOG_API Result<UniquePtr<TextService>>
StartHostTextService(const HostTextServiceDesc& desc) noexcept;

} // namespace rocks
