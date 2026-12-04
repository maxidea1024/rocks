#pragma once

#include "GalleryWidgetHost.h"

#include "../GalleryParts.h"

namespace rocks::ui::gallery {

// Game UI 탭 공용 도우미다(Docs/Design/UiToolkit 39.3절).

// 실패면 Warning을 남긴다(action은 영어 동사구 — "push a screen").
void WarnGameUiFailure(const Result<void>& result, StringView action) noexcept;

// 견본 트리에 글자 위젯을 만들고 text를 준다(붙잡는다). name은 트리 안에서 고유한 식별자다. 고정
// 문구는 Loc, 실행 중 값은 Text::FromValue로 넘긴다.
Result<ObjectHandle> MakeGameUiLabel(GalleryWidgetHost& host, StringView name,
                                     const Text& text) noexcept;
// 같지만 붙잡지 않는다(목록 항목처럼 다른 객체가 참조할 때 — 참조를 건 뒤 루트를 놓는다).
Result<RootRef<Widget>> MakeGameUiLabelRoot(GalleryWidgetHost& host, StringView name,
                                            const Text& text) noexcept;

// content를 오목 바탕 고정 크기 칸에 담는다(위젯 견본 경계가 보이게).
Result<SharedPtr<Element>> MakeGameUiPanel(GalleryContext& context,
                                           const SharedPtr<Element>& content, Vec2 size) noexcept;

} // namespace rocks::ui::gallery
