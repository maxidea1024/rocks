#include "CompilationChecker.h"
#include "TypeChecker.h"

// 실행 중에 보낸 문장의 결과다(Docs/Design/SparksRelease.ko.md 8.2절). Snippet.cpp가 보낸 글을
// 함수 하나의 본문으로 싼다.

namespace rocks::sparks::detail {

bool TypeChecker::IsSnippetResult(uint32 module, uint32 node) const noexcept {
    return node == snippetResult_ && node != NoNode && module == compilation_.snippetModule_;
}

void TypeChecker::FindSnippetResult() noexcept {
    const Compilation& c = compilation_;
    const uint32 module = c.snippetModule_;
    if (module == NoModule || c.nodeBase_[module] == NoNode) {
        return;
    }

    // `return`이 있으면 결과가 없다: 값 없이 끝나는 경로가 생긴다.
    const SyntaxTree& tree = c.trees_[module];
    for (uint32 node = 0; node < tree.NodeCount(); ++node) {
        if (tree.Node(node).kind == SyntaxKind::Return) {
            return;
        }
    }

    for (const uint32 declaration : tree.Children(tree.Child(tree.Root(), 1))) {
        const uint32 block = tree.Node(declaration).kind == SyntaxKind::Function
                                 ? tree.Child(declaration, 5)
                                 : NoNode;
        const uint32 count = block == NoNode ? 0 : tree.Node(block).childCount;
        const uint32 last = count == 0 ? NoNode : tree.Child(block, count - 1);
        if (last != NoNode && tree.Node(last).kind == SyntaxKind::ExpressionStatement) {
            snippetResult_ = last;
        }
    }
}

} // namespace rocks::sparks::detail
