#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/SystemModalService.h>

namespace rocks::desktop_dialogs {
struct OpenDirectoryDialogArgs;
} // namespace rocks::desktop_dialogs

namespace rocks::ui {
class Element;
} // namespace rocks::ui

namespace rocks::editor {

// 여러 파일을 한 번에 내보내거나 읽을 폴더를 묻는 대화상자다(파일 하나는 ExportFileDialog와
// ImportFileDialog). Open이 창 호스트의 시스템 모달 task를 맡기고, 이번 프레임을 낸 뒤 OS
// 대화상자를 연다. 닫히면 고른 폴더를 넘긴다. 마지막에 고른 폴더를 기억해 다음에 거기서 연다.
//
// 수명: SharedPtr로 쥔다. task는 약한 고리라 쥔 쪽이 먼저 놓으면 결과가 오지 않는다. UI 스레드
// 전용이다.
//
// 사용 예:
//   auto dialog = SharedPtr<FolderDialog>::TryMake(allocator, allocator);
//   auto opened = FolderDialog::Open(
//       dialog.Value(), *this, Text(ExportPagesTitle),
//       FolderDialog::PickedCallback::CreateWeakLambda(token,
//           [this](const Result<bool>& chosen, StringView folder) noexcept {
//               if (chosen && chosen.Value()) { WriteAll(folder); }
//           }));
//   if (!opened) { /* 알린다 */ }
class ROCKS_EDITORFRAMEWORK_API FolderDialog {
public:
    // 대화상자 결과다: chosen이 참이면 folder(OS 경로)를 고름, 거짓이면 취소, 오류면 대화상자
    // 오류. folder는 부르는 동안만 유효하다.
    using PickedCallback = Delegate<void(const Result<bool>& chosen, StringView folder)>;
    // OS 대화상자를 여는 함수다(desktop_dialogs::ShowOpenDirectoryDialog와 같은 계약 — 시험이
    // 바꾼다).
    using Presenter = Delegate<Result<bool>(
        Allocator&, const desktop_dialogs::OpenDirectoryDialogArgs&, String& folder)>;

    explicit FolderDialog(Allocator& allocator) noexcept;

    FolderDialog(const FolderDialog&) = delete;
    FolderDialog& operator=(const FolderDialog&) = delete;

    // 비우면 OS 대화상자다.
    void SetPresenter(Presenter&& presenter) noexcept;

    // from이 붙은 창 위에 다음 프레임에 연다. title은 그 창의 언어로 푼다. onPicked는 한 번 부르고,
    // 그 안에서 다시 열어도 된다. 오류: self나 title이 비었음 InvalidArgument, 앞 요청이 아직
    // 열리지 않음 Busy, from이 시스템 모달을 주는 창에 붙지 않음 Unsupported, 할당 실패·맡기기의
    // 오류. 실패하면 요청은 남지 않고 onPicked를 부르지 않는다.
    static Result<void> Open(const SharedPtr<FolderDialog>& self, const ui::Element& from,
                             const Text& title, PickedCallback&& onPicked) noexcept;

    // 맡긴 요청이 있는지다(결과를 넘기면 거짓).
    bool IsPending() const noexcept {
        return pending_;
    }

    // 마지막으로 고른 폴더다(비면 OS 기본).
    StringView LastFolder() const noexcept {
        return lastFolder_.View();
    }

private:
    // 시스템 모달 task와 그 이어짐이다.
    void Run(const ui::SystemModalOwner& owner) noexcept;
    void Deliver() noexcept;

    Allocator& allocator_;
    Presenter presenter_;
    PickedCallback onPicked_;
    // 맡긴 요청의 제목이다(창의 언어로 푼 것).
    String title_;
    bool pending_ = false;
    // Run이 둔 결과다(Deliver가 넘기고 비운다).
    bool ran_ = false;
    Result<bool> chosen_ = Result<bool>::Success(false);
    String folder_;
    String lastFolder_;
};

} // namespace rocks::editor
