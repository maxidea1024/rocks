#pragma once

#include <Core/Delegate.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 미리보기 위쪽의 경고 띠에 보일 것이다(EditorPreviewViewport::SetAlert). 고칠 곳이 다른 창에
// 있으면 link로 그 창을 연다.
//
// 사용 예:
//   (void)viewport.SetAlert({.message = Text(ParentErrorsText),
//                            .detail = Text::FromValue(error),
//                            .link = Text(OpenParentText),
//                            .onLink = Delegate<void()>::CreateLambda([open]() noexcept { ... })});
struct EditorPreviewAlert {
    // 비면 띠가 없다.
    Text message{};
    // 둘째 줄의 흐린 글이다(예: 첫 오류). 비면 한 줄이다. 넘치면 줄이고 툴팁이 다 보인다.
    Text detail{};
    // 오른쪽 링크의 글이다. 비면 링크가 없다.
    Text link{};
    Delegate<void()> onLink{};
};

} // namespace rocks::editor
