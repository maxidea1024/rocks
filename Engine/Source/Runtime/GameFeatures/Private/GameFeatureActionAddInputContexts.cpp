#include "AddInputContextsRun.h"

#include <Core/Text/StringBuilder.h>
#include <GameFeatures/GameFeatureActionAddInputContexts.h>

namespace rocks {

Result<UniquePtr<GameFeatureActionRun>>
GameFeatureActionAddInputContexts::CreateRun(const GameFeatureActionInit& init) const noexcept {
    using MadeRun = Result<UniquePtr<GameFeatureActionRun>>;
    auto made = UniquePtr<detail::AddInputContextsRun>::TryMake(*init.allocator, *init.allocator,
                                                                *init.engine);
    if (!made) {
        return MadeRun::Failure(made.Error());
    }

    if (auto prepared = made.Value()->Prepare(init.feature, contexts.View()); !prepared) {
        return MadeRun::Failure(prepared.Error());
    }

    return MadeRun::Success(UniquePtr<GameFeatureActionRun>(Move(made.Value())));
}

Result<void>
GameFeatureActionAddInputContexts::Validate(ObjectRegistry&,
                                            StringBuilderBase& problem) const noexcept {
    for (usize index = 0; index < contexts.Size(); ++index) {
        const SoftObjectRef<input::InputContext>& context = contexts[index].context;
        StringView own;
        if (context.asset.IsNull()) {
            own = "has no input context";
        } else if (!context.objectPath.IsEmpty()) {
            own = "names an object inside an asset; choose an input context asset";
        }

        if (!own.IsEmpty()) {
            auto written = problem.TryAppendFormat("input context entry {} {}", index, own);
            return written ? Result<void>::Failure(ErrorCode::InvalidArgument) : Move(written);
        }

        for (usize before = 0; before < index; ++before) {
            if (contexts[before].context.asset == context.asset) {
                auto written = problem.TryAppendFormat(
                    "input context entries {} and {} name the same context", before, index);
                return written ? Result<void>::Failure(ErrorCode::InvalidArgument) : Move(written);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
