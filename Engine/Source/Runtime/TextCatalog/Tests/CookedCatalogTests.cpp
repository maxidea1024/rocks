#include "TextServiceTestSupport.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/FileRead.h>
#include <Localization/CatalogBinary.h>
#include <Localization/CodeTextRegistry.h>

using namespace rocks;
namespace cooked_catalog_tests_file {

using namespace rocks::textcatalogtest;

// TextService가 쿠킹한 이진 catalog 폴더를 읽는 시험이다(Docs/Design/Localization 7.6절 "LZ5b1c
// 구현 규칙").

constexpr const char* ReadFailedTemplate = "Cooked catalog '{File}' could not be read ({Error})";
constexpr const char* NotTagTemplate =
    "Cooked catalog '{File}' in '{Folder}' is not named after a culture tag ({Error}); it is "
    "skipped";
constexpr const char* NotCanonicalTemplate =
    "Cooked catalog '{File}' in '{Folder}' is not named in canonical form (expected "
    "'{Expected}'); it is skipped";
constexpr const char* OutsideTablesTemplate =
    "Cooked catalog '{File}' in '{Folder}' names a culture outside the CLDR tables; it is skipped";
constexpr const char* CaseOnlyTemplate =
    "Cooked catalog '{File}' in '{Folder}' differs from the culture tag '{Expected}' only in "
    "letter case; rename the file to the tag";
constexpr const char* TooManyTemplate =
    "Cooked catalog folder '{Folder}' has {Count} catalogs, more than the limit {Limit}";
constexpr const char* FillFailedTemplate =
    "The code text registry could not be filled from the cooked source catalog ({Error}); saved "
    "code texts show their stored source";
constexpr const char* NoSourceTemplate =
    "No cooked source catalog was found; the code text registry stays empty";
constexpr const char* NoFolderTemplate =
    "Cooked catalog folder '{Folder}' was not found; only the source culture is available";
constexpr const char* UnloadedCodeTextTemplate =
    "Code text '{Key}' was read before the source-language data was loaded; showing the source "
    "stored with the value";
constexpr const char* RemovedCodeTextTemplate =
    "Code text '{Key}' is not in the code text registry (removed from code?); showing the source "
    "stored with the value";

// 이름이 /de.textcat으로 끝나는 파일의 열기를 NotFound로 바꾸는 전달 파일 시스템이다(목록에는
// 있지만 읽을 때 사라진 파일).
class CookedHookFileSystem final : public platform::FileSystem {
public:
    platform::FileStatus Open(const char* path, usize pathBytes, platform::FileOpenMode mode,
                              platform::FileHandle*& out) noexcept override {
        if (StringView(path, pathBytes).EndsWith("/de.textcat", StringComparison::CaseSensitive)) {
            return platform::FileStatus{platform::FileCode::NotFound};
        }

        return inner.Open(path, pathBytes, mode, out);
    }

    platform::FileStatus FileExists(const char* path, usize pathBytes,
                                    bool& exists) noexcept override {
        return inner.FileExists(path, pathBytes, exists);
    }

    platform::FileStatus Delete(const char* path, usize pathBytes) noexcept override {
        return inner.Delete(path, pathBytes);
    }

    platform::FileStatus Stat(const char* path, usize pathBytes,
                              platform::FileInfo& info) noexcept override {
        return inner.Stat(path, pathBytes, info);
    }

    platform::FileStatus DirectoryExists(const char* path, usize pathBytes,
                                         bool& exists) noexcept override {
        return inner.DirectoryExists(path, pathBytes, exists);
    }

    platform::FileStatus EnumerateDirectory(const char* path, usize pathBytes,
                                            platform::DirectoryVisitor visitor,
                                            void* context) noexcept override {
        return inner.EnumerateDirectory(path, pathBytes, visitor, context);
    }

