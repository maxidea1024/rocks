#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Meta/PropertyPathSchema.h>

namespace rocks {

// 만들지 않은 원형 노드를 가리켜 비운 참조들이다(PrefabGraphStage::CollectDropped).
class ROCKS_PREFAB_API PrefabDroppedReferences {
public:
    struct Row {
        // 참조를 담은 노드와 가리키던 노드다. 원형 전체의 번호다.
        uint32 node = 0;
        uint32 target = 0;
        uint32 firstStep = 0;
        uint32 stepCount = 0;
        bool weak = false;
    };

    explicit PrefabDroppedReferences(Allocator& allocator) noexcept
        : rows_(allocator), steps_(allocator) {
    }

    // row의 단계 번호는 여기서 정한다. 담은 노드가 커지는 차례로 부른다. 오류: 할당 실패.
    Result<void> Add(Row row, Span<const PathStep> path) noexcept;

    // 담은 노드의 차례다.
    Span<const Row> Rows() const noexcept {
        return rows_.View();
    }

    Span<const PathStep> PathOf(const Row& row) const noexcept {
        return steps_.View().Slice(row.firstStep, row.stepCount);
    }

    // node의 path 자리를 비웠는지다.
    bool Contains(uint32 node, Span<const PathStep> path) const noexcept;

private:
    Array<Row> rows_;
    Array<PathStep> steps_;
};

} // namespace rocks
