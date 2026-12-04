#pragma once

#include "../GalleryParts.h"

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

namespace rocks::ui {

class SearchBox;
class TextShaper;
class CheckBox;
class TextComboBox;
class EditableTextBox;
class VerticalStack;
class ScrollView;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// 설정 창의 쇼케이스 모델과 위젯이다. 실제 프로젝트 설정에는 접근하지 않는다.
// 위젯을 창보다 오래 보유해 창을 닫고 다시 열어도 현재 견본 값을 유지한다.
class ProjectSettingsView final : public Element {
    ROCKS_UI_ELEMENT(ProjectSettingsView, Element)

public:
    ProjectSettingsView(Allocator& allocator, GalleryContext& context,
                        SharedPtr<TextShaper> shaper) noexcept;

    // 견본 항목과 컨트롤을 한 번 구성한다. 메모리 할당이나 하위 컨트롤 초기화 실패를 반환한다.
    Result<void> Initialize() noexcept;

    // -1은 전체 설정, 0 이상은 표시 순서의 섹션이다. 범위 밖의 값은 무시한다.
    // 섹션 전환은 검색을 지우지만 다른 섹션의 편집값은 변경하지 않는다.
    void SelectSection(int32 section) noexcept;
    int32 SelectedSection() const noexcept;

    // 검색 위젯은 Initialize 이후에 유효하며 이 뷰보다 오래 보유하지 않는다.
    SearchBox* Search() const noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    struct FieldRow {
        StringView name;
        usize section;
        usize group;
        SharedPtr<Element> element;
    };
    struct Group {
        StringView name;
        usize section;
        SharedPtr<Element> element;
        bool expandedBeforeSearch = true;
        int32 parent = -1;
    };

    void Filter(StringView query) noexcept;
    void UpdateSplitControls() noexcept;
    void SetMapOverrideCount(usize count) noexcept;
    Allocator& allocator_;
    GalleryContext& context_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<Element> root_;
    SharedPtr<SearchBox> search_;
    SharedPtr<TextLabel> title_;
    SharedPtr<TextLabel> description_;
    SharedPtr<TextLabel> noResults_;
    SharedPtr<ScrollView> detailScroll_;
    Array<SharedPtr<Element>> sections_;
    Array<SharedPtr<TextLabel>> sectionHeaders_;
    Array<SharedPtr<Frame>> navigation_;
    SharedPtr<Frame> allNavigation_;
    SharedPtr<CheckBox> splitscreen_;
    SharedPtr<TextComboBox> splitLayouts_[3];
    SharedPtr<TextLabel> mapOverrideCount_;
    SharedPtr<Button> mapOverrideAdd_;
    SharedPtr<Button> mapOverrideRemove_;
    // Editor Template Map Overrides 견본 배열이 보이는 원소 수의 상한이다.
    static constexpr usize MapOverrideCapacity = 3;
    SharedPtr<EditableTextBox> mapOverrideFields_[MapOverrideCapacity];
    usize mapOverrideSize_ = 0;
    Array<FieldRow> fields_;
    Array<Group> groups_;
    String query_;
    int32 selected_ = -1;
    bool searching_ = false;
};

} // namespace rocks::ui::gallery
