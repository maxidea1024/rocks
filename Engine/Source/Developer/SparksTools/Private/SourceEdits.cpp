#include "SourceEdits.h"

namespace rocks::sparks::tools::detail {

namespace {

constexpr StringView SourceLineFeed = "\n";
constexpr StringView SourceCrLf = "\r\n";
constexpr StringView SourceLineComment = "//";
constexpr StringView SourceImportKeyword = "import ";
constexpr StringView SourceImportEnd = ";";
constexpr StringView SourcePackageSeparator = ".";
constexpr uint32 SourceFileImportsChild = 0; // SyntaxTree.h의 File 배치

bool SourceIsBlank(char value) noexcept {
    return value == ' ' || value == '\t';
}

} // namespace

uint32 SourceLineStart(StringView text, uint32 contentBegin, uint32 offset) noexcept {
    uint32 at = offset;
    while (at > contentBegin && text.Data()[at - 1] != '\n') {
        --at;
    }

    return at;
}

uint32 SourceNextLineStart(StringView text, uint32 offset) noexcept {
    uint32 at = offset;
    while (at < text.ByteCount() && text.Data()[at] != '\n') {
        ++at;
    }

    return at < text.ByteCount() ? at + 1 : at;
}

StringView SourceLineEnding(StringView text, uint32 contentBegin) noexcept {
    for (usize at = contentBegin; at < text.ByteCount(); ++at) {
        if (text.Data()[at] == '\n') {
            return at > contentBegin && text.Data()[at - 1] == '\r' ? SourceCrLf : SourceLineFeed;
        }
    }

    return SourceLineFeed;
}

StringView SourceIndent(StringView text, uint32 contentBegin, uint32 offset) noexcept {
    const uint32 begin = SourceLineStart(text, contentBegin, offset);
    uint32 end = begin;
    while (end < text.ByteCount() && SourceIsBlank(text.Data()[end])) {
        ++end;
    }

    return StringView(text.Data() + begin, end - begin);
}

bool SourceLineRestIsBlank(StringView text, uint32 offset) noexcept {
    uint32 rest = offset;
    while (rest < text.ByteCount() && SourceIsBlank(text.Data()[rest])) {
        ++rest;
    }

    const StringView tail(text.Data() + rest, text.ByteCount() - rest);
    return tail.IsEmpty() || tail.Data()[0] == '\n' || tail.Data()[0] == '\r' ||
           tail.StartsWith(SourceLineComment, StringComparison::CaseSensitive);
}

bool AppendImportStatement(const Compilation& compilation, uint32 module, uint32 target,
                           StringBuilderBase& line) noexcept {
    const uint32 package = compilation.ModulePackage(module);
    const uint32 targetPackage = compilation.ModulePackage(target);
    const StringView path = compilation.ModuleImportPath(target);
    if (path.IsEmpty() || package == NoPackage || targetPackage == NoPackage) {
        return false;
    }

    line.Append(SourceImportKeyword);
    if (targetPackage != package) {
        line.Append(compilation.Manifest(targetPackage).Name()).Append(SourcePackageSeparator);
    }

    line.Append(path).Append(SourceImportEnd);
    return true;
}

bool PlanImports(const Compilation& compilation, const SourceSet& sources, uint32 module,
                 Span<const uint32> targets, uint32& at, StringBuilderBase& inserted) noexcept {
    const SyntaxTree* tree = compilation.ModuleTree(module);
    if (tree == nullptr || targets.IsEmpty()) {
        return false;
    }

    const SourceFile& file = sources.Get(compilation.ModuleSource(module));
    const StringView text = file.Text();
    const StringView ending = SourceLineEnding(text, file.ContentBegin());
    uint32 last = NoNode;
    const uint32 imports = tree->Child(tree->Root(), SourceFileImportsChild);
    if (imports != NoNode) {
        for (const uint32 node : tree->Children(imports)) {
            last = node != NoNode && tree->Node(node).kind == SyntaxKind::Import ? node : last;
        }
    }

    const uint32 end = last == NoNode ? 0 : tree->Node(last).span.end;
    const bool sameLine = last != NoNode && !SourceLineRestIsBlank(text, end);
    at = last == NoNode ? file.ContentBegin() : (sameLine ? end : SourceNextLineStart(text, end));
    if (last != NoNode && !sameLine && at == text.ByteCount() &&
        (at == 0 || text.Data()[at - 1] != '\n')) {
        inserted.Append(ending); // 마지막 import가 원문 끝 줄이다
    }

    for (const uint32 target : targets) {
        if (sameLine) {
            inserted.Append(ending);
        }

        if (!AppendImportStatement(compilation, module, target, inserted)) {
            return false;
        }

        if (!sameLine) {
            inserted.Append(ending);
        }
    }

    if (last == NoNode) {
        inserted.Append(ending);
    }

    return true;
}

} // namespace rocks::sparks::tools::detail
