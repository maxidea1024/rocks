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
struct SaveFileDialogArgs;
} // namespace rocks::desktop_dialogs

namespace rocks::ui {
class Element;
} // namespace rocks::ui

namespace rocks::editor {

// 내보낼 파일을 묻는 요청 하나다. title과 filterName은 여는 요소가 붙은 창의 언어로 푼다.
// fileName은 처음 채울 이름이다(폴더 없이, 확장자까지). extension은 점 없는 소문자이고, 사용자가
// 확장자를 쓰지 않으면 붙는다. 글은 Open이 복사하므로 부르는 동안만 살면 된다.
struct ExportFileDialogRequest {
    Text title{};
    StringView fileName{};
    Text filterName{};
    StringView extension{};
};

// 에셋을 파일로 내보낼 때 쓰는 파일 저장 대화상자다(임포트의 ImportFileDialog와 짝). Open이 창
// 호스트의 시스템 모달 task를 맡기고, 이번 프레임을 낸 뒤 OS 대화상자를 연다. 닫히면 고른 경로를
// 넘긴다. 파일은 받는 쪽이 쓴다. 마지막에 고른 폴더를 기억해 다음에 거기서 연다.
//
// 수명: SharedPtr로 쥔다. task는 약한 고리라 쥔 쪽이 먼저 놓으면 결과가 오지 않는다. UI 스레드
// 전용이다.
//
// 사용 예:
//   auto dialog = SharedPtr<ExportFileDialog>::TryMake(allocator, allocator);
//   auto opened = ExportFileDialog::Open(
//       dialog.Value(), *this,
//       {.title = ExportTitle, .fileName = "Title.ttf", .filterName = FontFile, .extension =
//       "ttf"}, ExportFileDialog::PickedCallback::CreateWeakLambda(token,
//           [this](const Result<bool>& chosen, StringView file) noexcept {
//               if (chosen && chosen.Value()) { Write(file); }
//           }));
//   if (!opened) { /* 알린다 */ }
class ROCKS_EDITORFRAMEWORK_API ExportFileDialog {
public:
    // 대화상자 결과다: chosen이 참이면 file(OS 경로)을 고름, 거짓이면 취소, 오류면 대화상자 오류.
    // file은 부르는 동안만 유효하다.
    using PickedCallback = Delegate<void(const Result<bool>& chosen, StringView file)>;
    // OS 대화상자를 여는 함수다(desktop_dialogs::ShowSaveFileDialog와 같은 계약 — 시험이 바꾼다).
    using Presenter = Delegate<Result<bool>(Allocator&, const desktop_dialogs::SaveFileDialogArgs&,
                                            String& file)>;

    explicit ExportFileDialog(Allocator& allocator) noexcept;

    ExportFileDialog(const ExportFileDialog&) = delete;
    ExportFileDialog& operator=(const ExportFileDialog&) = delete;

    // 비우면 OS 대화상자다.
    void SetPresenter(Presenter&& presenter) noexcept;

    // from이 붙은 창 위에 다음 프레임에 연다. onPicked는 한 번 부르고, 그 안에서 다시 열어도 된다.
    // 오류: self·title·filterName·fileName·extension이 비었음 InvalidArgument, 앞 요청이 아직
    // 열리지 않음 Busy, from이 시스템 모달을 주는 창에 붙지 않음 Unsupported, 할당 실패·맡기기의
    // 오류. 실패하면 요청은 남지 않고 onPicked를 부르지 않는다.
    static Result<void> Open(const SharedPtr<ExportFileDialog>& self, const ui::Element& from,
                             ExportFileDialogRequest&& request, PickedCallback&& onPicked) noexcept;

    // 맡긴 요청이 있는지다(결과를 넘기면 거짓).
    bool IsPending() const noexcept {
        return pending_;
    }

    // 마지막으로 고른 폴더다(비면 OS 기본).
    StringView LastDirectory() const noexcept {
        return lastDirectory_.View();
    }

private:
    // 시스템 모달 task와 그 이어짐이다.
    void Run(const ui::SystemModalOwner& owner) noexcept;
    void Deliver() noexcept;

    Allocator& allocator_;
    Presenter presenter_;
    PickedCallback onPicked_;
    // 맡긴 요청의 글이다(창의 언어로 푼 것).
    String title_;
    String filterName_;
    String extension_;
    String fileName_;
    bool pending_ = false;
    // Run이 둔 결과다(Deliver가 넘기고 비운다).
    bool ran_ = false;
    Result<bool> chosen_ = Result<bool>::Success(false);
    String file_;
    String lastDirectory_;
};

} // namespace rocks::editor