    platform::FileSystem& inner = platform::PhysicalFileSystem();
};

// 파일 거부 알림 수를 센다(쿠킹 방식은 알리지 않는다).
struct RejectionCounter {
    explicit RejectionCounter(TextService& watched) noexcept : service(watched) {
        auto added = service.OnFileRejected().TryAddLambda(
            [this](const TextCatalogDiagnostic&) noexcept { ++rejected; });
        if (!added) {
            platform::Fatal("The test rejection listener could not be added");
        }

        handle = added.Value();
    }

    ~RejectionCounter() noexcept {
        service.OnFileRejected().Remove(handle);
    }

    TextService& service;
    DelegateHandle handle;
    uint32 rejected = 0;
};

// key 코드 문구의 번역 항목이다(revision은 source에서).
CatalogEntry CodeEntry(StringView key, StringView source, StringView translation) noexcept {
    return {CodeKeyTextId(key), CodeTextSourceRevision(source), translation};
}

// entries로 culture catalog를 만들어 이진으로 쓴다. sourceCatalog면 codeKeys로 키 표를 쓴다(원문
// 언어 catalog). 만들 수 없으면 Fatal이다.
Array<uint8> CookedBytes(StringView culture, Span<const CatalogEntry> entries,
                         bool sourceCatalog = false,
                         Span<const StringView> codeKeys = {}) noexcept {
    auto made = CatalogSnapshot::Create(culture, 1, entries);
    if (!made) {
        platform::Fatal("The cooked test catalog could not be created");
    }

    Array<uint8> bytes(TextAllocator());
    auto written = sourceCatalog ? WriteCatalogBinary(made.Value(), codeKeys, bytes)
                                 : WriteCatalogBinary(made.Value(), bytes);
    if (!written) {
        platform::Fatal("The cooked test catalog could not be written");
    }

    return bytes;
}

bool WriteBytes(const CatalogScratchDirectory& folder, StringView relative,
                const Array<uint8>& bytes) noexcept {
    return folder.Write(relative,
                        StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
}

// 시험 폴더 아래 relative 폴더를 쿠킹한 catalog 폴더로 쓰는 서비스다. 만들 수 없으면 Fatal이다.
UniquePtr<TextService> MakeCookedService(StringView cookedFolder) noexcept {
    TextServiceDesc desc;
    desc.cookedFolder = cookedFolder;
    auto created = TextService::Create(desc);
    if (!created) {
        platform::Fatal("The cooked test text service could not be created");
    }

    return Move(created.Value());
}

// fr(복사·붙여넣기)·fr-CA(복사만)와 원문 언어 catalog(복사 — 다른 원문)를 Cooked 폴더에 쓴다.
bool WriteFrench(const CatalogScratchDirectory& folder) noexcept {
    const CatalogEntry french[] = {CodeEntry("Edit.Copy", "Copy", "Copier"),
                                   CodeEntry("Edit.Paste", "Paste", "Coller")};
    const CatalogEntry canadian[] = {CodeEntry("Edit.Copy", "Copy", "Copier (CA)")};
    const CatalogEntry source[] = {CodeEntry("Edit.Copy", "Copy (cooked)", "Copy (cooked)")};
    const StringView sourceKeys[] = {"Edit.Copy"};
    return folder.MakeFolders("Cooked") &&
           WriteBytes(folder, "Cooked/fr.textcat",
                      CookedBytes("fr", Span<const CatalogEntry>(french))) &&
           WriteBytes(folder, "Cooked/fr-CA.textcat",
                      CookedBytes("fr-CA", Span<const CatalogEntry>(canadian))) &&
           WriteBytes(folder, "Cooked/en.textcat",
                      CookedBytes("en", Span<const CatalogEntry>(source), true,
                                  Span<const StringView>(sourceKeys)));
}

// 사슬 순(fr-CA 다음 fr)으로 번역을 보이고, 원문 언어 catalog는 사슬에 넣지 않는다.
TEST(CookedCatalog_SetCultureReadsTheChain) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteFrench(folder));
    REQUIRE(folder.Write("Cooked/fr.json5", "{}"));
    const String cooked = CatalogRootPath(folder, "Cooked");
    UniquePtr<TextService> service = MakeCookedService(cooked.View());
    RejectionCounter rejections(*service);

