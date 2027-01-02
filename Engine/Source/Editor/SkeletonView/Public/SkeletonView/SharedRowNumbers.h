#pragma once

#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <SkeletonView/TransformRowNumbers.h>

namespace rocks::editor {

// 여러 대상의 같은 행을 함께 보일 값이다. 서로 다른 성분은 비어 있다. 첫 대상부터 차례로 Add한다.
//
// 사용 예(고른 본의 자리를 함께 보인다):
//   SharedRowNumbers shared;
//   for (const Transform& place : places) {
//       shared.Add(ReadTransformRow(place, ui::TransformRow::Location),
//       ui::TransformRow::Location);
//   }
//   (void)box->SetComponent(0, shared.Components()[0]);
class SharedRowNumbers final {
public:
    ROCKS_SKELETONVIEW_API void Add(const TransformRowNumbers& numbers,
                                    ui::TransformRow row) noexcept;

    // X, Y, Z의 차례다.
    Span<const Optional<double>> Components() const noexcept {
        return components_;
    }

private:
    Optional<double> components_[ui::TransformComponentCount]{};
    bool any_ = false;
};

} // namespace rocks::editor
