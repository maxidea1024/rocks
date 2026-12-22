#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <LocalizationTools/PreparedTextCatalogs.h>
#include <Platform/File.h>

// 쿠킹 루트에 실을 게임 문구를 만든다(Docs/Design/Localization 7.6절 "LZ5b2c 구현 규칙").
// asset-cook이 에셋 쿠킹 전에 PrepareGameTexts로 번역을 읽고 검사하고, 에셋을 게시한 뒤
// WriteGameTexts로 쓴다. 그래서 번역 오류가 있으면 에셋을 게시하지 않고, 게시하지 못한 쿠킹은 지난
// 문구를 건드리지 않는다.
namespace rocks {

// 쿠킹 루트 아래 문구 폴더 이름이다(`<쿠킹 루트>/Localization/<언어>.textcat`).
inline constexpr StringView CookedTextFolderName = "Localization";

// PrepareGameTexts의 입력이다(모두 빌림 — 호출 동안 살아 있다).
struct GameTextCookDesc {
    // 출력 줄 앞의 명령 이름이다("asset-cook" — 정적 문자열).
    StringView commandName;
    // 읽을 파일 시스템이다. nullptr이면 platform::PhysicalFileSystem()이다.
    platform::FileSystem* files = nullptr;
    // 엔진 디렉터리(Config·Content·Plugins의 부모)와 프로젝트 디렉터리다. 프로젝트가 비면 엔진과
    // 엔진 플러그인의 문구만 쿠킹한다(엔진 전용 쿠킹).
    StringView engineDirectory;
    StringView projectDirectory;
    // 출시할 언어다(CookSettings::cultures — 정규화한 번역 언어 태그). 언어마다 실행 중 언어 사슬이
    // 고르는 폴더를 모두 넣는다(`fr-CA`면 `fr`도). 비면 원문 언어 `en.textcat`만 만든다.
    Span<const String> cultures;
};

// desc의 게임 문구를 읽고 검사해 쓸 내용을 prepared에 만든다(도구 모듈의 문구와 메타데이터는 넣지
// 않는다). 파일은 쓰지 않는다. 표준 오류에만 쓴다:
// - 번역 진단: text-cook과 같은 줄(`<경로>:<행>:<열>: error|warning: <메시지>`)
// - 쿠킹하지 않는 언어 폴더의 경고(pseudo, 태그가 아님, 언어 사슬과 대조할 수 없음)
// - 번역 파일이 없는 언어의 경고: `<명령>: warning: the culture '<언어>' is listed in
//   CookSettings.json5 but has no translation files`
//
// 반환: 준비했으면 0(경고만 있어도), 번역 오류·IO 실패·고를 수 없는 언어면 까닭을 쓰고 1이다
// (prepared는 비어 있다 — 게시하지 않는다). Result 실패: 빈 commandName·engineDirectory, 정규화한
// 번역 언어가 아닌 cultures, output.write 없음 InvalidArgument, 출력 실패(그 오류), 언어 목록의
// 할당 실패(문구 allocator — ScopedTextAllocatorOverride 아래에서만, 기본은 Fatal).
//
// 사용 예:
//   GameTextCookDesc desc;
//   desc.commandName = "asset-cook";
//   desc.engineDirectory = layout.EngineDirectory();
//   desc.projectDirectory = layout.Root();
//   desc.cultures = settings.cultures.View();
//   PreparedTextCatalogs texts;
//   auto ready = PrepareGameTexts(desc, texts, output);
//   if (!ready || ready.Value() != 0) { return ready; }
//   // … 에셋 쿠킹·게시 …
//   auto written = WriteGameTexts("asset-cook", files, texts, folder, output);
ROCKS_LOCALIZATIONTOOLS_API Result<int32> PrepareGameTexts(const GameTextCookDesc& desc,
                                                           PreparedTextCatalogs& prepared,
                                                           CommandletOutput& output) noexcept;

// prepared를 folder(`<쿠킹 루트>/Localization` — 없으면 만든다)에 쓰고, 이번에 쓰지 않은
// `.textcat`을 지운다. commandName은 출력 줄 앞의 명령 이름이다. 빌린 값은 호출 동안만 쓴다.
//
// 반환: 썼으면 0(디렉터리 동기화를 확인하지 못한 파일은 경고), 쓰지 못하면 `<명령>: <오류>:
// <folder>: cannot write the cooked texts; cook again`을 쓰고 1이다(일부 파일만 새 것일 수 있다).
// Result 실패: 빈 commandName·folder·prepared, output.write 없음 InvalidArgument, 출력 실패.
ROCKS_LOCALIZATIONTOOLS_API Result<int32> WriteGameTexts(StringView commandName,
                                                         platform::FileSystem& files,
                                                         const PreparedTextCatalogs& prepared,
                                                         StringView folder,
                                                         CommandletOutput& output) noexcept;

} // namespace rocks