    REQUIRE(service->SetCulture("fr-CA"));
    CHECK(service->Culture() == "fr-CA");
    const TextContextSnapshot canadian = service->Acquire();
    REQUIRE(canadian.Chain().Size() == 2);
    CHECK(canadian.Chain()[0].Culture() == "fr-CA");
    CHECK(canadian.Chain()[1].Culture() == "fr");
    CHECK(ShowWith(canadian, "Edit.Copy", "Copy").View() == "Copier (CA)");
    CHECK(ShowWith(canadian, "Edit.Paste", "Paste").View() == "Coller");
    CHECK(service->FileRejections().IsEmpty());

    // 다시 고르면 새 revision으로 다시 읽는다.
    REQUIRE(service->SetCulture("fr"));
    const TextContextSnapshot french = service->Acquire();
    REQUIRE(french.Chain().Size() == 1);
    CHECK(french.Revision() != canadian.Revision());
    CHECK(french.Chain()[0].Revision() != canadian.Chain()[1].Revision());
    CHECK(ShowWith(french, "Edit.Copy", "Copy").View() == "Copier");

    // 원문 언어는 catalog 없이 원문이다(en.textcat은 등록부 전용).
    REQUIRE(service->SetCulture("en"));
    CHECK(service->Acquire().Chain().IsEmpty());
    CHECK(ShowWith(service->Acquire(), "Edit.Copy", "Copy").View() == "Copy");
    CHECK(service->SetCulture("de").Error() == ErrorCode::NotFound);
    CHECK(service->Culture() == "en");
    CHECK(logs.Count(LogLevel::Error, ReadFailedTemplate) == 0);
    CHECK(logs.Count(LogLevel::Warning, NoFolderTemplate) == 0);
    CHECK(!logs.capture.overflowed);
    CHECK(rejections.rejected == 0);

    // 구분자로 끝나는 폴더도 같은 파일을 읽는다.
    String separated(TextAllocator());
    REQUIRE(separated.TryAssign(cooked.View()) && separated.TryAppend("/"));
    UniquePtr<TextService> slashed = MakeCookedService(separated.View());
    REQUIRE(slashed->SetCulture("fr-CA"));
    CHECK(ShowWith(slashed->Acquire(), "Edit.Copy", "Copy").View() == "Copier (CA)");

    // 폴더가 없으면 Warning 뒤 원문 언어만 고를 수 있다.
    const String missing = CatalogRootPath(folder, "Missing");
    UniquePtr<TextService> empty = MakeCookedService(missing.View());
    CHECK(empty->SetCulture("fr").Error() == ErrorCode::NotFound);
    CHECK(empty->Culture() == "en");
    CHECK(logs.Count(LogLevel::Warning, NoFolderTemplate) == 1);
}

// 쿠킹 방식의 번역 언어 목록은 catalog 파일의 언어다(8.4절 LZ5e1 — 원문 en.textcat과 catalog가
// 아닌 파일은 빠진다).
TEST(CookedCatalog_LocalizedCultures) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteFrench(folder));
    REQUIRE(folder.Write("Cooked/de.json5", "{}"));
    const String cooked = CatalogRootPath(folder, "Cooked");
    UniquePtr<TextService> service = MakeCookedService(cooked.View());

    Array<CultureTag> cultures(TextAllocator());
    REQUIRE(service->LocalizedCultures(cultures));
    REQUIRE(cultures.Size() == 2);
    CHECK(cultures[0].View() == "fr");
    CHECK(cultures[1].View() == "fr-CA");
}

