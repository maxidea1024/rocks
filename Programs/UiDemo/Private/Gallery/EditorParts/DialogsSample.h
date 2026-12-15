#pragma once

#include "../GalleryGrid.h"
#include "../GalleryParts.h"

#include <Core/Memory/SharedPtr.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/CheckBoxList.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Text/TextLabel.h>

// 갤러리 Editor Parts 탭 "Dialogs" 묶음이다(Docs/Design/UiToolkit 41.3절 a3b 5번). 단추로 모달
// 대화상자를 연다:
// - Message Info: Ok 형식·Info 범주.
// - Message Warning: YesNoCancel 형식·Warning 범주.
// - Message Error: YesNoYesAllNoAll 형식·Error 범주(Apply to All 보임).
// - Custom: 글자 내용과 단추 셋 Save(primary·Confirm)·Don't Save·Cancel(Cancel).
// - Check List: 체크 목록 대화상자(OK·Cancel) — 결과에 켠 항목 수를 남긴다.
// 아래 상태 글자에 마지막 결과를 남긴다. 모달 동안 갤러리 창은 입력을 받지 않는다(a3a).
namespace rocks::ui::gallery {

// 스냅샷으로 찍는 대화상자다(--snapshot — Gallery-Dialog-<이름>.ppm).
enum class DialogsSnapshot : uint8 {
    Message,
    Custom,
    CheckList
};

inline constexpr DialogsSnapshot DialogsSnapshots[] = {
    DialogsSnapshot::Message, DialogsSnapshot::Custom, DialogsSnapshot::CheckList};
inline constexpr StringView DialogsSnapshotNames[] = {"Message", "Custom", "CheckList"};
static_assert(sizeof(DialogsSnapshots) / sizeof(DialogsSnapshots[0]) ==
                  sizeof(DialogsSnapshotNames) / sizeof(DialogsSnapshotNames[0]),
              "Every dialog snapshot needs a name");

// 메시지 대화상자 창 제목이다(창 테두리 스냅샷도 같은 제목을 그린다).
inline constexpr TextLiteral DialogsMessageTitle = Loc("Gallery.Dialogs.MessageTitle", "Message");

class DialogsSample {
public:
    DialogsSample(GalleryContext& context, SharedPtr<TextShaper> shaper,
                  Platform platform) noexcept;
    DialogsSample(const DialogsSample&) = delete;
    DialogsSample& operator=(const DialogsSample&) = delete;

    // 행 하나를 grid에 더한다(한 번만).
    Result<void> Build(GalleryGrid& grid) noexcept;
    // 시험: 여는 단추, 마지막으로 연 대화상자(없으면 nullptr), 체크 목록, 상태 글자.
    Button* MessageInfoButton() const noexcept;
    Button* MessageWarningButton() const noexcept;
    Button* MessageErrorButton() const noexcept;
    Button* CustomButton() const noexcept;
    Button* CheckListButton() const noexcept;
    CustomDialog* LastDialog() const noexcept;
    CheckBoxList* CheckList() const noexcept;
    StringView Status() const noexcept;
    // 스냅샷용 대화상자를 만든다(열지 않는다 — Message는 YesNoYesAllNoAllCancel·Error 범주).
    Result<SharedPtr<CustomDialog>> MakeSnapshotDialog(DialogsSnapshot which) noexcept;

private:
    Result<SharedPtr<MessageDialog>> MakeMessage(AppMessageType type, AppMessageCategory category,
                                                 Text message) noexcept;
    Result<SharedPtr<CustomDialog>> MakeCustom() noexcept;
    // list에 만든 체크 목록을 준다.
    Result<SharedPtr<CustomDialog>> MakeCheckList(SharedPtr<CheckBoxList>& list) noexcept;
    void ShowMessage(AppMessageType type, AppMessageCategory category, Text message) noexcept;
    void ShowCustom() noexcept;
    void ShowCheckList() noexcept;
    void SetStatus(StringView text) noexcept;
    // 연 대화상자를 남기고 실패면 경고·상태다.
    void Opened(const SharedPtr<CustomDialog>& dialog, const Result<void>& shown) noexcept;

    GalleryContext& context_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    SharedPtr<Button> messageInfo_;
    SharedPtr<Button> messageWarning_;
    SharedPtr<Button> messageError_;
    SharedPtr<Button> custom_;
    SharedPtr<Button> checkList_;
    SharedPtr<TextLabel> status_;
    String statusText_;
    SharedPtr<CustomDialog> lastDialog_;
    SharedPtr<CheckBoxList> lastCheckList_;
};

} // namespace rocks::ui::gallery
