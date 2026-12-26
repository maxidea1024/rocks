#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/CatalogBinary.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>
#include <Platform/DirectoryWatch.h>
#include <Platform/File.h>
#include <Platform/Sync.h>
#include <TextCatalog/CatalogFiles.h>

namespace rocks::config {
class ConfigContext;
struct SyncChanges;
} // namespace rocks::config

// 실행 중 언어 서비스다(Docs/Design/Localization 8.3절, LZ3d1). 언어 사슬의 catalog를 읽어 해석
// 문맥으로 게시하고, 바뀌면 알린다. UI는 이것을 TextContextProvider로만 본다.
namespace rocks {

// TextServiceDesc::roots의 최대 수다(엔진·프로젝트·플러그인 Localization 폴더).
inline constexpr usize MaxTextCatalogRoots = 64;

// 루트 하나 바로 아래 폴더(원문 언어 폴더·언어 폴더와 그 밖의 폴더 모두)의 최대 수다. 넘으면
// SetCulture가 Error 로그와 함께 CapacityExceeded다.
inline constexpr usize MaxTextCatalogRootFolders = 256;

// 언어 하나에서 번역 누락을 알리는 서로 다른 TextId의 최대 수다(8.7절). 넘으면 Warning 하나 뒤
// 그 언어의 알림과 셈을 멈춘다.
inline constexpr usize MaxReportedTranslationMisses = 4096;

// 쿠킹한 이진 catalog 파일 이름 끝이다(`<언어>.textcat` — 7.6절). 정확히 이 byte만 받는다
// (`fr.TEXTCAT`은 언어 목록에 들지 않는다).
inline constexpr StringView CookedTextCatalogExtension = ".textcat";

// 쿠킹한 catalog 폴더 바로 아래 `.textcat` 파일의 최대 수다. 넘으면 SetCulture가 Error 로그와 함께
// CapacityExceeded다. 파일 하나의 크기 상한은 MaxCatalogBinaryBytes다(넘으면 그 파일을 읽지 않고
// CapacityExceeded).
inline constexpr usize MaxCookedTextCatalogFiles = 256;

namespace textcatalog {
class TranslationMissLog;
} // namespace textcatalog

// 쿠킹 매니페스트가 묶은 문구 파일 하나다(Docs/Design/Localization 7.6절 "LZ5b2c3 구현 규칙").
// 엔진 호스트는 EngineAssets의 HostCookedTexts로 얻는다.
//
// 사용 예:
//   const CookedTextFile files[] = {{"en", "Cooked/Localization/en-0123.textcat", bytes, hash}};
//   TextServiceDesc desc;
//   desc.cookedTexts = Span<const CookedTextFile>(files);
struct CookedTextFile {
    // 정규화한 언어 태그다(원문 언어 "en" 포함).
    StringView culture;
    // 파일 경로다. 이름은 보지 않는다(언어는 culture가 정한다).
    StringView path;
    // 파일의 크기(1 이상 MaxCatalogBinaryBytes 이하)와 콘텐츠 해시다. 읽은 내용이 다르면 쓰지
    // 않는다.
    uint64 bytes = 0;
    ContentHash hash{};
};

// TextService가 catalog를 읽는 곳이다. roots, cookedFolder, cookedTexts 가운데 하나만 준다(모두
// 비면 원문 언어만 고를 수 있다).
struct TextServiceDesc {
    // Localization 폴더 목록이다(엔진·프로젝트·플러그인 순으로 앞이 먼저 — ReadCultureCatalog의
    // roots). Create가 복사한다.
    Span<const StringView> roots;
    // 쿠킹한 이진 catalog 폴더다(Docs/Design/Localization 7.6절 "LZ5b1c 구현 규칙" — 바로 아래
    // `<언어>.textcat`, 원문 언어 `en.textcat`은 코드 문구 등록부 전용). 비어 있지 않으면 쿠킹
    // 방식이다: roots는 비어야 하고 mode는 보지 않으며 감시하지 않는다. 폴더가 없으면 Warning 뒤
    // 원문 언어만 고를 수 있다. Create가 복사한다. 파일을 대조하지 않으므로 text-cook 명령이 만든
    // 폴더를 확인하는 도구와 시험만 쓴다 — 게임은 cookedTexts를 쓴다.
    //
    // 사용 예:
    //   TextServiceDesc desc;
    //   desc.cookedFolder = "Content/Localization/Cooked";
    StringView cookedFolder;
    // 쿠킹 매니페스트가 묶은 문구 파일이다(언어마다 하나, 순서는 상관없다). 비어 있지 않으면 쿠킹
    // 방식이다. 파일은 읽을 때마다 크기와 해시를 대조하고, 대조한 그 버퍼를 쓴다. Create가
    // 복사한다.
    Span<const CookedTextFile> cookedTexts;
    // 파일 시스템이다. nullptr이면 platform::PhysicalFileSystem()이다. 서비스보다 오래 살아야 한다.
    platform::FileSystem* files = nullptr;
    // 확정 전 항목을 어떻게 다룰지다(7.8절 — 개발 빌드는 Preview).
    TextCatalogReadMode mode = TextCatalogReadMode::Preview;
};

// OS 지역 서식(platform::GetPreferredFormatLanguage)을 어디까지
// 쓸지다(Docs/Design/Localization 8.8절 — UE도 게임은 번역이 있는 언어만, 에디터는 모두 쓴다).
enum class OsFormatCultureUse : uint8 {
    // 그 언어의 번역이 있거나 원문 언어일 때, 화면 언어를 사용자가 고르지 않았을 때만 쓴다(게임 —
    // 영어만 있는 게임이 영어 문장에 다른 말의 달 이름을 섞지 않게).
    Translated,
    // 어느 언어든, 설정으로 화면 언어를 골랐어도 쓴다(에디터).
    Any
};

// TextService::SetCultures의 입력이다: 화면 언어와 서식 언어를 한 번에 정한다(8.8절). 뷰는 호출
// 동안만 빌린다.
//
// 사용 예(영어 화면에 독일 표기):
//   TextCultureSelection selection;
//   selection.culture = "en";
//   selection.formatCulture = "de";
//   auto changed = service.SetCultures(selection);
struct TextCultureSelection {
    // 화면 언어다(SetCulture의 인자와 같다).
    StringView culture;
    // culture를 사용자·게임이 고르지 않았으면 참이다(OS 언어 목록·원문). 서식 언어 설정을 비울 때
    // OS 지역 서식을 볼지 정한다.
    bool cultureIsDefault = false;
    // 서식 언어다(숫자·날짜 표기). 빈 뷰면 화면 언어를 따른다.
    StringView formatCulture;
    // formatCulture가 OS에서 왔으면 참이다. 다음 SetCulture가 버린다.
    bool formatIsDefault = false;
};

// TextService::FollowCultureSettings가 따르는 설정이다. 뷰는 호출 동안만 빌린다.
//
// 사용 예(게임 호스트):
//   TextCultureSettings names;
//   names.culture = CultureSettingName;
//   names.formatCulture = FormatCultureSettingName;
//   names.useOsLanguages = !unattended;
struct TextCultureSettings {
    // 화면 언어 설정의 콘솔 이름이다.
    StringView culture;
    // 서식 언어 설정의 콘솔 이름이다.
    StringView formatCulture;
    // 설정이 비었을 때 OS의 UI 언어와 지역 서식을 볼지다.
    bool useOsLanguages = false;
    // OS 지역 서식을 어디까지 쓸지다.
    OsFormatCultureUse osFormats = OsFormatCultureUse::Translated;
};

// 언어 하나의 해석 문맥을 게시하는 서비스다. 원문 언어(en, TextContextSnapshot::Source)로 시작하고
// SetCulture로 언어를 바꾼다. 데이터는 문구 allocator(TextAllocator)에 둔다.
//
// 스레드: Create·SetCulture·SetCultures·SetFormatCulture·Culture·OnTextRevisionChanged 등록과 알림,
// 감시(StartWatching· NoteFileChange·ReloadChangedFiles — platform::DirectoryWatcher는 열고
// Poll하고 닫는 스레드가 같아야 한다)와 파괴는 게임 스레드(ReloadAtConfigSync면 설정 문맥의 소유
// 스레드)다. Acquire는 어느 스레드에서 불러도 된다(게시 중이면 이전 문맥이나 새 문맥 하나를
// 받는다). 이미 받은 문맥은 서비스가 사라져도 유효하다.
//
// 재진입: OnTextRevisionChanged·OnFileRejected 리스너 안에서 SetCulture·SetCultures·
// SetFormatCulture·ReloadChangedFiles를 부르거나 서비스를 파괴하지 않는다(바깥 게시가 안쪽 결과를
// 덮는다).
//
// 사용 예:
//   const StringView roots[] = {"Engine/Content/Localization", "Game/Content/Localization"};
//   TextServiceDesc desc;
//   desc.roots = Span<const StringView>(roots);
//   auto service = TextService::Create(desc);
//   if (!service) { return service.Error(); }
//   if (auto changed = service.Value()->SetCulture("ko"); !changed) {
//       Log::Warning(LogGame, "Culture ko is not available ({Error})",
//       ErrorCodeName(changed.Error()));
//   }
//   // 실패해도 원문 언어 문맥으로 설치할 수 있다. 범위는 서비스보다 먼저 닫힌다.
//   TextContextProviderScope installed(service.Value().Get());
class ROCKS_TEXTCATALOG_API TextService final : public TextContextProvider {
    // Create만 만들 수 있게 하는 표지다(UniquePtr::TryMake가 생성자를 부른다).
    struct ConstructionKey {
        explicit ConstructionKey() noexcept = default;
    };

public:
    // 원문 언어(Culture() "en", Acquire()는 TextContextSnapshot::Source())로 시작하는 서비스를
    // 만든다. desc의 목록과 폴더는 복사한다. 오류: 빈 root, roots·cookedFolder·cookedTexts를 둘
    // 이상 줌, cookedTexts의 행이 틀림(정규화하지 않았거나 고를 수 없는 언어, 같은 언어 두 번, 빈
    // 경로, 크기 범위 밖) InvalidArgument, root가 MaxTextCatalogRoots보다 많음 CapacityExceeded,
    // 할당 실패 (ScopedTextAllocatorOverride 아래에서만 — 기본 문구 allocator는 Fatal).
    static Result<UniquePtr<TextService>> Create(const TextServiceDesc& desc) noexcept;