// 손상·판·culture 불일치 파일은 SetCulture 실패이고 언어·문맥은 그대로다(이전 내용이나 원문으로
// 대신하지 않는다).
TEST(CookedCatalog_DamagedFilesFailTheCultureChange) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteFrench(folder));
    const String cooked = CatalogRootPath(folder, "Cooked");
    UniquePtr<TextService> service = MakeCookedService(cooked.View());
    REQUIRE(service->SetCulture("fr"));
    const uint64 revision = service->Acquire().Revision();

    const CatalogEntry french[] = {CodeEntry("Edit.Copy", "Copy", "Copier")};
    Array<uint8> damaged = CookedBytes("fr", Span<const CatalogEntry>(french));
    damaged[damaged.Size() - 1] ^= 1;
    REQUIRE(WriteBytes(folder, "Cooked/fr.textcat", damaged));
    CHECK(service->SetCulture("fr").Error() == ErrorCode::CorruptData);

    Array<uint8> future = CookedBytes("fr", Span<const CatalogEntry>(french));
    future[4] = static_cast<uint8>(CatalogBinaryVersion + 1);
    REQUIRE(WriteBytes(folder, "Cooked/fr.textcat", future));
    CHECK(service->SetCulture("fr").Error() == ErrorCode::Unsupported);

    // 파일 이름과 다른 언어의 catalog다.
    REQUIRE(WriteBytes(folder, "Cooked/fr.textcat",
                       CookedBytes("de", Span<const CatalogEntry>(french))));
    CHECK(service->SetCulture("fr").Error() == ErrorCode::CorruptData);
    CHECK(logs.Count(LogLevel::Error, ReadFailedTemplate) == 3);

    CHECK(service->Culture() == "fr");
    CHECK(service->Acquire().Revision() == revision);
    CHECK(ShowWith(service->Acquire(), "Edit.Paste", "Paste").View() == "Coller");
    CHECK(service->FileRejections().IsEmpty());

    // 목록에 있던 파일이 읽을 때 없으면 NotFound("없는 언어")가 아니라 IoError다(처음 언어
    // 고르기가 다음 후보로 넘어가지 않는다).
    REQUIRE(WriteBytes(folder, "Cooked/fr.textcat",
                       CookedBytes("fr", Span<const CatalogEntry>(french))));
    REQUIRE(WriteBytes(folder, "Cooked/de.textcat",
                       CookedBytes("de", Span<const CatalogEntry>(french))));
    CookedHookFileSystem hooked;
    TextServiceDesc desc;
    desc.cookedFolder = cooked.View();
    desc.files = &hooked;
    auto created = TextService::Create(desc);
    REQUIRE(created);
    UniquePtr<TextService> racing = Move(created.Value());
    CHECK(racing->SetCulture("de").Error() == ErrorCode::IoError);
    CHECK(racing->Culture() == "en");
    CHECK(logs.Count(LogLevel::Error, ReadFailedTemplate) == 4);
}

// 파일 이름 가르기는 언어 폴더와 같은 규칙이다.
TEST(CookedCatalog_NamesFollowTheFolderRules) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteFrench(folder));
    const CatalogEntry korean[] = {CodeEntry("Edit.Copy", "Copy", "복사")};
    const Array<uint8> koreanBytes = CookedBytes("ko", Span<const CatalogEntry>(korean));
    REQUIRE(WriteBytes(folder, "Cooked/ko_KR.textcat", koreanBytes));
    REQUIRE(WriteBytes(folder, "Cooked/ko.editor.textcat", koreanBytes));
    REQUIRE(WriteBytes(folder, "Cooked/xx.textcat", koreanBytes));
    const String cooked = CatalogRootPath(folder, "Cooked");
    UniquePtr<TextService> service = MakeCookedService(cooked.View());
    CHECK(service->SetCulture("ko").Error() == ErrorCode::NotFound);
    CHECK(logs.Count(LogLevel::Warning, NotCanonicalTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, NotTagTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, OutsideTablesTemplate) == 1);
    REQUIRE(service->SetCulture("fr"));

    // 정규화 표기와 대소문자만 다른 이름은 건너뛸 수 없다.
    CatalogScratchDirectory upper;
    REQUIRE(upper.created);
    REQUIRE(upper.MakeFolders("Cooked"));
    REQUIRE(WriteBytes(upper, "Cooked/KO.textcat", koreanBytes));
    const String upperFolder = CatalogRootPath(upper, "Cooked");
    UniquePtr<TextService> cased = MakeCookedService(upperFolder.View());
    CHECK(cased->SetCulture("ko").Error() == ErrorCode::InvalidArgument);
    CHECK(cased->Culture() == "en");
    CHECK(logs.Count(LogLevel::Error, CaseOnlyTemplate) == 1);
}

