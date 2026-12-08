#pragma once

#include "../Model/AssetBrowserModel.h"

#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Lists/TableRowSource.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

// Asset Browser 에셋 목록의 행 원본이다(Docs/Design/RocksStrata 22.5절 — 고른 폴더 바로 아래, 경로
// 키 순). 키는 목록 번호 + 1이다(ST8a3 뼈대 — 해시 키는 ST8a4). model은 이 원본보다 오래 산다.
class AssetListSource final : public ui::TableRowSource {
public:
    AssetListSource(const AssetBrowserModel& model, SharedPtr<ui::TextShaper> shaper) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

private:
    const AssetBrowserModel& model_;
    SharedPtr<ui::TextShaper> shaper_;
};

} // namespace rocks::editor