    // Create만 쓴다(ConstructionKey는 밖에서 만들 수 없다).
    TextService(ConstructionKey key, const TextServiceDesc& desc) noexcept;
    ~TextService() noexcept override;

    // 언어를 culture로 바꾼다(8.3절 "SetCulture 순서"). 루트에서 언어 폴더를 찾아 사슬 순서로
    // 고르고 폴더마다 ReadCultureCatalog로 읽어 새 문맥(새 revision)을 게시한 뒤
    // OnTextRevisionChanged를 부른다. 읽기 진단은 로그로 남긴다. 같은 언어로 다시 불러도 다시 읽어
    // 게시한다. 맞는 폴더가 없으면 확장형의 언어가 원문 언어(en — und 포함)일 때만 원문 문맥이다.
    // 확장형의 언어가 원문 언어가 아니면 그 언어의 번역 누락 진단(8.7절)을 문맥에 붙이고 Trace
    // 카운터(TextCatalogTrace.h)를 그 언어의 누계로 맞춘다. 원문 언어(폴더 있는 en-GB 포함)는
    // 진단하지 않고 카운터를 0으로 맞춘다.
    // 정규화 표기가 아니거나 태그가 아니거나 CLDR 표에 없는 언어의 폴더는 Warning을 남기고 뺀다.
    // 정규화 표기와 대소문자만 다른 폴더(KO, EN)는 Error 로그와 함께 InvalidArgument다(대소문자를
    // 가리지 않는 파일 시스템에서는 그 폴더가 읽히므로 건너뛸 수 없다).
    // pseudo 언어(IsPseudoCulture — pseudo·en-XA, 8.5절)는 폴더를 찾거나 읽지 않고 빈 사슬의 pseudo
    // 문맥을 게시한다(원문 언어처럼 진단하지 않고 카운터를 0으로 맞춘다).
    // 쿠킹 방식(desc.cookedFolder)은 폴더 대신 `<cookedFolder>/<태그>.textcat` 파일을 같은 규칙으로
    // 가르고(원문 언어 파일은 사슬에 넣지 않는다, 파일 수 상한 MaxCookedTextCatalogFiles) 사슬
    // 단계마다 CatalogSnapshot::FromBinary로 읽는다. 읽기 실패(목록 뒤 사라짐 IoError — 처음 언어
    // 고르기가 없는 언어로 넘어가지 않게, 크기 상한 MaxCatalogBinaryBytes CapacityExceeded, IO
    // 오류, FromBinary의 오류, 파일 culture가 이름 태그와 다름 CorruptData)는 Error 로그 뒤 그
    // 오류다(이전 내용으로 대신하지 않는다). 파일 거부 진단은 없다.
    // desc.cookedTexts는 그 목록의 언어에서 고른다. 파일이 없으면 IoError, 크기나 해시가 다르면
    // CorruptData이고 나머지는 위와 같다.
    //
    // 오류(실패하면 언어·문맥은 그대로이고 알리지 않는다): 빈 값·태그 문법·대소문자만 다른 폴더
    // InvalidArgument, 출시 빌드의 pseudo Unsupported, 태그가 MaxCultureTagBytes를 넘음
    // CapacityExceeded, CLDR 표에 없는 언어 Unsupported, 그 언어의 언어 폴더가 없음 NotFound, 루트
    // 하나 바로 아래 폴더가 MaxTextCatalogRootFolders를 넘음 CapacityExceeded,
    // ReadCultureCatalog·SelectCultureFolders·TextContextSnapshot::Create의 오류 (같은 키 다른 원문
    // AlreadyExists, IO 오류, catalog 한도 CapacityExceeded, 할당 실패).
    Result<void> SetCulture(StringView culture) noexcept;