// 파일 수가 MaxCookedTextCatalogFiles를 넘으면 CapacityExceeded다.
TEST(CookedCatalog_FileLimit) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteFrench(folder));
    // fr·fr-CA·en과 합쳐 한도 그대로면 읽는다(태그가 아닌 이름은 Warning).
    for (usize index = 0; index + 3 < MaxCookedTextCatalogFiles; ++index) {
        char name[48]{};
        FixedStringBuilder builder{Span<char>(name)};
        REQUIRE(builder.TryAppendFormat("Cooked/_extra{}.textcat", index));
        REQUIRE(folder.Write(builder.View(), "x"));
    }

    const String cooked = CatalogRootPath(folder, "Cooked");
    UniquePtr<TextService> service = MakeCookedService(cooked.View());
    REQUIRE(service->SetCulture("fr"));

    REQUIRE(folder.Write("Cooked/_overflow.textcat", "x"));
    CHECK(service->SetCulture("en").Error() == ErrorCode::CapacityExceeded);
    CHECK(service->Culture() == "fr");
    CHECK(logs.Count(LogLevel::Error, TooManyTemplate) == 1);
}

// 원문 언어 catalog로 등록부를 채운다. 실패하면 등록부는 그대로이고, 파일이 없으면 비운다.
TEST(CookedCatalog_FillsTheCodeTextRegistry) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteFrench(folder));
    const String cooked = CatalogRootPath(folder, "Cooked");
    UniquePtr<TextService> service = MakeCookedService(cooked.View());
    REQUIRE(service->FillCodeTextRegistry());
    CHECK(CodeTextRegistrySize() == 1);
    CHECK(RegisteredSource("Edit.Copy").View() == "Copy (cooked)");

    // 손상 파일, 키 표 없는 파일은 Error 뒤 그 오류이고 등록부는 그대로다.
    const CatalogEntry source[] = {CodeEntry("Edit.Copy", "Copy (new)", "Copy (new)")};
    const StringView sourceKeys[] = {"Edit.Copy"};
    Array<uint8> damaged = CookedBytes("en", Span<const CatalogEntry>(source), true,
                                       Span<const StringView>(sourceKeys));
    damaged[damaged.Size() - 1] ^= 1;
    REQUIRE(WriteBytes(folder, "Cooked/en.textcat", damaged));
    CHECK(service->FillCodeTextRegistry().Error() == ErrorCode::CorruptData);
    REQUIRE(WriteBytes(folder, "Cooked/en.textcat",
                       CookedBytes("en", Span<const CatalogEntry>(source))));
    CHECK(service->FillCodeTextRegistry().Error() == ErrorCode::InvalidArgument);
    // 판이 다른 파일, 다른 언어(키 표 있음)의 파일도 같다.
    Array<uint8> future = CookedBytes("en", Span<const CatalogEntry>(source), true,
                                      Span<const StringView>(sourceKeys));
    future[4] = static_cast<uint8>(CatalogBinaryVersion + 1);
    REQUIRE(WriteBytes(folder, "Cooked/en.textcat", future));
    CHECK(service->FillCodeTextRegistry().Error() == ErrorCode::Unsupported);
    REQUIRE(WriteBytes(folder, "Cooked/en.textcat",
                       CookedBytes("fr", Span<const CatalogEntry>(source), true,
                                   Span<const StringView>(sourceKeys))));
    CHECK(service->FillCodeTextRegistry().Error() == ErrorCode::CorruptData);
    CHECK(logs.Count(LogLevel::Error, FillFailedTemplate) == 4);
    CHECK(RegisteredSource("Edit.Copy").View() == "Copy (cooked)");

    REQUIRE(WriteBytes(folder, "Cooked/en.textcat",
                       CookedBytes("en", Span<const CatalogEntry>(source), true,
                                   Span<const StringView>(sourceKeys))));
    REQUIRE(service->FillCodeTextRegistry());
    CHECK(RegisteredSource("Edit.Copy").View() == "Copy (new)");

    // 파일이 없으면 Info 뒤 등록부를 비운다(채우지 않은 상태 — 못 찾은 키가 Error가 아니라
    // Warning이다).
    String path(TextAllocator());
    REQUIRE(path.TryAssign(cooked.View()) && path.TryAppend("/en.textcat"));
    REQUIRE(platform::PhysicalFileSystem().Delete(path.View().Data(), path.View().ByteCount()));
    REQUIRE(service->FillCodeTextRegistry());
    CHECK(CodeTextRegistrySize() == 0);
    CHECK(logs.Count(LogLevel::Info, NoSourceTemplate) == 1);
    auto unloaded = Text::CodeLiteral("CookedTest.Unloaded", "Stored");
    REQUIRE(unloaded);
    CHECK(logs.Count(LogLevel::Warning, UnloadedCodeTextTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, RemovedCodeTextTemplate) == 0);
}

