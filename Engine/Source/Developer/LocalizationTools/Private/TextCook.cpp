#include <LocalizationTools/TextCook.h>

#include <Core/Algorithms.h>
#include <Core/AtomicFileWrite.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Localization/CatalogBinary.h>
#include <Localization/CodeTextId.h>
#include <Localization/TextMemory.h>

// 번역 파일에서 쿠킹한 이진 catalog를 만든다(Docs/Design/Localization 7.6절 "LZ5b2a 구현 규칙").
namespace rocks {

namespace {

// 쿠킹한 catalog 이름 끝과 원문 언어 catalog 이름이다(TextService 쿠킹 방식이 읽는 이름 — 7.6절
// "LZ5b1c 구현 규칙").
constexpr StringView TextCookExtension = ".textcat";
// 원문 언어 snapshot의 revision이다(파일에는 revision이 없다 — 0만 아니면 된다).
constexpr uint64 TextCookSnapshotRevision = 1;

// 출력 폴더가 구분자로 끝난다(ListDirectoryFiles가 그 뒤에 '/'를 붙이지 않는다).
bool TextCookFolderSeparated(StringView folder) noexcept {
    return folder.EndsWith("/", StringComparison::CaseSensitive) ||
           folder.EndsWith("\\", StringComparison::CaseSensitive);
}

// ListDirectoryFiles가 만드는 경로와 같은 꼴로 folder와 name을 잇는다.
Result<void> TextCookJoin(StringView folder, StringView name, String& out) noexcept {
    if (auto assigned = out.TryAssign(folder); !assigned) {
        return assigned;
    }

    if (!TextCookFolderSeparated(folder)) {
        if (auto appended = out.TryAppend("/"); !appended) {
            return appended;
        }
    }

    return out.TryAppend(name);
}

// 새로 만든 folder의 이름을 저장 매체에 남긴다(부모 디렉터리 동기화 — WriteFileAtomically는 folder
// 안만 동기화한다). 확인하지 못하면 notDurable에 folder를 담는다.
Result<void> TextCookSyncParent(platform::FileSystem& files, StringView folder,
                                TextCookResult& out) noexcept {
    usize end = folder.ByteCount();
    while (end > 0 && TextCookFolderSeparated(folder.SliceBytes(0, end))) {
        --end;
    }

    while (end > 0 && !TextCookFolderSeparated(folder.SliceBytes(0, end))) {
        --end;
    }

    // 구분자가 없으면 현재 작업 폴더 바로 아래다. 부모가 루트(`/`·`C:/`)일 수 있어 끝 구분자는
    // 남긴다.
    const StringView parent = end == 0 ? StringView(".") : folder.SliceBytes(0, end);
    const platform::FileStatus synced = files.SyncDirectory(parent.Data(), parent.ByteCount());
    if (synced) {
        return Result<void>::Success();
    }

    if (synced.code != platform::FileCode::NotDurable) {
        return Result<void>::Failure(FileErrorCode(synced));
    }

    String unsynced(TextAllocator());
    if (auto copied = unsynced.TryAssign(folder); !copied) {
        return copied;
    }

    return out.notDurable.TryPushBack(Move(unsynced));
}

// 두 진단이 같다(무게·파일·행·열·메시지 — 원문 파일 진단은 언어마다 다시 나온다).
bool TextCookSameDiagnostic(const TextCatalogDiagnostic& left,
                            const TextCatalogDiagnostic& right) noexcept {
    return left.severity == right.severity && left.line == right.line &&
           left.column == right.column && left.file.View() == right.file.View() &&
           left.message.View() == right.message.View();
}

// 읽기 진단을 결과에 옮긴다. 이미 담은 것과 같은 진단은 담지도 세지도 않는다.
Result<void> TextCookAbsorb(Array<TextCatalogDiagnostic>& from, usize omitted, usize errors,
                            TextCookResult& out) noexcept {
    usize repeatedErrors = 0;
    for (TextCatalogDiagnostic& diagnostic : from) {
        bool repeated = false;
        for (const TextCatalogDiagnostic& kept : out.diagnostics) {
            if (TextCookSameDiagnostic(kept, diagnostic)) {
                repeated = true;
                break;
            }
        }

        if (repeated) {
            if (diagnostic.severity == TextCatalogSeverity::Error) {
                ++repeatedErrors;
            }

            continue;
        }

        if (out.diagnostics.Size() >= MaxTextCatalogDiagnostics) {
            ++out.omittedDiagnostics;
            continue;
        }

        if (auto pushed = out.diagnostics.TryPushBack(Move(diagnostic)); !pushed) {
            return pushed;
        }
    }

    out.omittedDiagnostics += omitted;
    out.errorCount += errors - repeatedErrors;
    return Result<void>::Success();
}

// 준비의 인자 규칙(7.6절 "LZ5b2a 구현 규칙" 오류 목록 — domains는 읽기 함수가 본다)이다.
bool TextCookArgumentsValid(const TextCookDesc& desc) noexcept {
    if (desc.roots.IsEmpty()) {
        return false;
    }

    for (const StringView root : desc.roots) {
        if (root.IsEmpty()) {
            return false;
        }
    }

    for (usize index = 0; index < desc.cultures.Size(); ++index) {
        const CultureTag& culture = desc.cultures[index];
        if (culture.IsEmpty() || culture.View() == SourceCultureFolder ||
            IsPseudoCulture(culture)) {
            return false;
        }

        for (usize other = 0; other < index; ++other) {
            if (desc.cultures[other].View() == culture.View()) {
                return false;
            }
        }
    }

    return true;
}

// 원문 언어 catalog(코드 키 표)를 만든다(코드 문구가 없어도 — 빈 원문 catalog).
Result<void> TextCookSourceCatalog(const TextSourceReadResult& read,
                                   PreparedTextCatalog& out) noexcept {
    Array<CatalogEntry> entries(TextAllocator());
    Array<StringView> keys(TextAllocator());
    if (auto reserved = entries.TryReserve(read.texts.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = keys.TryReserve(read.texts.Size()); !reserved) {
        return reserved;
    }

    for (const CodeTextSource& text : read.texts) {
        CatalogEntry entry;
        entry.id = CodeKeyTextId(text.key);
        entry.sourceRevision = CodeTextSourceRevision(text.source);
        entry.translation = text.source;
        if (auto pushed = entries.TryPushBack(entry); !pushed) {
            return pushed;
        }

        if (auto pushed = keys.TryPushBack(text.key); !pushed) {
            return pushed;
        }
    }

    auto snapshot =
        CatalogSnapshot::Create(SourceCultureFolder, TextCookSnapshotRevision, entries.View());
    if (!snapshot) {
        return Result<void>::Failure(snapshot.Error());
    }

    if (auto named = out.culture.TryAssign(SourceCultureFolder); !named) {
        return named;
    }

    if (auto named = out.name.TryAssign(SourceCultureFolder); !named) {
        return named;
    }

    if (auto named = out.name.TryAppend(TextCookExtension); !named) {
        return named;
    }

    return WriteCatalogBinary(snapshot.Value(), keys.View(), out.bytes);
}

// 지난 쿠킹이 남긴 `.textcat` 가운데 이번에 쓰지 않은 것을 지운다(이름 byte 순 — 목록 순서).
Result<void> TextCookRemoveStale(platform::FileSystem& files, StringView folder,
                                 Span<const String> written, TextCookResult& out) noexcept {
    Array<String> paths(TextAllocator());
    bool exists = false;
    if (auto listed = ListDirectoryFiles(files, folder, TextCookExtension, paths, exists);
        !listed) {
        return listed;
    }

    for (String& path : paths) {
        bool kept = false;
        for (const String& current : written) {
            if (current.View() == path.View()) {
                kept = true;
                break;
            }
        }

        if (kept) {
            continue;
        }

        const platform::FileStatus removed =
            files.Delete(path.View().Data(), path.View().ByteCount());
        if (!removed && removed.code == platform::FileCode::NotFound) {
            // 목록과 지우기 사이에 사라졌다(지운 목록에 넣지 않는다).
            continue;
        }

        if (!removed) {
            return Result<void>::Failure(FileErrorCode(removed));
        }

        if (auto pushed = out.removed.TryPushBack(Move(path)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// desc의 catalog를 outputs에 만든다(진단은 out에). 인자는 이미 봤다.
Result<void> TextCookBuild(const TextCookDesc& desc, Array<PreparedTextCatalog>& outputs,
                           TextCookResult& out) noexcept {
    platform::FileSystem& files =
        desc.files != nullptr ? *desc.files : platform::PhysicalFileSystem();
    TextCatalogReadScope scope;
    scope.metadata = false;
    scope.currentOnly = true;
    scope.toolTexts = desc.toolTexts;
    scope.domains = desc.domains;

    // 원문 언어 catalog를 먼저 만든다(읽기 함수가 domains 규칙을 본다).
    if (auto reserved = outputs.TryReserve(desc.cultures.Size() + 1); !reserved) {
        return reserved;
    }

    auto sources = ReadSourceTexts(files, desc.roots, nullptr, scope);
    if (!sources) {
        return Result<void>::Failure(sources.Error());
    }

    if (auto absorbed =
            TextCookAbsorb(sources.Value().diagnostics, sources.Value().omittedDiagnostics,
                           sources.Value().errorCount, out);
        !absorbed) {
        return absorbed;
    }

    if (auto pushed = outputs.TryPushBack(PreparedTextCatalog()); !pushed) {
        return pushed;
    }

    if (auto built = TextCookSourceCatalog(sources.Value(), outputs[0]); !built) {
        return built;
    }

    // 언어는 태그 byte 순으로 읽고 쓴다(입력 순서와 상관없이 같은 진단·파일 순서).
    Array<usize> order(TextAllocator());
    if (auto sized = order.TryResize(desc.cultures.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < order.Size(); ++index) {
        order[index] = index;
    }

    algo::Sort(order.View(), [&desc](usize left, usize right) noexcept {
        return StringView::CompareBytes(desc.cultures[left].View(), desc.cultures[right].View()) <
               0;
    });

    for (const usize index : order) {
        const CultureTag& culture = desc.cultures[index];
        auto read = ReadCultureCatalog(files, desc.roots, culture, TextCatalogReadMode::Accepted,
                                       nullptr, scope);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (auto absorbed =
                TextCookAbsorb(read.Value().diagnostics, read.Value().omittedDiagnostics,
                               read.Value().errorCount, out);
            !absorbed) {
            return absorbed;
        }

        if (auto pushed = outputs.TryPushBack(PreparedTextCatalog()); !pushed) {
            return pushed;
        }

        PreparedTextCatalog& file = outputs[outputs.Size() - 1];
        if (auto named = file.culture.TryAssign(culture.View()); !named) {
            return named;
        }

        if (auto named = file.name.TryAssign(culture.View()); !named) {
            return named;
        }

        if (auto named = file.name.TryAppend(TextCookExtension); !named) {
            return named;
        }

        if (auto written = WriteCatalogBinary(read.Value().catalog, file.bytes); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

} // namespace

PreparedTextCatalog::PreparedTextCatalog() noexcept
    : culture(TextAllocator()), name(TextAllocator()), bytes(TextAllocator()) {
}

PreparedTextCatalogs::PreparedTextCatalogs() noexcept : files(TextAllocator()) {
}

TextCookResult::TextCookResult() noexcept
    : diagnostics(TextAllocator()), written(TextAllocator()), removed(TextAllocator()),
      notDurable(TextAllocator()) {
}

Result<void> PrepareTextCatalogs(const TextCookDesc& desc, PreparedTextCatalogs& prepared,
                                 TextCookResult& out) noexcept {
    prepared.files.Clear();
    out.diagnostics.Clear();
    out.omittedDiagnostics = 0;
    out.errorCount = 0;
    out.written.Clear();
    out.removed.Clear();
    out.notDurable.Clear();
    if (!TextCookArgumentsValid(desc)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<PreparedTextCatalog> outputs(TextAllocator());
    if (auto built = TextCookBuild(desc, outputs, out); !built) {
        return built;
    }

    // 오류가 하나라도 있으면 쓸 것을 넘기지 않는다(7.6절 — 조용히 빼지 않는다).
    if (out.errorCount == 0) {
        prepared.files = Move(outputs);
    }

    return Result<void>::Success();
}

Result<void> WriteTextCatalogs(platform::FileSystem& files, const PreparedTextCatalogs& prepared,
                               StringView outputFolder, TextCookResult& out) noexcept {
    out.written.Clear();
    out.removed.Clear();
    out.notDurable.Clear();
    if (outputFolder.IsEmpty() || prepared.files.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool existed = false;
    if (const platform::FileStatus looked =
            files.DirectoryExists(outputFolder.Data(), outputFolder.ByteCount(), existed);
        !looked) {
        return Result<void>::Failure(FileErrorCode(looked));
    }

    for (const PreparedTextCatalog& file : prepared.files) {
        auto written = WriteFileAtomically(files, TextAllocator(), outputFolder, file.name.View(),
                                           file.bytes.View());
        if (!written) {
            return Result<void>::Failure(written.Error());
        }

        String path(TextAllocator());
        if (auto joined = TextCookJoin(outputFolder, file.name.View(), path); !joined) {
            return joined;
        }

        // 교체는 보이지만 디렉터리 동기화를 확인하지 못했다(명령이 경고한다 — 조용히 버리지
        // 않는다).
        if (written.Value().notDurable) {
            String unsynced(TextAllocator());
            if (auto copied = unsynced.TryAssign(path.View()); !copied) {
                return copied;
            }

            if (auto pushed = out.notDurable.TryPushBack(Move(unsynced)); !pushed) {
                return pushed;
            }
        }

        if (auto pushed = out.written.TryPushBack(Move(path)); !pushed) {
            return pushed;
        }
    }

    if (!existed) {
        if (auto synced = TextCookSyncParent(files, outputFolder, out); !synced) {
            return synced;
        }
    }

    return TextCookRemoveStale(files, outputFolder, out.written.View(), out);
}

Result<void> CookTextCatalogs(const TextCookDesc& desc, TextCookResult& out) noexcept {
    PreparedTextCatalogs prepared;
    if (auto made = PrepareTextCatalogs(desc, prepared, out); !made) {
        return made;
    }

    // 쓸 곳이 없으면 번역 오류가 있어도 인자 오류다.
    if (desc.outputFolder.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (out.errorCount != 0) {
        return Result<void>::Success();
    }

    platform::FileSystem& files =
        desc.files != nullptr ? *desc.files : platform::PhysicalFileSystem();
    return WriteTextCatalogs(files, prepared, desc.outputFolder, out);
}

} // namespace rocks