    // 화면 언어와 서식 언어를 함께 정하고 한 번만 게시한다(8.8절 LZ10c — 처음 언어 고르기가 쓴다).
    // SetCulture(culture)는 사용자가 고른 서식 언어를 지키고, OS에서 온 서식 언어는 버려 화면
    // 언어를 따르게 한다. 오류(실패하면 둘 다 그대로): SetCulture의 오류, 서식 언어의 태그 문법·
    // pseudo InvalidArgument, CLDR 표에 없는 서식 언어 Unsupported, 너무 긴 태그 CapacityExceeded.
    Result<void> SetCultures(const TextCultureSelection& selection) noexcept;

    // 서식 언어(숫자·날짜·통화 표기)를 화면 언어와 따로 정한다(8.8절 — UE SetCurrentLocale). 빈
    // 값이면 화면 언어를 따른다. 번역 파일을 다시 읽지 않고 새 문맥(새 revision)을 게시한 뒤
    // OnTextRevisionChanged를 부른다. 표기하는 언어(FormatCulture())가 그대로면 게시하지 않고 고른
    // 것만 기억한다(ko를 따르는 중에 "ko"를 고르면 다음 SetCulture가 ko 표기를 지킨다). 빈 값은
    // 고른 것이 아니므로 화면 언어 설정이 바뀌면 서식 언어 설정을 다시 본다. 그 언어의 번역은
    // 없어도 되고,
    // CLDR 숫자 데이터가 없는 언어는 SetCulture처럼 경고 뒤 root 표기다. 게임 스레드에서 부른다.
    //
    // 사용 예(옵션 화면의 지역 서식):
    //   if (auto changed = service.SetFormatCulture("de"); !changed) { ... }
    //
    // 오류(실패하면 그대로): SetCultures의 서식 언어 오류, TextContextSnapshot::Create의 오류.
    Result<void> SetFormatCulture(StringView formatCulture) noexcept;

