#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <UiCore/SystemModalService.h>
#include <WorldIntegration/Textures/RenderTargetReads.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

// 읽어 온 render target을 저장할 파일을 고르고 쓴다(Docs/Design/RenderTargetTexture.ko.md 8.2절).
//
// 사용 예:
//   (void)dialog->Open(*anchor, "RT_Map", Move(image),
//       RenderTargetSaveDialog::Done::CreateLambda([](StringView file, ErrorCode error) noexcept {
//           ... // error가 None이면 file에 썼다
//       }));
//
// 수명: 창이 열린 동안 이 객체가 사라지면 결과를 버린다. UI 스레드 전용이다.
class RenderTargetSaveDialog final : public EnableSharedFromThis<RenderTargetSaveDialog> {
public:
    // 고른 파일에 썼거나 실패했을 때 한 번 부른다. 취소하면 부르지 않는다.
    using Done = Delegate<void(StringView file, ErrorCode error)>;

    explicit RenderTargetSaveDialog(Allocator& allocator) noexcept;

    RenderTargetSaveDialog(const RenderTargetSaveDialog&) = delete;
    RenderTargetSaveDialog& operator=(const RenderTargetSaveDialog&) = delete;

    // 이번 프레임이 끝난 뒤 from이 붙은 창에서 저장 창을 연다. name은 처음 채울 이름이다(확장자
    // 없이). 폴더는 지난번에 저장한 곳이다. 오류: 이미 열기로 함 Busy, 창에 붙지 않음이나 받지
    // 않는 형식 Unsupported, 할당 실패.
    Result<void> Open(const ui::Element& from, StringView name, RenderTargetRead&& image,
                      Done&& done) noexcept;

    bool IsPending() const noexcept {
        return isPending_;
    }

    // 지금 갖고 있는 이미지를 path에 쓰고 done을 부른다. 창에서 고른 뒤의 길이다(시험이 창 없이
    // 부른다).
    void SaveTo(StringView path) noexcept;

    // 이미지를 갖는다(Open의 앞부분 — 시험이 창 없이 부른다).
    void Hold(RenderTargetRead&& image, Done&& done) noexcept;

private:
    void Run(const ui::SystemModalOwner& owner) noexcept;
    void Deliver() noexcept;
    Result<void> Write(StringView path) noexcept;

    Allocator& allocator_;
    bool isPending_ = false;
    RenderTargetRead image_;
    Done done_;
    // 창의 글이다. Open이 창의 언어로 푼다.
    String title_;
    String filterName_;
    String fileName_;
    // 지난번에 저장한 폴더다.
    String folder_;
    // Run이 고른 파일이다. 비었으면 취소다.
    String chosen_;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::editor
