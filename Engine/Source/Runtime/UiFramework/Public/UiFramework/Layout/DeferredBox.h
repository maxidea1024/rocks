#pragma once

#include <UiCore/Declarative.h>
#include <UiFramework/Layout/SizeBox.h>

namespace rocks::ui {

// 내용 하나를 자기 자리에 배치하고, 그리기는 창 그리기 끝으로 미룬다(UE SPopup — Docs/Design/
// UiToolkit 48.3절). 부모 clip·layer를 벗어나 창 맨 위에 그려야 하는 작은 장식(끌기 미리보기의
// 위치 표시, 잘리는 목록 안의 펼침 표시)에 쓴다. 메뉴·툴팁·콤보 목록은 팝업 층을 쓴다(화면 영역·
// 바깥 누름·초점 규칙이 층에 있다). 배치는 트리 자리 그대로이고, 그림은 창 내용 위에 clip 없이
// 그려진다. 크기 제한은 SizeBox와 같다.
//
// 사용 예:
//   auto marker = Build<DeferredBox>({.content = Make<Frame>({...})});
//   if (!marker || !list->TryAddChild(marker.Value().AsSharedPtr())) { /* 오류 */ }
//   // 목록이 자르는 자리 밖으로 나가도 marker 내용은 창 위에 보인다.
class ROCKS_UIFRAMEWORK_API DeferredBox final : public SizeBox {
    ROCKS_UI_ELEMENT(DeferredBox, SizeBox)

public:
    struct Args {
        ElementChild content{};
        ElementArgs common{};
    };

    explicit DeferredBox(Allocator& allocator) noexcept;

    // Build·Make로 만들 때 내용을 연결한다. 내용 생성 오류를 그대로 돌려준다.
    Result<void> Construct(const Args& args) noexcept;
};

} // namespace rocks::ui
