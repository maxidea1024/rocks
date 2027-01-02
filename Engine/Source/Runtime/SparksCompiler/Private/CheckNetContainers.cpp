#include "CompilationChecker.h"
#include "TypeChecker.h"

// 표준 복제 컨테이너(`NetArray`·`NetList`·`NetMap`·`NetSet`)를 쓸 수 있는 자리다(Docs/Design/
// ScriptRuntime 56장 7b-D15·D16 — S1011). class의 `@net let` 필드가 빈 값에서 시작해 끝까지 쥐고,
// 식에서는 멤버·원소·`for`·이벤트 경로로만 읽는다. 값으로 옮기면 원소 ID가 두 곳에 생긴다.

namespace rocks::sparks::detail {

namespace {

constexpr uint32 FieldTypeChild = 3;
constexpr uint32 FieldInitializerChild = 4;
constexpr uint32 ForSourceChild = 2;

} // namespace

void TypeChecker::ReportNetStart(const CheckContext& context, uint32 at, uint32 type) noexcept {
    StringBuilder<CompilationMessageInlineBytes> message(allocator_);
    StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
    message.Append("A '");
    AppendDisplayType(message, NonOptional(type));
    message.Append("' field starts empty.");
    fix.Append("Write '= ");
    AppendDisplayType(fix, NonOptional(type));
    fix.Append("()'.");
    if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
        Report(context, DiagnosticCode::NetTypePlace, at, message.View(),
               "Its elements get their ids when they are added, so nothing else can be its first "
               "value.",
               fix.View());
    }
}