// roots와 함께 주면 Create가 거부하고, 쿠킹 방식은 감시하지 않는다.
TEST(CookedCatalog_DoesNotMixSourcesOrWatch) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteFrench(folder));
    const String cooked = CatalogRootPath(folder, "Cooked");
    const StringView roots[] = {cooked.View()};
    TextServiceDesc mixed;
    mixed.roots = Span<const StringView>(roots);
    mixed.cookedFolder = cooked.View();
    auto rejected = TextService::Create(mixed);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);

    UniquePtr<TextService> service = MakeCookedService(cooked.View());
    REQUIRE(service->SetCulture("fr"));
    // 출시 빌드는 방식과 상관없이 Unsupported다. 개발 빌드에서 이 값은 쿠킹 방식 때문이다.
    CHECK(service->StartWatching().Error() == ErrorCode::Unsupported);
    service->NoteFileChange(MakeChange(platform::DirectoryChangeKind::Overflow, ""));
    service->NoteFileChange(MakeChange(platform::DirectoryChangeKind::Modified, "fr.textcat"));
    auto reloaded = service->ReloadChangedFiles();
    REQUIRE(reloaded);
    CHECK(!reloaded.Value());
}

constexpr const char* MismatchTemplate =
    "Cooked text file '{File}' does not match the cooked manifest; it was changed after the cook";

// WriteFrench의 세 파일을 매니페스트가 묶은 목록으로 만든다. 만들 수 없으면 ready가 거짓이다.
struct ListedFrench {
    explicit ListedFrench(const CatalogScratchDirectory& folder) noexcept
        : paths{CatalogRootPath(folder, "Cooked/en.textcat"),
                CatalogRootPath(folder, "Cooked/fr.textcat"),
                CatalogRootPath(folder, "Cooked/fr-CA.textcat")} {
        const StringView cultures[] = {"en", "fr", "fr-CA"};
        ready = true;
        for (usize index = 0; index < 3; ++index) {
            Array<uint8> bytes(TextAllocator());
            bool existed = false;
            ready = ready &&
                    ReadWholeFile(platform::PhysicalFileSystem(), paths[index].View(),
                                  MaxCatalogBinaryBytes, bytes, existed) &&
                    existed;
            files[index] = {cultures[index], paths[index].View(), bytes.Size(),
                            ContentHasher::Hash(bytes.View())};
        }
    }

    String paths[3];
    CookedTextFile files[3];
    bool ready = false;
};

