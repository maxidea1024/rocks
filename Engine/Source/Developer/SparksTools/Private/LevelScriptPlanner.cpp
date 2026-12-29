#include "LevelScriptPlanner.h"
#include "SourceEdits.h"

namespace rocks::sparks::tools::detail {

namespace {

constexpr usize LevelScriptTextBytes = 256;
constexpr uint32 LevelScriptWholeFile = NumericLimits<uint32>::Max();
constexpr StringView LevelScriptBaseName = "LevelScript";
constexpr StringView LevelScriptEditAttribute = "edit";
constexpr StringView LevelScriptIndentStep = "    ";
constexpr char LevelScriptPathSeparator = '/';

// 구문 오류 코드의 끝이다(S01xx 어휘, S02xx 구문 — SparksLanguage 8.1절).
constexpr uint32 LevelScriptSyntaxCodeEnd = 300;

// 구문 트리 자식 자리다(SyntaxTree.h 배치).
constexpr uint32 LevelScriptNameChild = 2;
constexpr uint32 LevelScriptMembersChild = 4;
constexpr uint32 LevelScriptAttributesChild = 1;
constexpr uint32 LevelScriptHandlerPathChild = 2;
constexpr uint32 LevelScriptHandlerBlockChild = 4;
constexpr uint32 LevelScriptEventParametersChild = 3;
constexpr uint32 LevelScriptExtensionParametersChild = 4;
constexpr uint32 LevelScriptImportAliasChild = 1;
constexpr usize LevelScriptHandlerPathNames = 2;

constexpr uint32 LevelScriptFileDeclarationsChild = 1;

// 편집 전 원문의 진단 하나다. region은 그 자리를 담은 멤버나 선언이다(없으면 빈 범위).
struct KnownDiagnostic {
    uint32 source = 0;
    DiagnosticCode code{};
    uint32 at = LevelScriptWholeFile;
    SourceSpan region{};
};

bool IsLevelScriptIdentifier(StringView name) noexcept {
    if (name.IsEmpty()) {
        return false;
    }

    for (usize at = 0; at < name.ByteCount(); ++at) {
        const char value = name.Data()[at];
        const bool letter = (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z');
        const bool digit = value >= '0' && value <= '9';
        if (!letter && !(digit && at != 0)) {
            return false;
        }
    }

    return true;
}

// `<패키지>/<폴더>/<모듈>`의 조각이 모두 식별자인지다.
bool IsLevelScriptModulePath(StringView path) noexcept {
    usize begin = 0;
    for (usize at = 0; at <= path.ByteCount(); ++at) {
        if (at < path.ByteCount() && path.Data()[at] != LevelScriptPathSeparator) {
            continue;
        }

        if (!IsLevelScriptIdentifier(StringView(path.Data() + begin, at - begin))) {
            return false;
        }

        begin = at + 1;
    }

    return true;
}

bool SpanContains(SourceSpan span, uint32 offset) noexcept {
    return span.begin <= offset && offset < span.end;
}

// offset을 담은 클래스 멤버나, 클래스가 아닌 최상위 선언의 범위다(없으면 빈 범위).
SourceSpan DiagnosticRegion(const SyntaxTree& tree, uint32 offset) noexcept {
    const uint32 declarations = tree.Child(tree.Root(), LevelScriptFileDeclarationsChild);
    if (declarations == NoNode) {
        return SourceSpan{};
    }

    for (const uint32 declaration : tree.Children(declarations)) {
        if (declaration == NoNode || !SpanContains(tree.Node(declaration).span, offset)) {
            continue;
        }

        if (tree.Node(declaration).kind != SyntaxKind::Class) {
            return tree.Node(declaration).span;
        }

        const uint32 members = tree.Child(declaration, LevelScriptMembersChild);
        if (members == NoNode) {
            return SourceSpan{};
        }

        for (const uint32 member : tree.Children(members)) {
            if (member != NoNode && SpanContains(tree.Node(member).span, offset)) {
                return tree.Node(member).span;
            }
        }
    }

    return SourceSpan{};
}

bool IsFieldSymbol(SymbolKind kind) noexcept {
    return kind == SymbolKind::Field || kind == SymbolKind::EngineField;
}

class LevelScriptPlanner final {
public:
    LevelScriptPlanner(Allocator& allocator, LevelScriptCompiler& compiler,
                       const LevelScriptEditRequest& request, LevelScriptEdit& out) noexcept
        : allocator_(allocator), compiler_(compiler), request_(request), out_(out),
          known_(allocator), imports_(allocator) {
    }

    Result<bool> Run(StringView text) noexcept;

private:
    template <typename... Args>
    Result<bool> Reject(StringView format, Args&&... args) noexcept;
    Result<bool> CheckRequest() noexcept;
    Result<bool> Start(StringView text) noexcept;
    Result<bool> Recompile() noexcept;
    Result<bool> CheckDiagnostics() noexcept;
    bool IsKnown(const Diagnostic& diagnostic) const noexcept;
    Result<void> Insert(uint32 at, StringView text) noexcept;
    Result<bool> InsertImports() noexcept;
    Result<bool> FindTarget(uint32& target) noexcept;
    Result<bool> AddReference() noexcept;
    Result<bool> AddHandler() noexcept;
    Result<bool> FindEvent(uint32 type, uint32& event) noexcept;
    Result<void> AppendType(uint32 type, StringBuilderBase& out) noexcept;
    Result<void> AppendSymbolName(uint32 symbol, StringBuilderBase& out) noexcept;
    Result<void> AppendParameters(uint32 event, StringBuilderBase& types,
                                  StringBuilderBase& names) noexcept;
    void PlaceField(StringView declaration, uint32& at, StringBuilderBase& text) const noexcept;
    void PlaceHandler(StringView head, StringView note, uint32& at, uint32& cursor,
                      StringBuilderBase& text) const noexcept;

    const Symbol& SymbolAt(uint32 symbol) const noexcept {
        return compiled_.compilation->Symbols()[symbol];
    }

    const SourceFile& File() const noexcept {
        return compiled_.sources->Get(compiled_.compilation->ModuleSource(compiled_.module));
    }

    const SyntaxTree& Tree() const noexcept {
        return *compiled_.compilation->ModuleTree(compiled_.module);
    }

    StringView Slice(SourceSpan span) const noexcept {
        return StringView(File().Text().Data() + span.begin, span.end - span.begin);
    }

    StringView TokenText(uint32 node) const noexcept {
        const SyntaxTree& tree = Tree();
        return node == NoNode || tree.Node(node).token == NoToken
                   ? StringView()
                   : Slice(tree.Tokens()[tree.Node(node).token].span);
    }

    uint32 OwnSource() const noexcept {
        return compiled_.compilation->ModuleSource(compiled_.module).index;
    }

    const SyntaxTree* TreeOfSource(uint32 source) const noexcept;
    bool CanImport(uint32 module) const noexcept;
    StringView IndentStep(StringView outer) const noexcept;
    uint32 FindClass() const noexcept;
    bool IsLevelScript(uint32 symbol) const noexcept;
    uint32 FindMember(uint32 owner, StringView name) const noexcept;
    uint32 TypeSymbol(uint32 type) const noexcept;
    bool HasEditAttribute(uint32 field) const noexcept;
    uint32 FindHandler() const noexcept;
    bool IsVisibleModule(uint32 module, StringView& alias) const noexcept;
    bool IsExtensionEvent(uint32 symbol) const noexcept;
    uint32 ClassMembers() const noexcept;
    uint32 MovedOffset(uint32 original) const noexcept;

    Allocator& allocator_;
    LevelScriptCompiler& compiler_;
    const LevelScriptEditRequest& request_;
    LevelScriptEdit& out_;
    LevelScriptCompiled compiled_;
    uint32 class_ = NoSymbol;
    Array<KnownDiagnostic> known_;
    Array<uint32> imports_; // 지금 넣을 글자가 쓰는, 아직 import하지 않은 모듈
};

template <typename... Args>
Result<bool> LevelScriptPlanner::Reject(StringView format, Args&&... args) noexcept {
    StringBuilder<LevelScriptTextBytes> text(allocator_);
    text.AppendFormat(format, Forward<Args>(args)...);
    if (text.HasFailed()) {
        return Result<bool>::Failure(text.Status().Error());
    }

    if (auto assigned = out_.problem.TryAssign(text.View()); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    return Result<bool>::Success(false);
}

// 원문에 그대로 들어가는 글자는 식별자뿐이어야 한다(요청은 바깥 프로그램이 보낸다). 식별자가 아닌
// 값은 까닭에도 옮기지 않는다 — 받는 쪽이 링크로 그리거나 UTF-8이 아닐 수 있다.
Result<bool> LevelScriptPlanner::CheckRequest() noexcept {
    const bool reference = !request_.reference.name.IsEmpty();
    const bool handler = !request_.event.IsEmpty();
    if (!reference && !handler) {
        return Reject("The request names neither a reference nor an event.");
    }

    if (!IsLevelScriptIdentifier(request_.className)) {
        return Reject("The class name of the request is not an identifier.");
    }

    if (reference && !IsLevelScriptIdentifier(request_.reference.name)) {
        return Reject("The reference name of the request is not an identifier.");
    }

    if (reference && !IsLevelScriptIdentifier(request_.reference.type)) {
        return Reject("The type name of the request is not an identifier.");
    }

    if (reference && !request_.reference.module.IsEmpty() &&
        !IsLevelScriptModulePath(request_.reference.module)) {
        return Reject("The module path of the request is not '<package>/<module>'.");
    }

    if (handler && !IsLevelScriptIdentifier(request_.field)) {
        return Reject("The event field of the request is not an identifier.");
    }

    if (handler && !IsLevelScriptIdentifier(request_.event)) {
        return Reject("The event name of the request is not an identifier.");
    }

    if (reference && handler && request_.reference.name != request_.field) {
        return Reject("The event field '{}' is not the reference '{}'.", request_.field,
                      request_.reference.name);
    }

    return Result<bool>::Success(true);
}

// 편집 전 원문을 컴파일하고 클래스를 확인한다. 이때의 진단은 원래 있던 것이다.
Result<bool> LevelScriptPlanner::Start(StringView text) noexcept {
    if (auto assigned = out_.text.TryAssign(text); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    StringBuilder<LevelScriptTextBytes> problem(allocator_);
    auto done = compiler_.Compile(out_.text.View(), compiled_, problem);
    if (!done) {
        return Result<bool>::Failure(done.Error());
    }

    if (!done.Value()) {
        return Reject("{}", problem.View());
    }

    if (compiled_.module == NoModule ||
        compiled_.compilation->ModuleTree(compiled_.module) == nullptr) {
        return Reject("The file is not a module of a valid Sparks package in the workspace.");
    }

    // 위치는 모두 이 원문 기준이다(같은 파일을 두 문서로 열면 다른 쪽을 컴파일할 수 있다).
    if (File().Text() != out_.text.View()) {
        return Reject("The file is open more than once with different contents.");
    }

    const uint32 own = OwnSource();
    for (const Diagnostic& diagnostic : compiled_.diagnostics->View()) {
        KnownDiagnostic known;
        known.source = diagnostic.Source().index;
        known.code = diagnostic.Code();
        if (known.source == own &&
            static_cast<uint32>(diagnostic.Code()) < LevelScriptSyntaxCodeEnd) {
            return Reject("Fix the syntax errors in the file first: {}", diagnostic.Message());
        }

        if (diagnostic.HasSpan()) {
            known.at = diagnostic.Span().begin;
            const SyntaxTree* tree = TreeOfSource(known.source);
            known.region = tree == nullptr ? SourceSpan{} : DiagnosticRegion(*tree, known.at);
        }

        if (auto pushed = known_.TryPushBack(known); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    class_ = FindClass();
    if (class_ == NoSymbol) {
        return Reject("The file has no class '{}'.", request_.className);
    }

    if (!IsLevelScript(class_)) {
        return Reject("'{}' does not derive from LevelScript.", request_.className);
    }

    return Result<bool>::Success(true);
}

// 지금 원문을 다시 컴파일하고, 편집이 만든 진단이 없는지 본다.
Result<bool> LevelScriptPlanner::Recompile() noexcept {
    StringBuilder<LevelScriptTextBytes> problem(allocator_);
    auto done = compiler_.Compile(out_.text.View(), compiled_, problem);
    if (!done) {
        return Result<bool>::Failure(done.Error());
    }

    if (!done.Value()) {
        return Reject("{}", problem.View());
    }

    if (compiled_.module == NoModule ||
        compiled_.compilation->ModuleTree(compiled_.module) == nullptr ||
        File().Text() != out_.text.View()) {
        return Reject("The Sparks package changed while the edit was made; try again.");
    }

    auto checked = CheckDiagnostics();
    if (!checked || !checked.Value()) {
        return checked;
    }

    class_ = FindClass();
    return class_ == NoSymbol ? Reject("The file has no class '{}'.", request_.className)
                              : Result<bool>::Success(true);
}

const SyntaxTree* LevelScriptPlanner::TreeOfSource(uint32 source) const noexcept {
    const Compilation& compilation = *compiled_.compilation;
    for (uint32 module = 0; module < compilation.ModuleCount(); ++module) {
        if (compilation.ModuleSource(module).index == source) {
            return compilation.ModuleTree(module);
        }
    }

    return nullptr;
}

// 편집 전에도 있던 진단이거나, 편집 전에 이미 진단이 있던 멤버 안의 진단인지다. 넣은 이름을 이미
// 쓰던 함수는 그 이름이 풀리면서 가려져 있던 진단이 드러난다(컴파일러는 풀지 못한 이름의 여파를 그
// 함수 안에서 숨긴다).
bool LevelScriptPlanner::IsKnown(const Diagnostic& diagnostic) const noexcept {
    const uint32 at = diagnostic.HasSpan() ? diagnostic.Span().begin : LevelScriptWholeFile;
    const uint32 source = diagnostic.Source().index;
    const bool own = source == OwnSource();
    for (const KnownDiagnostic& before : known_) {
        if (before.source != source) {
            continue;
        }

        const bool move = own && before.at != LevelScriptWholeFile;
        if (before.code == diagnostic.Code() && (move ? MovedOffset(before.at) : before.at) == at) {
            return true;
        }

        const uint32 bytes = before.region.end - before.region.begin;
        const uint32 begin = own ? MovedOffset(before.region.begin) : before.region.begin;
        if (diagnostic.HasSpan() && SpanContains(SourceSpan{begin, begin + bytes}, at)) {
            return true;
        }
    }

    return false;
}

Result<bool> LevelScriptPlanner::CheckDiagnostics() noexcept {
    for (const Diagnostic& diagnostic : compiled_.diagnostics->View()) {
        if (IsKnown(diagnostic)) {
            continue;
        }

        StringBuilder<LevelScriptTextBytes> code(allocator_);
        if (auto appended = AppendDiagnosticCode(code, static_cast<uint32>(diagnostic.Code()));
            !appended) {
            return Result<bool>::Failure(appended.Error());
        }

        // 이 클래스에서 파생한 클래스의 파일도 깨질 수 있다.
        if (diagnostic.Source().index != OwnSource()) {
            return Reject("The edit would not compile ({} in '{}'): {}", code.View(),
                          compiled_.sources->Get(diagnostic.Source()).Path(), diagnostic.Message());
        }

        return Reject("The edit would not compile ({}): {}", code.View(), diagnostic.Message());
    }

    return Result<bool>::Success(true);
}

// 편집 전 원문 위치가 지금 원문에서 있는 자리다.
uint32 LevelScriptPlanner::MovedOffset(uint32 original) const noexcept {
    uint32 moved = original;
    for (const LevelScriptInsertion& insertion : out_.insertions) {
        moved += insertion.at <= original ? static_cast<uint32>(insertion.text.ByteCount()) : 0;
    }

    return moved;
}

// 지금 원문의 at에 text를 넣는다. 앞서 넣은 글자 안이면 그 글자에 잇는다. 커서는 함께 밀린다.
Result<void> LevelScriptPlanner::Insert(uint32 at, StringView text) noexcept {
    auto splice = [this](String& into, usize position, StringView added) noexcept {
        const StringView old = into.View();
        String made(allocator_);
        if (!made.TryAppend(StringView(old.Data(), position)) || !made.TryAppend(added) ||
            !made.TryAppend(StringView(old.Data() + position, old.ByteCount() - position))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        into = Move(made);
        return Result<void>::Success();
    };

    if (auto spliced = splice(out_.text, at, text); !spliced) {
        return spliced;
    }

    out_.cursor += at <= out_.cursor ? static_cast<uint32>(text.ByteCount()) : 0;
    uint32 before = 0; // 앞선 삽입의 byte 수
    usize index = 0;
    for (; index < out_.insertions.Size(); ++index) {
        LevelScriptInsertion& known = out_.insertions[index];
        const uint32 begin = known.at + before;
        const uint32 bytes = static_cast<uint32>(known.text.ByteCount());
        if (at <= begin) {
            break;
        }

        if (at < begin + bytes) {
            return splice(known.text, at - begin, text);
        }

        before += bytes;
    }

    LevelScriptInsertion added(allocator_);
    added.at = at - before;
    if (auto assigned = added.text.TryAssign(text); !assigned) {
        return assigned;
    }

    return out_.insertions.TryInsert(Move(added), index);
}

// imports_의 import 문을 넣는다. 컴파일한 원문의 자리이므로, 그 뒤에 넣은 멤버가 있어도
// 맞다(import는 모든 선언 앞이다).
Result<bool> LevelScriptPlanner::InsertImports() noexcept {
    if (imports_.IsEmpty()) {
        return Result<bool>::Success(true);
    }

    uint32 at = 0;
    StringBuilder<LevelScriptTextBytes> text(allocator_);
    if (!PlanImports(*compiled_.compilation, *compiled_.sources, compiled_.module, imports_.View(),
                     at, text)) {
        return Reject("A type of the edit is in a module that cannot be imported.");
    }

    if (text.HasFailed()) {
        return Result<bool>::Failure(text.Status().Error());
    }

    if (auto inserted = Insert(at, text.View()); !inserted) {
        return Result<bool>::Failure(inserted.Error());
    }

    imports_.Clear();
    return Result<bool>::Success(true);
}

uint32 LevelScriptPlanner::FindClass() const noexcept {
    const Span<const Symbol> symbols = compiled_.compilation->Symbols();
    for (uint32 at = 0; at < symbols.Size(); ++at) {
        if (symbols[at].kind == SymbolKind::Class && symbols[at].module == compiled_.module &&
            symbols[at].owner == NoSymbol && symbols[at].name == request_.className) {
            return at;
        }
    }

    return NoSymbol;
}

bool LevelScriptPlanner::IsLevelScript(uint32 symbol) const noexcept {
    const usize count = compiled_.compilation->Symbols().Size();
    for (usize step = 0; symbol != NoSymbol && step < count; ++step) {
        if (SymbolAt(symbol).kind == SymbolKind::EngineType &&
            SymbolAt(symbol).name == LevelScriptBaseName) {
            return true;
        }

        symbol = SymbolAt(symbol).base;
    }

    return false;
}

// owner와 기반 체인의 멤버다.
uint32 LevelScriptPlanner::FindMember(uint32 owner, StringView name) const noexcept {
    const Span<const Symbol> symbols = compiled_.compilation->Symbols();
    for (usize step = 0; owner != NoSymbol && step < symbols.Size(); ++step) {
        for (uint32 at = 0; at < symbols.Size(); ++at) {
            if (symbols[at].owner == owner && symbols[at].name == name) {
                return at;
            }
        }

        owner = symbols[owner].base;
    }

    return NoSymbol;
}

uint32 LevelScriptPlanner::TypeSymbol(uint32 type) const noexcept {
    const Span<const TypeEntry> types = compiled_.compilation->Types();
    return type == NoType || type >= types.Size() ? NoSymbol : types[type].symbol;
}

bool LevelScriptPlanner::HasEditAttribute(uint32 field) const noexcept {
    const SyntaxTree& tree = Tree();
    const uint32 attributes = tree.Child(field, LevelScriptAttributesChild);
    if (attributes == NoNode) {
        return false;
    }

    for (const uint32 attribute : tree.Children(attributes)) {
        if (attribute != NoNode && tree.Node(attribute).kind == SyntaxKind::Attribute &&
            TokenText(attribute) == LevelScriptEditAttribute) {
            return true;
        }
    }

    return false;
}

uint32 LevelScriptPlanner::ClassMembers() const noexcept {
    return Tree().Child(SymbolAt(class_).node, LevelScriptMembersChild);
}

// `on <field>.<event>` handler 노드다(없으면 NoNode).
uint32 LevelScriptPlanner::FindHandler() const noexcept {
    const SyntaxTree& tree = Tree();
    for (const uint32 member : tree.Children(ClassMembers())) {
        if (member == NoNode || tree.Node(member).kind != SyntaxKind::Handler) {
            continue;
        }

        const uint32 path = tree.Child(member, LevelScriptHandlerPathChild);
        if (path == NoNode || tree.Node(path).childCount != LevelScriptHandlerPathNames) {
            continue;
        }

        if (TokenText(tree.Child(path, 0)) == request_.field &&
            TokenText(tree.Child(path, 1)) == request_.event) {
            return member;
        }
    }

    return NoNode;
}

// module의 이름을 이 모듈에서 쓸 수 있는지다. 별칭으로 import했으면 alias에 그 이름을 둔다.
bool LevelScriptPlanner::IsVisibleModule(uint32 module, StringView& alias) const noexcept {
    alias = StringView();
    if (module == NoModule || module == compiled_.module) {
        return true;
    }

    for (const ImportResolution& resolution :
         compiled_.compilation->ModuleImports(compiled_.module)) {
        if (resolution.module == module) {
            alias = TokenText(Tree().Child(resolution.node, LevelScriptImportAliasChild));
            return true;
        }
    }

    return false;
}

// 이 모듈이 import할 수 있는 모듈인지다(같은 패키지나 manifest의 의존 패키지).
bool LevelScriptPlanner::CanImport(uint32 module) const noexcept {
    const Compilation& compilation = *compiled_.compilation;
    const uint32 package = compilation.ModulePackage(compiled_.module);
    const uint32 target = compilation.ModulePackage(module);
    if (package == NoPackage || target == NoPackage || package == target) {
        return package != NoPackage && package == target;
    }

    const PackageManifest& manifest = compilation.Manifest(package);
    for (const ManifestName& name : manifest.Dependencies()) {
        if (manifest.Text(name) == compilation.Manifest(target).Name()) {
            return true;
        }
    }

    return false;
}

// 확장 이벤트(`event Actor.X`)인지다. 선언한 모듈을 import해야 보인다(S0815).
bool LevelScriptPlanner::IsExtensionEvent(uint32 symbol) const noexcept {
    const Symbol& entry = SymbolAt(symbol);
    return entry.kind == SymbolKind::Event && entry.owner != NoSymbol &&
           SymbolAt(entry.owner).kind == SymbolKind::EngineType;
}

// symbol의 이름을 이 모듈에서 쓰는 모양으로 붙인다. import하지 않은 모듈이면 imports_에 더한다.
Result<void> LevelScriptPlanner::AppendSymbolName(uint32 symbol, StringBuilderBase& out) noexcept {
    const Symbol& entry = SymbolAt(symbol);
    StringView alias;
    if (!IsVisibleModule(entry.module, alias)) {
        bool listed = false;
        for (const uint32 module : imports_) {
            listed = listed || module == entry.module;
        }

        if (!listed) {
            if (auto pushed = imports_.TryPushBack(entry.module); !pushed) {
                return pushed;
            }
        }
    }

    if (!alias.IsEmpty()) {
        out.Append(alias).Append(".");
    }

    out.Append(entry.name);
    return Result<void>::Success();
}

Result<void> LevelScriptPlanner::AppendType(uint32 type, StringBuilderBase& out) noexcept {
    const uint32 symbol = TypeSymbol(type);
    if (symbol == NoSymbol) {
        out.Append("?"); // 해석하지 못한 타입이다 — 다시 컴파일할 때 거부된다
        return Result<void>::Success();
    }

    if (auto named = AppendSymbolName(symbol, out); !named) {
        return named;
    }

    const TypeEntry entry = compiled_.compilation->Types()[type];
    for (uint32 at = 0; at < entry.argumentCount; ++at) {
        out.Append(at == 0 ? "<" : ", ");
        const uint32 argument = compiled_.compilation->TypeArguments()[entry.firstArgument + at];
        if (auto appended = AppendType(argument, out); !appended) {
            return appended;
        }
    }

    out.Append(entry.argumentCount == 0 ? "" : ">").Append(entry.optional ? "?" : "");
    return Result<void>::Success();
}

// reference.type이 가리키는 타입 심볼이다.
Result<bool> LevelScriptPlanner::FindTarget(uint32& target) noexcept {
    const Compilation& compilation = *compiled_.compilation;
    const LevelScriptReference& reference = request_.reference;
    uint32 module = NoModule;
    if (!reference.module.IsEmpty()) {
        const usize slash = reference.module.Find(StringView(&LevelScriptPathSeparator, 1),
                                                  StringComparison::CaseSensitive);
        StringBuilder<LevelScriptTextBytes> path(allocator_);
        uint32 package = NoPackage;
        if (slash != StringView::NotFound) {
            package = compilation.FindPackage(StringView(reference.module.Data(), slash));
            // ASCII 식별자와 `/`뿐이다(CheckRequest).
            for (usize at = slash + 1; at < reference.module.ByteCount(); ++at) {
                const char value = reference.module.Data()[at];
                path.Append(value == LevelScriptPathSeparator
                                ? StringView(".")
                                : StringView(reference.module.Data() + at, 1));
            }
        }

        if (path.HasFailed()) {
            return Result<bool>::Failure(path.Status().Error());
        }

        module = package == NoPackage ? NoModule : compilation.FindModule(package, path.View());
        if (module == NoModule) {
            return Reject("There is no Sparks module '{}'.", reference.module);
        }
    }

    const Span<const Symbol> symbols = compilation.Symbols();
    const SymbolKind kind = module == NoModule ? SymbolKind::EngineType : SymbolKind::Class;
    for (uint32 at = 0; at < symbols.Size(); ++at) {
        if (symbols[at].kind == kind && symbols[at].module == module &&
            symbols[at].owner == NoSymbol && symbols[at].name == reference.type) {
            target = at;
            return Result<bool>::Success(true);
        }
    }

    return module == NoModule
               ? Reject("There is no engine type '{}'.", reference.type)
               : Reject("The module '{}' has no class '{}'.", reference.module, reference.type);
}

// 들여쓰기 한 단계다: 자기 줄에서 시작하는 첫 멤버의 것, 없으면 공백 넷. outer는 클래스의
// 들여쓰기다.
StringView LevelScriptPlanner::IndentStep(StringView outer) const noexcept {
    const SyntaxTree& tree = Tree();
    for (const uint32 member : tree.Children(ClassMembers())) {
        if (member == NoNode) {
            continue;
        }

        const StringView indent =
            SourceIndent(File().Text(), File().ContentBegin(), tree.Node(member).span.begin);
        if (indent.ByteCount() > outer.ByteCount() &&
            indent.StartsWith(outer, StringComparison::CaseSensitive)) {
            return StringView(indent.Data() + outer.ByteCount(),
                              indent.ByteCount() - outer.ByteCount());
        }
    }

    return LevelScriptIndentStep;
}

// `@edit` 필드 선언을 넣을 자리와 글자다: 마지막 `@edit` 필드 다음, 없으면 클래스 본문 처음.
void LevelScriptPlanner::PlaceField(StringView declaration, uint32& at,
                                    StringBuilderBase& text) const noexcept {
    const SyntaxTree& tree = Tree();
    const StringView source = File().Text();
    const uint32 begin = File().ContentBegin();
    const StringView ending = SourceLineEnding(source, begin);
    uint32 last = NoNode;
    uint32 first = NoNode;
    for (const uint32 member : tree.Children(ClassMembers())) {
        if (member == NoNode) {
            continue;
        }

        first = first == NoNode ? member : first;
        last =
            tree.Node(member).kind == SyntaxKind::Field && HasEditAttribute(member) ? member : last;
    }

    if (last != NoNode) {
        const SourceSpan span = tree.Node(last).span;
        const StringView indent = SourceIndent(source, begin, span.begin);
        if (SourceLineRestIsBlank(source, span.end)) {
            at = SourceNextLineStart(source, span.end);
            text.Append(indent).Append(declaration).Append(ending);
        } else {
            at = span.end;
            text.Append(ending).Append(indent).Append(declaration);
        }

        return;
    }

    // 본문을 여는 `{`다(구문 오류가 없으므로 클래스 이름 뒤 첫 `{`다).
    const SyntaxNode& node = tree.Node(SymbolAt(class_).node);
    uint32 brace = tree.Node(tree.Child(SymbolAt(class_).node, LevelScriptNameChild)).token;
    while (tree.Tokens()[brace].kind != TokenKind::LeftBrace) {
        ++brace;
    }

    const uint32 open = tree.Tokens()[brace].span.end;
    const StringView outer = SourceIndent(source, begin, node.span.begin);
    const StringView step = IndentStep(outer);
    if (!SourceLineRestIsBlank(source, open)) {
        // 본문이 `{`와 같은 줄에 있다.
        at = open;
        while (source.Data()[at] == ' ' || source.Data()[at] == '\t') {
            ++at;
        }

        text.Append(ending).Append(outer).Append(step).Append(declaration);
        text.Append(ending).Append(outer);
        return;
    }

    at = SourceNextLineStart(source, open);
    text.Append(outer).Append(step).Append(declaration).Append(ending);
    if (first != NoNode && tree.Node(first).kind != SyntaxKind::Field) {
        text.Append(ending);
    }
}

Result<bool> LevelScriptPlanner::AddReference() noexcept {
    const LevelScriptReference& reference = request_.reference;
    uint32 target = NoSymbol;
    auto found = FindTarget(target);
    if (!found || !found.Value()) {
        return found;
    }

    const uint32 member = FindMember(class_, reference.name);
    if (member != NoSymbol) {
        const Symbol& entry = SymbolAt(member);
        if (entry.kind != SymbolKind::Field || TypeSymbol(entry.type) != target) {
            return Reject("'{}' already has a member '{}' of another type.", request_.className,
                          reference.name);
        }

        if (!compiled_.compilation->HasAttribute(member, LevelScriptEditAttribute)) {
            return Reject("The field '{}' has no '@edit', so the editor cannot set it.",
                          reference.name);
        }

        // 다른 파일의 기반 클래스가 가진 필드면 이 클래스의 이름에 둔다.
        const bool here = entry.module == compiled_.module;
        const uint32 name = Tree().Child(SymbolAt(class_).node, LevelScriptNameChild);
        out_.cursor = Tree().Node(here ? entry.node : name).span.end;

        return Result<bool>::Success(true);
    }

    StringBuilder<LevelScriptTextBytes> declaration(allocator_);
    declaration.Append("@edit var ").Append(reference.name).Append(": ");
    if (auto named = AppendSymbolName(target, declaration); !named) {
        return Result<bool>::Failure(named.Error());
    }

    declaration.Append("?;");
    uint32 at = 0;
    StringBuilder<LevelScriptTextBytes> text(allocator_);
    PlaceField(declaration.View(), at, text);
    if (declaration.HasFailed() || text.HasFailed()) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    // import보다 멤버를 먼저 넣는다(컴파일한 원문의 자리가 그대로 맞다).
    if (auto inserted = Insert(at, text.View()); !inserted) {
        return Result<bool>::Failure(inserted.Error());
    }

    const usize within = text.View().Find(declaration.View(), StringComparison::CaseSensitive);
    out_.cursor = at + static_cast<uint32>(within + declaration.View().ByteCount());
    auto imported = InsertImports();
    if (!imported || !imported.Value()) {
        return imported;
    }

    auto compiled = Recompile();
    if (!compiled || !compiled.Value()) {
        return compiled;
    }

    // 넣은 이름이 요청한 타입으로 해석됐는지 본다(같은 이름의 다른 타입이 가리면 다르다).
    uint32 resolved = NoSymbol;
    found = FindTarget(resolved);
    if (!found || !found.Value()) {
        return found;
    }

    const uint32 field = FindMember(class_, reference.name);
    if (field == NoSymbol || TypeSymbol(SymbolAt(field).type) != resolved) {
        return Reject("'{}' names another type in this file.", reference.type);
    }

    return Result<bool>::Success(true);
}

// type(심볼)과 기반 체인에서 요청한 이벤트를 찾는다. 보이지 않는 확장 이벤트는 import할 수 있는
// 것이 하나뿐일 때 그 모듈을 import한다.
Result<bool> LevelScriptPlanner::FindEvent(uint32 type, uint32& event) noexcept {
    const Span<const Symbol> symbols = compiled_.compilation->Symbols();
    uint32 hidden = NoSymbol;
    bool several = false;
    uint32 owner = type;
    for (usize step = 0; owner != NoSymbol && step < symbols.Size(); ++step) {
        for (uint32 at = 0; at < symbols.Size(); ++at) {
            const Symbol& entry = symbols[at];
            if (entry.owner != owner || entry.name != request_.event ||
                (entry.kind != SymbolKind::EngineEvent && entry.kind != SymbolKind::Event)) {
                continue;
            }

            StringView alias;
            if (!IsExtensionEvent(at) || IsVisibleModule(entry.module, alias)) {
                event = at;
                return Result<bool>::Success(true);
            }

            if (!CanImport(entry.module)) {
                continue;
            }

            several = hidden != NoSymbol;
            hidden = hidden == NoSymbol ? at : hidden;
        }

        owner = symbols[owner].base;
    }

    if (hidden == NoSymbol) {
        return Reject("'{}' has no event '{}'.", symbols[type].name, request_.event);
    }

    if (several) {
        return Reject("Several modules declare the event '{}'; import one of them first.",
                      request_.event);
    }

    event = hidden;
    if (auto pushed = imports_.TryPushBack(symbols[hidden].module); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    return Result<bool>::Success(true);
}

// 이벤트의 매개변수를 `_: T, _: U`(types)와 `a, b`(names)로 붙인다.
Result<void> LevelScriptPlanner::AppendParameters(uint32 event, StringBuilderBase& types,
                                                  StringBuilderBase& names) noexcept {
    const Compilation& compilation = *compiled_.compilation;
    const Symbol entry = SymbolAt(event);
    uint32 count = 0;
    auto append = [&](StringView name, uint32 type) noexcept {
        types.Append(count == 0 ? "_: " : ", _: ");
        names.Append(count == 0 ? "" : ", ").Append(name);
        ++count;
        return AppendType(type, types);
    };

    if (entry.kind == SymbolKind::Event) {
        const SyntaxTree* tree = compilation.ModuleTree(entry.module);
        if (tree == nullptr) {
            return Result<void>::Success();
        }

        const uint32 list =
            tree->Child(entry.node, tree->Node(entry.node).kind == SyntaxKind::ExtensionEvent
                                        ? LevelScriptExtensionParametersChild
                                        : LevelScriptEventParametersChild);
        const StringView text =
            compiled_.sources->Get(compilation.ModuleSource(entry.module)).Text();
        for (const uint32 parameter : tree->Children(list)) {
            if (parameter == NoNode || tree->Node(parameter).kind != SyntaxKind::Parameter) {
                continue;
            }

            const SourceSpan name = tree->Node(tree->Child(parameter, 0)).span;
            const uint32 type = compilation.NodeType(entry.module, tree->Child(parameter, 1));
            if (auto appended =
                    append(StringView(text.Data() + name.begin, name.end - name.begin), type);
                !appended) {
                return appended;
            }
        }

        return Result<void>::Success();
    }

    const BindingSchema& schema = compilation.Schema(entry.index);
    const SchemaEvent& declared = schema.Events()[entry.item];
    if (entry.signature == NoSignature) {
        return Result<void>::Success();
    }

    const Signature signature = compilation.Signatures()[entry.signature];
    for (uint32 at = 0; at < signature.parameterCount && at < declared.parameterCount; ++at) {
        const SchemaParameter& parameter = schema.Parameters()[declared.firstParameter + at];
        const uint32 type = compilation.SignatureParameters()[signature.firstParameter + at];
        if (auto appended = append(schema.Text(parameter.name), type); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

// handler를 클래스 끝에 넣을 자리와 글자다. cursor는 본문 첫 줄의 끝(text 안의 위치)이다.
void LevelScriptPlanner::PlaceHandler(StringView head, StringView note, uint32& at, uint32& cursor,
                                      StringBuilderBase& text) const noexcept {
    const SyntaxTree& tree = Tree();
    const StringView source = File().Text();
    const uint32 begin = File().ContentBegin();
    const StringView ending = SourceLineEnding(source, begin);
    const SourceSpan span = tree.Node(SymbolAt(class_).node).span;
    const uint32 brace = span.end - 1; // 클래스는 `}`로 끝난다
    const StringView outer = SourceIndent(source, begin, span.begin);
    const StringView step = IndentStep(outer);
    const uint32 line = SourceLineStart(source, begin, brace);
    const bool alone = line + SourceIndent(source, begin, brace).ByteCount() == brace;
    if (alone) {
        at = line;
        // 앞 줄이 비었거나 본문이 비었으면 빈 줄을 더하지 않는다.
        const uint32 previous = line == begin ? line : SourceLineStart(source, begin, line - 1);
        bool blank = true;
        for (uint32 byte = previous; byte < line; ++byte) {
            const char value = source.Data()[byte];
            blank = blank && (value == ' ' || value == '\t' || value == '\r' || value == '\n');
        }

        text.Append(tree.Node(ClassMembers()).childCount != 0 && !blank ? ending : StringView());
    } else {
        at = brace;
        text.Append(ending);
    }

    text.Append(outer).Append(step).Append(head).Append(" {");
    if (!note.IsEmpty()) {
        text.Append(ending).Append(outer).Append(step).Append(step);
        text.Append("// Parameters: ").Append(note);
    }

    cursor = static_cast<uint32>(text.View().ByteCount());
    text.Append(ending).Append(outer).Append(step).Append("}").Append(ending);
    text.Append(alone ? StringView() : outer);
}

Result<bool> LevelScriptPlanner::AddHandler() noexcept {
    const uint32 field = FindMember(class_, request_.field);
    if (field == NoSymbol || !IsFieldSymbol(SymbolAt(field).kind)) {
        return Reject("'{}' has no field '{}'.", request_.className, request_.field);
    }

    if (const uint32 handler = FindHandler(); handler != NoNode) {
        const uint32 block = Tree().Child(handler, LevelScriptHandlerBlockChild);
        out_.cursor = Tree().Node(block).span.begin + 1; // `{` 뒤
        return Result<bool>::Success(true);
    }

    const uint32 type = TypeSymbol(SymbolAt(field).type);
    if (type == NoSymbol) {
        return Reject("The type of '{}' is not known.", request_.field);
    }

    uint32 event = NoSymbol;
    auto found = FindEvent(type, event);
    if (!found || !found.Value()) {
        return found;
    }

    // 쓰지 않는 handler 인자는 오류(S0712)라 이름 자리는 `_`로 두고 이름을 주석으로 보인다.
    StringBuilder<LevelScriptTextBytes> head(allocator_);
    StringBuilder<LevelScriptTextBytes> note(allocator_);
    head.Append("on ").Append(request_.field).Append(".").Append(request_.event).Append("(");
    if (auto appended = AppendParameters(event, head, note); !appended) {
        return Result<bool>::Failure(appended.Error());
    }

    head.Append(")");
    uint32 at = 0;
    uint32 cursor = 0;
    StringBuilder<LevelScriptTextBytes> text(allocator_);
    PlaceHandler(head.View(), note.View(), at, cursor, text);
    if (head.HasFailed() || note.HasFailed() || text.HasFailed()) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto inserted = Insert(at, text.View()); !inserted) {
        return Result<bool>::Failure(inserted.Error());
    }

    out_.cursor = at + cursor;
    auto imported = InsertImports();
    if (!imported || !imported.Value()) {
        return imported;
    }

    return Recompile();
}

Result<bool> LevelScriptPlanner::Run(StringView text) noexcept {
    out_.Clear();
    auto step = CheckRequest();
    if (step && step.Value()) {
        step = Start(text);
    }

    if (step && step.Value() && !request_.reference.name.IsEmpty()) {
        step = AddReference();
    }

    if (step && step.Value() && !request_.event.IsEmpty()) {
        step = AddHandler();
    }

    if (!step || !step.Value()) {
        // 거부하거나 실패한 편집을 남기지 않는다(까닭은 남긴다).
        out_.insertions.Clear();
        out_.text.Clear();
        out_.cursor = 0;
    }

    return step;
}

} // namespace

Result<bool> PlanLevelScriptEdit(Allocator& allocator, LevelScriptCompiler& compiler,
                                 StringView text, const LevelScriptEditRequest& request,
                                 LevelScriptEdit& out) noexcept {
    LevelScriptPlanner planner(allocator, compiler, request, out);
    return planner.Run(text);
}

} // namespace rocks::sparks::tools::detail
