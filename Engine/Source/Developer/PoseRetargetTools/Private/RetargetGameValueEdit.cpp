#include "NamedItems.h"

#include <Core/Move.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/RetargetGameValueInfo.generated.h>
#include <PoseRetarget/RetargetOverride.generated.h>
#include <PoseRetarget/RetargetProfile.generated.h>
#include <PoseRetargetTools/RetargetGameValueEdit.h>

// 리타깃의 게임 값을 고치는 일이다(Docs/Design/PoseRetarget 7.13절).
namespace rocks {

Result<Name> AddRetargetGameValue(PoseRetarget& retarget, StringView name,
                                  RetargetGameValueKind kind, NamePool& names) noexcept {
    auto chosen = retarget_edit_detail::ChooseItemName(retarget.gameValues, name, names);
    if (!chosen) {
        return chosen;
    }

    RetargetGameValueInfo made;
    made.name = chosen.Value();
    made.kind = kind;
    auto added = retarget.gameValues.TryPushBack(made);
    return added ? Move(chosen) : Result<Name>::Failure(added.Error());
}

Result<void> RenameRetargetGameValue(PoseRetarget& retarget, usize gameValue, Name to) noexcept {
    Array<RetargetGameValueInfo>& values = retarget.gameValues;
    if (auto checked = retarget_edit_detail::CheckNewName(values, gameValue, to); !checked) {
        return checked;
    }

    const Name from = values[gameValue].name;
    const bool isUsed = retarget_edit_detail::FindNamed(values, from) == gameValue;
    values[gameValue].name = to;
    if (!isUsed) {
        return Result<void>::Success();
    }

    for (RetargetProfile& profile : retarget.profiles) {
        for (RetargetOverride& change : profile.overrides) {
            change.gameValue = change.gameValue == from ? to : change.gameValue;
        }
    }

    return Result<void>::Success();
}

Result<usize> RemoveRetargetGameValue(PoseRetarget& retarget, usize gameValue) noexcept {
    Array<RetargetGameValueInfo>& values = retarget.gameValues;
    if (gameValue >= values.Size()) {
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    const Name removed = values[gameValue].name;
    (void)values.TryRemoveAt(gameValue);
    if (removed.IsNone() || retarget_edit_detail::FindNamed(values, removed) != IndexNone) {
        return Result<usize>::Success(0);
    }

    usize removedRows = 0;
    for (RetargetProfile& profile : retarget.profiles) {
        for (usize index = profile.overrides.Size(); index-- > 0;) {
            RetargetOverride& change = profile.overrides[index];
            if (change.gameValue != removed) {
                continue;
            }

            change.gameValue = Name{};
            if (change.value.View().IsEmpty() && change.curve.IsNone()) {
                (void)profile.overrides.TryRemoveAt(index);
                ++removedRows;
            }
        }
    }

    return Result<usize>::Success(removedRows);
}

} // namespace rocks
