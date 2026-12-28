#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Text.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class Button;

} // namespace rocks::ui

namespace rocks::editor {

class NewAssetDialogs;

// "External Curve" 행의 값 칸이다(Docs/Design/RocksStrata 29.8절 ST6d23 — UE
// FCurveStructCustomization::CustomizeChildren). 기본 에셋 칸 옆에 "Convert to Internal Curve"
// 단추를, 아래에 "Create External Curve" 단추를 둔다. 원천의 다른 멤버(인라인 곡선)는 부모 행으로
// 읽고 쓴다.
//
// 수명: CurveCell과 같다. 경로 대화상자가 떠 있는 동안 칸이 사라지면 그 답은 아무것도 만들지
// 않는다. UI 스레드 전용이다.
//
// 사용 예(필드 공장):
//   auto cell = SharedPtr<ExternalCurveCell>::TryMake(allocator, allocator);
//   if (auto made = cell.Value()->Initialize(args, dialogs); !made) { ... }
class ExternalCurveCell final : public ui::StackPanel,
                                public EnableSharedFromThis<ExternalCurveCell> {
    ROCKS_UI_ELEMENT(ExternalCurveCell, ui::StackPanel)

public:
    explicit ExternalCurveCell(Allocator& allocator) noexcept;

    // 기본 칸과 단추를 만들고 행의 지금 값을 보인다. dialogs가 없으면 만들기 단추가 꺼진다. 오류:
    // 두 번 AlreadyExists, 요소 만들기의 오류.
    Result<void> Initialize(const InspectorValueArgs& args,
                            SharedPtr<NewAssetDialogs> dialogs) noexcept;

    // 행의 지금 값을 다시 보인다. 오류는 기본 칸의 것이다.
    Result<void> Show(const InspectorValueArgs& args) noexcept;

    // 묻고 알리는 창을 바꾼다. 비우면 만들기 단추가 꺼진다. Initialize 뒤에 부른다.
    void SetDialogs(SharedPtr<NewAssetDialogs> dialogs) noexcept;

    // Initialize 뒤에만 null이 아니다.
    const SharedPtr<ui::Button>& ConvertButton() const noexcept {
        return convert_;
    }

    const SharedPtr<ui::Button>& CreateButton() const noexcept {
        return create_;
    }

private:
    Result<void> Build(const InspectorValueArgs& args) noexcept;
    // 행의 지금 값으로 단추의 켜짐을 정한다.
    void UpdateButtons() noexcept;
    void Convert() noexcept;
    void AskPath() noexcept;
    void CreateAt(StringView path) noexcept;
    void ShowError(Text&& message) noexcept;

    Allocator& allocator_;
    FieldHandle handle_;
    SharedPtr<NewAssetDialogs> dialogs_;
    InspectorValueCell inner_;
    SharedPtr<ui::Button> convert_;
    SharedPtr<ui::Button> create_;
    // 행을 고칠 수 있다.
    bool editable_ = false;
};

} // namespace rocks::editor
