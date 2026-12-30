#include <UiFramework/Menus/MakeCommandAction.h>

namespace rocks::ui {

CommandDelegates MakeCommandAction(const CommandList& commands, Guid id) noexcept {
    const CommandList* list = &commands;
    return {
        .execute =
            Delegate<void()>::CreateLambda([list, id]() noexcept { (void)list->Execute(id); }),
        .canExecute =
            Delegate<bool()>::CreateLambda([list, id]() noexcept { return list->IsEnabled(id); }),
        .isChecked =
            Delegate<bool()>::CreateLambda([list, id]() noexcept { return list->IsChecked(id); }),
        .isVisible =
            Delegate<bool()>::CreateLambda([list, id]() noexcept { return list->IsVisible(id); }),
        .describe =
            Delegate<Text()>::CreateLambda([list, id]() noexcept { return list->Describe(id); }),
        .label = list->HasLiveLabel(id) ? Delegate<Text()>::CreateLambda(
                                              [list, id]() noexcept { return list->LabelOf(id); })
                                        : Delegate<Text()>{},
        .icon = list->HasLiveIcon(id) ? Delegate<VectorImageKey()>::CreateLambda(
                                            [list, id]() noexcept { return list->IconOf(id); })
                                      : Delegate<VectorImageKey()>{}};
}

} // namespace rocks::ui
