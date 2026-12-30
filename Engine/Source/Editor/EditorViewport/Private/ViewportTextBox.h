#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

// 장면 그림 위에서 읽히는 글 상자다(어두운 반투명 둥근 바탕, 흰 글).
struct ViewportTextBox {
    SharedPtr<ui::Frame> box;
    SharedPtr<ui::TextLabel> label;
};

// 빈 글 상자를 숨긴 채로 만든다(글은 BindPlainLabel로 묶는다). minimum은 가장 작은 크기다. 오류:
// 할당 실패, 글 배치 오류.
//
// 사용 예:
//   auto made = MakeViewportTextBox(allocator, shaper, {});
//   (void)ui::BindPlainLabel(*made.Value().label, shaper, text, ui::NormalFontSize);
//   made.Value().box->SetVisibility(ui::Visibility::HitTestInvisible);
Result<ViewportTextBox> MakeViewportTextBox(Allocator& allocator,
                                            const SharedPtr<ui::TextShaper>& shaper,
                                            Vec2 minimum) noexcept;

} // namespace rocks::editor