void TypeChecker::CheckNetContainers(uint32 module) noexcept {
    const Compilation& c = compilation_;
    const SyntaxTree& tree = c.trees_[module];
    CheckContext context;
    context.module = module;
    bool used = false;
    for (uint32 node = 0; node < tree.NodeCount() && !used; ++node) {
        used = IsNetCollection(c.NodeType(module, node)) ||
               IsNetCollection(c.ExpressionType(module, node));
    }

    if (!used) {
        return;
    }

    // 노드의 부모와, 바른 자리라 더 보지 않는 노드다.
    Array<uint32> parents(allocator_);
    Array<bool> settled(allocator_);
    if (!parents.TryResize(tree.NodeCount()) || !settled.TryResize(tree.NodeCount())) {
        binder_.error_ = ErrorCode::OutOfMemory;
        return;
    }

    for (uint32 node = 0; node < tree.NodeCount(); ++node) {
        parents[node] = NoNode;
        settled[node] = false;
    }

    for (uint32 node = 0; node < tree.NodeCount(); ++node) {
        for (const uint32 child : tree.Children(node)) {
            if (child != NoNode) {
                parents[child] = node;
            }
        }
    }

    auto reportPlace = [&](uint32 at, uint32 type, StringView field) noexcept {
        const uint32 value = NonOptional(type);
        StringBuilder<CompilationMessageInlineBytes> message(allocator_);
        StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
        message.AppendFormat("'{}' is only for a '@net let' field of a class.",
                             c.symbols_[SymbolOf(value)].name);
        if (field.IsEmpty()) {
            fix.AppendFormat("Use '{}' here.", CollectionOf(value).plain);
        } else {
            fix.AppendFormat("Write '@net let {} = ", field);
            AppendDisplayType(fix, value);
            fix.Append("();' in a class.");
        }

        if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
            Report(context, DiagnosticCode::NetTypePlace, at, message.View(),
                   "Its elements are replicated one by one, so one field holds it for the whole "
                   "life of the object.",
                   fix.View());
        }
    };
    auto isConstruction = [&](uint32 node) noexcept {
        if (node == NoNode || tree.Node(node).kind != SyntaxKind::Call ||
            !IsNetCollection(c.ExpressionType(module, node))) {
            return false;
        }

        const uint32 callee = c.NodeSymbol(module, tree.Child(node, 0));
        return callee != NoSymbol && c.symbols_[callee].kind == SymbolKind::PreludeType;
    };
    for (uint32 node = 0; node < tree.NodeCount() && binder_.error_ == ErrorCode::None; ++node) {
        if (tree.Node(node).kind != SyntaxKind::Field) {
            continue;
        }

        const uint32 nameNode = tree.Child(node, 2);
        const uint32 field = c.NodeSymbol(module, nameNode);
        const uint32 type = field == NoSymbol ? NoType : FieldType(field);
        if (!IsNetCollection(type)) {
            continue;
        }

        const uint32 typeNode = tree.Child(node, FieldTypeChild);
        uint32 initial = tree.Child(node, FieldInitializerChild);
        while (initial != NoNode && tree.Node(initial).kind == SyntaxKind::Parenthesized) {
            initial = tree.Child(initial, 0);
        }

        if (typeNode != NoNode) {
            settled[typeNode] = true;
        }

        if (initial != NoNode) {
            settled[initial] = true;
        }

        const uint32 owner = c.symbols_[field].owner;
        if (IsOptional(type) || owner == NoSymbol || c.symbols_[owner].kind != SymbolKind::Class ||
            (tree.Node(node).flags & SyntaxFlags::Let) == 0 || !HasAttribute(module, node, "net")) {
            reportPlace(typeNode != NoNode ? typeNode : nameNode, type, c.symbols_[field].name);
        } else if (initial == NoNode) {
            ReportNetStart(context, nameNode, type);
        } else if (!isConstruction(initial) && IsNetCollection(c.ExpressionType(module, initial))) {
            ReportNetStart(context, initial, type); // 다른 필드의 값(틀린 타입은 이미 알렸다)
        }
    }

    for (uint32 node = 0; node < tree.NodeCount() && binder_.error_ == ErrorCode::None; ++node) {
        if (settled[node]) {
            continue;
        }

        const SyntaxNode& entry = tree.Node(node);
        if (entry.kind == SyntaxKind::Type) {
            if (IsNetCollection(c.NodeType(module, node))) {
                reportPlace(node, c.NodeType(module, node), StringView());
            }

            continue;
        }

        const uint32 type = c.ExpressionType(module, node);
        if (entry.kind == SyntaxKind::Parenthesized || !IsNetCollection(type)) {
            continue;
        }

        if (entry.kind == SyntaxKind::Call) {
            // 함수가 돌려준 값은 그 반환 타입 표기에서 알렸고, 대입은 `let`이나 타입 오류로 알렸다.
            const uint32 parent = parents[node];
            const bool assigned =
                parent != NoNode && tree.Node(parent).kind == SyntaxKind::Assignment;
            if (isConstruction(node) && !assigned) {
                reportPlace(node, type, StringView());
            }

            continue;
        }

        const uint32 symbol = c.NodeSymbol(module, node);
        if (symbol != NoSymbol && (c.symbols_[symbol].kind == SymbolKind::Local ||
                                   c.symbols_[symbol].kind == SymbolKind::Parameter)) {
            continue; // 그 이름의 선언이나 처음 값에서 알렸다
        }

        uint32 value = node;
        while (parents[value] != NoNode &&
               tree.Node(parents[value]).kind == SyntaxKind::Parenthesized) {
            value = parents[value];
        }

        const uint32 parent = parents[value];
        const SyntaxKind around = parent == NoNode ? SyntaxKind::Error : tree.Node(parent).kind;
        const bool reads =
            ((around == SyntaxKind::Member || around == SyntaxKind::Index) &&
             tree.Child(parent, 0) == value) ||
            (around == SyntaxKind::For && tree.Child(parent, ForSourceChild) == value);
        // 대입의 대상은 `let`이라, 연산과 보간은 타입 때문에 이미 알렸다. 디버거의 식은 값을 보여
        // 주기만 한다.
        const bool reported = around == SyntaxKind::Binary || around == SyntaxKind::Interpolation;
        const bool target = around == SyntaxKind::Assignment && tree.Child(parent, 0) == value;
        if (reads || target || reported || IsProbe(module, parent)) {
            continue;
        }

        StringBuilder<CompilationMessageInlineBytes> message(allocator_);
        StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
        message.AppendFormat("A '{}' cannot be copied out of its field.",
                             c.symbols_[SymbolOf(type)].name);
        fix.AppendFormat("Copy the elements you need into a new '{}'.", CollectionOf(type).plain);
        if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
            Report(context, DiagnosticCode::NetTypePlace, node, message.View(),
                   "Read it through its members, its elements or 'for'.", fix.View());
        }
    }
}

} // namespace rocks::sparks::detail
