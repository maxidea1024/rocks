#include "AddAbilitiesRun.h"

#include <AbilityFeatures/GameFeatureActionAddAbilities.h>
#include <Core/Text/StringBuilder.h>
#include <Object/NativeClass.h>
#include <World/Actor.generated.h>

namespace rocks {

namespace {

// 문제를 적고 InvalidArgument로 실패한다. 적지 못하면 그 오류다.
template <class... Args>
Result<void> RejectAbilityEntry(StringBuilderBase& problem, StringView format,
                                const Args&... args) noexcept {
    auto written = problem.TryAppendFormat(format, args...);
    return written ? Result<void>::Failure(ErrorCode::InvalidArgument) : Move(written);
}

// 항목의 클래스만 보고 아는 문제다. 없으면 빈 글이다.
StringView AbilityEntryProblem(const GameFeatureAbilityEntry& entry) noexcept {
    if (entry.actorClass.IsNull()) {
        return "has no actor class";
    }

    if (entry.actorClass.Id() == ObjectTypeIdOf<Actor>()) {
        return "names Actor itself; choose a derived class";
    }

    return entry.kits.IsEmpty() ? StringView("has no ability kits") : StringView();
}

Result<void> CheckAbilityEntry(const GameFeatureAbilityEntry& entry, usize index,
                               StringBuilderBase& problem) noexcept {
    if (const StringView own = AbilityEntryProblem(entry); !own.IsEmpty()) {
        return RejectAbilityEntry(problem, "ability entry {} {}", index, own);
    }

    for (usize at = 0; at < entry.kits.Size(); ++at) {
        const SoftObjectRef<AbilityKit>& kit = entry.kits[at];
        if (kit.asset.IsNull()) {
            return RejectAbilityEntry(problem, "ability entry {}: kit {} is not set", index, at);
        }

        if (!kit.objectPath.IsEmpty()) {
            return RejectAbilityEntry(problem,
                                      "ability entry {}: kit {} names an object inside an asset; "
                                      "choose an ability kit asset",
                                      index, at);
        }

        for (usize before = 0; before < at; ++before) {
            if (entry.kits[before].asset == kit.asset) {
                return RejectAbilityEntry(problem,
                                          "ability entry {}: kits {} and {} are the same asset",
                                          index, before, at);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<UniquePtr<GameFeatureActionRun>>
GameFeatureActionAddAbilities::CreateRun(const GameFeatureActionInit& init) const noexcept {
    using MadeRun = Result<UniquePtr<GameFeatureActionRun>>;
    auto made = UniquePtr<detail::AddAbilitiesRun>::TryMake(*init.allocator, *init.allocator);
    if (!made) {
        return MadeRun::Failure(made.Error());
    }

    if (auto prepared = made.Value()->Prepare(init.feature, abilities.View()); !prepared) {
        return MadeRun::Failure(prepared.Error());
    }

    return MadeRun::Success(UniquePtr<GameFeatureActionRun>(Move(made.Value())));
}

Result<void> GameFeatureActionAddAbilities::Validate(ObjectRegistry&,
                                                     StringBuilderBase& problem) const noexcept {
    for (usize index = 0; index < abilities.Size(); ++index) {
        if (auto checked = CheckAbilityEntry(abilities[index], index, problem); !checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
