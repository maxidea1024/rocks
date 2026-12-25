#include "AddScriptsRun.h"

#include <Core/Text/StringBuilder.h>
#include <GameFeatures/GameFeatureActionAddScripts.h>
#include <GameFeatures/Script/GameFeatureScript.generated.h>
#include <Object/NativeClass.h>

namespace rocks {
namespace {

// 항목 하나만 보고 아는 문제다. 없으면 빈 글이다.
StringView ScriptEntryProblem(const GameFeatureScriptEntry& entry) noexcept {
    if (entry.scriptClass.IsNull()) {
        return "has no script class";
    }

    if (entry.scriptClass.Id() == ObjectTypeIdOf<GameFeatureScript>()) {
        return "names GameFeatureScript itself; choose a Sparks class";
    }

    return entry.onClient || entry.onServer ? StringView() : StringView("is added on neither side");
}

} // namespace

Result<UniquePtr<GameFeatureActionRun>>
GameFeatureActionAddScripts::CreateRun(const GameFeatureActionInit& init) const noexcept {
    using MadeRun = Result<UniquePtr<GameFeatureActionRun>>;
    auto made = UniquePtr<detail::AddScriptsRun>::TryMake(*init.allocator, *init.allocator);
    if (!made) {
        return MadeRun::Failure(made.Error());
    }

    if (auto prepared = made.Value()->Prepare(init.feature, scripts.View()); !prepared) {
        return MadeRun::Failure(prepared.Error());
    }

    return MadeRun::Success(UniquePtr<GameFeatureActionRun>(Move(made.Value())));
}

Result<void> GameFeatureActionAddScripts::Validate(ObjectRegistry&,
                                                   StringBuilderBase& problem) const noexcept {
    for (usize index = 0; index < scripts.Size(); ++index) {
        const GameFeatureScriptEntry& entry = scripts[index];
        if (const StringView own = ScriptEntryProblem(entry); !own.IsEmpty()) {
            auto written = problem.TryAppendFormat("script entry {} {}", index, own);
            return written ? Result<void>::Failure(ErrorCode::InvalidArgument) : Move(written);
        }

        for (usize before = 0; before < index; ++before) {
            if (scripts[before].scriptClass == entry.scriptClass) {
                auto written = problem.TryAppendFormat(
                    "script entries {} and {} name the same script class", before, index);
                return written ? Result<void>::Failure(ErrorCode::InvalidArgument) : Move(written);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