    // 지금 표기를 정하는 언어의 정규화 표기다(따로 고르지 않았으면 화면 언어, 그 화면 언어가
    // pseudo면 원문 언어). 다음 게시까지 유효하다. 게임 스레드에서 부른다.
    StringView FormatCulture() const noexcept;

    // SetCulture(culture)가 고를 번역이 있는지다(언어 폴더나 쿠킹한 문구, 또는 원문 언어 — 파일
    // 내용은 읽지 않는다). 게임 스레드에서 부른다.
    //
    // 사용 예(언어 고르기 화면):
    //   auto translated = service.HasTranslation("ko");
    //
    // 오류: 태그 문법 InvalidArgument, CLDR 표에 없는 언어 Unsupported, LocalizedCultures의 오류.
    Result<bool> HasTranslation(StringView culture) const noexcept;

    // 지금 언어의 정규화 표기다(요청한 태그 — 고른 폴더가 아니다. 처음은 "en"). 다음 SetCulture
    // 성공까지 유효하다.
    StringView Culture() const noexcept;

    // 번역이 있는 언어 목록이다(Docs/Design/Localization 8.4절 LZ5e1 — UE
    // FTextLocalizationManager::GetLocalizedCultureNames). 개발 방식은 루트들의 언어 폴더, 쿠킹
    // 방식은 `<cookedFolder>/<태그>.textcat` 파일이나 cookedTexts의 언어다. 원문 언어(en — 변형
    // 아님)는 넣지 않고, 바이트 순으로 정렬하며 여러 루트의 같은 언어는 한 번이다. out을 먼저
    // 비운다. 태그가 아닌 폴더·파일은 SetCulture처럼 Warning 뒤 뺀다. 게임 스레드에서
    // 부른다(SetCulture와 같다).
    //
    // 사용 예(미리보기 언어 후보):
    //   Array<CultureTag> cultures(allocator);
    //   if (auto listed = preview.LocalizedCultures(cultures); !listed) { ... }
    //
    // 오류(실패하면 out은 비어 있다): 대소문자만 다른 폴더 InvalidArgument, 루트 하나 바로 아래
    // 폴더나 쿠킹 catalog 파일이 상한을 넘음 CapacityExceeded, IO 오류, 할당 실패.
    Result<void> LocalizedCultures(Array<CultureTag>& out) const noexcept;

