#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 대화상자 단추가 단축키로 눌리는지다(UE SCustomDialog::EButtonRole — Docs/Design/UiToolkit 41.3절
// a3b). Confirm은 Enter, Cancel은 Escape다. 같은 역할이 여럿이면 마지막 단추다.
enum class CustomDialogButtonRole : uint8 {
    Custom,
    Cancel,
    Confirm
};

} // namespace rocks::ui
