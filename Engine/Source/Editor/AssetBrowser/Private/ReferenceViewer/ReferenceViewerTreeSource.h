#pragma once

#include "ReferenceViewerSide.h"

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class ReferenceViewerPanel;

// Reference Viewer 한 쪽(참조자·의존) 트리의 행 원본이다(Docs/Design/RocksStrata 33.14절 4): 패널
// 모델의 그 쪽 뿌리·자식을 그대로 읽는다(키는 모델 마디 키 — Rebuild 사이에서만 같다). 펼친 마디만
// 자식 키가 있다(트리 펼침은 패널이 모델 Expand·Collapse로 맞춘다). 패널이 원본보다 오래 산다.
class ReferenceViewerTreeSource final : public ui::TableRowSource {
public:
    ReferenceViewerTreeSource(ReferenceViewerPanel& panel, ReferenceViewerSide side) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    ReferenceViewerPanel& panel_;
    ReferenceViewerSide side_;
};

} // namespace rocks::editor
