#pragma once

#include <Meta/Annotations.h>

namespace rocks::ui {

// ViewModel 소스를 어떻게 얻는가다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md
// 53.5.1절 2항 — UE EMVVMBlueprintViewModelContextCreationType). Manual은 나중에 코드가 설정하고
// 늘 선택(optional) 소스다. CreateInstance는 Construct마다 새 객체를 UserWidget 아래에 만든다.
// GlobalCollection·PropertyPath·Resolver·Context는 UH1a2에서 채운다(그 전에는 Compile이 거절한다).
ROCKS_ENUM(ScriptType)
enum class ViewModelCreation : uint8 {
    Manual = 0,
    CreateInstance = 1,
    GlobalCollection = 2,
    PropertyPath = 3,
    Resolver = 4,
    Context = 5,
};

} // namespace rocks::ui