    // 지금 게시한 문맥이다(늘 유효하다). 어느 스레드에서 불러도 된다. 받은 문맥은 서비스와 다음
    // 게시보다 오래 살아도 유효하다.
    TextContextSnapshot Acquire() const noexcept override;
    // 새 문맥을 게시할 때마다(SetCulture·SetCultures·SetFormatCulture·재게시) 게임 스레드에서 그
    // 문맥의 revision으로 부른다. 등록·제거는 게임
    // 스레드에서 하고, 등록한 쪽은 서비스보다 먼저 Remove한다(delegate는 서비스가 소유한다).
    MulticastDelegate<void(uint64)>& OnTextRevisionChanged() noexcept override;

    // 루트마다 번역 파일 감시(platform::DirectoryWatcher, 하위 폴더 포함)를 연다(Docs/Design/
    // Localization 7.8·8.3절 "파일 감시와 재게시", 개발 빌드). 이벤트는 ReloadChangedFiles가
    // 모은다. 루트 폴더가 없으면 Info, 그 밖의 열기 오류는 Warning을 남기고 그 루트를 빼고
    // 성공한다(감시는 개발 편의라 시작을 막지 않는다). 오류: 출시 빌드와 쿠킹 방식 Unsupported
    // (기록하지 않는다 — 쿠킹 결과는 바뀌지 않는다), 이미 감시 중 AlreadyExists, 할당 실패.
    Result<void> StartWatching() noexcept;

    // 파일 변경 하나(경로는 루트 기준)를 본다. 지금 언어 사슬(BuildCultureChain)의 언어 부분 태그
    // 폴더(ko-KR이면 ko·ko-KR·ko-KP, nb면 nb·no — 부모가 다른 언어인 CLDR parentLocales)나 원문
    // 언어 폴더(en…) 바로 아래 .json5 파일, 루트 바로 아래 그 언어 폴더 자체, 그 언어 폴더의
    // Meta 하위 폴더(메타데이터 — TextCatalogMetadataFolder)·Assets 하위 폴더(에셋 문구 —
    // TextCatalogAssetsFolder, 둘 다 대소문자 무시) 자체와 그 바로 아래 .json5 파일,
    // Overflow·RootRemoved면 재게시 대기를 표시한다(Renamed는 두 경로 모두 본다). 코드 문구
    // 등록부의 소유자(FillCodeTextRegistry)면 원문 언어 폴더(en — 변형 아님) 자체·그 바로 아래
    // .json5 변경과 Overflow·RootRemoved에 등록부 다시 채우기 대기도 표시한다(en/Meta·en/Assets는
    // 등록부에 없으므로 아니다). 폴더 이름은 ASCII
    // 대소문자를 가리지 않는다. 시험은 이것으로 이벤트를 직접 넣는다. 쿠킹 방식은 아무것도 하지
    // 않는다.
    void NoteFileChange(const platform::DirectoryChange& change) noexcept;

    // 열린 감시를 모두 Poll해 NoteFileChange로 넘긴다. 등록부 다시 채우기 대기가 있으면 먼저
    // FillCodeTextRegistry를 부른다(실패는 그 함수의 Error 로그만 — 반환값에 넣지 않고 이전
    // 등록부가 그대로다). 재게시 대기가 있으면 지우고 지금 언어를 SetCulture처럼 다시 읽어 새
    // revision으로 게시한다(재게시했으면 참 — 다시 채우기만으로는 참이 아니지만 원문 파일 변경은
    // 재게시도 부른다). Poll 오류는 Warning(감시는 계속), 루트가 지워지면 그 감시를 닫고
    // Warning이다. 오류: 다시 읽기의 SetCulture 오류(지금 문맥은 그대로, Error 로그 — 다음 관련
    // 변경 때 다시 읽는다).
    Result<bool> ReloadChangedFiles() noexcept;

    // 설정 문맥의 sync 지점(엔진 프레임 sync — ConfigContext::AddSyncHook)마다
    // ReloadChangedFiles를 부른다. config는 서비스보다 오래 살아야 하고, 서비스 파괴 때 hook을
    // 뺀다(설정 문맥의 소유 스레드에서, sync hook·리스너 밖에서 파괴한다 — hook을 뺄 수 없으면
    // Fatal). 오류: 이미 걸었으면 AlreadyExists, AddSyncHook의 오류(다른 스레드 WrongThread 등).
    Result<void> ReloadAtConfigSync(config::ConfigContext& config) noexcept;

