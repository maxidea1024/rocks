#pragma once

#include <Core/Math/Vector4.h>
#include <UiCore/Styles/EditableTextBoxStyle.h>

namespace rocks::ui {

// 검색 상자 스타일이다(UE FSearchBoxStyle — 키 "SearchBox", Docs/Design/UiToolkit 26.6절·42.7절).
// textBox는 편집 상자 모양, imagePadding은 돋보기·지우기 X·결과 이동 단추 칸 둘레 여백(왼쪽, 위,
// 오른쪽, 아래 — UE ImagePadding, 기본 (small, 0, 0, 0))이다. 결과 글자·단추 내용 여백은 UE가 위젯
// 코드에 둔 값이라 테마 키("SearchBox.ResultTextPadding"·"SearchBox.ResultButtonPadding")다.
struct SearchBoxStyle {
    EditableTextBoxStyle textBox{};
    Vec4 imagePadding{};
    bool operator==(const SearchBoxStyle&) const noexcept = default;
};

} // namespace rocks::ui
