#include "AbilityTestSupport.h"

#include <AbilitiesTestFixtures/AbilitiesTestFixtures.module.generated.h>
#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitiesModule.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/AttributeSetEntry.h>
#include <Abilities/StartingEffect.h>
#include <Abilities/TagEffectTable.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectFieldEdit.h>
#include <Object/SoftObjectRef.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Tags/Tests/TagsTestSupport.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include <stdio.h>
#include <string.h>

// 모듈 생성 헤더는 번역 단위만 include한다(Docs/Design/ReflectionGeneratedSources.ko.md 8절).
namespace rocks::ability_test {

namespace {

constexpr usize ReportBytes = 256;
constexpr uint64 AbilityContext = 0x4142494c49545931ull;

constexpr StringView TagText =
    R"({ tags: [ { name: "State.Stunned.Long" }, { name: "State.Rooted" }, { name: "Team" },
        { name: "Ability.Attack.Heavy" }, { name: "Ability.Attack.Light" }, { name: "Ability.Dash" },
        { name: "Event.Hit.Critical" }, { name: "Ability.ActivateFail.NotReady" }, { name: "Ability.ActivateFail.NoAvatar" },
        { name: "Ability.ActivateFail.Inhibited" }, { name: "Ability.ActivateFail.AlreadyActive" },
        { name: "Ability.ActivateFail.Cooldown" }, { name: "Ability.ActivateFail.Cost" },
        { name: "Ability.ActivateFail.TagsBlocked" }, { name: "Ability.ActivateFail.TagsMissing" },
        { name: "Ability.ActivateFail.InputBlocked" }, { name: "Ability.ActivateFail.Rejected" },
        { name: "Ability.ActivateFail.Cancelled" }, { name: "Input.Primary.Aimed" }, { name: "Input.Dash" } ] })";

LogSystemConfig AbilityLogConfig() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    return config;
}

// 컴포넌트의 필드 name이다.
Guid FieldOf(TypeRegistry& types, StringView name) noexcept {
    auto lease = types.Acquire(TypeIdOf<AbilitySystemComponent>());
    if (lease) {
        for (const FieldSchema& field : lease.Value().Schema().fields) {
            if (StringView(field.toolName.Data(), field.toolName.Size()) == name) {
                return field.id;
            }
        }
    }

    platform::Fatal("The ability system field was not found");
}