    // 콘솔 이름이 names의 둘인 문자열 사용자 설정을 따른다(Docs/Design/Localization 8.3절 "설정
    // 따르기", LZ3f2·LZ5e5a1·LZ10c — UE 에디터 언어 설정을 바꾸면 바로 적용되는 것과 같다). 게임
    // 호스트는 CultureSettingName·FormatCultureSettingName, Strata 에디터 UI는 에디터 설정
    // internationalization.editor_culture·editor_format_culture다. 지금 값을 기억하고 config의
    // OnSynced를 구독해, Sync 뒤 값이 기억한 값과 다르면 Info 로그 뒤 다시 고른다(설정 struct
    // 필드는 Sync 변경 목록에 struct 단위로만 들어오므로 값을 비교한다).
    //
    // - 화면 언어 설정이 바뀌면 ApplyStartupCulture와 같은 규칙이다(명령줄 없이 설정 →
    //   OS(useOsLanguages일 때) → 원문). 이미 고른 서식 언어(명령줄·설정·SetFormatCulture)는
    //   지킨다.
    // - 서식 언어 설정만 바뀌면 화면 언어는 그대로 두고 서식 언어만 바꾼다. 비우면 OS 지역
    //   서식(8.8절 순서 4–6), 쓸 수 없는 값이면 Warning 뒤 비운 것과 같다.
    //
    // 고르기 실패는 Error를 남기고 지금 언어가 그대로다. 적용하지 못한 서식 언어 설정은 다음에
    // 무엇이든 바뀐 Sync에서 다시 고른다. 출시 빌드에서도 쓴다. config는 서비스보다 오래 살아야
    // 하고, 서비스 파괴 때 구독을 뗀다(설정 문맥의 소유 스레드에서, Sync 리스너 밖에서
    // 파괴한다 — 뗄 수 없으면 Fatal). 설정 문맥의 소유 스레드에서 부른다.
    //
    // 오류: 이미 걸었으면 AlreadyExists, 두 이름의 오류(ReadCultureSetting(config, name)과 같다 —
    // 빈 이름 InvalidArgument, 등록되지 않은 이름 NotFound, 문자열이 아닌 설정 TypeMismatch, 다른
    // 스레드 WrongThread), 이름·값 복사의 String 오류(할당 실패 등).
    //
    // 사용 예(호스트 — StartHostTextService가 desc.config와 두 설정 이름으로 부른다):
    //   auto followed = service.FollowCultureSettings(settings, names);
    //   if (!followed) { ... }
    Result<void> FollowCultureSettings(config::ConfigContext& config,
                                       const TextCultureSettings& names) noexcept;

    // 루트의 원문 언어 파일(ReadSourceTexts — 서비스의 파일 기억)로 코드 문구 등록부
    // (SetCodeTextRegistry)를 통째 채운다(Docs/Design/Localization 7.3절 "코드 문구 등록부
    // 채우기", LZ3h4 — 저장된 CodeLiteral이 지금 원문을 보인다). 읽기 진단은 SetCulture와 같은
    // 형식으로 로그에 남긴다(en 파일 거부는 OnFileRejected로 알리지 않는다 — 화면 알림은 언어 읽기
    // 몫이다). 원문 언어 파일이 하나도 없으면(루트·en 폴더 없음) Info 로그 뒤 등록부를 비운다
    // (채우지 않은 상태 — 저장된 CodeLiteral의 못 찾음이 Warning). 처음 부른 서비스가 등록부의
    // 소유자다(프로세스에 하나 — 소유 검사는 이 함수만 한다. SetCodeTextRegistry를 직접 부르는
    // 쪽은 시험뿐이다): 감시 중
    // 원문 언어 폴더(en) 바로 아래 번역 파일·그 폴더 자체의 변경이나 Overflow·RootRemoved를 보면
    // ReloadChangedFiles가 언어 재게시 전에 다시 채우고, 파괴될 때 ClearCodeTextRegistry로 비운다.
    // 이미 읽은 CodeLiteral 값은 그대로이고 다음 읽기부터 새 원문이다. 게임 스레드에서 부른다.
    // 쿠킹 방식은 `<cookedFolder>/en.textcat`(원문 언어 catalog)을 SetCodeTextRegistryFromCatalog로
    // 넣는다(cookedTexts면 그 목록의 `en` 파일을 대조해 넣는다): 파일이나 행이 없으면 Info 로그 뒤
    // 등록부를 비우고(채우지 않은 상태), 그 밖의 실패(크기 상한 CapacityExceeded, IO 오류, 파일
    // 오류, 키 표 없음 InvalidArgument)는 Error 로그 뒤 그 오류이고 등록부는 그대로다.
    //
    // 오류: 다른 서비스가 소유 중 AlreadyRegistered(로그 없음, 등록부 그대로). 그 밖의 실패
    // (ReadSourceTexts의 AlreadyExists·IO 오류, 등록부 검사 InvalidArgument 등)는 Error 로그를
    // 남기고 등록부는 그대로다 — 소유는 유지한다(원문 파일을 고치면 다음 변경에서 다시 채운다).
    //
    // 사용 예(호스트 — StartHostTextService가 fillsCodeTextRegistry면 부른다):
    //   if (auto filled = service.FillCodeTextRegistry();
    //       !filled && filled.Error() == ErrorCode::AlreadyRegistered) { ... }
    Result<void> FillCodeTextRegistry() noexcept;

