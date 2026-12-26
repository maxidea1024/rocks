#include <SparksCompiler/Snippet.h>

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Lexer.h>
#include <SparksCompiler/PackageManifest.h>
#include <SparksCompiler/Source.h>
#include <SparksCompiler/SyntaxTree.h>

namespace rocks::sparks {

namespace {

constexpr StringView SnippetExtension = ".spark";
constexpr StringView SnippetNameStem = "Eval";

// 보낸 글을 싼 원문에서 글이 시작하는 줄이다. 그 앞 줄은 도구가 넣은 import와 함수 머리다.
constexpr uint32 SnippetFirstLine = SnippetLinesBefore + 1;

Result<void> AppendString(Allocator& allocator, Array<String>& out, StringView text) noexcept {
    String copy(allocator);
    if (auto assigned = copy.TryAssign(text); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(copy));
}

// 모듈 파일 경로 `Combat/Score.spark`의 import 경로 `Combat.Score`를 쓴다.
void AppendImportPath(StringBuilderBase& out, StringView path) noexcept {
    const StringView stem =
        path.EndsWith(SnippetExtension, StringComparison::CaseSensitive)
            ? path.SliceBytes(0, path.ByteCount() - SnippetExtension.ByteCount())
            : path;
    usize begin = 0;
    for (usize at = 0; at <= stem.ByteCount(); ++at) {
        if (at == stem.ByteCount() || stem.Data()[at] == '/') {
            out.Append(begin == 0 ? "" : ".").Append(stem.SliceBytes(begin, at - begin));
            begin = at + 1;
        }
    }
}

// 진단들을 한 줄씩 쓴다. module의 진단은 보낸 글의 줄·열로 쓴다.
void AppendProblems(StringBuilderBase& out, const SourceSet& sources,
                    const DiagnosticList& diagnostics, SourceId module, uint32 lines) noexcept {
    for (const Diagnostic& diagnostic : diagnostics.View()) {
        const SourceFile& file = sources.Get(diagnostic.Source());
        if (!(diagnostic.Source() == module)) {
            out.AppendFormat("{}: ", file.Path());
        } else if (diagnostic.HasSpan()) {
            SourceLocation at = file.Locate(diagnostic.Span().begin);
            if (at.line >= SnippetFirstLine + lines) {
                // 닫는 `}`에서 알린 진단은 글의 끝을 가리킨다.
                at = file.Locate(file.LineBegin(SnippetFirstLine + lines) - 1);
            }

            if (at.line >= SnippetFirstLine) {
                out.AppendFormat("{}:{}: ", at.line - SnippetFirstLine + 1, at.column);
            }
        }

        out.AppendFormat("error S{:04}: {}", static_cast<uint32>(diagnostic.Code()),
                         diagnostic.Message());
        if (!diagnostic.Fix().IsEmpty()) {
            out.AppendFormat(" {}", diagnostic.Fix());
        }

        out.Append("\n");
    }
}

} // namespace

SnippetCompiler::SnippetCompiler(Allocator& allocator) noexcept
    : allocator_(&allocator), declarations_(allocator), packages_(allocator), modules_(allocator),
      exports_(allocator), importPaths_(allocator), imports_(allocator), services_(allocator),
      servicePackages_(allocator) {
}

Result<void> SnippetCompiler::Open(ScriptDeclarations&& declarations,
                                   StringBuilderBase& reason) noexcept {
    open_ = false;
    packages_.Clear();
    modules_.Clear();
    exports_.Clear();
    importPaths_.Clear();
    imports_.Clear();
    services_.Clear();
    servicePackages_.Clear();
    declarations_ = Move(declarations);
    auto read = ReadManifests();
    if (read) {
        read = ReadModules();
    }

    if (read) {
        read = ResolveImports();
    }

    if (!read) {
        if (read.Error() != ErrorCode::OutOfMemory) {
            reason.Append("the Sparks declarations cannot be used: a file does not compile");
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        return read;
    }

    algo::Sort(exports_.View(), [](const Export& left, const Export& right) noexcept {
        const int order = StringView::CompareBytes(left.name, right.name);
        return order != 0 ? order < 0 : left.module < right.module;
    });
    open_ = true;
    return Result<void>::Success();
}

Result<void> SnippetCompiler::ReadManifests() noexcept {
    for (const DeclarationFile& file : declarations_.Files()) {
        if (file.kind != DeclarationKind::Manifest) {
            continue;
        }

        SourceSet sources(*allocator_);
        DiagnosticList diagnostics(*allocator_);
        auto id = sources.TryAdd(file.path.View(), file.text.View(), diagnostics);
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        PackageManifest manifest(*allocator_);
        auto read = ReadPackageManifest(sources, id.Value(), diagnostics, manifest);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (!read.Value()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        Package package(*allocator_);
        if (auto named = package.name.TryAssign(manifest.Name()); !named) {
            return named;
        }

        for (const ManifestName& service : manifest.Services()) {
            if (auto added = AppendString(*allocator_, services_, manifest.Text(service)); !added) {
                return added;
            }

            if (auto pushed = servicePackages_.TryPushBack(file.package); !pushed) {
                return pushed;
            }
        }

        if (auto pushed = packages_.TryPushBack(Move(package)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> SnippetCompiler::ReadModules() noexcept {
    const Span<const DeclarationFile> files = declarations_.Files();
    for (uint32 at = 0; at < files.Size(); ++at) {
        if (files[at].kind != DeclarationKind::Module) {
            continue;
        }

        Module module(*allocator_);
        module.file = at;
        module.package = files[at].package;
        StringBuilder<> path(*allocator_);
        AppendImportPath(path, files[at].path.View());
        if (path.HasFailed()) {
            return path.Status();
        }

        if (auto named = module.path.TryAssign(path.View()); !named) {
            return named;
        }

        if (auto pushed = modules_.TryPushBack(Move(module)); !pushed) {
            return pushed;
        }

        if (auto read = ReadModule(static_cast<uint32>(modules_.Size() - 1)); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> SnippetCompiler::ReadModule(uint32 module) noexcept {
    Module& entry = modules_[module];
    const DeclarationFile& file = declarations_.Files()[entry.file];
    const StringView text = file.text.View();
    SourceSet sources(*allocator_);
    DiagnosticList diagnostics(*allocator_);
    auto id = sources.TryAdd(file.path.View(), text, diagnostics);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    if (!sources.Get(id.Value()).IsUsable()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    SyntaxTree tree(*allocator_);
    if (auto parsed = ParseFile(sources, id.Value(), diagnostics, tree); !parsed) {
        return parsed;
    }

    if (!diagnostics.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const auto nameOf = [&](uint32 node) noexcept {
        const SourceSpan span = tree.Tokens()[tree.Node(node).token].span;
        return text.SliceBytes(span.begin, span.end - span.begin);
    };
    entry.firstImport = static_cast<uint32>(importPaths_.Size());
    for (const uint32 import : tree.Children(tree.Child(tree.Root(), 0))) {
        StringBuilder<> path(*allocator_);
        for (const uint32 name : tree.Children(tree.Child(import, 0))) {
            path.Append(path.IsEmpty() ? "" : ".").Append(nameOf(name));
        }

        if (path.HasFailed()) {
            return path.Status();
        }

        if (auto added = AppendString(*allocator_, importPaths_, path.View()); !added) {
            return added;
        }

        ++entry.importCount;
    }

    for (const uint32 declaration : tree.Children(tree.Child(tree.Root(), 1))) {
        switch (tree.Node(declaration).kind) {
        case SyntaxKind::Class:
        case SyntaxKind::Interface:
        case SyntaxKind::Struct:
        case SyntaxKind::Enum:
        case SyntaxKind::Const:
        case SyntaxKind::Function:
            if (auto pushed =
                    exports_.TryPushBack(Export{nameOf(tree.Child(declaration, 2)), module});
                !pushed) {
                return pushed;
            }

            break;
        default:
            break;
        }
    }

    return Result<void>::Success();
}

uint32 SnippetCompiler::FindPackage(StringView name) const noexcept {
    for (uint32 package = 0; package < packages_.Size(); ++package) {
        if (packages_[package].name.View() == name) {
            return package;
        }
    }

    return NoEntry;
}

uint32 SnippetCompiler::FindModule(uint32 package, StringView path) const noexcept {
    for (uint32 module = 0; module < modules_.Size(); ++module) {
        if (modules_[module].package == package && modules_[module].path.View() == path) {
            return module;
        }
    }

    return NoEntry;
}

Result<void> SnippetCompiler::ResolveImports() noexcept {
    if (auto sized = imports_.TryResize(importPaths_.Size()); !sized) {
        return sized;
    }

    for (const Module& module : modules_) {
        for (uint32 at = module.firstImport; at < module.firstImport + module.importCount; ++at) {
            // 의존 패키지의 모듈은 패키지 이름으로 시작한다. 모듈의 첫 폴더는 의존 패키지와 이름이
            // 같을 수 없으므로(S1109) 자기 패키지에 있으면 그것이다.
            const StringView path = importPaths_[at].View();
            uint32 target = FindModule(module.package, path);
            const usize dot = path.Find(".", StringComparison::CaseSensitive);
            if (target == NoEntry && dot != StringView::NotFound) {
                const uint32 package = FindPackage(path.SliceBytes(0, dot));
                target =
                    package == NoEntry
                        ? NoEntry
                        : FindModule(package, path.SliceBytes(dot + 1, path.ByteCount() - dot - 1));
            }

            imports_[at] = target;
        }
    }

    // service 클래스 경로의 마지막 마디는 클래스 이름이다.
    for (usize at = 0; at < services_.Size(); ++at) {
        const StringView path = services_[at].View();
        usize end = path.ByteCount();
        while (end > 0 && path.Data()[end - 1] != '.') {
            --end;
        }

        const uint32 module =
            end == 0 ? NoEntry : FindModule(servicePackages_[at], path.SliceBytes(0, end - 1));
        if (module != NoEntry) {
            modules_[module].service = true;
        }
    }

    return Result<void>::Success();
}

Result<void> SnippetCompiler::MakeName(StringBuilderBase& out) const noexcept {
    for (uint32 number = 1;; ++number) {
        out.Clear();
        out.Append(SnippetNameStem);
        if (number > 1) {
            out.AppendFormat("{}", number);
        }

        if (out.HasFailed()) {
            return out.Status();
        }

        bool used = FindPackage(out.View()) != NoEntry;
        for (const Module& module : modules_) {
            used = used || module.path.View() == out.View();
        }

        for (const Export& entry : exports_) {
            used = used || entry.name == out.View();
        }

        if (!used) {
            return Result<void>::Success();
        }
    }
}

// tokens[at]이 호출의 인자 이름(`Hit(Amount: 2)`)인지다. Map 리터럴의 키(`[Limit: 1]`)는 식이다.
static bool IsArgumentName(Span<const Token> tokens, usize at) noexcept {
    if (at == 0 || tokens[at + 1].kind != TokenKind::Colon) { // 끝에는 EndOfFile이 있다
        return false;
    }

    // 이름을 담은 가장 안쪽 괄호를 찾는다.
    usize closed = 0;
    for (usize back = at; back > 0; --back) {
        switch (tokens[back - 1].kind) {
        case TokenKind::RightParen:
        case TokenKind::RightBracket:
        case TokenKind::RightBrace:
            ++closed;
            break;
        case TokenKind::LeftParen:
        case TokenKind::LeftBracket:
        case TokenKind::LeftBrace:
            if (closed == 0) {
                return tokens[back - 1].kind == TokenKind::LeftParen;
            }

            --closed;
            break;
        default:
            break;
        }
    }

    return false;
}

Result<bool> SnippetCompiler::ChooseModules(const SourceFile& file, Span<const Token> tokens,
                                            StringView preferred, Array<uint8>& chosen,
                                            StringBuilderBase& problems) const noexcept {
    const StringView source = file.Text();
    bool clear = true;
    for (usize at = 0; at < tokens.Size(); ++at) {
        const TokenKind before = at == 0 ? TokenKind::EndOfFile : tokens[at - 1].kind;
        if (tokens[at].kind != TokenKind::Identifier || before == TokenKind::Dot ||
            before == TokenKind::QuestionDot || IsArgumentName(tokens, at)) {
            continue;
        }

        const SourceSpan span = tokens[at].span;
        const StringView name = source.SliceBytes(span.begin, span.end - span.begin);
        usize first = 0;
        usize end = exports_.Size();
        while (first < end) {
            const usize middle = first + (end - first) / 2;
            if (StringView::CompareBytes(exports_[middle].name, name) < 0) {
                first = middle + 1;
            } else {
                end = middle;
            }
        }

        // 공개한 모듈이 하나면 그 모듈, 여럿이면 preferred다.
        usize count = 0;
        uint32 module = NoEntry;
        while (first + count < exports_.Size() && exports_[first + count].name == name) {
            const uint32 candidate = exports_[first + count].module;
            ++count;
            if (count == 1 || modules_[candidate].path.View() == preferred) {
                module = candidate;
            }
        }

        if (count == 0) {
            continue;
        }

        if (count > 1 && modules_[module].path.View() != preferred) {
            const SourceLocation where = file.Locate(span.begin);
            problems.AppendFormat("{}:{}: error: '{}' is declared by several modules:", where.line,
                                  where.column, name);
            for (usize index = 0; index < count; ++index) {
                const Module& entry = modules_[exports_[first + index].module];
                problems.AppendFormat("{} {}.{}", index == 0 ? "" : ",",
                                      packages_[entry.package].name.View(), entry.path.View());
            }

            problems.Append(". Name the module to use.\n");
            clear = false;
            continue;
        }

        chosen[module] = 1;
    }

    return problems.HasFailed() ? Result<bool>::Failure(problems.Status().Error())
                                : Result<bool>::Success(clear);
}

Result<bool> SnippetCompiler::Compile(StringView source, StringView module, BytecodeModule& out,
                                      StringBuilderBase& problems) noexcept {
    if (!open_) {
        return Result<bool>::Failure(ErrorCode::WrongContext);
    }

    if (source.ByteCount() > MaxSnippetBytes) {
        return Result<bool>::Failure(ErrorCode::CapacityExceeded);
    }

    // 어휘 오류는 아래에서 싼 글을 분석하며 알린다.
    SourceSet given(*allocator_);
    DiagnosticList ignored(*allocator_);
    Array<Token> tokens(*allocator_);
    auto givenId = given.TryAdd("Eval.spark", source, ignored);
    if (!givenId) {
        return Result<bool>::Failure(givenId.Error());
    }

    if (!given.Get(givenId.Value()).IsUsable()) {
        problems.Append("error: The text is not UTF-8.\n");
        return problems.HasFailed() ? Result<bool>::Failure(problems.Status().Error())
                                    : Result<bool>::Success(false);
    }

    if (auto read = Tokenize(given, givenId.Value(), ignored, tokens); !read) {
        return Result<bool>::Failure(read.Error());
    }

    // 글이 이름을 쓴 모듈이다. 그 모듈들만 import한다.
    Array<uint8> chosen(*allocator_);
    if (auto sized = chosen.TryResize(modules_.Size()); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    for (uint8& mark : chosen) {
        mark = 0;
    }

    auto clear = ChooseModules(given.Get(givenId.Value()), tokens.View(), module, chosen, problems);
    if (!clear || !clear.Value()) {
        return clear;
    }

    StringBuilder<64> name(*allocator_);
    if (auto made = MakeName(name); !made) {
        return Result<bool>::Failure(made.Error());
    }

    StringBuilder<> text(*allocator_);
    // 겹친 이름은 앞의 import가 정하므로 고른 모듈을 먼저 적는다. 고른 모듈의 것이 아닌 겹친 이름은
    // 글에 없다(ChooseModules).
    uint32 imports = 0;
    for (const bool wanted : {true, false}) {
        for (uint32 at = 0; at < modules_.Size(); ++at) {
            const Module& entry = modules_[at];
            if (chosen[at] != 0 && (entry.path.View() == module) == wanted) {
                text.AppendFormat("import {}.{}; ", packages_[entry.package].name.View(),
                                  entry.path.View());
                ++imports;
            }
        }
    }

    text.AppendFormat("@test fn {}() {{\n", name.View());
    // 마지막 문장의 `;`는 빠져도 된다.
    TokenKind last = TokenKind::Semicolon;
    for (const Token& token : tokens) {
        last = token.kind == TokenKind::EndOfFile || token.kind == TokenKind::DocComment
                   ? last
                   : token.kind;
    }

    const bool closed = last == TokenKind::Semicolon || last == TokenKind::LeftBrace ||
                        last == TokenKind::RightBrace;
    text.Append(source).Append(closed ? "\n}" : "\n;}");
    const usize end = text.ByteCount();
    text.Append("\n");
    if (text.HasFailed()) {
        return Result<bool>::Failure(text.Status().Error());
    }

    uint32 lines = 1;
    for (const char character : Span<const char>(source.Data(), source.ByteCount())) {
        lines += character == '\n' ? 1 : 0;
    }

    // 글이 함수 본문 하나를 꼭 채우는지 먼저 본다(`} fn Other() {`는 선언이다).
    {
        SourceSet sources(*allocator_);
        DiagnosticList diagnostics(*allocator_);
        SyntaxTree tree(*allocator_);
        auto id = sources.TryAdd("Eval.spark", text.View(), diagnostics);
        if (!id) {
            return Result<bool>::Failure(id.Error());
        }

        if (auto parsed = ParseFile(sources, id.Value(), diagnostics, tree); !parsed) {
            return Result<bool>::Failure(parsed.Error());
        }

        if (!diagnostics.IsEmpty()) {
            AppendProblems(problems, sources, diagnostics, id.Value(), lines);
            return problems.HasFailed() ? Result<bool>::Failure(problems.Status().Error())
                                        : Result<bool>::Success(false);
        }

        const uint32 list = tree.Child(tree.Root(), 1);
        const bool whole = tree.Node(tree.Child(tree.Root(), 0)).childCount == imports &&
                           tree.Node(list).childCount == 1 &&
                           tree.Node(tree.Child(list, 0)).span.end == end;
        if (!whole) {
            problems.Append("error: Send statements and expressions only. Types, functions and "
                            "imports cannot be declared here.\n");
            return problems.HasFailed() ? Result<bool>::Failure(problems.Status().Error())
                                        : Result<bool>::Success(false);
        }
    }

    // 고른 모듈과 service 모듈이 거쳐 import하는 모듈까지 컴파일에 넣는다.
    Array<uint32> pending(*allocator_);
    if (auto reserved = pending.TryReserve(modules_.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (uint32 at = 0; at < modules_.Size(); ++at) {
        if (chosen[at] != 0 || modules_[at].service) {
            chosen[at] = 1;
            static_cast<void>(pending.TryPushBack(at)); // 예약했다(모듈마다 한 번)
        }
    }

    while (!pending.IsEmpty()) {
        const Module& entry = modules_[pending.TryPopBack().Value()]; // 비어 있지 않다
        for (uint32 at = entry.firstImport; at < entry.firstImport + entry.importCount; ++at) {
            const uint32 target = imports_[at];
            if (target != NoEntry && chosen[target] == 0) {
                chosen[target] = 1;
                static_cast<void>(pending.TryPushBack(target)); // 예약했다
            }
        }
    }

    SourceSet sources(*allocator_);
    DiagnosticList diagnostics(*allocator_);
    Compilation compilation(*allocator_, sources);
    uint32 next = 0; // 다음 모듈의 번호
    for (const DeclarationFile& file : declarations_.Files()) {
        if (file.kind == DeclarationKind::Module && chosen[next++] == 0) {
            continue;
        }

        auto id = sources.TryAdd(file.path.View(), file.text.View(), diagnostics);
        if (!id) {
            return Result<bool>::Failure(id.Error());
        }

        Result<void> added = Result<void>::Success();
        switch (file.kind) {
        case DeclarationKind::Schema:
            added = compilation.AddBindingSchema(id.Value());
            break;
        case DeclarationKind::Dictionary:
            added = compilation.AddLiteralDictionary(id.Value());
            break;
        case DeclarationKind::Manifest:
            if (auto package = compilation.AddPackage(id.Value()); !package) {
                added = Result<void>::Failure(package.Error());
            }

            break;
        case DeclarationKind::Ids:
            added = compilation.AddIdManifest(file.package, id.Value());
            break;
        default:
            if (auto entry = compilation.AddModule(file.package, id.Value(), file.path.View());
                !entry) {
                added = Result<void>::Failure(entry.Error());
            }

            break;
        }

        if (!added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    // 글의 모듈은 모든 패키지에 의존하는 임시 패키지에 둔다.
    StringBuilder<> manifest(*allocator_);
    manifest.AppendFormat("{{ name: \"{}\", sparks: 1, profile: \"full\", dependencies: [",
                          name.View());
    for (usize at = 0; at < packages_.Size(); ++at) {
        manifest.AppendFormat("{}\"{}\"", at == 0 ? "" : ", ", packages_[at].name.View());
    }

    manifest.Append("] }");
    StringBuilder<64> path(*allocator_);
    path.Append(name.View()).Append(SnippetExtension);
    if (manifest.HasFailed() || path.HasFailed()) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    auto manifestId = sources.TryAdd("Eval/SparksPackage.json5", manifest.View(), diagnostics);
    if (!manifestId) {
        return Result<bool>::Failure(manifestId.Error());
    }

    auto sourceId = sources.TryAdd(path.View(), text.View(), diagnostics);
    if (!sourceId) {
        return Result<bool>::Failure(sourceId.Error());
    }

    auto package = compilation.AddPackage(manifestId.Value());
    if (!package) {
        return Result<bool>::Failure(package.Error());
    }

    auto snippet = compilation.AddModule(package.Value(), sourceId.Value(), path.View());
    if (!snippet) {
        return Result<bool>::Failure(snippet.Error());
    }

    if (auto set = compilation.SetSnippet(snippet.Value()); !set) {
        return Result<bool>::Failure(set.Error());
    }

    if (auto checked = compilation.Check(diagnostics); !checked) {
        return Result<bool>::Failure(checked.Error());
    }

    diagnostics.Sort(sources);
    AppendProblems(problems, sources, diagnostics, sourceId.Value(), lines);
    if (problems.HasFailed()) {
        return Result<bool>::Failure(problems.Status().Error());
    }

    return Result<bool>::Success(compilation.TakeModuleBytecode(snippet.Value(), out));
}

} // namespace rocks::sparks
