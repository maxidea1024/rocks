#pragma once

#include <Core/Text/StringView.h>
#include <ToolElements/Filtering/TextFilterCompare.h>
#include <ToolElements/Filtering/TextFilterTarget.h>

namespace rocks::editor {

// 검색 식이 보는 클래스의 이름이다: 보이는 이름이나 원문 이름(Docs/Design/RocksStrata 56.4절).
class ClassPickerFilterTarget final : public ui::TextFilterTarget {
public:
    // 두 글은 이 객체보다 오래 산다.
    ClassPickerFilterTarget(StringView shown, StringView source) noexcept
        : shown_(shown), source_(source) {
    }

    bool TestText(StringView value, ui::TextFilterTextMode mode) const noexcept override {
        return ui::TextFilterCompareText(shown_, value, mode) ||
               ui::TextFilterCompareText(source_, value, mode);
    }

    // 글자 방식의 식이라 불리지 않는다.
    bool TestKey(StringView, StringView, ui::TextFilterComparison,
                 ui::TextFilterTextMode) const noexcept override {
        return false;
    }

private:
    StringView shown_;
    StringView source_;
};

} // namespace rocks::editor
