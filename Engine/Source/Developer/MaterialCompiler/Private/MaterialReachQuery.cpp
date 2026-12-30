#include <MaterialCompiler/MaterialReachQuery.h>
#include <MaterialCompiler/MaterialTranslation.h>
#include <MaterialCompiler/MaterialTranslator.h>

namespace rocks::material {

namespace {

bool Before(const MaterialReachedNode& left, const MaterialReachedNode& right) noexcept {
    if (!(left.asset == right.asset)) {
        return GuidLess(left.asset, right.asset);
    }

    return left.graph == right.graph ? GuidLess(left.node, right.node)
                                     : GuidLess(left.graph, right.graph);
}

bool Same(const MaterialReachedNode& left, const MaterialReachedNode& right) noexcept {
    return left.asset == right.asset && left.graph == right.graph && left.node == right.node;
}

// 정렬된 out에 node를 끼운다(이미 있으면 그대로).
Result<void> Insert(Array<MaterialReachedNode>& out, const MaterialReachedNode& node) noexcept {
    usize at = 0;
    while (at < out.Size() && Before(out[at], node)) {
        ++at;
    }

    if (at < out.Size() && Same(out[at], node)) {
        return Result<void>::Success();
    }

    return out.TryInsert(node, at);
}

Result<void> Collect(Allocator& allocator, const MaterialTranslationInput& input,
                     Span<const MaterialTranslationTarget> targets,
                     Array<MaterialReachedNode>& out) noexcept {
    for (const MaterialTranslationTarget& target : targets) {
        MaterialTranslationInput query = input;
        query.target = target;
        query.allStaticBranches = true;
        MaterialTranslation translation(allocator);
        if (auto translated = TranslateMaterial(allocator, query, translation); !translated) {
            return translated;
        }

        for (const MaterialReachedNode& node : translation.reachedUnknownNodes) {
            if (auto inserted = Insert(out, node); !inserted) {
                return inserted;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> FindReachingUnknownNodes(Allocator& allocator, const MaterialTranslationInput& input,
                                      Span<const MaterialTranslationTarget> targets,
                                      Array<MaterialReachedNode>& out) noexcept {
    out.Clear();
    if (targets.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto collected = Collect(allocator, input, targets, out);
    if (!collected) {
        out.Clear();
    }

    return collected;
}

} // namespace rocks::material
