#include "AbilityTestSupport.h"

#include <AbilitiesTestFixtures/AbilitiesTestFixtures.module.generated.h>
#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitiesModule.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/AttributeSetEntry.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectFieldEdit.h>
#include <Tags/Tests/TagsTestSupport.h>
#include <stdio.h>
#include <string.h>

// 모듈 생성 헤더는 번역 단위만 include한다(Docs/Design/ReflectionGeneratedSources.ko.md 8절).
namespace rocks::ability_test {

namespace {

constexpr usize ReportBytes = 256;
constexpr uint64 AbilityContext = 0x4142494c49545931ull;

constexpr StringView TagText =
    R"({ tags: [ { name: "State.Stunned.Long" }, { name: "State.Rooted" }, { name: "Team" } ] })";

LogSystemConfig AbilityLogConfig() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    return config;
}

// 컴포넌트에 적는 묶음 목록 필드다.
Guid SetsField(TypeRegistry& types) noexcept {
    auto lease = types.Acquire(TypeIdOf<AbilitySystemComponent>());
    if (lease) {
        for (const FieldSchema& field : lease.Value().Schema().fields) {
            if (StringView(field.toolName.Data(), field.toolName.Size()) == "attributeSets") {
                return field.id;
            }
        }
    }

    platform::Fatal("The attribute set list field was not found");
}

} // namespace

Result<void> AbilityLogSink::Write(const LogEvent& event) noexcept {
    if (event.level == LogLevel::Error) {
        ++errors;
    } else if (event.level == LogLevel::Warning) {
        ++warnings;
    } else {
        return Result<void>::Success();
    }

    const usize bytes =
        event.message.ByteCount() < TextBytes - 1 ? event.message.ByteCount() : TextBytes - 1;
    memcpy(last, event.message.Data(), bytes);
    last[bytes] = 0;
    return Result<void>::Success();
}

AbilityLogs::AbilityLogs() noexcept
    : logs(allocator, AbilityLogConfig()), started(logs.Start() && logs.AddSink(sink)),
      installed(logs) {
    if (!started) {
        platform::Fatal("Manual log system did not start");
    }

    // 앞 시험에서 버린 기록의 알림은 세지 않는다.
    (void)logs.Pump();
    sink.errors = 0;
    sink.warnings = 0;
}

bool AbilityLogs::Took(uint32 errors, uint32 warnings, StringView text) noexcept {
    (void)logs.Pump();
    const bool matched =
        sink.errors == errors && sink.warnings == warnings &&
        (text.IsEmpty() || StringView(sink.last).Contains(text, StringComparison::CaseSensitive));
    if (!matched) {
        printf("  %u errors and %u warnings, last '%s'\n", sink.errors, sink.warnings, sink.last);
    }

    sink.errors = 0;
    sink.warnings = 0;
    return matched;
}

AbilityScene::AbilityScene(WorldKind kind, bool withTags) noexcept
    : memory(system), types(system), modules(types, system), names(system), dictionary(system) {
    StringBuilder<ReportBytes> report(system);
    if (!RegisterAbilitiesTypes(modules) ||
        !generated::AbilitiesTestFixtures::RegisterModuleTypes(modules) || !names.Initialize() ||
        !tags::tagstest::TryBuildFromText(system, TagText, dictionary, report)) {
        return;
    }

    WorldDesc desc;
    desc.name = "Abilities";
    desc.context = {AbilityContext, 1};
    desc.timeStep = {FrameSeconds, LongestFrame, 8};
    const WorldSubsystemType subsystems[] = {AbilityWorldSubsystem::Type()};
    desc.subsystems = subsystems;
    desc.kind = kind;
    desc.objects.names = &names;
    desc.tags = withTags ? &dictionary : nullptr;
    auto created = UniquePtr<World>::TryMake(system, memory, types, desc);
    if (!created || !created.Value()->Initialize()) {
        return;
    }

    if (kind != WorldKind::Editor && !created.Value()->BeginPlay()) {
        return;
    }

    world = Move(created.Value());
}

AbilityScene::~AbilityScene() {
    memory.DisableFailure();
    if (world) {
        CHECK(world->Shutdown());
    }

    world.Reset();
    CHECK(modules.Unregister().IsOk());
}

ObjectHandle AbilityScene::Spawn() noexcept {
    auto actor = world->SpawnActor<Actor>();
    if (!actor) {
        platform::Fatal("Test actor could not be spawned");
    }

    return actor.Value();
}

ObjectHandle AbilityScene::Give(ObjectHandle actor, Span<const SetSpec> sets) noexcept {
    auto component = world->AddComponentDeferred<AbilitySystemComponent>(actor);
    if (!component) {
        platform::Fatal("Test ability system could not be added");
    }

    ObjectRegistry& registry = world->Objects();
    ObjectFieldEdit edit(registry.ObjectAllocator());
    if (!edit.Open(registry, world->Access(), component.Value(), TypeIdOf<AbilitySystemComponent>(),
                   SetsField(types))) {
        platform::Fatal("Test attribute sets could not be edited");
    }

    auto& entries = *static_cast<Array<AttributeSetEntry>*>(edit.Value());
    for (const SetSpec& spec : sets) {
        AttributeSetEntry entry(registry.ObjectAllocator());
        entry.set = ClassRef<AttributeSet>(spec.set);
        for (const InitialValue& value : spec.initial) {
            auto name = names.TryIntern(value.attribute);
            if (!name || !entry.initial.TryPushBack(AttributeInitial{name.Value(), value.value})) {
                platform::Fatal("Test attribute value could not be added");
            }
        }

        if (!entries.TryPushBack(Move(entry))) {
            platform::Fatal("Test attribute set could not be added");
        }
    }

    if (!edit.Commit() || !world->FinishAddingComponent(component.Value())) {
        platform::Fatal("Test ability system could not start");
    }

    return component.Value();
}

detail::AbilitySystemState& AbilityScene::State(ObjectHandle component) noexcept {
    detail::AbilitySystemState* const state =
        detail::AbilitySystemAccess::State(Abilities(component));
    if (state == nullptr) {
        platform::Fatal("Test ability system is not registered");
    }

    return *state;
}

float AbilityScene::Current(ObjectHandle component, const AttributeKey& key) noexcept {
    const auto value = Abilities(component).Attribute(key);
    if (!value.HasValue()) {
        platform::Fatal("Test attribute has no value");
    }

    return value.Value().currentValue;
}

float AbilityScene::Base(ObjectHandle component, const AttributeKey& key) noexcept {
    const auto value = Abilities(component).Attribute(key);
    if (!value.HasValue()) {
        platform::Fatal("Test attribute has no value");
    }

    return value.Value().baseValue;
}

} // namespace rocks::ability_test