    // 게시한 읽기의 파일 거부 진단(TextCatalogDiagnostic::fileRejected — 크기·문법·파일 머리)마다
    // 게시 뒤 게임 스레드에서 부른다(SetCulture·재게시 모두, 같은 진단은 사슬 단계가 여럿이어도
    // 한 번). 화면 알림 원천이다. 진단은 호출 동안만 유효하다. 등록한 쪽은 서비스보다 먼저
    // Remove한다. 등록 전의 거부(처음 언어 고르기)는 FileRejections로 본다.
    MulticastDelegate<void(const TextCatalogDiagnostic&)>& OnFileRejected() noexcept;

    // 지금 게시한 문맥을 만든 읽기의 파일 거부 진단이다(없으면 빈 목록). 다음 게시까지 유효하다.
    // 게임 스레드에서 부른다. 시작 뒤 리스너를 단 호스트가 이미 난 거부를 알리는 데 쓴다.
    Span<const TextCatalogDiagnostic> FileRejections() const noexcept;

private:
    // 지금 고른 언어다. 태그는 정규화했고 format이 비면 화면 언어를 따른다(뜻은
    // TextCultureSelection과 같다).
    struct ActiveCultures {
        CultureTag culture;
        bool cultureIsDefault = true;
        CultureTag format;
        bool formatIsDefault = false;
    };

    // 따르는 설정 하나다: 콘솔 이름, 마지막으로 본 값, 그 값을 기억하는지(LZ5e5a1 — 기억 실패 뒤엔
    // 비교 없이 고른다).
    struct FollowedSetting {
        explicit FollowedSetting(Allocator& allocator) noexcept
            : name(allocator), value(allocator) {
        }

        String name;
        String value;
        bool remembered = false;
    };

    static void OnConfigSync(void* context, config::ConfigContext& config) noexcept;
    // FollowCultureSettings의 OnSynced 리스너다.
    void OnSettingsSynced(const config::SyncChanges& changes) noexcept;
    // 따를 설정의 이름과 지금 값을 기억한다.
    static Result<void> RememberSetting(const config::ConfigContext& config, StringView name,
                                        FollowedSetting& setting) noexcept;
    // Sync 뒤 값을 value에 읽고 기억을 고친다. 값이 바뀌었으면 참이다(읽지 못하면 Error 로그 뒤
    // 거짓).
    bool RefreshSetting(FollowedSetting& setting, StringView& value) const noexcept;
    // 서식 언어 설정만 바뀌었을 때 value(빈 값이면 비움)로 서식 언어를 바꾼다. 적용하지 못했으면
    // Error 로그 뒤 거짓이다.
    bool ApplyFormatSetting(StringView value) noexcept;
    // 서식 언어만 바꿔 게시한다(표기하는 언어가 그대로면 게시하지 않는다).
    Result<void> ApplyFormatCulture(StringView formatCulture, bool isDefault) noexcept;
    // path(루트 기준)가 지금 언어나 원문 언어의 번역 파일·언어 폴더이거나 그 Meta·Assets 하위
    // 폴더·그 바로 아래 번역 파일인지다.
    bool IsWatchedPath(StringView path) const noexcept;
    // path(루트 기준)가 원문 언어 폴더(en — 변형 아님) 자체나 그 바로 아래 번역 파일인지다.
    static bool IsSourceTextPath(StringView path) noexcept;
    Result<void> FindCultureFolders(Array<CultureTag>& folders) const noexcept;
    Result<void> FindRootFolders(StringView root, Array<CultureTag>& folders) const noexcept;
    // 쿠킹 방식의 언어 찾기다(cookedFolder_ 바로 아래 `<태그>.textcat`).
    Result<void> FindCookedCultures(Array<CultureTag>& cultures) const noexcept;
    // culture의 쿠킹한 catalog 경로다(`<cookedFolder_>/<태그>.textcat`).
    Result<String> CookedCatalogPath(StringView culture) const noexcept;
    // 쿠킹 방식인지다(cookedFolder나 cookedTexts).
    bool ReadsCooked() const noexcept;
    // desc.cookedTexts를 검사해 cookedTexts_에 복사한다(Create가 부른다).
    Result<void> CopyCookedTexts(Span<const CookedTextFile> texts) noexcept;
    // culture의 쿠킹한 파일을 bytes로 읽고 그 경로를 path에 쓴다. cookedTexts면 크기와 해시를
    // 대조한다. 폴더에 파일이 없거나 목록에 행이 없으면 거짓이다.
    Result<bool> ReadCookedFile(StringView culture, String& path,
                                Array<uint8>& bytes) const noexcept;
    // culture의 쿠킹한 catalog를 읽는다(실패는 Error 로그 뒤 그 오류).
    Result<CatalogSnapshot> ReadCookedCatalog(const CultureTag& culture) const noexcept;
    // 쿠킹 방식의 FillCodeTextRegistry 몸통이다(소유는 이미 정했다).
    Result<void> FillCookedCodeTexts() noexcept;
    SharedPtr<textcatalog::TranslationMissLog>
    FindMissLog(const CultureTag& culture) const noexcept;
    // context의 숫자가 root 표기면 그 서식 언어를 처음 볼 때 한 번 경고한다(rootNumberCultures_).
    Result<void> NoteRootNumbers(const TextContextSnapshot& context,
                                 const ActiveCultures& cultures) noexcept;
    // pseudo 언어 문맥을 만들어 게시한다(SetCultures가 부른다).
    Result<void> SetPseudoCulture(const ActiveCultures& cultures) noexcept;
    // current_를 context로 바꾼다(이전 문맥은 gate 밖에서 놓는다).
    void ReplaceContext(TextContextSnapshot context) noexcept;
    // 새 문맥을 게시한다: 문맥을 바꾸고, 번역 누락 진단을 맞추고(missLog가 없으면 카운터 0), 언어·
    // 감시 언어 목록·파일 거부를 바꾼 뒤 revision과 파일 거부를 알린다. 실패하지 않는다.
    void Publish(TextContextSnapshot context, const ActiveCultures& cultures,
                 Array<String> languages, Array<TextCatalogDiagnostic> rejections,
                 SharedPtr<textcatalog::TranslationMissLog> missLog) noexcept;

