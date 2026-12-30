#include <PlumeCompiler/PlumeCodeTreeText.h>

// Plume 코드 구문 나무 글이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d3 구현 세부).
namespace rocks {

namespace {

constexpr usize TreeTextIndent = 2;
constexpr uint8 TreeTextFirstPrintable = 0x20;
constexpr uint8 TreeTextDeleteByte = 0x7F;

StringView TreeTextKindName(PlumeCodeNodeKind kind) noexcept {
    switch (kind) {
    case PlumeCodeNodeKind::Body:
        return "Body";
    case PlumeCodeNodeKind::Expression:
        return "Expression";
    case PlumeCodeNodeKind::Empty:
        return "Empty";
    case PlumeCodeNodeKind::Block:
        return "Block";
    case PlumeCodeNodeKind::Declaration:
        return "Declaration";
    case PlumeCodeNodeKind::ConstDeclaration:
        return "ConstDeclaration";
    case PlumeCodeNodeKind::Declarator:
        return "Declarator";
    case PlumeCodeNodeKind::Assign:
        return "Assign";
    case PlumeCodeNodeKind::Step:
        return "Step";
    case PlumeCodeNodeKind::If:
        return "If";
    case PlumeCodeNodeKind::For:
        return "For";
    case PlumeCodeNodeKind::IntLiteral:
        return "IntLiteral";
    case PlumeCodeNodeKind::FloatLiteral:
        return "FloatLiteral";
    case PlumeCodeNodeKind::BoolLiteral:
        return "BoolLiteral";
    case PlumeCodeNodeKind::Name:
        return "Name";
    case PlumeCodeNodeKind::Member:
        return "Member";
    case PlumeCodeNodeKind::Index:
        return "Index";
    case PlumeCodeNodeKind::Call:
        return "Call";
    case PlumeCodeNodeKind::Construct:
        return "Construct";
    case PlumeCodeNodeKind::Cast:
        return "Cast";
    case PlumeCodeNodeKind::Unary:
        return "Unary";
    case PlumeCodeNodeKind::Binary:
        return "Binary";
    case PlumeCodeNodeKind::Conditional:
        return "Conditional";
    }

    return "Unknown";
}

// text를 쓰는 마디(이름·타입·함수)인가.
bool TreeTextHasName(PlumeCodeNodeKind kind) noexcept {
    switch (kind) {
    case PlumeCodeNodeKind::Declaration:
    case PlumeCodeNodeKind::ConstDeclaration:
    case PlumeCodeNodeKind::Declarator:
    case PlumeCodeNodeKind::Name:
    case PlumeCodeNodeKind::Member:
    case PlumeCodeNodeKind::Call:
    case PlumeCodeNodeKind::Construct:
    case PlumeCodeNodeKind::Cast:
        return true;
    default:
        return false;
    }
}

bool TreeTextHasLiteral(PlumeCodeNodeKind kind) noexcept {
    return kind == PlumeCodeNodeKind::IntLiteral || kind == PlumeCodeNodeKind::FloatLiteral ||
           kind == PlumeCodeNodeKind::BoolLiteral;
}

// 따옴표 안 글이다('"'·'\\'는 앞에 '\\', 제어 byte는 \xHH).
Result<void> TreeTextQuoted(StringView text, StringBuilderBase& out) noexcept {
    if (auto open = out.TryAppendAscii('"'); !open) {
        return open;
    }

    for (const char character : text) {
        const uint8 byte = static_cast<uint8>(character);
        Result<void> written = Result<void>::Success();
        if (character == '"' || character == '\\') {
            written = out.TryAppendAscii('\\');
            if (written) {
                written = out.TryAppendAscii(character);
            }
        } else if (byte < TreeTextFirstPrintable || byte == TreeTextDeleteByte) {
            written = out.TryAppendFormat("\\x{:02X}", static_cast<uint32>(byte));
        } else {
            written = out.TryAppendAscii(character);
        }

        if (!written) {
            return written;
        }
    }

    return out.TryAppendAscii('"');
}

Result<void> TreeTextNode(const PlumeCodeNode& node, usize depth, StringBuilderBase& out) noexcept {
    if (auto indent = out.TryAppendRepeated(' ', depth * TreeTextIndent); !indent) {
        return indent;
    }

    if (auto kind = out.TryAppend(TreeTextKindName(node.kind)); !kind) {
        return kind;
    }

    if (node.operation != PlumeCodeOperator::None) {
        if (auto operation = out.TryAppendFormat(" {}", PlumeCodeOperatorText(node.operation));
            !operation) {
            return operation;
        }
    }

    if (TreeTextHasName(node.kind)) {
        if (auto space = out.TryAppendAscii(' '); !space) {
            return space;
        }

        if (auto name = TreeTextQuoted(node.text, out); !name) {
            return name;
        }
    }

    if (TreeTextHasLiteral(node.kind)) {
        if (auto literal = out.TryAppendFormat(" literal 0x{:08X}", node.literal); !literal) {
            return literal;
        }
    }

    return out.TryAppendFormat(" @{}:{}\n", node.line, node.column);
}

struct TreeTextFrame {
    uint32 node;
    usize depth;
};

} // namespace

Result<void> WritePlumeCodeTreeText(const PlumeCodeTree& tree, StringBuilderBase& out) noexcept {
    if (!tree.diagnostics.IsEmpty()) {
        const PlumeCodeDiagnostic& diagnostic = tree.diagnostics[0];
        if (auto head = out.TryAppendFormat("error {} ", static_cast<uint32>(diagnostic.code));
            !head) {
            return head;
        }

        if (auto subject = TreeTextQuoted(diagnostic.subject, out); !subject) {
            return subject;
        }

        return out.TryAppendFormat(" @{}:{}\n", diagnostic.line, diagnostic.column);
    }

    if (tree.root == PlumeCodeNoNode) {
        return Result<void>::Success();
    }

    // 왼쪽으로 깊은 식(a + b + c …)도 stack을 쓰지 않게 명시 stack으로 걷는다.
    Array<TreeTextFrame> stack(out.GetAllocator());
    if (auto pushed = stack.TryPushBack(TreeTextFrame{tree.root, 0}); !pushed) {
        return pushed;
    }

    while (!stack.IsEmpty()) {
        auto popped = stack.TryPopBack();
        if (!popped) {
            return Result<void>::Failure(popped.Error());
        }

        const TreeTextFrame frame = popped.Value();
        const PlumeCodeNode& node = tree.nodes[frame.node];
        if (auto written = TreeTextNode(node, frame.depth, out); !written) {
            return written;
        }

        for (uint32 index = node.childCount; index-- > 0;) {
            const uint32 child = tree.children[node.firstChild + index];
            if (auto pushed = stack.TryPushBack(TreeTextFrame{child, frame.depth + 1}); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
