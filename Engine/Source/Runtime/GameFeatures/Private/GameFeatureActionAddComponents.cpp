#include "AddComponentsRun.h"

#include <Core/Text/StringBuilder.h>
#include <GameFeatures/GameFeatureActionAddComponents.h>
#include <Object/NativeClass.h>
#include <World/Actor.generated.h>

namespace rocks {
namespace {

// 항목 하나만 보고 아는 문제다. 없으면 빈 글이다.
StringView EntryProblem(const GameFeatureComponentEntry& entry) noexcept {
    if (entry.actorClass.IsNull()) {
        return "has no actor class";
    }

    if (entry.actorClass.Id() == ObjectTypeIdOf<Actor>()) {
        return "names Actor itself; choose a derived class";
    }

    if (entry.componentClass.IsNull()) {
        return "has no component class";
    }

    return entry.onClient || entry.onServer ? StringView() : StringView("is added on neither side");
}

} // namespace

Result<UniquePtr<GameFeatureActionRun>>
GameFeatureActionAddComponents::CreateRun(const GameFeatureActionInit& init) const noexcept {
    using MadeRun = Result<UniquePtr<GameFeatureActionRun>>;
    auto made = UniquePtr<detail::AddComponentsRun>::TryMake(*init.allocator, *init.allocator);
    if (!made) {
        return MadeRun::Failure(made.Error());
    }

    if (auto prepared = made.Value()->Prepare(init.feature, components.View()); !prepared) {
        return MadeRun::Failure(prepared.Error());
    }

    return MadeRun::Success(UniquePtr<GameFeatureActionRun>(Move(made.Value())));
}

Result<void> GameFeatureActionAddComponents::Validate(ObjectRegistry&,
                                                      StringBuilderBase& problem) const noexcept {
    for (usize index = 0; index < components.Size(); ++index) {
        const GameFeatureComponentEntry& entry = components[index];
        if (const StringView own = EntryProblem(entry); !own.IsEmpty()) {
            auto written = problem.TryAppendFormat("component entry {} {}", index, own);
            return written ? Result<void>::Failure(ErrorCode::InvalidArgument) : Move(written);
        }

        for (usize before = 0; before < index; ++before) {
            const GameFeatureComponentEntry& other = components[before];
            if (other.actorClass == entry.actorClass &&
                other.componentClass == entry.componentClass && other.flags != entry.flags) {
                auto written = problem.TryAppendFormat(
                    "component entries {} and {} name the same classes with different flags",
                    before, index);
                return written ? Result<void>::Failure(ErrorCode::InvalidArgument) : Move(written);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
