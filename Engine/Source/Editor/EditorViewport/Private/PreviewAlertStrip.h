#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorViewport/EditorPreviewAlert.h>

namespace rocks::ui {

class Element;
class Frame;
class Hyperlink;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 미리보기 툴바 아래의 경고 띠다(Docs/Design/RocksStrata 48.4절 4). 왼쪽부터 오류 아이콘, 글 두 줄,
// 링크다. UE는 오류 글을 장면 그림 위에 그리므로 밝은 배경에서 읽기 어렵다. 우리는 바탕이 있는 띠를
// 둔다. UI 스레드 전용이다.
//
// 사용 예:
//   PreviewAlertStrip strip(allocator, shaper);
//   if (auto built = strip.Build(); !built) { return built; }
//   (void)host.TryAddChild(strip.Root());
//   (void)strip.Show({.message = text});
class PreviewAlertStrip final {
public:
    PreviewAlertStrip(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~PreviewAlertStrip() noexcept;

    PreviewAlertStrip(const PreviewAlertStrip&) = delete;
    PreviewAlertStrip& operator=(const PreviewAlertStrip&) = delete;

    // 숨긴 채로 짓는다. 한 번만 부른다. 오류: 할당 실패, 글 배치 오류.
    Result<void> Build() noexcept;

    // alert를 보인다. message가 비면 숨긴다. 오류: 글 배치 오류(띠를 숨긴다).
    Result<void> Show(EditorPreviewAlert&& alert) noexcept;

    bool IsShown() const noexcept;

    const SharedPtr<ui::Frame>& Root() const noexcept {
        return root_;
    }

private:
    Result<SharedPtr<ui::Element>> BuildTexts() noexcept;
    Result<void> Bind(EditorPreviewAlert& alert) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::Frame> root_;
    SharedPtr<ui::TextLabel> message_;
    SharedPtr<ui::TextLabel> detail_;
    SharedPtr<ui::Hyperlink> link_;
};

} // namespace rocks::editor
