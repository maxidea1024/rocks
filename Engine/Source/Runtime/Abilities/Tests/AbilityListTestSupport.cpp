#include "AbilityListTestSupport.h"

#include <Abilities/AbilityFailure.h>
#include <Base/InitializerList.h>
#include <Tags/TagIdSet.h>

#include <cstdio>

// AbilityListScene의 정의다.
namespace rocks::ability_test {

namespace {

const char* CallName(TestAbilityCall call) noexcept {
    switch (call) {
    case TestAbilityCall::CanActivate:
        return "can";
    case TestAbilityCall::Activate:
        return "activate";
    case TestAbilityCall::End:
        return "end";
    case TestAbilityCall::Granted:
        return "granted";
    case TestAbilityCall::Removed:
        return "removed";
    case TestAbilityCall::AvatarSet:
        return "avatar";
    case TestAbilityCall::InputPressed:
        return "press";
    case TestAbilityCall::InputReleased:
        return "release";
    }

    return "unknown";
}

const char* AbilityEventName(AbilityEventKind kind) noexcept {
    switch (kind) {
    case AbilityEventKind::Granted:
        return "Granted";
    case AbilityEventKind::Removed:
        return "Removed";
    case AbilityEventKind::Activated:
        return "Activated";
    case AbilityEventKind::Committed:
        return "Committed";
    case AbilityEventKind::Failed:
        return "Failed";
    case AbilityEventKind::Ended:
        return "Ended";
    }

    return "Unknown";
}

constexpr const char* CancelledNote = "!";

} // namespace

void AbilityJournal::Add(TestAbilityCall call, const TestAbility& ability,
                         bool cancelled) noexcept {
    Write(CallName(call), ability.GrantHandle().serial, cancelled ? CancelledNote : "");
}

void AbilityJournal::Add(const AbilityEvent& event) noexcept {
    const char* note = event.cancelled ? CancelledNote : "";
    if (event.kind == AbilityEventKind::Failed) {
        note = AbilityFailureName(event.failure);
    }

    Write(AbilityEventName(event.kind), event.ability.serial, note);
}

void AbilityJournal::Write(StringView word, uint64 serial, StringView note) noexcept {
    const bool isFirst = text_.View().IsEmpty();
    if (!text_.TryAppendFormat("{}{}{}{}", isFirst ? "" : " ", word, serial, note)) {
        platform::Fatal("Test journal could not be written");
    }
}

bool AbilityJournal::Took(StringView expected) noexcept {
    const bool matched = text_.View() == expected;
    if (!matched) {
        printf("  the journal is '%.*s'\n", static_cast<int>(text_.View().ByteCount()),
               text_.View().Data());
    }

    text_.Clear();
    return matched;
}

AbilityListScene::AbilityListScene(WorldKind kind, bool withPhysics, OuterSubsystemLookup outer,
                                   Span<const WorldSubsystemType> extra) noexcept
    : world(kind, true, outer, withPhysics, extra),
      assets(&world.dictionary, PackageKind::Editor, &world.names), journal(world.system),
      component(world.MakeWith<TestVitalsSet>()) {
    auto heard = decltype(probe.onCall)::TryCreate(
        world.system, [this](TestAbilityCall call, const TestAbility& ability,
                             bool cancelled) noexcept { journal.Add(call, ability, cancelled); });
    if (!heard) {
        platform::Fatal("Test function could not be made");
    }

    probe.onCall = Move(heard.Value());
    Record();
    // 컴포넌트는 첫 프레임에 시작한다.
    if (!world.Frame()) {
        platform::Fatal("Test world did not tick");
    }
}

AbilityListScene::~AbilityListScene() {
    // 능력이 assets의 메모리로 만든 사본을 쥐고, 끝나면서 probe를 부른다.
    probe.hook.Reset();
    probe.prepareCost.Reset();
    probe.prepareCooldown.Reset();
    probe.affordsExtra.Reset();
    probe.payExtra.Reset();
    probe.onContext.Reset();
    recording.Reset();
    world.End();
}

SharedPtr<const AbilityTemplateSet> AbilityListScene::Built(ObjectHandle definition) noexcept {
    auto made = assets.BuildDefinition(definition);
    if (!made) {
        platform::Fatal("Test ability definition could not be built");
    }

    return Move(made.Value());
}

AbilityHandle AbilityListScene::Give(ObjectHandle definition, float level,
                                     const AbilityGrantOptions& options) noexcept {
    const auto given = Abilities().GiveAbility(Built(definition), level, options);
    if (!given) {
        platform::Fatal("Test ability could not be given");
    }

    return given.Value();
}

AbilityActivation AbilityListScene::Start(const AbilityHandle& ability) noexcept {
    const auto activated = Abilities().TryActivate(ability);
    if (!activated) {
        platform::Fatal("Test ability could not be activated");
    }

    return activated.Value();
}

tags::TagIdSet AbilityListScene::Tags(std::initializer_list<const char*> names) noexcept {
    tags::TagIdSet tags(world.dictionary, world.system);
    for (const char* const name : names) {
        const tags::TagId tag = world.Tag(name);
        if (!tag.IsValid() || !tags.TryAdd(tag)) {
            platform::Fatal("Test tag could not be added");
        }
    }

    return tags;
}

} // namespace rocks::ability_test
