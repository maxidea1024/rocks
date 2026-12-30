#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <MeshTools/Collision/ConvexDecomposition.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class Button;
class ProgressBar;
class SpinBox;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 볼록 나누기의 설정 판이다(Docs/Design/MeshEditor 16.4절 12 — UE SConvexDecomposition): Hull
// Count, Max Hull Verts, Hull Precision, 가운데의 Apply·Defaults 단추. 도는 동안 Apply 자리에
// Cancel이 서고 아래에 진행 막대가 보인다. 값만 다루고 메시는 모른다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto panel = ConvexDecompositionPanel::Make(
//       allocator, {.shaper = shaper, .platform = platform,
//                   .onApply = Delegate<void(const
//                   ConvexDecompositionSettings&)>::CreateLambda(...), .onCancel =
//                   Delegate<void()>::CreateLambda(...)});
//   panel.Value()->SetRunning(true);
//   panel.Value()->SetProgress(run.Progress());
class ConvexDecompositionPanel final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(ConvexDecompositionPanel, ui::StackPanel)

public:
    struct Args {
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        Delegate<void(const ConvexDecompositionSettings&)> onApply{};
        Delegate<void()> onCancel{};
        // Apply를 누를 수 있는지다. 비면 늘 누를 수 있다.
        Delegate<bool()> canApply{};
    };

    explicit ConvexDecompositionPanel(Allocator& allocator) noexcept;

    // 오류: 셰이퍼나 onApply·onCancel이 없음 InvalidArgument, 할당·셰이핑의 오류.
    static Result<SharedPtr<ConvexDecompositionPanel>> Make(Allocator& allocator,
                                                            Args&& args) noexcept;

    // 지금 보이는 값이다.
    ConvexDecompositionSettings Settings() const noexcept;
    // 값을 기본으로 되돌린다(Defaults 단추).
    void RestoreDefaults() noexcept;

    // Apply와 Cancel, 진행 막대를 바꾼다. 켜면 진행은 0에서 시작한다.
    void SetRunning(bool running) noexcept;
    bool IsRunning() const noexcept {
        return running_;
    }

    void SetProgress(float progress) noexcept;

    // 시험이 보는 칸이다.
    ui::SpinBox* HullCount() const noexcept;
    ui::SpinBox* MaxHullVertices() const noexcept;
    ui::SpinBox* HullPrecision() const noexcept;
    ui::Button* ApplyButton() const noexcept;
    ui::Button* CancelButton() const noexcept;
    ui::Button* DefaultsButton() const noexcept;
    ui::ProgressBar* Progress() const noexcept;

private:
    struct Field;

    Result<void> Build() noexcept;
    Result<SharedPtr<ui::SpinBox>> AddField(const Field& field) noexcept;
    Result<void> AddButtons() noexcept;
    Result<SharedPtr<ui::Button>> AddButton(ui::StackPanel& row, const Text& text,
                                            Delegate<void()>&& onClicked) noexcept;
    Result<void> AddProgress() noexcept;

    Allocator& allocator_;
    Args args_;
    SharedPtr<ui::SpinBox> hullCount_;
    SharedPtr<ui::SpinBox> maxHullVertices_;
    SharedPtr<ui::SpinBox> hullPrecision_;
    SharedPtr<ui::Button> apply_;
    SharedPtr<ui::Button> cancel_;
    SharedPtr<ui::Button> defaults_;
    SharedPtr<ui::ProgressBar> progress_;
    bool running_ = false;
};

} // namespace rocks::editor
