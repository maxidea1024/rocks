#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Probe.h>
#include <SparksCompiler/SyntaxTree.h>

namespace rocks::sparks {

namespace {

constexpr StringView ProbeOpening = "(";
// 식 끝의 줄 주석이 문장을 삼키지 않게 줄을 바꾼다.
constexpr StringView ProbeClosing = "\n);";

bool Before(SourceLocation left, SourceLocation right) noexcept {
    return left.line != right.line ? left.line < right.line : left.column < right.column;
}

// text를 분석한다. 실패하거나 진단이 있으면 false이고, 진단이면 그 첫 문장을 reason에 붙인다.
Result<bool> Parse(StringView text, SourceSet& sources, SyntaxTree& tree, StringBuilderBase& reason,
                   Allocator& allocator) noexcept {
    DiagnosticList diagnostics(allocator);
    auto id = sources.TryAdd("Probe.spark", text, diagnostics);
    if (!id) {
        return Result<bool>::Failure(id.Error());
    }

    if (sources.Get(id.Value()).IsUsable()) {
        if (auto parsed = ParseFile(sources, id.Value(), diagnostics, tree); !parsed) {
            return Result<bool>::Failure(parsed.Error());
        }
    }

    if (!diagnostics.IsEmpty()) {
        reason.Append(diagnostics[0].Message());
    }

    return Result<bool>::Success(diagnostics.IsEmpty());
}

} // namespace

Result<void> InsertProbe(Allocator& allocator, StringView source, SourceLocation location,
                         StringView expression, ProbeSource& out,
                         StringBuilderBase& reason) noexcept {
    SourceSet sources(allocator);
    SyntaxTree tree(allocator);
    auto parsed = Parse(source, sources, tree, reason, allocator);
    if (!parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    if (!parsed.Value()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // location을 담은 가장 안쪽 블록의 문장을 찾는다. 담은 문장이 없으면 블록의 닫는 `}`다.
    const SourceFile& file = sources.Get(tree.Source());
    uint32 node = tree.Root();
    uint32 place = NoNode;
    while (node != NoNode) {
        const SyntaxNode& entry = tree.Node(node);
        uint32 next = NoNode;
        for (const uint32 child : tree.Children(node)) {
            if (child == NoNode) {
                continue;
            }

            const SourceSpan span = tree.Node(child).span;
            if (!Before(location, file.Locate(span.begin)) &&
                Before(location, file.Locate(span.end))) {
                next = child;
            }
        }

        if (entry.kind == SyntaxKind::Block) {
            place = next != NoNode ? tree.Node(next).span.begin : entry.span.end - 1;
        }

        node = next;
    }

    if (place == NoNode) {
        reason.Append("Expressions are evaluated only where the game stops inside a function");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StringBuilder<> text(allocator);
    text.Append(source.SliceBytes(0, place)).Append(ProbeOpening).Append(expression);
    text.Append(ProbeClosing).Append(source.SliceBytes(place, source.ByteCount() - place));
    if (text.HasFailed()) {
        return Result<void>::Failure(text.Status().Error());
    }

    SourceSet probed(allocator);
    SyntaxTree probedTree(allocator);
    parsed = Parse(text.View(), probed, probedTree, reason, allocator);
    if (!parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    if (!parsed.Value()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 넣은 글자가 문장 하나를 꼭 채워야 식 하나다(`a); Quit(); (b`는 문장 셋이다).
    const uint32 length = static_cast<uint32>(ProbeOpening.ByteCount() + expression.ByteCount() +
                                              ProbeClosing.ByteCount());
    bool whole = false;
    for (uint32 at = 0; at < probedTree.NodeCount() && !whole; ++at) {
        const SyntaxNode& entry = probedTree.Node(at);
        whole = entry.kind == SyntaxKind::ExpressionStatement && entry.span.begin == place &&
                entry.span.end == place + length;
    }

    if (!whole) {
        reason.Append("This is not one expression");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = out.text.TryAssign(text.View()); !copied) {
        return copied;
    }

    out.position = place;
    out.begin = place + static_cast<uint32>(ProbeOpening.ByteCount());
    out.end = out.begin + static_cast<uint32>(expression.ByteCount());
    return Result<void>::Success();
}

} // namespace rocks::sparks