// component의 Value 필드 name에 fill(값, allocator)로 적는다.
template <class Value, class Fill>
void EditField(World& world, ObjectHandle component, StringView name, Fill fill) noexcept {
    ObjectRegistry& registry = world.Objects();
    ObjectFieldEdit edit(registry.ObjectAllocator());
    if (!edit.Open(registry, world.Access(), component, TypeIdOf<AbilitySystemComponent>(),
                   FieldOf(registry.Types(), name))) {
        platform::Fatal("Test ability system could not be edited");
    }

    fill(*static_cast<Value*>(edit.Value()), registry.ObjectAllocator());
    if (!edit.Commit()) {
        platform::Fatal("Test ability system could not be changed");
    }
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

AbilityScene::AbilityScene(WorldKind kind, bool withTags, OuterSubsystemLookup outer,
                           bool withPhysics, Span<const WorldSubsystemType> extra) noexcept
    : memory(system), types(system), modules(types, system), names(system), dictionary(system) {
    StringBuilder<ReportBytes> report(system);
    if (!RegisterWorldIntegrationTypes(modules) || !RegisterAbilitiesTypes(modules) ||
        !generated::AbilitiesTestFixtures::RegisterModuleTypes(modules) || !names.Initialize() ||
        !tags::tagstest::TryBuildFromText(system, TagText, dictionary, report)) {
        return;
    }

    WorldDesc desc;
    desc.name = "Abilities";
    desc.context = {AbilityContext, 1};
    desc.timeStep = {FrameSeconds, LongestFrame, 8};
    WorldSubsystemType subsystems[2 + MaxExtraSubsystems] = {AbilityWorldSubsystem::Type()};
    usize count = 1;
    if (withPhysics) {
        subsystems[count++] = PhysicsWorldSubsystem::Type();
    }

    if (extra.Size() > MaxExtraSubsystems) {
        platform::Fatal("The test world has too many extra subsystems");
    }

    for (const WorldSubsystemType& type : extra) {
        subsystems[count++] = type;
    }

    desc.subsystems = Span<const WorldSubsystemType>(subsystems, count);
    desc.kind = kind;
    desc.seed = Seed;
    desc.outerSubsystems = outer;
    desc.objects.names = &names;
    desc.tags = withTags ? &dictionary : nullptr;
    if (withPhysics) {
        auto made = UniquePtr<test::collision::CollisionConfig>::TryMake(system);
        StringBuilder<ReportBytes> text(system);
        if (!made || !test::collision::ExtractCollisionSection(system, text) ||
            !made.Value()->AddEngineLayer(text.View()) || !made.Value()->Context().Sync()) {
            platform::Fatal("Engine collision profiles could not be read");
        }

        settings = Move(made.Value());
        desc.settings = &settings->Context();
    }

    auto created = UniquePtr<World>::TryMake(system, memory, types, desc);
    if (!created || !created.Value()->Initialize()) {
        return;
    }

    if (kind != WorldKind::Editor && !created.Value()->BeginPlay()) {
        return;
    }

    // World는 틱마다 설정의 가장 긴 프레임으로 시간을 자른다. 시험은 긴 시간을 한 번에 흘린다.
    if (!created.Value()->WithWorldSettings<WorldSettings>([](WorldSettings& settings) noexcept {
            settings.maxUndilatedFrameTime = LongestFrame;
        })) {
        return;
    }

    world = Move(created.Value());
}

void AbilityScene::End() noexcept {
    memory.DisableFailure();
    if (world) {
        CHECK(world->Shutdown());
        if (onEnded != nullptr) {
            onEnded(endedContext, *world);
        }
    }

    world.Reset();
}

AbilityScene::~AbilityScene() {
    End();
    CHECK(modules.Unregister().IsOk());
}

ObjectHandle AbilityScene::Spawn() noexcept {
    auto actor = world->SpawnActor<Actor>();
    if (!actor) {
        platform::Fatal("Test actor could not be spawned");
    }

    return actor.Value();
}

void DeclareSets(World& world, ObjectHandle component, Span<const SetSpec> sets) noexcept {
    EditField<Array<AttributeSetEntry>>(
        world, component, "attributeSets",
        [&](Array<AttributeSetEntry>& entries, Allocator& allocator) noexcept {
            for (const SetSpec& spec : sets) {
                AttributeSetEntry entry(allocator);
                entry.set = ClassRef<AttributeSet>(spec.set);
                for (const InitialValue& value : spec.initial) {
                    auto name = world.Objects().Names()->TryIntern(value.attribute);
                    if (!name ||
                        !entry.initial.TryPushBack(AttributeInitial{name.Value(), value.value})) {
                        platform::Fatal("Test attribute value could not be added");
                    }
                }

                if (!entries.TryPushBack(Move(entry))) {
                    platform::Fatal("Test attribute set could not be added");
                }
            }
        });
}

ObjectHandle AddAbilities(World& world, ObjectHandle actor, Span<const SetSpec> sets,
                          Span<const StartingSpec> effects, AssetId tagEffects,
                          Span<const StartingSpec> abilities, AssetId inputMap) noexcept {
    auto component = world.AddComponentDeferred<AbilitySystemComponent>(actor);
    if (!component) {
        platform::Fatal("Test ability system could not be added");
    }

    DeclareSets(world, component.Value(), sets);
    EditField<Array<StartingEffect>>(
        world, component.Value(), "startingEffects",
        [&](Array<StartingEffect>& entries, Allocator& allocator) noexcept {
            for (const StartingSpec& spec : effects) {
                StartingEffect entry(allocator);
                entry.level = spec.level;
                if (!entry.effect.TryAssign(spec.asset, StringView()) ||
                    !entries.TryPushBack(Move(entry))) {
                    platform::Fatal("Test effect could not be added");
                }
            }
        });
    EditField<Array<StartingAbility>>(
        world, component.Value(), "startingAbilities",
        [&](Array<StartingAbility>& entries, Allocator& allocator) noexcept {
            for (const StartingSpec& spec : abilities) {
                StartingAbility entry(allocator);
                entry.level = spec.level;
                entry.inputTag = spec.inputTag;
                if (!entry.ability.TryAssign(spec.asset, StringView()) ||
                    !entries.TryPushBack(Move(entry))) {
                    platform::Fatal("Test ability could not be added");
                }
            }
        });
    if (!tagEffects.IsNull()) {
        EditField<SoftObjectRef<TagEffectTable>>(
            world, component.Value(), "tagEffects",
            [&](SoftObjectRef<TagEffectTable>& table, Allocator&) noexcept {
                if (!table.TryAssign(tagEffects, StringView())) {
                    platform::Fatal("Test tag effect table could not be chosen");
                }
            });
    }

    if (!inputMap.IsNull()) {
        EditField<SoftObjectRef<AbilityInputMap>>(
            world, component.Value(), "inputMap",
            [&](SoftObjectRef<AbilityInputMap>& map, Allocator&) noexcept {
                if (!map.TryAssign(inputMap, StringView())) {
                    platform::Fatal("Test ability input map could not be chosen");
                }
            });
    }

    if (!world.FinishAddingComponent(component.Value())) {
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