    platform::FileSystem& files_;
    TextCatalogReadMode mode_;
    Array<String> roots_;
    Array<StringView> rootViews_;
    // cookedTexts의 사본 한 행이다.
    struct CookedText {
        CultureTag culture;
        String path;
        uint64 bytes = 0;
        ContentHash hash{};
    };

    // 쿠킹한 catalog 폴더와 매니페스트가 묶은 파일이다(둘 다 비어 있으면 JSON5 방식).
    String cookedFolder_;
    Array<CookedText> cookedTexts_;
    ActiveCultures cultures_;
    MulticastDelegate<void(uint64)> changed_;
    mutable platform::Mutex gate_;
    TextContextSnapshot current_;
    // 언어마다 하나인 번역 누락 진단이다(8.7절 — 언어를 오가도 같은 것을 쓴다).
    Array<SharedPtr<textcatalog::TranslationMissLog>> missLogs_;
    // 지금 게시한 언어의 진단이다(원문 언어면 비어 있다).
    SharedPtr<textcatalog::TranslationMissLog> activeMissLog_;
    // 숫자가 root 표기라고 이미 알린 culture 태그다(Docs/Design/Localization 5.6절 "LZ4b 구현
    // 규칙" — 태그마다 처음 게시할 때 한 번).
    Array<CultureTag> rootNumberCultures_;
    // 지금 언어 사슬의 언어 부분 태그(겹치지 않게)다(처음은 비어 있다 — 원문 언어 폴더는 늘
    // 본다). 감시 이벤트의 관련 판정에 쓴다.
    Array<String> languages_;
    // 지금 게시한 읽기의 파일 거부 진단이다.
    Array<TextCatalogDiagnostic> rejections_;
    // 파일마다 마지막으로 받은 내용이다(파일 거부 때 이전 내용을 읽는다).
    TextCatalogFileMemory memory_;
    MulticastDelegate<void(const TextCatalogDiagnostic&)> rejected_;
    // roots_와 같은 순서의 감시다(열지 못했거나 루트가 지워졌으면 비어 있다).
    Array<UniquePtr<platform::DirectoryWatcher>> watchers_;
    bool watching_ = false;
    bool reloadPending_ = false;
    // 코드 문구 등록부의 소유자인지(FillCodeTextRegistry)와 다시 채울 원문 파일 변경이 있는지다.
    bool ownsCodeTexts_ = false;
    bool codeTextsPending_ = false;
    // ReloadAtConfigSync로 hook을 건 설정 문맥이다.
    config::ConfigContext* syncConfig_ = nullptr;
    // FollowCultureSettings로 구독한 설정 문맥과 그 구독, 따르는 두 설정, OS 값을 쓰는 법이다.
    config::ConfigContext* settingConfig_ = nullptr;
    DelegateHandle settingHandle_{};
    FollowedSetting cultureSetting_;
    FollowedSetting formatSetting_;
    bool settingUsesOs_ = false;
    OsFormatCultureUse settingOsFormats_ = OsFormatCultureUse::Translated;
};

} // namespace rocks
