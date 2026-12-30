#pragma once

#include <Core/Memory/Allocator.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class AnimationNamePicker;

// AnimationNamePicker의 줄 소스다. 줄의 키는 보이는 차례에 1을 더한 것이다. UI 스레드 전용이다.
class AnimationNamePickerRows final : public ui::TableRowSource {
public:
    // allocator와 picker가 더 오래 산다.
    AnimationNamePickerRows(Allocator& allocator, const AnimationNamePicker& picker) noexcept
        : allocator_(allocator), picker_(picker) {
    }

    // 0은 빈 키다.
    static constexpr uint64 KeyOf(usize row) noexcept {
        return static_cast<uint64>(row) + 1;
    }

    static constexpr usize RowOf(uint64 key) noexcept {
        return key == 0 ? IndexNone : static_cast<usize>(key - 1);
    }

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    Allocator& allocator_;
    const AnimationNamePicker& picker_;
};

} // namespace rocks::editor
