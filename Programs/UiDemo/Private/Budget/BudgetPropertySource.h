#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class SpinBox;
class TextShaper;

} // namespace rocks::ui

namespace rocks::ui::budget {

// 범주 수와 범주마다 속성 수다(300줄 — Docs/Design/UiToolkit 50.2절 Editor).
inline constexpr uint32 BudgetPropertyCategories = 10;
inline constexpr uint32 BudgetPropertiesPerCategory = 30;

// Editor 장면의 PropertyGrid 원본이다. 범주 10개에 속성 30개씩이고, 속성 값 칸은 번호에 따라 숫자
// (SpinBox)·체크(CheckBox)·색(ColorBlock)·콤보(TextComboBox)를 돌아가며 쓴다. 만든 숫자 칸은 키별로
// 기억해 장면 갱신이 값을 바꾼다(Update).
//
// 수명: allocator는 원본보다 오래 살고, 격자는 원본보다 먼저 풀린다.
class BudgetPropertySource final : public PropertyGridSource {
public:
    BudgetPropertySource(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;

    // 이름 글자를 미리 만든다(Describe는 원본이 쥔 문자열을 빌려준다). 오류: 할당 실패.
    Result<void> Initialize() noexcept;
    // 위 범주의 숫자 칸 count개 값을 frame에 따라 바꾼다(보이는 줄 — 만들지 않은 칸은 건너뛴다).
    Result<void> Update(uint64 frame, uint32 count) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    bool Describe(uint64 key, PropertyGridItem& out) const noexcept override;
    Result<SharedPtr<Element>> MakeValueElement(const PropertyGridItem& item,
                                                Allocator& allocator) noexcept override;

private:
    struct SpinEntry {
        uint64 key = 0;
        WeakPtr<SpinBox> spin;
    };

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    // 범주 이름 다음에 속성 이름이 범주 순서로 놓인다.
    Array<String> names_;
    // names_와 같은 순서의 격자 이름 Text다(Initialize가 한 번 만든다).
    Array<Text> nameTexts_;
    Array<SpinEntry> spins_;
};

} // namespace rocks::ui::budget
