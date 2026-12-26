#include <LocalizationTools/TranslationWorkspace.h>

#include "TextEntryWriting.h"
#include "TextFileWriting.h"
#include "TextSourceStates.h"
#include "TextToolCommand.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/AtomicFileWrite.h>
#include <Core/FileError.h>
#include <Core/Text/Json.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextKey.h>
#include <Localization/TextMemory.h>
#include <Platform/Fatal.h>
#include <TextCatalog/CatalogFiles.h>

namespace rocks {

namespace {

// Problem() 줄에 적는 이름이다(TextToolCommand의 명령 이름 자리).
constexpr StringView WorkspaceName = "translations";
constexpr StringView WorkspacePathSeparator = "/";
constexpr StringView WorkspaceMergeProblem =
    "The source language files could not be merged; run text-check to see the conflicting texts\n";
constexpr StringView WorkspaceNotDurable =
    "the file was replaced, but the folder update could not be confirmed as durable";

// 조립 버퍼의 처음 크기다(넘치면 allocator로 자란다).
constexpr usize WorkspacePathBytes = 256;
constexpr usize WorkspaceFileBytes = 4096;

// 도구가 낸 줄을 Problem()에 모은다.
Result<void> WorkspaceAppendLine(void* context, CommandletStream, StringView line) noexcept {
    return static_cast<String*>(context)->TryAppend(line);
}

StringView WorkspaceStateName(TranslationReview review) noexcept {
    switch (review) {
    case TranslationReview::Translated:
        return TextCatalogStateTranslated;
    case TranslationReview::Reviewed:
        return TextCatalogStateReviewed;
    }

    platform::Fatal("TranslationWorkspace got a review state outside TranslationReview");
}

} // namespace

TranslationWorkspace::Contents::Contents() noexcept
    : folders(TextAllocator()), folderViews(TextAllocator()), cultureFolders(TextAllocator()),
      rows(TextAllocator()), areas(TextAllocator()) {
}

TranslationWorkspace::TranslationWorkspace() noexcept
    : TranslationWorkspace(platform::PhysicalFileSystem()) {
}

TranslationWorkspace::TranslationWorkspace(platform::FileSystem& files) noexcept
    : files_(files), engineDirectory_(TextAllocator()), projectDirectory_(TextAllocator()),
      cultures_(TextAllocator()), problem_(TextAllocator()) {
}

Result<void> TranslationWorkspace::SetDirectories(StringView engineDirectory,
                                                  StringView projectDirectory) noexcept {
    if (engineDirectory.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto assigned = engineDirectory_.TryAssign(engineDirectory); !assigned) {
        return assigned;
    }

    return projectDirectory_.TryAssign(projectDirectory);
}

Result<void> TranslationWorkspace::FindRoots(Array<String>& folders,
                                             Array<CultureTag>& cultures) noexcept {
    if (engineDirectory_.View().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    CommandletOutput output{&WorkspaceAppendLine, &problem_};
    TextToolCommand tool(WorkspaceName, StringView(), output, files_);
    if (auto used = tool.UseDirectories(engineDirectory_.View(), projectDirectory_.View()); !used) {
        return used;
    }

    const auto failed = [&tool](ErrorCode error) noexcept {
        (void)tool.Failed(error);
        return Result<void>::Failure(error);
    };
    if (auto collected = tool.CollectRoots(); !collected) {
        return failed(collected.Error());
    }

    // 루트를 다 찾지 못했으면 원문이 빠졌을 수 있다(까닭은 도구가 이미 적었다).
    if (tool.ScanErrors() != 0) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Array<String> skipped(TextAllocator());
    Array<String> pseudoFolders(TextAllocator());
    if (auto listed = tool.ListCultures(cultures, skipped, pseudoFolders); !listed) {
        return failed(listed.Error());
    }

    for (const TextSyncRoot& root : tool.Roots()) {
        String folder(TextAllocator());
        if (auto assigned = folder.TryAssign(root.localizationFolder.View()); !assigned) {
            return assigned;
        }

        if (auto pushed = folders.TryPushBack(Move(folder)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> TranslationWorkspace::RefreshCultures() noexcept {
    problem_.Clear();
    Array<String> folders(TextAllocator());
    Array<CultureTag> cultures(TextAllocator());
    if (auto found = FindRoots(folders, cultures); !found) {
        return found;
    }

    cultures_ = Move(cultures);
    return Result<void>::Success();
}

Span<const CultureTag> TranslationWorkspace::Cultures() const noexcept {
    return cultures_.View();
}

Result<void> TranslationWorkspace::Open(const CultureTag& culture) noexcept {
    problem_.Clear();
    return Load(culture);
}

Result<void> TranslationWorkspace::Reload() noexcept {
    problem_.Clear();
    if (contents_.culture.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return Load(contents_.culture);
}

void TranslationWorkspace::Close() noexcept {
    contents_ = Contents();
    checked_ = false;
}

Result<void> TranslationWorkspace::Load(const CultureTag& culture) noexcept {
    Contents contents;
    contents.culture = culture;
    Array<CultureTag> cultures(TextAllocator());
    if (auto found = FindRoots(contents.folders, cultures); !found) {
        return found;
    }

    if (auto read = ReadContents(contents); !read) {
        return read;
    }

    if (auto made = MakeRows(contents); !made) {
        return made;
    }

    cultures_ = Move(cultures);
    contents_ = Move(contents);
    checked_ = false;
    return Result<void>::Success();
}

Result<void> TranslationWorkspace::ReadContents(Contents& contents) noexcept {
    for (const String& folder : contents.folders) {
        if (auto pushed = contents.folderViews.TryPushBack(folder.View()); !pushed) {
            return pushed;
        }
    }

    auto inspected = InspectCultureFiles(files_, contents.folderViews.View(), contents.culture);
    if (!inspected) {
        if (inspected.Error() == ErrorCode::AlreadyExists) {
            (void)problem_.TryAssign(WorkspaceMergeProblem);
        } else {
            Describe(contents.culture.View(), ErrorCodeName(inspected.Error()));
        }

        return Result<void>::Failure(inspected.Error());
    }

    contents.inspection = Move(inspected.Value());
    for (const StringView folder : contents.folderViews) {
        StringBuilder<WorkspacePathBytes> path(TextAllocator());
        path.Append(folder).Append(WorkspacePathSeparator).Append(contents.culture.View());
        if (auto built = path.Status(); !built) {
            return built;
        }

        bool exists = false;
        if (const platform::FileStatus found =
                files_.DirectoryExists(path.View().Data(), path.View().ByteCount(), exists);
            !found) {
            return Result<void>::Failure(FailedAt(path.View(), FileErrorCode(found)).Error());
        }

        if (auto pushed = contents.cultureFolders.TryPushBack(exists); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> TranslationWorkspace::MakeRows(Contents& contents) noexcept {
    const TextCatalogInspection& inspection = contents.inspection;
    Array<TextSourceState> states(TextAllocator());
    Array<usize> textEntries(TextAllocator());
    if (auto classified = ClassifyTextSources(inspection, states, textEntries); !classified) {
        return classified;
    }

    if (auto sized = contents.rows.TryResize(inspection.sources.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < contents.rows.Size(); ++index) {
        TranslationRow& row = contents.rows[index];
        row = TranslationRow{};
        row.entry = textEntries[index];
        row.state = states[index];
        ++contents.counts[static_cast<usize>(row.state)];
    }

    // 원문마다 처음 만난 언어 항목이다(두 번째 항목이면 언어 파일 사이 중복이다).
    Array<usize> firstEntries(TextAllocator());
    if (auto sized = firstEntries.TryResize(contents.rows.Size()); !sized) {
        return sized;
    }

    for (usize& first : firstEntries) {
        first = IndexNone;
    }

    for (usize index = 0; index < inspection.entries.Size(); ++index) {
        const TextEntryInspection& entry = inspection.entries[index];
        if (entry.source == IndexNone) {
            continue;
        }

        TranslationRow& row = contents.rows[entry.source];
        usize& first = firstEntries[entry.source];
        row.blocked = row.blocked || first != IndexNone ||
                      entry.status == TextEntryStatus::Rejected ||
                      entry.status == TextEntryStatus::Duplicate;
        first = first == IndexNone ? index : first;
        row.entry = row.entry == IndexNone ? index : row.entry;
    }

    const RejectedTextScopes rejected = FindRejectedTextScopes(inspection, contents.culture);
    for (usize index = 0; index < contents.rows.Size(); ++index) {
        TranslationRow& row = contents.rows[index];
        row.blocked = row.blocked || (row.entry == IndexNone &&
                                      rejected.Contains(inspection.sources[index].scope));
    }

    if (auto found = FindMissingFolders(contents); !found) {
        return found;
    }

    return MakeAreas(contents);
}

Result<void> TranslationWorkspace::FindMissingFolders(Contents& contents) noexcept {
    // 언어 항목이 있으면 그 파일이 있으니 폴더도 있다. 나머지는 원문 파일이 정한다.
    const TextCatalogInspection& inspection = contents.inspection;
    constexpr uint8 Unknown = 0;
    constexpr uint8 Exists = 1;
    constexpr uint8 Missing = 2;
    Array<uint8> files(TextAllocator());
    if (auto sized = files.TryResize(inspection.files.Size()); !sized) {
        return sized;
    }

    for (uint8& file : files) {
        file = Unknown;
    }

    for (usize index = 0; index < contents.rows.Size(); ++index) {
        TranslationRow& row = contents.rows[index];
        if (row.entry != IndexNone) {
            continue;
        }

        uint8& file = files[inspection.sources[index].file];
        if (file == Unknown) {
            StringBuilder<WorkspacePathBytes> path(TextAllocator());
            auto missing =
                AppendTextEntryPath(inspection, index, IndexNone, contents.folderViews.View(),
                                    contents.cultureFolders.View(), contents.culture, path);
            if (!missing) {
                return Result<void>::Failure(missing.Error());
            }

            file = missing.Value().IsEmpty() ? Exists : Missing;
        }

        row.noCultureFolder = file == Missing;
    }

    return Result<void>::Success();
}

Result<void> TranslationWorkspace::MakeAreas(Contents& contents) noexcept {
    // 만난 순서로 이름을 모은 뒤 이름순으로 바꾼다. 같은 영역의 원문은 대개 이어져 있어 앞 행의
    // 영역부터 본다.
    const TextCatalogInspection& inspection = contents.inspection;
    Array<String> names(TextAllocator());
    usize last = 0;
    for (usize index = 0; index < contents.rows.Size(); ++index) {
        const TextSourceInspection& source = inspection.sources[index];
        const StringView prefix = TextAreaPrefixOf(source.scope);
        const StringView stem = source.scope == TextCatalogScope::Code
                                    ? TextKeyArea(source.key)
                                    : TextFileStem(inspection.files[source.file].View());
        const auto matches = [prefix, stem](StringView name) noexcept {
            return name.ByteCount() == prefix.ByteCount() + stem.ByteCount() &&
                   name.StartsWith(prefix) && name.EndsWith(stem);
        };
        if (last >= names.Size() || !matches(names[last].View())) {
            last = 0;
            while (last < names.Size() && !matches(names[last].View())) {
                ++last;
            }
        }

        if (last == names.Size()) {
            String name(TextAllocator());
            if (auto assigned = name.TryAssign(prefix); !assigned) {
                return assigned;
            }

            if (auto appended = name.TryAppend(stem); !appended) {
                return appended;
            }

            if (auto pushed = names.TryPushBack(Move(name)); !pushed) {
                return pushed;
            }
        }

        contents.rows[index].area = last;
    }

    Array<usize> order(TextAllocator());
    Array<usize> places(TextAllocator());
    if (auto reserved = order.TryReserve(names.Size()); !reserved) {
        return reserved;
    }

    if (auto sized = places.TryResize(names.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < names.Size(); ++index) {
        (void)order.TryPushBack(index);
    }

    algo::Sort(order.View(), [&names](usize left, usize right) noexcept {
        return StringView::CompareBytes(names[left].View(), names[right].View()) < 0;
    });
    if (auto reserved = contents.areas.TryReserve(names.Size()); !reserved) {
        return reserved;
    }

    for (usize place = 0; place < order.Size(); ++place) {
        places[order[place]] = place;
        (void)contents.areas.TryPushBack(Move(names[order[place]]));
    }

    for (TranslationRow& row : contents.rows) {
        row.area = places[row.area];
    }

    return Result<void>::Success();
}

const CultureTag& TranslationWorkspace::Culture() const noexcept {
    return contents_.culture;
}

Span<const TranslationRow> TranslationWorkspace::Rows() const noexcept {
    return contents_.rows.View();
}

const TextCatalogInspection& TranslationWorkspace::Inspection() const noexcept {
    return contents_.inspection;
}

Span<const String> TranslationWorkspace::Areas() const noexcept {
    return contents_.areas.View();
}

usize TranslationWorkspace::Count(TextSourceState state) const noexcept {
    const usize index = static_cast<usize>(state);
    if (index >= TextSourceStateCount) {
        platform::Fatal("TranslationWorkspace::Count got a state outside TextSourceState");
    }

    return contents_.counts[index];
}

usize TranslationWorkspace::Find(StringView key) const noexcept {
    const Array<TextSourceInspection>& sources = contents_.inspection.sources;
    const usize at = algo::LowerBound(
        sources.View(), key, [](const TextSourceInspection& text, StringView wanted) noexcept {
            return StringView::CompareBytes(text.key, wanted) < 0;
        });
    return at < sources.Size() && sources[at].key == key ? at : IndexNone;
}

const TranslationRow& TranslationWorkspace::RowAt(usize row) const noexcept {
    if (row >= contents_.rows.Size()) {
        platform::Fatal("TranslationWorkspace got a row that does not exist");
    }

    return contents_.rows[row];
}

Result<void> TranslationWorkspace::Check(usize row, StringView text,
                                         TranslationReview review) noexcept {
    (void)RowAt(row);
    checked_ = false;
    const TextSourceInspection& source = contents_.inspection.sources[row];
    Array<TextArgumentDeclaration> declarations(TextAllocator());
    for (usize index = 0; index < source.argumentCount; ++index) {
        const TextArgumentInspection& declared =
            contents_.inspection.arguments[source.firstArgument + index];
        if (auto pushed =
                declarations.TryPushBack(TextArgumentDeclaration{declared.name, declared.kind});
            !pushed) {
            return pushed;
        }
    }

    // 메타데이터는 글자 그대로의 문구다(서식·인자·한도가 없다).
    TranslatedTextSource checked{source.source, declarations.View(), source.maxChars};
    checked.pattern = source.scope != TextCatalogScope::Metadata;
    if (auto ran =
            checker_.Check(checked, text, contents_.culture, review == TranslationReview::Reviewed);
        !ran) {
        return ran;
    }

    checked_ = true;
    return Result<void>::Success();
}

Span<const TranslatedTextFinding> TranslationWorkspace::Findings() const noexcept {
    return checked_ ? checker_.Findings() : Span<const TranslatedTextFinding>();
}

usize TranslationWorkspace::ErrorCount() const noexcept {
    return checked_ ? checker_.ErrorCount() : 0;
}

Result<TranslationWriteResult> TranslationWorkspace::Save(usize row, StringView text,
                                                          TranslationReview review) noexcept {
    using Outcome = Result<TranslationWriteResult>;
    problem_.Clear();
    checked_ = false;
    const TranslationRow& target = RowAt(row);
    const StringView state = WorkspaceStateName(review);
    if (target.blocked) {
        return Outcome::Success(TranslationWriteResult::Blocked);
    }

    if (auto checked = Check(row, text, review); !checked) {
        return Outcome::Failure(checked.Error());
    }

    if (ErrorCount() != 0) {
        return Outcome::Success(TranslationWriteResult::Refused);
    }

    if (target.entry != IndexNone) {
        const TextEntryInspection& entry = contents_.inspection.entries[target.entry];
        if (entry.status == TextEntryStatus::Current && entry.text == text &&
            entry.state == state) {
            return Outcome::Success(TranslationWriteResult::Unchanged);
        }
    }

    return Write(row, text, state, false);
}

Result<TranslationWriteResult> TranslationWorkspace::Clear(usize row) noexcept {
    using Outcome = Result<TranslationWriteResult>;
    problem_.Clear();
    checked_ = false;
    const TranslationRow& target = RowAt(row);
    if (target.blocked) {
        return Outcome::Success(TranslationWriteResult::Blocked);
    }

    if (target.entry == IndexNone || !contents_.inspection.entries[target.entry].hasText) {
        return Outcome::Success(TranslationWriteResult::Unchanged);
    }

    return Write(row, StringView(), StringView(), true);
}

Result<TranslationWriteResult> TranslationWorkspace::Write(usize row, StringView text,
                                                           StringView state, bool clear) noexcept {
    using Outcome = Result<TranslationWriteResult>;
    const TextCatalogInspection& inspection = contents_.inspection;
    const TextSourceInspection& source = inspection.sources[row];
    const usize entry = contents_.rows[row].entry;
    StringBuilder<WorkspacePathBytes> path(TextAllocator());
    auto missing = AppendTextEntryPath(inspection, row, entry, contents_.folderViews.View(),
                                       contents_.cultureFolders.View(), contents_.culture, path);
    if (!missing) {
        return Outcome::Failure(missing.Error());
    }

    if (!missing.Value().IsEmpty()) {
        Describe(missing.Value(), "the folder has no folder for this language");
        return Outcome::Success(TranslationWriteResult::NoCultureFolder);
    }

    // 쓰기 직전에 다시 읽어 읽었을 때와 같은 항목에만 쓴다.
    const bool listed = IsInspectedTextFile(inspection, path.View());
    Array<uint8> bytes(TextAllocator());
    JsonDocument document(TextAllocator());
    JsonValue domain;
    JsonValue texts;
    auto read =
        ReadBackTextFile(files_, path.View(), contents_.culture, bytes, document, domain, texts);
    if (!read) {
        return FailedAt(path.View(), read.Error());
    }

    const bool usable = read.Value() == TextFileReadBack::Usable;
    const bool isNew = read.Value() == TextFileReadBack::Missing && !listed;
    if (!usable) {
        texts = JsonValue();
    }

    const TextEntryInspection* known = entry == IndexNone ? nullptr : &inspection.entries[entry];
    if ((!usable && !isNew) || !IsSameTextEntry(texts, source.key, known)) {
        return Outcome::Success(TranslationWriteResult::Changed);
    }

    TextEntryWrite write;
    write.key = source.key;
    write.source = source.source;
    write.text = text;
    write.state = state;
    write.clear = clear;
    StringBuilder<WorkspaceFileBytes> out(TextAllocator());
    if (auto built =
            BuildTextEntryFile(contents_.culture.View(), TextFileStem(path.View()), texts,
                               Span<const TextEntryWrite>(&write, 1), out, TextAllocator());
        !built) {
        if (built.Error() == ErrorCode::InvalidArgument) {
            return Outcome::Success(TranslationWriteResult::Unwritable);
        }

        return Outcome::Failure(built.Error());
    }

    // 읽은 뒤 언어 폴더가 사라졌으면 다시 만들지 않는다(언어를 더하지 않는다).
    const StringView folder = TextPathFolder(path.View());
    if (isNew) {
        if (const platform::FileStatus made = PrepareTextFolder(files_, path.View(), source.scope);
            !made) {
            return FailedAt(folder, FileErrorCode(made));
        }
    }

    auto written =
        WriteFileAtomically(files_, TextAllocator(), folder, TextPathName(path.View()),
                            Span<const uint8>(reinterpret_cast<const uint8*>(out.View().Data()),
                                              out.View().ByteCount()));
    if (!written) {
        return FailedAt(path.View(), written.Error());
    }

    // contents_를 바꾸므로 culture는 복사해 넘긴다. 이 뒤로 inspection의 뷰는 쓰지 않는다.
    const CultureTag culture = contents_.culture;
    if (auto loaded = Load(culture); !loaded) {
        return Outcome::Failure(loaded.Error());
    }

    if (written.Value().notDurable) {
        Describe(path.View(), WorkspaceNotDurable);
    }

    return Outcome::Success(TranslationWriteResult::Written);
}

StringView TranslationWorkspace::Problem() const noexcept {
    return problem_.View();
}

StringView TranslationWorkspace::ShortPath(StringView path) const noexcept {
    for (const StringView directory : {engineDirectory_.View(), projectDirectory_.View()}) {
        const auto parent = Path::Parent(directory);
        const usize bytes = parent ? parent.Value().ByteCount() : 0;
        if (bytes == 0 || path.ByteCount() <= bytes + 1 ||
            path.SliceBytes(0, bytes) != parent.Value()) {
            continue;
        }

        const char separator = path.Data()[bytes];
        if (separator == '/' || separator == '\\') {
            return path.SliceBytes(bytes + 1, path.ByteCount() - bytes - 1);
        }
    }

    return path;
}

void TranslationWorkspace::Describe(StringView path, StringView message) noexcept {
    StringBuilder<WorkspacePathBytes> line(TextAllocator());
    line.Append(path).Append(": ").Append(message).Append("\n");
    if (line.Status()) {
        (void)problem_.TryAssign(line.View());
    }
}

Result<TranslationWriteResult> TranslationWorkspace::FailedAt(StringView path,
                                                              ErrorCode error) noexcept {
    Describe(path, ErrorCodeName(error));
    return Result<TranslationWriteResult>::Failure(error);
}

} // namespace rocks
