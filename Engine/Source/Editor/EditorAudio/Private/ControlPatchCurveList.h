#pragma once

#include "ControlPatchCurveChart.h"
#include "ControlPatchInputState.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {

class ControlPatch;
class ObjectRegistry;

} // namespace rocks

namespace rocks::ui {

class Element;
class ScrollView;
class StackPanel;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// patch의 입력마다의 곡선을 위에서 아래로 쌓은 보기다(Docs/Design/AudioSystem 3.65.4절). 입력
// 차례가 곧 차트 차례다. 셸 프레임마다 Show를 부른다. UI 스레드 전용이다.
//
// 사용 예:
//   ControlPatchCurveList curves(allocator);
//   (void)curves.Initialize(shaper);
//   curves.Show(registry, access, patch);
class ControlPatchCurveList final {
public:
    explicit ControlPatchCurveList(Allocator& allocator) noexcept;
    ~ControlPatchCurveList() noexcept;

    ControlPatchCurveList(const ControlPatchCurveList&) = delete;
    ControlPatchCurveList& operator=(const ControlPatchCurveList&) = delete;

    // 빈 보기를 만든다. 오류: 두 번 AlreadyExists, 요소 만들기의 오류.
    Result<void> Initialize(const SharedPtr<ui::TextShaper>& shaper) noexcept;

    // 차트 수를 입력 수에 맞추고 값을 보인다. 차트를 만들지 못하면 다음에 다시 한다.
    void Show(ObjectRegistry& registry, const ObjectAccessContext& access,
              const ControlPatch& patch) noexcept;

    // 창에 두는 요소다. Initialize 뒤에만 null이 아니다.
    SharedPtr<ui::Element> Content() const noexcept;

    usize Count() const noexcept {
        return curves_.Size();
    }

    // at은 Count보다 작다.
    const ControlPatchCurveChart& At(usize at) const noexcept {
        return curves_[at]->chart;
    }

    // 입력이 없다는 글이 보이는지다.
    bool ShowsEmptyText() const noexcept;

private:
    struct Curve {
        explicit Curve(Allocator& allocator) noexcept : chart(allocator) {
        }

        ControlPatchCurveChart chart;
        // 차트의 높이를 정하는 칸이다.
        SharedPtr<ui::Element> box;
    };

    Result<void> Fit(usize count) noexcept;
    Result<void> AddCurve() noexcept;
    void NoteFailure(ErrorCode error) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::ScrollView> scroll_;
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::TextLabel> empty_;
    Array<UniquePtr<Curve>> curves_;
    ControlPatchInputState state_;
    bool failureNoted_ = false;
};

} // namespace rocks::editor
