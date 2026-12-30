#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class ComboBox;
class StackPanel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphCurveState;
class AnimationGraphPoseWatching;

// Curves 탭이 무엇의 커브를 보일지 고르는 콤보다(Docs/Design/AnimationGraph 28.7절): 캐릭터의 결과
// (Output Curves)와, 지켜보는 노드의 색과 이름. UI 스레드 전용이다.
//
// 사용 예(탭의 내용):
//   auto combo = SharedPtr<AnimationGraphCurveSourceCombo>::TryMake(allocator, allocator, state,
//                                                                   watching, shaper);
//   (void)combo.Value()->Initialize();
//   if (combo.Value()->NeedsSync()) { combo.Value()->Sync(); }   // 탭이 보이는 프레임마다
//   combo.Value()->Release();                                    // state를 멈출 때
class AnimationGraphCurveSourceCombo final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationGraphCurveSourceCombo, ui::Element)

public:
    // state는 이 요소보다 오래 산다.
    AnimationGraphCurveSourceCombo(Allocator& allocator, AnimationGraphCurveState& state,
                                   const SharedPtr<AnimationGraphPoseWatching>& watching,
                                   const SharedPtr<ui::TextShaper>& shaper) noexcept;
    ~AnimationGraphCurveSourceCombo() noexcept override;

    // 오류: 두 번 AlreadyExists, 할당과 화면 부품의 오류.
    Result<void> Initialize() noexcept;
    // Output Curves만 남기고 더는 고르지 못한다. 여러 번 불러도 된다.
    void Release() noexcept;

    // 마지막 Sync 뒤에 지켜보는 것이나 이름, 보이는 것이 바뀌었는지다.
    bool NeedsSync() const noexcept;
    // 목록과 고른 것을 맞춘다. 열려 있던 목록은 닫힌다. 실패하면 Warning을 내고 앞의 것이 남는다.
    void Sync() noexcept;

    // 목록의 항목 수다. 0번은 늘 Output Curves다.
    usize OptionCount() const noexcept {
        return options_.Size();
    }

    // index번 항목의 노드다. Output Curves면 비었다.
    Guid NodeAt(usize index) const noexcept {
        return options_[index].node;
    }

    // index번 항목의 글이다.
    Text LabelAt(usize index) const noexcept;

    ui::ComboBox* Combo() const noexcept;

    // --- ui::Element ---

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    struct Option {
        explicit Option(Allocator& allocator) noexcept : name(allocator) {
        }

        Guid node{};
        LinearColor color{};
        String name;
    };

    Result<void> Collect(Array<Option>& out) const noexcept;
    Result<void> Show() noexcept;
    Result<SharedPtr<ui::Element>> MakeOption(usize index) noexcept;
    Result<void> AddSwatch(ui::StackPanel& row, LinearColor color) noexcept;
    void Choose(int32 index) noexcept;

    Allocator& allocator_;
    AnimationGraphCurveState& state_;
    SharedPtr<AnimationGraphPoseWatching> watching_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::ComboBox> combo_;
    Array<Option> options_;
    // 마지막 Sync가 본 것이다.
    uint64 watches_ = 0;
    uint64 names_ = 0;
    Guid shown_{};
};

} // namespace rocks::editor
