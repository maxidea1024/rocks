#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <SparksCompiler/PackageManifest.h>

#include "ConformanceInternal.h"

// corpus·schema 폴더 탐색과 사례 짝 맞추기다(Docs/Design/SparksLanguage 13.1절).

namespace rocks::sparks::conformance {

namespace {

// 폴더 사례 안 폴더 중첩의 상한이다(corpus는 우리가 쓰지만 끝없는 재귀를 막는다).
constexpr uint32 MaxCaseFolderDepth = 8;

// 디렉터리 항목 하나다(열거 결과를 이름 순으로 정렬해 쓴다).
struct DirectoryItem {
    String name;
    bool directory = false;
};

struct ListContext {
    Allocator* allocator = nullptr;
    Array<DirectoryItem>* items = nullptr;
    ErrorCode error = ErrorCode::None;
};

bool CollectItem(const platform::DirectoryEntry& entry, void* context) noexcept {
    auto& list = *static_cast<ListContext*>(context);
    DirectoryItem item{String(*list.allocator), entry.info.type == platform::FileType::Directory};
    if (auto assigned = item.name.TryAssign(StringView(entry.name, entry.nameBytes)); !assigned) {
        list.error = assigned.Error();
        return false;
    }

    if (auto pushed = list.items->TryPushBack(Move(item)); !pushed) {
        list.error = pushed.Error();
        return false;
    }

    return true;
}

bool ItemLess(const DirectoryItem& left, const DirectoryItem& right) noexcept {
    return StringView::CompareBytes(left.name.View(), right.name.View()) < 0;
}

// 폴더 항목을 이름 순으로 모은다. Result 실패는 할당 실패, 값 false는 파일 오류(status에 원인).
Result<bool> ListDirectory(Allocator& allocator, platform::FileSystem& files, StringView path,
                           Array<DirectoryItem>& items, platform::FileStatus& status) noexcept {
    ListContext context{&allocator, &items, ErrorCode::None};
    status = files.EnumerateDirectory(path.Data(), path.ByteCount(), CollectItem, &context);
    if (context.error != ErrorCode::None) {
        return Result<bool>::Failure(context.error);
    }

    if (!status) {
        return Result<bool>::Success(false);
    }

    algo::Sort(items.View(), ItemLess);
    return Result<bool>::Success(true);
}

// 파일 전체를 읽는다. Result 실패는 할당 실패, 값 false는 읽지 못한 것(problem에 이유).
Result<bool> ReadWholeFile(platform::FileSystem& files, StringView path, Array<char>& out,
                           StringBuilderBase& problem) noexcept {
    platform::File file;
    if (auto opened =
            file.Open(files, path.Data(), path.ByteCount(), platform::FileOpenMode::ReadExisting);
        !opened) {
        if (auto appended = problem.TryAppend("cannot open the file"); !appended) {
            return Result<bool>::Failure(appended.Error());
        }

        return Result<bool>::Success(false);
    }

    StringView reason;
    uint64 size = 0;
    if (!file.Size(size)) {
        reason = "cannot read the file size";
    } else if (size > detail::MaxCorpusFileBytes) {
        reason = "the file is larger than a corpus file may be";
    } else if (auto resized = out.TryResize(static_cast<usize>(size)); !resized) {
        static_cast<void>(file.Close());
        return Result<bool>::Failure(resized.Error());
    } else {
        const platform::FileTransfer read = file.ReadExact(out.Data(), out.Size());
        if (!read.status || read.bytes != out.Size()) {
            reason = "cannot read the file";
        }
    }

    if (!file.Close() && reason.IsEmpty()) {
        reason = "cannot close the file";
    }

    if (reason.IsEmpty()) {
        return Result<bool>::Success(true);
    }

    if (auto appended = problem.TryAppend(reason); !appended) {
        return Result<bool>::Failure(appended.Error());
    }

    return Result<bool>::Success(false);
}

bool HasExtension(StringView name, StringView extension) noexcept {
    return name.ByteCount() > extension.ByteCount() &&
           name.EndsWith(extension, StringComparison::CaseSensitive);
}

Result<void> AddLayoutFailure(Report& report, Allocator& allocator, StringView areaName,
                              StringView name, StringView reason) noexcept {
    StringBuilder<detail::MessageInlineBytes> message(allocator);
    if (auto formatted = message.TryAppendFormat("{}/{}: {}", areaName, name, reason); !formatted) {
        return formatted;
    }

    return report.TryAddFailure(message.View());
}

// 읽은 파일 하나다(경로는 진단 경로, 내용은 bytes).
struct LoadedFile {
    String path;
    Array<char> bytes;
};

// 파일 하나를 읽어 files에 더한다. 읽기 실패는 failureName과 이유로 기록하고 false다.
Result<bool> LoadFile(Allocator& allocator, platform::FileSystem& files, StringView fullPath,
                      StringView path, StringView areaName, StringView failureName,
                      Array<LoadedFile>& loaded, Report& report) noexcept {
    LoadedFile file{String(allocator), Array<char>(allocator)};
    if (auto assigned = file.path.TryAssign(path); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    StringBuilder<detail::MessageInlineBytes> problem(allocator);
    auto read = ReadWholeFile(files, fullPath, file.bytes, problem);
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    if (!read.Value()) {
        if (auto added = AddLayoutFailure(report, allocator, areaName, failureName, problem.View());
            !added) {
            return Result<bool>::Failure(added.Error());
        }

        return Result<bool>::Success(false);
    }

    if (auto pushed = loaded.TryPushBack(Move(file)); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    return Result<bool>::Success(true);
}

// 폴더 사례의 파일을 모두 읽는다(사례 폴더 기준 경로, 이름 순). 배치 오류는 실패 항목으로 기록하고
// false다.
Result<bool> LoadFolderCase(Allocator& allocator, platform::FileSystem& files,
                            StringView folderPath, StringView relative, uint32 depth,
                            StringView areaName, StringView caseName, Array<LoadedFile>& loaded,
                            Report& report) noexcept {
    if (depth > MaxCaseFolderDepth) {
        if (auto added = AddLayoutFailure(report, allocator, areaName, caseName,
                                          "folders are nested too deeply");
            !added) {
            return Result<bool>::Failure(added.Error());
        }

        return Result<bool>::Success(false);
    }

    Array<DirectoryItem> items(allocator);
    platform::FileStatus status;
    auto listed = ListDirectory(allocator, files, folderPath, items, status);
    if (!listed) {
        return Result<bool>::Failure(listed.Error());
    }

    if (!listed.Value()) {
        if (auto added =
                AddLayoutFailure(report, allocator, areaName, caseName, "cannot list the folder");
            !added) {
            return Result<bool>::Failure(added.Error());
        }

        return Result<bool>::Success(false);
    }

    for (const DirectoryItem& item : items) {
        auto full = Path::Combine(allocator, folderPath, item.name.View());
        if (!full) {
            return Result<bool>::Failure(full.Error());
        }

        StringBuilder<detail::MessageInlineBytes> path(allocator);
        path.Append(relative).Append(item.name.View());
        if (path.HasFailed()) {
            return Result<bool>::Failure(path.Status().Error());
        }

        if (item.directory) {
            path.Append("/");
            if (path.HasFailed()) {
                return Result<bool>::Failure(path.Status().Error());
            }

            auto nested = LoadFolderCase(allocator, files, full.Value().View(), path.View(),
                                         depth + 1, areaName, caseName, loaded, report);
            if (!nested || !nested.Value()) {
                return nested;
            }

            continue;
        }

        StringBuilder<detail::MessageInlineBytes> failureName(allocator);
        failureName.Append(caseName).Append("/").Append(path.View());
        if (failureName.HasFailed()) {
            return Result<bool>::Failure(failureName.Status().Error());
        }

        auto read = LoadFile(allocator, files, full.Value().View(), path.View(), areaName,
                             failureName.View(), loaded, report);
        if (!read || !read.Value()) {
            return read;
        }
    }

    return Result<bool>::Success(true);
}

// 폴더 사례의 배치(13.1절)를 본다. 틀리면 reason에 이유를 쓰고 false다.
bool CheckFolderLayout(const Array<LoadedFile>& loaded, StringBuilderBase& reason) noexcept {
    if (loaded.IsEmpty()) {
        reason.Append("the case folder has no files");
        return false;
    }

    bool rootPackage = false;
    for (const LoadedFile& file : loaded) {
        rootPackage = rootPackage || file.path.View() == ManifestFileName;
    }

    for (const LoadedFile& file : loaded) {
        const StringView path = file.path.View();
        const usize slash = path.Find("/", StringComparison::CaseSensitive);
        if (path.EndsWith(ManifestFileName, StringComparison::CaseSensitive) &&
            (path.ByteCount() == ManifestFileName.ByteCount() ||
             path.Data()[path.ByteCount() - ManifestFileName.ByteCount() - 1] == '/')) {
            // 패키지 루트에만 둔다: 루트 패키지면 사례 루트, 아니면 "<패키지>/".
            const bool atRoot = path.ByteCount() == ManifestFileName.ByteCount();
            const bool atPackage = slash != StringView::NotFound &&
                                   slash + 1 + ManifestFileName.ByteCount() == path.ByteCount();
            if (rootPackage ? !atRoot : !atPackage) {
                reason.AppendFormat("'{}' is not at a package root", path);
                return false;
            }

            continue;
        }

        if (!HasExtension(path, detail::SourceExtension)) {
            reason.AppendFormat("unexpected file '{}' (only .spark and SparksPackage.json5)", path);
            return false;
        }

        if (!rootPackage && slash == StringView::NotFound) {
            reason.AppendFormat("'{}' is at the case root, which has no SparksPackage.json5", path);
            return false;
        }
    }

    if (!rootPackage) {
        // 패키지 폴더마다 manifest가 있어야 한다.
        for (const LoadedFile& file : loaded) {
            const StringView path = file.path.View();
            const usize slash = path.Find("/", StringComparison::CaseSensitive);
            const StringView package(path.Data(), slash);
            bool hasManifest = false;
            for (const LoadedFile& other : loaded) {
                const StringView otherPath = other.path.View();
                hasManifest =
                    hasManifest ||
                    (otherPath.ByteCount() ==
                         package.ByteCount() + 1 + ManifestFileName.ByteCount() &&
                     otherPath.StartsWith(package, StringComparison::CaseSensitive) &&
                     otherPath.EndsWith(ManifestFileName, StringComparison::CaseSensitive));
            }

            if (!hasManifest) {
                reason.AppendFormat("package folder '{}' has no SparksPackage.json5", package);
                return false;
            }
        }
    }

    return true;
}

// 사례 하나를 돈다(파일 사례 또는 폴더 사례). syntaxTreeName·namesName은 `.ast`·`.names`가 없으면
// 비어 있다. revisionNames는 reload revision 원문 파일 이름(`<사례>.<버전>.spark`)이다.
Result<void> RunPairedCase(Allocator& allocator, platform::FileSystem& files, StringView areaPath,
                           StringView areaName, StringView stem, StringView expectName,
                           StringView sourceName, StringView folderName, StringView syntaxTreeName,
                           StringView namesName, StringView typesName, StringView irName,
                           StringView bytecodeName, StringView runName,
                           Span<const StringView> revisionNames,
                           Span<const StringView> revisionFolders, Span<const CaseFile> schemas,
                           const CaseMutation* mutation, Report& report) noexcept {
    Array<LoadedFile> loaded(allocator);
    // 0: .expect, 1: .spark 또는 없음, 2: .ast 또는 없음, 3: .names 또는 없음, 4: .types 또는 없음,
    // 5: .ir 또는 없음, 6: .bc 또는 없음, 7: .run 또는 없음
    const StringView names[] = {expectName, sourceName, syntaxTreeName, namesName,
                                typesName,  irName,     bytecodeName,   runName};
    bool present[] = {false, false, false, false, false, false, false, false};
    for (usize index = 0; index < sizeof(names) / sizeof(names[0]); ++index) {
        if (names[index].IsEmpty()) {
            continue;
        }

        auto full = Path::Combine(allocator, areaPath, names[index]);
        if (!full) {
            return Result<void>::Failure(full.Error());
        }

        auto read = LoadFile(allocator, files, full.Value().View(), names[index], areaName,
                             names[index], loaded, report);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (!read.Value()) {
            return Result<void>::Success();
        }

        present[index] = true;
    }

    auto textOf = [&loaded](StringView name) noexcept {
        for (const LoadedFile& file : loaded) {
            if (file.path.View() == name) {
                return StringView(file.bytes.Data(), file.bytes.Size());
            }
        }

        return StringView();
    };

    StringBuilder<detail::MessageInlineBytes> caseName(allocator);
    CaseInput input;
    input.expect = textOf(expectName);
    input.schemas = schemas;
    Array<LoadedFile> folderFiles(allocator);
    Array<CaseFile> caseFiles(allocator);
    if (!folderName.IsEmpty()) {
        caseName.AppendFormat("{}/{}", areaName, stem);
        if (caseName.HasFailed()) {
            return Result<void>::Failure(caseName.Status().Error());
        }

        auto folderPath = Path::Combine(allocator, areaPath, folderName);
        if (!folderPath) {
            return Result<void>::Failure(folderPath.Error());
        }

        auto read = LoadFolderCase(allocator, files, folderPath.Value().View(), "", 0, areaName,
                                   folderName, folderFiles, report);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (!read.Value()) {
            return Result<void>::Success();
        }

        StringBuilder<detail::MessageInlineBytes> reason(allocator);
        if (!CheckFolderLayout(folderFiles, reason)) {
            if (reason.HasFailed()) {
                return Result<void>::Failure(reason.Status().Error());
            }

            return AddLayoutFailure(report, allocator, areaName, folderName, reason.View());
        }

        for (const LoadedFile& file : folderFiles) {
            if (auto pushed = caseFiles.TryPushBack(
                    CaseFile{file.path.View(), StringView(file.bytes.Data(), file.bytes.Size())});
                !pushed) {
                return pushed;
            }
        }

        input.folder = true;
        input.files = caseFiles.View();
    } else {
        caseName.AppendFormat("{}/{}{}", areaName, stem, detail::SourceExtension);
        if (caseName.HasFailed()) {
            return Result<void>::Failure(caseName.Status().Error());
        }

        input.source = textOf(sourceName);
        input.hasSyntaxTree = present[2];
        input.syntaxTree = textOf(syntaxTreeName);
    }

    input.hasNames = present[3];
    input.names = textOf(namesName);
    input.hasTypes = present[4];
    input.types = textOf(typesName);
    input.hasIr = present[5];
    input.ir = textOf(irName);
    input.hasBytecode = present[6];
    input.bytecode = textOf(bytecodeName);
    // reload revision 원문(path는 버전 — `<사례>.<버전>.spark`).
    Array<LoadedFile> revisionFiles(allocator);
    Array<CaseFile> revisions(allocator);
    for (const StringView& name : revisionNames) {
        auto full = Path::Combine(allocator, areaPath, name);
        if (!full) {
            return Result<void>::Failure(full.Error());
        }

        auto read = LoadFile(allocator, files, full.Value().View(), name, areaName, name,
                             revisionFiles, report);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (!read.Value()) {
            return Result<void>::Success();
        }
    }

    for (usize at = 0; at < revisionFiles.Size(); ++at) {
        const StringView name = revisionNames[at];
        const usize skip = stem.ByteCount() + 1;
        const StringView version(name.Data() + skip,
                                 name.ByteCount() - skip - detail::SourceExtension.ByteCount());
        const LoadedFile& file = revisionFiles[at];
        if (auto pushed = revisions.TryPushBack(
                CaseFile{version, StringView(file.bytes.Data(), file.bytes.Size())});
            !pushed) {
            return pushed;
        }
    }

    input.revisions = revisions.View();
    // 폴더 사례의 revision 폴더(`<사례>.<버전>/` — 바뀐 파일만, 배치 검사 없음).
    Array<LoadedFile> revisionFolderFiles(allocator);
    Array<usize> folderStarts(allocator);
    for (const StringView& name : revisionFolders) {
        if (auto pushed = folderStarts.TryPushBack(revisionFolderFiles.Size()); !pushed) {
            return pushed;
        }

        auto full = Path::Combine(allocator, areaPath, name);
        if (!full) {
            return Result<void>::Failure(full.Error());
        }

        auto read = LoadFolderCase(allocator, files, full.Value().View(), "", 0, areaName, name,
                                   revisionFolderFiles, report);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (!read.Value()) {
            return Result<void>::Success();
        }
    }

    if (auto pushed = folderStarts.TryPushBack(revisionFolderFiles.Size()); !pushed) {
        return pushed;
    }

    Array<CaseFile> revisionFolderCases(allocator);
    for (const LoadedFile& file : revisionFolderFiles) {
        if (auto pushed = revisionFolderCases.TryPushBack(
                CaseFile{file.path.View(), StringView(file.bytes.Data(), file.bytes.Size())});
            !pushed) {
            return pushed;
        }
    }

    Array<CaseRevision> folderRevisions(allocator);
    for (usize at = 0; at < revisionFolders.Size(); ++at) {
        const StringView name = revisionFolders[at];
        CaseRevision revision;
        revision.version =
            StringView(name.Data() + stem.ByteCount() + 1, name.ByteCount() - stem.ByteCount() - 1);
        revision.files = Span<const CaseFile>(revisionFolderCases.Data() + folderStarts[at],
                                              folderStarts[at + 1] - folderStarts[at]);
        if (auto pushed = folderRevisions.TryPushBack(revision); !pushed) {
            return pushed;
        }
    }

    input.folderRevisions = folderRevisions.View();
    input.hasRun = present[7];
    input.mutation = mutation;
    input.gateSweep =
        present[7] &&
        mutation == nullptr; // 저장소 corpus는 Gate G4 주입 행렬도 돈다(SparksRuntime 4절)
    input.run = textOf(runName);
    input.name = caseName.View();
    return RunCase(allocator, input, report);
}

// 이름에서 확장자를 뗀 사례 이름(stem)과 그 항목 번호다.
struct CaseItem {
    StringView stem;
    usize item = 0;
};

bool CaseItemLess(const CaseItem& left, const CaseItem& right) noexcept {
    return StringView::CompareBytes(left.stem, right.stem) < 0;
}

bool HasStem(Span<const CaseItem> list, StringView stem) noexcept {
    for (const CaseItem& item : list) {
        if (item.stem == stem) {
            return true;
        }
    }

    return false;
}

bool SplitRevisionStem(StringView stem, StringView& base) noexcept;

// stem이 reload revision인지다: `.spark`만(파일 사례 revision) 또는 폴더만(폴더 사례 revision —
// SparksReload 6절 LC7c2b) 있고 `<사례>.<버전>`의 사례에 같은 종류와 `.run`이 있다(목록 순서는
// RunArea의 종류 번호 — 0 `.spark`, 1 폴더, 8 `.run`).
bool IsRevisionStem(const Array<CaseItem>* lists, usize kinds, StringView stem) noexcept {
    StringView base;
    if (!SplitRevisionStem(stem, base) || !HasStem(lists[8].View(), base)) {
        return false;
    }

    constexpr usize RevisionKinds[] = {0, 1};
    for (const usize kind : RevisionKinds) {
        if (!HasStem(lists[kind].View(), stem) || !HasStem(lists[kind].View(), base)) {
            continue;
        }

        bool alone = true;
        for (usize other = 0; other < kinds; ++other) {
            alone = alone && (other == kind || !HasStem(lists[other].View(), stem));
        }

        if (alone) {
            return true;
        }
    }

    return false;
}

// stem이 `<사례>.<버전>`이면 사례 stem을 base에 두고 true다(버전에는 점이 없다).
bool SplitRevisionStem(StringView stem, StringView& base) noexcept {
    for (usize at = stem.ByteCount(); at > 0; --at) {
        if (stem.Data()[at - 1] == '.') {
            if (at == 1 || at == stem.ByteCount()) {
                return false;
            }

            base = StringView(stem.Data(), at - 1);
            return true;
        }
    }

    return false;
}

// 영역 폴더 하나의 사례를 돈다. 짝은 stem(확장자를 뗀 이름, 폴더는 이름 그대로)으로 맞춘다.
Result<void> RunArea(Allocator& allocator, platform::FileSystem& files, StringView areaPath,
                     StringView areaName, Span<const CaseFile> schemas,
                     const CaseMutation* mutation, Report& report) noexcept {
    Array<DirectoryItem> items(allocator);
    platform::FileStatus status;
    auto listed = ListDirectory(allocator, files, areaPath, items, status);
    if (!listed) {
        return Result<void>::Failure(listed.Error());
    }

    if (!listed.Value()) {
        StringBuilder<detail::MessageInlineBytes> message(allocator);
        if (auto formatted = message.TryAppendFormat("{}: cannot list the folder", areaName);
            !formatted) {
            return formatted;
        }

        return report.TryAddFailure(message.View());
    }

    // 0: .spark, 1: 폴더, 2: .expect, 3: .ast, 4: .names, 5: .types, 6: .ir, 7: .bc, 8: .run
    constexpr usize KindCount = 9;
    Array<CaseItem> lists[KindCount] = {
        Array<CaseItem>(allocator), Array<CaseItem>(allocator), Array<CaseItem>(allocator),
        Array<CaseItem>(allocator), Array<CaseItem>(allocator), Array<CaseItem>(allocator),
        Array<CaseItem>(allocator), Array<CaseItem>(allocator), Array<CaseItem>(allocator)};
    for (usize index = 0; index < items.Size(); ++index) {
        const StringView name = items[index].name.View();
        usize kind = KindCount;
        StringView extension;
        if (items[index].directory) {
            kind = 1;
        } else if (HasExtension(name, detail::SourceExtension)) {
            kind = 0;
            extension = detail::SourceExtension;
        } else if (HasExtension(name, detail::ExpectExtension)) {
            kind = 2;
            extension = detail::ExpectExtension;
        } else if (HasExtension(name, detail::SyntaxTreeExtension)) {
            kind = 3;
            extension = detail::SyntaxTreeExtension;
        } else if (HasExtension(name, detail::NamesExtension)) {
            kind = 4;
            extension = detail::NamesExtension;
        } else if (HasExtension(name, detail::TypesExtension)) {
            kind = 5;
            extension = detail::TypesExtension;
        } else if (HasExtension(name, detail::IrExtension)) {
            kind = 6;
            extension = detail::IrExtension;
        } else if (HasExtension(name, detail::BytecodeExtension)) {
            kind = 7;
            extension = detail::BytecodeExtension;
        } else if (HasExtension(name, detail::RunExtension)) {
            kind = 8;
            extension = detail::RunExtension;
        }

        if (kind == KindCount) {
            if (auto added =
                    AddLayoutFailure(report, allocator, areaName, name,
                                     "unexpected file (only .spark, .expect, .ast, .names, "
                                     ".types, .ir, .bc, .run and case folders)");
                !added) {
                return added;
            }

            continue;
        }

        const CaseItem item{StringView(name.Data(), name.ByteCount() - extension.ByteCount()),
                            index};
        if (auto pushed = lists[kind].TryPushBack(item); !pushed) {
            return pushed;
        }
    }

    for (Array<CaseItem>& list : lists) {
        algo::Sort(list.View(), CaseItemLess);
    }

    // 네 목록을 stem 순으로 함께 훑는다(같은 stem이 한 사례다).
    usize next[KindCount] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
    while (true) {
        bool any = false;
        StringView stem;
        for (usize kind = 0; kind < KindCount; ++kind) {
            if (next[kind] == lists[kind].Size()) {
                continue;
            }

            const StringView candidate = lists[kind][next[kind]].stem;
            if (!any || StringView::CompareBytes(candidate, stem) < 0) {
                stem = candidate;
                any = true;
            }
        }

        if (!any) {
            break;
        }

        StringView present[KindCount];
        for (usize kind = 0; kind < KindCount; ++kind) {
            if (next[kind] < lists[kind].Size() && lists[kind][next[kind]].stem == stem) {
                present[kind] = items[lists[kind][next[kind]].item].name.View();
                ++next[kind];
            }
        }

        const StringView& sourceName = present[0];
        const StringView& folderName = present[1];
        const StringView& expectName = present[2];
        StringView syntaxTreeName = present[3];
        const StringView namesName = present[4];
        const StringView typesName = present[5];
        const StringView irName = present[6];
        const StringView bytecodeName = present[7];
        const StringView runName = present[8];
        if (sourceName.IsEmpty() && folderName.IsEmpty()) {
            const StringView orphans[] = {expectName, syntaxTreeName, namesName, typesName,
                                          irName,     bytecodeName,   runName};
            for (const StringView& orphan : orphans) {
                if (orphan.IsEmpty()) {
                    continue;
                }

                if (auto added = AddLayoutFailure(report, allocator, areaName, orphan,
                                                  "missing the .spark file or case folder");
                    !added) {
                    return added;
                }
            }

            continue;
        }

        if (!sourceName.IsEmpty() && !folderName.IsEmpty()) {
            if (auto added = AddLayoutFailure(report, allocator, areaName, folderName,
                                              "a file case and a folder case share the name");
                !added) {
                return added;
            }

            continue;
        }

        if (!folderName.IsEmpty() && !syntaxTreeName.IsEmpty()) {
            if (auto added = AddLayoutFailure(report, allocator, areaName, syntaxTreeName,
                                              ".ast is only for file cases");
                !added) {
                return added;
            }

            syntaxTreeName = StringView();
        }

        // `.run`이 있는 파일 사례 옆의 `<사례>.<버전>.spark`(짝 파일 없음)는 reload revision
        // 원문이다(SparksReload K9 — 그 사례가 읽는다).
        if (IsRevisionStem(lists, KindCount, stem)) {
            continue;
        }

        if (expectName.IsEmpty()) {
            if (auto added = AddLayoutFailure(report, allocator, areaName,
                                              sourceName.IsEmpty() ? folderName : sourceName,
                                              "missing the .expect file");
                !added) {
                return added;
            }

            continue;
        }

        Array<StringView> revisionNames(allocator);
        for (const CaseItem& candidate : lists[0]) {
            StringView base;
            if (SplitRevisionStem(candidate.stem, base) && base == stem &&
                IsRevisionStem(lists, KindCount, candidate.stem)) {
                if (auto pushed = revisionNames.TryPushBack(items[candidate.item].name.View());
                    !pushed) {
                    return pushed;
                }
            }
        }

        Array<StringView> revisionFolders(allocator);
        for (const CaseItem& candidate : lists[1]) {
            StringView base;
            if (SplitRevisionStem(candidate.stem, base) && base == stem &&
                IsRevisionStem(lists, KindCount, candidate.stem)) {
                if (auto pushed = revisionFolders.TryPushBack(items[candidate.item].name.View());
                    !pushed) {
                    return pushed;
                }
            }
        }

        if (auto ran = RunPairedCase(allocator, files, areaPath, areaName, stem, expectName,
                                     sourceName, folderName, syntaxTreeName, namesName, typesName,
                                     irName, bytecodeName, runName, revisionNames.View(),
                                     revisionFolders.View(), schemas, mutation, report);
            !ran) {
            return ran;
        }
    }

    return Result<void>::Success();
}

// schema 폴더의 `*.sparkbind.json`·`*.sparkbind.json5`·`*.sparkdict.json`을 읽는다. 다른 파일은
// 실패 항목이다.
Result<void> LoadSchemas(Allocator& allocator, platform::FileSystem& files,
                         StringView schemaDirectory, Array<LoadedFile>& loaded,
                         Report& report) noexcept {
    Array<DirectoryItem> items(allocator);
    platform::FileStatus status;
    auto listed = ListDirectory(allocator, files, schemaDirectory, items, status);
    if (!listed) {
        return Result<void>::Failure(listed.Error());
    }

    if (!listed.Value()) {
        return Result<void>::Failure(status.code == platform::FileCode::NotFound
                                         ? ErrorCode::NotFound
                                         : ErrorCode::InvalidArgument);
    }

    for (const DirectoryItem& item : items) {
        const StringView name = item.name.View();
        StringBuilder<detail::MessageInlineBytes> path(allocator);
        path.Append(detail::SchemaPathPrefix).Append(name);
        if (path.HasFailed()) {
            return Result<void>::Failure(path.Status().Error());
        }

        if (item.directory || (!HasExtension(name, detail::SchemaExtension) &&
                               !HasExtension(name, HostDefinedSchemaExtension) &&
                               !HasExtension(name, detail::DictionaryExtension))) {
            StringBuilder<detail::MessageInlineBytes> message(allocator);
            if (auto formatted = message.TryAppendFormat(
                    "{}: unexpected item (only .sparkbind.json, .sparkbind.json5 and "
                    ".sparkdict.json)",
                    path.View());
                !formatted) {
                return formatted;
            }

            if (auto added = report.TryAddFailure(message.View()); !added) {
                return added;
            }

            continue;
        }

        auto full = Path::Combine(allocator, schemaDirectory, name);
        if (!full) {
            return Result<void>::Failure(full.Error());
        }

        auto read = LoadFile(allocator, files, full.Value().View(), path.View(), "Schema", name,
                             loaded, report);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> RunCorpus(Allocator& allocator, platform::FileSystem& files,
                       StringView corpusDirectory, StringView schemaDirectory, Report& report,
                       const CaseMutation* mutation) noexcept {
    Array<LoadedFile> schemaFiles(allocator);
    if (!schemaDirectory.IsEmpty()) {
        if (auto loaded = LoadSchemas(allocator, files, schemaDirectory, schemaFiles, report);
            !loaded) {
            return loaded;
        }
    }

    Array<CaseFile> schemas(allocator);
    for (const LoadedFile& file : schemaFiles) {
        if (auto pushed = schemas.TryPushBack(
                CaseFile{file.path.View(), StringView(file.bytes.Data(), file.bytes.Size())});
            !pushed) {
            return pushed;
        }
    }

    Array<DirectoryItem> areas(allocator);
    platform::FileStatus status;
    auto listed = ListDirectory(allocator, files, corpusDirectory, areas, status);
    if (!listed) {
        return Result<void>::Failure(listed.Error());
    }

    if (!listed.Value()) {
        return Result<void>::Failure(status.code == platform::FileCode::NotFound
                                         ? ErrorCode::NotFound
                                         : ErrorCode::InvalidArgument);
    }

    StringBuilder<detail::MessageInlineBytes> message(allocator);
    for (const DirectoryItem& area : areas) {
        if (!area.directory) {
            message.Clear();
            if (auto formatted = message.TryAppendFormat(
                    "{}: unexpected file at the corpus root (cases live in area folders)",
                    area.name.View());
                !formatted) {
                return formatted;
            }

            if (auto added = report.TryAddFailure(message.View()); !added) {
                return added;
            }

            continue;
        }

        auto areaPath = Path::Combine(allocator, corpusDirectory, area.name.View());
        if (!areaPath) {
            return Result<void>::Failure(areaPath.Error());
        }

        if (auto ran = RunArea(allocator, files, areaPath.Value().View(), area.name.View(),
                               schemas.View(), mutation, report);
            !ran) {
            return ran;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::sparks::conformance