ErrorCode CreateErrorOf(Span<const CookedTextFile> files) noexcept {
    TextServiceDesc desc;
    desc.cookedTexts = files;
    auto created = TextService::Create(desc);
    return created ? ErrorCode::None : created.Error();
}

// 매니페스트가 묶은 목록으로 사슬·언어 목록·등록부를 읽는다. 언어는 파일 이름이 아니라 행이 정하고,
// 목록에 없는 파일은 보지 않는다. 감시하지 않는다.
TEST(CookedCatalog_ReadsTheListedTexts) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteFrench(folder));
    const CatalogEntry german[] = {CodeEntry("Edit.Copy", "Copy", "Kopieren")};
    REQUIRE(WriteBytes(folder, "Cooked/de.textcat",
                       CookedBytes("de", Span<const CatalogEntry>(german))));
    const ListedFrench listed(folder);
    REQUIRE(listed.ready);
    TextServiceDesc desc;
    desc.cookedTexts = Span<const CookedTextFile>(listed.files);
    auto created = TextService::Create(desc);
    REQUIRE(created);
    TextService& service = *created.Value();
    REQUIRE(service.SetCulture("fr-CA"));
    REQUIRE(service.Acquire().Chain().Size() == 2);
    CHECK(ShowWith(service.Acquire(), "Edit.Copy", "Copy").View() == "Copier (CA)");
    CHECK(ShowWith(service.Acquire(), "Edit.Paste", "Paste").View() == "Coller");
    CHECK(service.SetCulture("de").Error() == ErrorCode::NotFound);
    Array<CultureTag> cultures(TextAllocator());
    REQUIRE(service.LocalizedCultures(cultures));
    REQUIRE(cultures.Size() == 2);
    CHECK(cultures[0].View() == "fr" && cultures[1].View() == "fr-CA");
    REQUIRE(service.FillCodeTextRegistry());
    CHECK(RegisteredSource("Edit.Copy").View() == "Copy (cooked)");
    CHECK(service.StartWatching().Error() == ErrorCode::Unsupported);
    CHECK(logs.Count(LogLevel::Error, MismatchTemplate) == 0);

    // 원문 행이 없으면 등록부를 비우고 성공한다.
    created.Value().Reset();
    desc.cookedTexts = Span<const CookedTextFile>(listed.files + 1, 2);
    auto sourceless = TextService::Create(desc);
    REQUIRE(sourceless && sourceless.Value()->FillCodeTextRegistry());
    CHECK(CodeTextRegistrySize() == 0);
    CHECK(logs.Count(LogLevel::Info, NoSourceTemplate) == 1);
}

