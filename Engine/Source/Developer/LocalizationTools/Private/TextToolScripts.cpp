#include "TextToolCommand.h"

#include <Core/Algorithms.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <LocalizationTools/TextSync.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/LocCalls.h>
#include <SparksCompiler/PackageManifest.h>
#include <SparksCompiler/Source.h>
#include <SparksCompiler/SyntaxTree.h>
#include "CodeTextRules.h"

// text-* 명령의 Sparks 스크립트 문구 모으기다(Docs/Design/Localization 7.3절 "LZ6 구현 규칙" —
// 패키지 찾기, 루트와 domain, 진단). 패키지 찾기 범위는 게임 빌드(Rocks.Build.Cli
// SparksCompileRunner.PackageRoots)를 따른다. 다만 게임 빌드가 인자로 받아 빼는 출력·SDK 폴더는 이
// 도구가 모르므로 보통 폴더로 본다.
namespace rocks {

namespace {

constexpr StringView ToolScriptExtension = ".spark";

// 프로젝트 폴더 바로 아래에서 들어가지 않는 폴더다(대소문자 무시 — GameProjectLayout.IsExcluded).
constexpr StringView ToolScriptExcludedTopFolders[] = {"out", "Saved", "Intermediate"};

// 플러그인 루트의 Localization 폴더에서 플러그인 폴더를 얻을 때 떼는 끝이다.
constexpr StringView ToolScriptLocalizationSuffix = "/Content/Localization";

// 값 오류 메시지에 쓰는 이름이다.
constexpr CodeTextPartNames ToolScriptPartNames{"Note", "MaxChars"};

// 메시지 조립 버퍼의 처음 크기다(넘치면 allocator로 자란다).
constexpr usize ToolScriptMessageBytes = 192;

// 폴더 항목 하나다.
struct ToolScriptEntry {
    String name;
    bool folder = false;
    bool link = false;
};

struct ToolScriptListing {
    Allocator& allocator;
    Array<ToolScriptEntry>& entries;
    ErrorCode error = ErrorCode::None;
};

bool ToolScriptCollectEntry(const platform::DirectoryEntry& item, void* context) noexcept {
    auto& listing = *static_cast<ToolScriptListing*>(context);
    ToolScriptEntry entry{String(listing.allocator),
                          item.info.type == platform::FileType::Directory, item.info.isLink};
    if (auto assigned = entry.name.TryAssign(StringView(item.name, item.nameBytes)); !assigned) {
        listing.error = assigned.Error();
        return false;
    }

    if (auto pushed = listing.entries.TryPushBack(Move(entry)); !pushed) {
        listing.error = pushed.Error();
        return false;
    }

    return true;
}

bool ToolScriptIsExcludedTopFolder(StringView name) noexcept {
    for (const StringView excluded : ToolScriptExcludedTopFolders) {
        if (EqualsIgnoringAsciiCase(name, excluded)) {
            return true;
        }
    }

    return false;
}

// path가 folder이거나 그 아래면 참이다. 둘은 처음 baseBytes가 같은 기준 폴더이고, 그 바로 아래
// 이름까지는 ASCII 대소문자를 무시하고 나머지는 그대로 비교한다.
bool ToolScriptIsAtOrUnder(StringView path, StringView folder, usize baseBytes) noexcept {
    const usize bytes = folder.ByteCount();
    if (path.ByteCount() < bytes || (path.ByteCount() > bytes && path.Data()[bytes] != '/')) {
        return false;
    }

    // 기준 폴더 뒤 구분자(기준이 구분자로 끝나면 없다)를 지나 첫 이름의 끝을 찾는다.
    usize top = baseBytes + 1;
    while (top < bytes && folder.Data()[top] != '/') {
        ++top;
    }

    return EqualsIgnoringAsciiCase(path.SliceBytes(0, top), folder.SliceBytes(0, top)) &&
           path.SliceBytes(top, bytes - top) == folder.SliceBytes(top, bytes - top);
}

// 위반한 값의 자리다.
sparks::SourceSpan ToolScriptPartSpan(const sparks::LocCall& call, CodeTextPart part) noexcept {
    switch (part) {
    case CodeTextPart::Key:
        return call.keySpan;
    case CodeTextPart::Note:
        return call.noteSpan;
    case CodeTextPart::Source:
        return call.sourceSpan;
    case CodeTextPart::MaxChars:
        return call.maxCharsSpan;
    }

    return call.span;
}

} // namespace

Result<void>
TextToolCommand::PrintScriptDiagnostics(const sparks::SourceSet& sources,
                                        const sparks::DiagnosticList& diagnostics) noexcept {
    for (const sparks::Diagnostic& diagnostic : diagnostics.View()) {
        ++scanErrors_;
        StringBuilder<ToolScriptMessageBytes> message(allocator_);
        if (auto code =
                sparks::AppendDiagnosticCode(message, static_cast<uint32>(diagnostic.Code()));
            !code) {
            return code;
        }

        if (auto appended = message.TryAppendFormat(": {}", diagnostic.Message()); !appended) {
            return appended;
        }

        const sparks::SourceFile& file = sources.Get(diagnostic.Source());
        sparks::SourceLocation at;
        if (diagnostic.HasSpan()) {
            at = file.Locate(diagnostic.Span().begin);
        }

        if (auto printed =
                PrintShownDiagnostic(true, file.Path(), at.line, at.column, message.View());
            !printed) {
            return printed;
        }
    }

    return Result<void>::Success();
}

usize TextToolCommand::ScriptRoot(StringView package) const noexcept {
    // 플러그인 안의 플러그인은 없으므로(FindPlugins) 맞는 플러그인은 하나뿐이다. FindPlugins는 상수
    // `Plugins`로 열고 WalkScripts는 디스크의 이름을 쓰므로, 대소문자를 가리지 않는 파일 시스템의
    // `plugins/`도 맞도록 최상위 이름까지는 대소문자를 무시한다(그 앞 base_는 두 경로가 같다).
    for (usize index = projectRoot_ + 1; index < roots_.Size(); ++index) {
        const StringView localization = roots_[index].localizationFolder.View();
        const StringView plugin = localization.SliceBytes(
            0, localization.ByteCount() - ToolScriptLocalizationSuffix.ByteCount());
        if (ToolScriptIsAtOrUnder(package, plugin, base_.ByteCount())) {
            return index;
        }
    }

    return projectRoot_;
}

Result<void> TextToolCommand::ReadScriptFile(StringView path, StringView shown,
                                             sparks::SourceSet& sources,
                                             sparks::DiagnosticList& diagnostics,
                                             bool& usable) noexcept {
    usable = false;
    bool existed = false;
    if (auto read = ReadWholeFile(files_, path, sparks::MaxSourceBytes, bytes_, existed); !read) {
        if (read.Error() != ErrorCode::CapacityExceeded) {
            return FailedAt(path, read.Error());
        }

        ++scanErrors_;
        return Print(CommandletStream::Error,
                     "{}: error: the Sparks file is larger than {} bytes and is not read\n", shown,
                     sparks::MaxSourceBytes);
    }

    // 목록과 읽기 사이에 지워졌다(없는 파일이다).
    if (!existed) {
        return Result<void>::Success();
    }

    auto added = sources.TryAdd(
        shown, StringView(reinterpret_cast<const char*>(bytes_.Data()), bytes_.Size()),
        diagnostics);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    usable = sources.Get(added.Value()).IsUsable();
    return Result<void>::Success();
}

Result<void> TextToolCommand::AddScriptPackage(StringView relative, StringView full,
                                               ScriptPackage& package) noexcept {
    package = ScriptPackage{};
    package.inside = true;
    String path(allocator_);
    String shown(allocator_);
    if (auto joined = JoinPath(full, sparks::ManifestFileName, path); !joined) {
        return joined;
    }

    if (auto joined = JoinPath(relative, sparks::ManifestFileName, shown); !joined) {
        return joined;
    }

    sparks::SourceSet sources(allocator_);
    sparks::DiagnosticList diagnostics(allocator_);
    bool usable = false;
    if (auto read = ReadScriptFile(path.View(), shown.View(), sources, diagnostics, usable);
        !read) {
        return read;
    }

    sparks::PackageManifest manifest(allocator_);
    bool valid = false;
    if (usable) {
        auto read =
            sparks::ReadPackageManifest(sources, sparks::SourceId{0}, diagnostics, manifest);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        valid = read.Value();
    }

    diagnostics.Sort(sources);
    if (auto printed = PrintScriptDiagnostics(sources, diagnostics); !printed) {
        return printed;
    }

    if (!valid) {
        return Result<void>::Success();
    }

    ++modules_;
    TextSyncDomain added;
    if (auto assigned = added.name.TryAssign(manifest.Name()); !assigned) {
        return assigned;
    }

    if (auto appended = added.name.TryAppend(TextSyncScriptDomainSuffix); !appended) {
        return appended;
    }

    package.root = ScriptRoot(full);
    package.domain = roots_[package.root].domains.Size();
    return roots_[package.root].domains.TryPushBack(Move(added));
}

Result<void> TextToolCommand::ScanScript(StringView path, StringView shown,
                                         const ScriptPackage& package) noexcept {
    sparks::SourceSet sources(allocator_);
    sparks::DiagnosticList diagnostics(allocator_);
    bool usable = false;
    if (auto read = ReadScriptFile(path, shown, sources, diagnostics, usable); !read) {
        return read;
    }

    Array<sparks::LocCall> calls(allocator_);
    if (usable) {
        sparks::SyntaxTree tree(allocator_);
        if (auto parsed = sparks::ParseFile(sources, sparks::SourceId{0}, diagnostics, tree);
            !parsed) {
            return parsed;
        }

        // 구문 진단이 있는 트리는 복구한 모양이라 읽지 않는다.
        if (diagnostics.IsEmpty()) {
            if (auto collected =
                    sparks::CollectLocCalls(allocator_, sources, tree, diagnostics, calls);
                !collected) {
                return collected;
            }
        }
    }

    diagnostics.Sort(sources);
    if (auto printed = PrintScriptDiagnostics(sources, diagnostics); !printed) {
        return printed;
    }

    TextSyncDomain& domain = roots_[package.root].domains[package.domain];
    for (const sparks::LocCall& call : calls) {
        const sparks::SourceFile& file = sources.Get(sparks::SourceId{0});
        const CodeTextValues values{call.key.View(), call.source.View(), call.note.View(),
                                    call.maxChars};
        CodeTextPart part = CodeTextPart::Key;
        StringBuilder<ToolScriptMessageBytes> message(allocator_);
        auto checked = CheckCodeTextValues(values, ToolScriptPartNames, part, message);
        if (!checked) {
            return Result<void>::Failure(checked.Error());
        }

        if (!checked.Value()) {
            ++scanErrors_;
            const sparks::SourceLocation at = file.Locate(ToolScriptPartSpan(call, part).begin);
            if (auto printed =
                    PrintShownDiagnostic(true, shown, at.line, at.column, message.View());
                !printed) {
                return printed;
            }

            continue;
        }

        const sparks::SourceLocation at = file.Locate(call.span.begin);
        if (auto added = AddText(domain, values, shown, at.line, at.column); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TextToolCommand::WalkScripts(StringView relative, const ScriptPackage& outer,
                                          usize depth) noexcept {
    if (depth > MaxFolderDepth) {
        return TooDeep(relative);
    }

    String full(allocator_);
    const bool top = relative.IsEmpty();
    if (auto joined = top ? full.TryAssign(base_) : JoinPath(base_, relative, full); !joined) {
        return joined;
    }

    Array<ToolScriptEntry> entries(allocator_);
    ToolScriptListing listing{allocator_, entries};
    const platform::FileStatus listed = files_.EnumerateDirectory(
        full.View().Data(), full.View().ByteCount(), ToolScriptCollectEntry, &listing);
    if (listing.error != ErrorCode::None) {
        return Result<void>::Failure(listing.error);
    }

    if (!listed) {
        return FailedAt(full.View(), FileErrorCode(listed));
    }

    algo::Sort(entries.View(),
               [](const ToolScriptEntry& left, const ToolScriptEntry& right) noexcept {
                   return StringView::CompareBytes(left.name.View(), right.name.View()) < 0;
               });

    ScriptPackage package = outer;
    for (const ToolScriptEntry& entry : entries) {
        if (entry.folder || entry.link ||
            !EqualsIgnoringAsciiCase(entry.name.View(), sparks::ManifestFileName)) {
            continue;
        }

        if (top) {
            ++scanErrors_;
            return PrintDiagnostic(true, full.View(), 0, 0,
                                   "the project root is a Sparks package; put the Sparks packages "
                                   "in folders below the project, such as Scripts/");
        }

        // 게임 빌드가 이 파일을 찾는지는 파일 시스템의 대소문자 규칙에 달렸으므로 이름을 고치게
        // 한다. 안의 파일은 manifest를 읽지 못한 패키지처럼 읽지 않는다.
        if (entry.name.View() != sparks::ManifestFileName) {
            ++scanErrors_;
            package = ScriptPackage{};
            package.inside = true;
            String shown(allocator_);
            if (auto joined = JoinPath(relative, entry.name.View(), shown); !joined) {
                return joined;
            }

            StringBuilder<ToolScriptMessageBytes> message(allocator_);
            if (auto appended = message.TryAppendFormat("the Sparks manifest must be named {}",
                                                        sparks::ManifestFileName);
                !appended) {
                return appended;
            }

            if (auto printed = PrintShownDiagnostic(true, shown.View(), 0, 0, message.View());
                !printed) {
                return printed;
            }

            continue;
        }

        if (auto added = AddScriptPackage(relative, full.View(), package); !added) {
            return added;
        }
    }

    for (const ToolScriptEntry& entry : entries) {
        const StringView name = entry.name.View();
        const bool hidden = name.StartsWith(".", StringComparison::CaseSensitive);
        const bool mayBeFolder = entry.folder || entry.link;
        if (mayBeFolder && (hidden || (top && ToolScriptIsExcludedTopFolder(name)))) {
            continue;
        }

        // 이름이 확장자뿐인 파일은 스크립트가 아니다(SparksTools와 같다).
        const bool script = package.inside && !entry.folder &&
                            name.ByteCount() > ToolScriptExtension.ByteCount() &&
                            name.EndsWith(ToolScriptExtension, StringComparison::CaseSensitive);
        if (!mayBeFolder && !script) {
            continue;
        }

        String shown(allocator_);
        if (auto joined = top ? shown.TryAssign(name) : JoinPath(relative, name, shown); !joined) {
            return joined;
        }

        if (entry.link) {
            ++scanErrors_;
            if (auto printed = PrintShownDiagnostic(
                    true, shown.View(), 0, 0, "the Sparks package search does not follow links");
                !printed) {
                return printed;
            }

            continue;
        }

        if (entry.folder) {
            if (auto walked = WalkScripts(shown.View(), package, depth + 1); !walked) {
                return walked;
            }

            continue;
        }

        // manifest를 읽지 못한 패키지의 파일은 읽지 않는다(문구를 둘 domain이 없다).
        if (package.domain == IndexNone) {
            continue;
        }

        String path(allocator_);
        if (auto joined = JoinPath(full.View(), name, path); !joined) {
            return joined;
        }

        if (auto scanned = ScanScript(path.View(), shown.View(), package); !scanned) {
            return scanned;
        }
    }

    return Result<void>::Success();
}

Result<void> TextToolCommand::CollectScripts() noexcept {
    return WalkScripts(StringView(), ScriptPackage{}, 0);
}

} // namespace rocks
