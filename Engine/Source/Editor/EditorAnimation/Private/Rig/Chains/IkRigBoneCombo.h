#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/ComboButton.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class SkeletonModelSource;

// 지금 본의 이름을 보이고, 누르면 본 트리를 펼쳐 하나를 고르는 콤보다(Docs/Design/IkRig 6.10절 — UE
// SBoneSelectionWidget). UI 스레드 전용이다.
//
// 사용 예:
//   auto combo = SharedPtr<IkRigBoneCombo>::TryMake(allocator, allocator);
//   (void)combo.Value()->Initialize({.source = bones, .shaper = shaper, .platform = platform,
//                                    .onPicked = ...});
//   (void)combo.Value()->Show(ReadNameText(packages, rig.pelvisBone), Text());
class IkRigBoneCombo final : public ui::ComboButton {
    ROCKS_UI_ELEMENT(IkRigBoneCombo, ui::ComboButton)

public:
    struct PickerArgs {
        SharedPtr<SkeletonModelSource> source{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 메뉴를 닫은 뒤에 온다. 콤보보다 오래 사는 것만 잡는다.
        Delegate<void(Name)> onPicked{};
    };

    explicit IkRigBoneCombo(Allocator& allocator) noexcept;
    ~IkRigBoneCombo() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당과 글자의 오류.
    Result<void> Initialize(PickerArgs&& args) noexcept;
    // 본의 이름을 보인다. 비면 "None"이다. problem이 있으면 경고 색이고 툴팁이 까닭을 말한다.
    Result<void> Show(const Text& bone, const Text& problem) noexcept;

    ui::TextLabel* Label() const noexcept {
        return label_.Get();
    }

private:
    Result<SharedPtr<ui::Element>> MakePicker() noexcept;
    void Pick(Name bone) noexcept;

    Allocator& allocator_;
    PickerArgs args_{};
    SharedPtr<ui::TextLabel> label_;
};

} // namespace rocks::editor
