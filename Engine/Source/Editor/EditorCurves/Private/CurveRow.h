#pragma once

#include "CurveBinding.h"
#include "CurveWindow.h"

#include <Core/Memory/SharedPtr.h>
#include <Inspector/InspectorRowCompanion.h>
#include <Inspector/InspectorValueEditors.h>

namespace rocks::editor {

// 커브 원천 행과 함께 사는 것이다(Docs/Design/RocksStrata 29.8절 ST6d23 CC4). 작업 사본과 떨어진
// 창을 쥔다. 격자가 칸을 버려도(스크롤) 남아서 창과 보기 상태가 이어진다.
//
// 칸의 곡선을 두 번 누르면 인라인 곡선은 떨어진 창을, 외부 곡선은 그 에셋의 편집기를 연다. 인라인
// 곡선을 고칠 수 없게 되면 창을 닫는다.
//
// 사용 예(값 칸 공장):
//   auto row = CurveRow::FindOrMake(args);
//   if (row) { ... SharedPtr<CurveCell>::TryMake(..., row.Value()->Binding()); }
class CurveRow final : public InspectorRowCompanion {
public:
    CurveRow(Allocator& allocator, const InspectorUiContext& ui,
             SharedPtr<CurveBinding> binding) noexcept;
    ~CurveRow() noexcept override;

    // args 행의 짝이다. 없으면 만들어 단다. 오류: 커브 원천이 아니면 InvalidArgument, 다른 짝이
    // 있으면 AlreadyExists, 할당 실패.
    static Result<CurveRow*> FindOrMake(const InspectorValueArgs& args) noexcept;

    StringView Kind() const noexcept override;
    Result<void> Refresh(const InspectorValueArgs& args) noexcept override;

    const SharedPtr<CurveBinding>& Binding() const noexcept {
        return binding_;
    }

    const CurveWindow& Window() const noexcept {
        return window_;
    }

private:
    void Open(const ui::Element& element, Vec2 at) noexcept;

    InspectorUiContext ui_;
    SharedPtr<CurveBinding> binding_;
    CurveWindow window_;
};

} // namespace rocks::editor
