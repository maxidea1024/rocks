#pragma once

namespace rocks::ui {

// 디테일 격자 보기 설정이다(Docs/Design/UiToolkit 35.4절 — 호출자가 OnViewOptionsChanged로
// 저장한다): 바뀐 속성만, 고급 모두 펼침, 범주 이름이 맞으면 자식 모두 보임,
// 구획 단추 줄과 그 끝의 도움 단추(Modified). 뒤의 둘은 구획을 주는 원본에서만 메뉴에
// 있다(35.24절).
struct PropertyGridViewOptions {
    bool showOnlyModified = false;
    bool showAllAdvanced = false;
    bool showChildOnCategoryMatch = false;
    bool showSections = false;
    bool showHelperSections = false;
    bool operator==(const PropertyGridViewOptions&) const noexcept = default;
};

} // namespace rocks::ui
