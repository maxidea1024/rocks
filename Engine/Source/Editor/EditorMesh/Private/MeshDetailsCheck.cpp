#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsCheck.h"

#include <Inspector/InspectorLayoutBuilder.h>

#include <Core/Move.h>
#include <UiCore/ColorRef.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

Result<SharedPtr<ui::CheckBox>> MakeMeshCheck(Allocator& allocator, const InspectorRowUi& ui,
                                              const Text& label, bool subdued, bool checked,
                                              Delegate<void(ui::CheckState)>&& onChanged) noexcept {
    using CheckResult = Result<SharedPtr<ui::CheckBox>>;
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    auto text = ui::MakePlainLabel(allocator, ui.shaper, label, ui.fontSize);
    if (!check || !text) {
        return CheckResult::Failure(!check ? check.Error() : text.Error());
    }

    if (subdued) {
        text.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    }

    auto made = ui::EnableEllipsis(*text.Value(), allocator, ui.shaper, ui.fontSize);
    if (made) {
        made = check.Value()->AddLabel(text.Value());
    }

    if (made) {
        // 체크 안의 레이블은 포인터를 받지 않으므로 잘린 글의 전체는 체크가 보인다. 레이블은 체크의
        // 자식이라 이 factory보다 오래 산다.
        made = check.Value()->SetToolTipFactory(ui::Element::ToolTipFactory::CreateLambda(
            [name = text.Value().Get()]() noexcept { return name->MakeFullTextToolTip(); }));
    }

    if (made) {
        made = check.Value()->SetState(MeshCheckState(checked));
    }

    if (!made) {
        return CheckResult::Failure(made.Error());
    }

    check.Value()->SetOnChanged(Move(onChanged));
    return CheckResult::Success(check.Value());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
