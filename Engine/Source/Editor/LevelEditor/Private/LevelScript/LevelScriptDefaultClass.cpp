#include "LevelScriptDefaultClass.h"

#include <Config/ConfigContext.h>
#include <Gameplay/GameplayClassesSettings.generated.h>
#include <Gameplay/GameplayClassesSettings.h>
#include <Object/TypeRegistry.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>

namespace rocks::editor {

Result<TypeId> ReadDefaultLevelScriptClass(const config::ConfigContext& settings,
                                           TypeRegistry& types,
                                           ClassReferenceTextFailure* failure) noexcept {
    if (failure != nullptr) {
        *failure = ClassReferenceTextFailure::None;
    }

    const auto* classes = static_cast<const GameplayClassesSettings*>(
        settings.FindSettings(GeneratedType<GameplayClassesSettings>::Id()));
    if (classes == nullptr) {
        return Result<TypeId>::Failure(ErrorCode::NotFound);
    }

    const TypeId fallback = ObjectTypeIdOf<LevelScript>();
    const StringView text = classes->defaultLevelScriptClass.View();
    if (text.IsEmpty()) {
        return Result<TypeId>::Success(fallback);
    }

    auto parsed = ParseClassReferenceText(types, text, fallback, failure);
    // none은 해석이 빈 값으로 준다.
    if (parsed && parsed.Value() == TypeId{}) {
        return Result<TypeId>::Success(fallback);
    }

    return parsed;
}

} // namespace rocks::editor