// 묶인 파일을 1 byte 바꾸거나, 자르거나, 늘리거나, 다른 온전한 catalog로 바꾸면 CorruptData, 없으면
// IoError다. 언어와 문맥은 그대로이고 등록부도 그대로다.
TEST(CookedCatalog_ListedTextsMustMatch) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteFrench(folder));
    const ListedFrench listed(folder);
    REQUIRE(listed.ready);
    TextServiceDesc desc;
    desc.cookedTexts = Span<const CookedTextFile>(listed.files);
    auto created = TextService::Create(desc);
    REQUIRE(created);
    TextService& service = *created.Value();
    REQUIRE(service.SetCulture("fr") && service.FillCodeTextRegistry());
    const uint64 revision = service.Acquire().Revision();

    const CatalogEntry french[] = {CodeEntry("Edit.Copy", "Copy", "Copier"),
                                   CodeEntry("Edit.Paste", "Paste", "Coller")};
    const CatalogEntry forged[] = {CodeEntry("Edit.Copy", "Copy", "Copiez"),
                                   CodeEntry("Edit.Paste", "Paste", "Coller")};
    const Array<uint8> original = CookedBytes("fr", Span<const CatalogEntry>(french));
    REQUIRE(original.Size() == listed.files[1].bytes);
    uint32 mismatches = 0;
    for (uint32 kind = 0; kind < 4; ++kind) {
        Array<uint8> changed(TextAllocator());
        REQUIRE(changed.TryAppend(original.View()));
        if (kind == 0) {
            changed[changed.Size() / 2] ^= 1;
        } else if (kind == 1) {
            REQUIRE(changed.TryResize(changed.Size() - 1));
        } else if (kind == 2) {
            REQUIRE(changed.TryPushBack(uint8{0}));
        } else {
            // 형식과 크기가 모두 맞는 다른 번역이다. 매니페스트의 해시만 잡는다.
            changed = CookedBytes("fr", Span<const CatalogEntry>(forged));
            REQUIRE(changed.Size() == original.Size());
        }

        REQUIRE(WriteBytes(folder, "Cooked/fr.textcat", changed));
        CHECK(service.SetCulture("fr").Error() == ErrorCode::CorruptData);
        CHECK(logs.Count(LogLevel::Error, MismatchTemplate) == ++mismatches);
    }

    REQUIRE(platform::PhysicalFileSystem().Delete(listed.paths[1].View().Data(),
                                                  listed.paths[1].View().ByteCount()));
    CHECK(service.SetCulture("fr").Error() == ErrorCode::IoError);
    CHECK(logs.Count(LogLevel::Error, ReadFailedTemplate) == mismatches + 1);
    CHECK(service.Culture() == "fr" && service.Acquire().Revision() == revision);

    const CatalogEntry source[] = {CodeEntry("Edit.Copy", "Copy (forged)", "Copy (forged)")};
    const StringView sourceKeys[] = {"Edit.Copy"};
    REQUIRE(WriteBytes(folder, "Cooked/en.textcat",
                       CookedBytes("en", Span<const CatalogEntry>(source), true,
                                   Span<const StringView>(sourceKeys))));
    CHECK(service.FillCodeTextRegistry().Error() == ErrorCode::CorruptData);
    CHECK(RegisteredSource("Edit.Copy").View() == "Copy (cooked)");
    REQUIRE(platform::PhysicalFileSystem().Delete(listed.paths[0].View().Data(),
                                                  listed.paths[0].View().ByteCount()));
    CHECK(service.FillCodeTextRegistry().Error() == ErrorCode::IoError);
}

// 틀린 행과 다른 소스를 함께 준 것은 Create가 거부한다.
TEST(CookedCatalog_RejectsWrongListedTexts) {
    const ContentHash hash{};
    const CookedTextFile good{"fr", "Cooked/fr.textcat", 1, hash};
    CHECK(CreateErrorOf(Span<const CookedTextFile>(&good, 1)) == ErrorCode::None);
    const CookedTextFile bad[] = {
        {"", "Cooked/fr.textcat", 1, hash},
        {"FR", "Cooked/fr.textcat", 1, hash},
        {"fr_CA", "Cooked/fr.textcat", 1, hash},
        {"not a tag", "Cooked/fr.textcat", 1, hash},
        {"xx", "Cooked/fr.textcat", 1, hash},
        {"fr", "", 1, hash},
        {"fr", "Cooked/fr.textcat", 0, hash},
        {"fr", "Cooked/fr.textcat", MaxCatalogBinaryBytes + 1, hash},
    };
    for (const CookedTextFile& row : bad) {
        CHECK(CreateErrorOf(Span<const CookedTextFile>(&row, 1)) == ErrorCode::InvalidArgument);
    }

    const CookedTextFile twice[] = {good, good};
    CHECK(CreateErrorOf(Span<const CookedTextFile>(twice)) == ErrorCode::InvalidArgument);

    const StringView roots[] = {"Content/Localization"};
    TextServiceDesc mixed;
    mixed.cookedTexts = Span<const CookedTextFile>(&good, 1);
    mixed.roots = Span<const StringView>(roots);
    CHECK(TextService::Create(mixed).Error() == ErrorCode::InvalidArgument);
    mixed.roots = {};
    mixed.cookedFolder = "Cooked";
    CHECK(TextService::Create(mixed).Error() == ErrorCode::InvalidArgument);
}

} // namespace cooked_catalog_tests_file
