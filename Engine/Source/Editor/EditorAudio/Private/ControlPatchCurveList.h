#pragma once

#include "ControlPatchCurveChart.h"
#include "ControlPatchCurveEditor.h"
#include "ControlPatchInputState.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks {

class ControlPatch;

} // namespace rocks

namespace rocks::ui {

class Element;
class Overlay;
class ScrollView;
class StackPanel;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// patch의 입력마다의 곡선을 위에서 아래로 쌓은 보기다(Docs/Design/AudioSystem 3.65.4·3.66.3절).
// 입력 차례가 곧 칸 차례다. Custom 곡선은 고칠 수 있는 화면, 그 밖은 차트다. 셸 프레임마다 Show를
// 부른다. UI 스레드 전용이다.
//
// 사용 예:
//   ControlPatchCurveList curves(allocator);
//   (void)curves.Initialize(shaper, target);
//   curves.Show(patch);
//   curves.Clear();           // 문서를 닫기 전에
class ControlPatchCurveList final {
public:
    explicit ControlPatchCurveList(Allocator& allocator) noexcept;
    ~ControlPatchCurveList() noexcept;

    ControlPatchCurveList(const ControlPatchCurveList&) = delete;
    ControlPatchCurveList& operator=(const ControlPatchCurveList&) = delete;

    // 빈 보기를 만든다. target이 가리키는 것은 Clear까지 산다. 오류: 패키지가 없으면
    // InvalidArgument, 두 번 AlreadyExists, 요소 만들기의 오류.
    Result<void> Initialize(const SharedPtr<ui::TextShaper>& shaper,
                            const ControlPatchEditTarget& target) noexcept;

    // 칸 수를 입력 수에 맞추고 target의 patch 값을 보인다. 칸을 만들지 못하면 다음에 다시 한다.
    void Show(const ControlPatch& patch) noexcept;

    // 모든 칸을 뗀다. 끄는 중인 키는 처음 값으로 돌아간다.
    void Clear() noexcept;

    // 창에 두는 요소다. Initialize 뒤에만 null이 아니다.
    SharedPtr<ui::Element> Content() const noexcept;

    usize Count() const noexcept {
        return curves_.Size();
    }

    // 칸의 차트다. 곡선 편집기가 보이는 칸에서는 비어 있거나 앞 값이다. at은 Count보다 작다.
    const ControlPatchCurveChart& At(usize at) const noexcept {
        return curves_[at]->chart;
    }

    // 칸의 곡선 편집기다. 차트를 보이는 칸이면 null이다. at은 Count보다 작다.
    const ControlPatchCurveEditor* EditorAt(usize at) const noexcept {
        return curves_[at]->editor.Get();
    }

    // 칸에 곡선이 그려졌는지다. 까닭을 보이면 거짓이다. at은 Count보다 작다.
    bool IsDrawn(usize at) const noexcept;

    // 입력이 없다는 글이 보이는지다.
    bool ShowsEmptyText() const noexcept;

private:
    struct Curve {
        explicit Curve(Allocator& allocator) noexcept : chart(allocator) {
        }

        ControlPatchCurveChart chart;
        // Custom 곡선을 보이는 동안만 있다.
        UniquePtr<ControlPatchCurveEditor> editor;
        // 차트와 편집기를 겹쳐 둔 자리다. 하나만 보인다.
        SharedPtr<ui::Overlay> stack;
        // 높이를 정하는 칸이다.
        SharedPtr<ui::Element> box;
    };

    Result<void> Fit(usize count) noexcept;
    Result<void> AddCurve() noexcept;
    Result<void> ShowInput(usize at, const ControlPatch& patch) noexcept;
    Result<void> AddEditor(usize at) noexcept;
    static void RemoveEditor(Curve& curve) noexcept;
    void NoteFailure(ErrorCode error) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ControlPatchEditTarget target_;
    SharedPtr<ui::ScrollView> scroll_;
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::TextLabel> empty_;
    Array<UniquePtr<Curve>> curves_;
    ControlPatchInputState state_;
    bool failureNoted_ = false;
};

} // namespace rocks::editor
