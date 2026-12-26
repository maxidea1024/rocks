#include "../Private/AbilityWorldState.h"
#include "AbilityListTestSupport.h"
#include "AbilitySaveTestSupport.h"

#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/AbilityTraceTypes.h>
#include <Abilities/AbilityTrigger.h>
#include <Abilities/CallerMagnitude.generated.h>
#include <Abilities/CallerMagnitude.h>
#include <Abilities/EffectAbilityGrant.generated.h>
#include <Abilities/EffectAbilityGrant.h>
#include <Abilities/EffectAdditional.generated.h>
#include <Abilities/EffectAdditional.h>
#include <Abilities/EffectAssetTags.generated.h>
#include <Abilities/EffectAssetTags.h>
#include <Abilities/EffectGrantAbilities.generated.h>
#include <Abilities/EffectGrantAbilities.h>
#include <Abilities/EffectImmunity.generated.h>
#include <Abilities/EffectImmunity.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Memory.h>
#include <TraceAnalysis/TraceStreamDecoder.h>
#include <TraceCapture/Tests/TraceCaptureTestSupport.h>
#include <TraceCapture/TraceSession.h>

#include <cstdio>

// trace 채널 abilities의 시험이다(Docs/Design/Abilities 11.1.3절).
namespace rocks::test {

namespace ability_trace_tests_file {

namespace {

using ability_test::AbilityListScene;
using ability_test::AbilityLogs;
using ability_test::SaveScene;

constexpr StringView ChannelName = "abilities";
constexpr usize TextBytes = 4096;

// 스스로 비우는 writer로 기억에 쓰는 trace 세션이다.
struct TraceRun {
    explicit TraceRun(bool enabled = true) noexcept : output(allocator) {
        TraceSessionSettings settings;
        settings.allocator = &allocator;
        settings.writerMode = TraceWriterMode::Manual;
        if (!session.Start(settings) || !RegisterAbilityTraceTypes(session) ||
            !session.AttachCallbackOutput(&tracetest::MemoryOutput::Write, &output) ||
            !session.SetChannelEnabled(ChannelName, enabled)) {
            platform::Fatal("Test trace could not be started");
        }
    }

    ~TraceRun() {
        Stop();
    }

    void Stop() noexcept {
        if (session.IsRunning()) {
            CHECK(UnregisterAbilityTraceTypes(session));
            session.Stop();
        }
    }

    SystemAllocator allocator;
    tracetest::MemoryOutput output;
    TraceSession session;
};

// 남은 기록을 한 줄씩 적은 글이다. 문자열은 필드 이름과 함께, 수는 번호·레벨·쌓인 수만 적는다. 예:
// "Effect 1 L1 x1 event=Applied detail= owner=Actor#3 instigator=none asset=...".
class TraceText {
public:
    TraceText(TraceRun& run, Allocator& allocator) noexcept
        : lines(allocator), decoder_(allocator) {
        run.Stop();
        if (!decoder_.Decode(run.output.bytes.View())) {
            platform::Fatal("Test trace could not be decoded");
        }

        Array<DecodedRecord> records(allocator);
        for (const DecodedStream& stream : decoder_.Streams()) {
            if (stream.id != TraceFormat::SchemaStreamId &&
                !decoder_.DecodeRecords(stream.id, records)) {
                platform::Fatal("Test trace records could not be decoded");
            }
        }

        for (const DecodedRecord& record : records) {
            const DecodedSchema* const schema = decoder_.FindSchema(record.typeId);
            if (schema != nullptr && schema->name.StartsWith("Abilities.")) {
                Write(record, *schema);
                ++count;
            }
        }

        if (!lines.Status()) {
            platform::Fatal("Test trace text could not be written");
        }
    }

    bool Is(StringView expected) const noexcept {
        const bool same = lines.View() == expected;
        if (!same) {
            printf("  the trace is\n%s  not\n%.*s", lines.CString(),
                   static_cast<int>(expected.ByteCount()), expected.Data());
        }

        return same;
    }

    StringBuilder<TextBytes> lines;
    usize count = 0;

private:
    void Write(const DecodedRecord& record, const DecodedSchema& schema) noexcept {
        StringView before;
        StringView name;
        (void)schema.name.Split(".", before, name);
        lines.Append(name);
        usize variable = 0;
        for (usize index = 0; index < schema.fieldCount; ++index) {
            const DecodedField& field = schema.fields[index];
            if (field.type == TraceFieldType::String) {
                const Span<const uint8> text = record.variable[variable++];
                lines.AppendFormat(
                    " {}={}", field.name,
                    StringView(reinterpret_cast<const char*>(text.Data()), text.Size()));
            } else if (field.name == "effect" || field.name == "ability") {
                lines.AppendFormat(" {}", ReadFixed<uint64>(record, field.offset));
            } else if (field.name == "level") {
                lines.AppendFormat(
                    " L{:.6g}", platform::BitCast<float>(ReadFixed<uint32>(record, field.offset)));
            } else if (field.name == "stacks") {
                lines.AppendFormat(" x{}", ReadFixed<uint32>(record, field.offset));
            } else if (field.name == "inhibited" && ReadFixedByte(record, field.offset) != 0) {
                lines.Append(" inhibited");
            }
        }

        lines.Append("\n");
    }

    TraceStreamDecoder decoder_;
};

// 효과를 걸고 예상 글을 적는 환경이다. 시험의 에셋은 이름이 없어 에셋 id로 적힌다.
struct TraceScene : AbilityListScene {
    TraceScene() noexcept : expected(world.system) {
    }

    // 끝나지 않는 새 효과다.
    ObjectHandle Endless() noexcept {
        const ObjectHandle effect = assets.Effect();
        assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
        return effect;
    }

    AbilityEffectApplied Apply(ObjectHandle effect) noexcept {
        return ApplyFrom(component, effect);
    }

    // source가 만든 효과를 이 장면의 컴포넌트에 건다.
    AbilityEffectApplied ApplyFrom(ObjectHandle source, ObjectHandle effect) noexcept {
        AbilitySystemComponent& from = world.Abilities(source);
        const auto spec = from.MakeEffectSpec(assets.Built(effect), AbilityTemplateSet::Root, 1.0f);
        if (!spec) {
            platform::Fatal("Test effect spec could not be made");
        }

        const auto applied = from.ApplyEffectTo(component, spec.Value());
        if (!applied) {
            platform::Fatal("Test effect could not be applied");
        }

        return applied.Value();
    }

    // 예상 글의 효과 줄을 더한다. state는 번호, 레벨, 쌓인 수다. 예: "1 L1 x1".
    void Effect(StringView state, StringView event, StringView detail, ObjectHandle effect,
                ObjectHandle source = {}) noexcept {
        const uint32 owner = Abilities().GetOwner().slot;
        const uint32 instigator = source.IsNull() ? owner : world.Abilities(source).GetOwner().slot;
        expected.AppendFormat(
            "Effect {} event={} detail={} owner=Actor#{} instigator=Actor#{} asset={}\n", state,
            event, detail, owner, instigator,
            assets.Built(effect)->Effect(AbilityTemplateSet::Root).name);
    }

    // 예상 글의 능력 줄을 더한다.
    void Ability(uint64 serial, StringView event, StringView detail, StringView cause,
                 ObjectHandle definition) noexcept {
        expected.AppendFormat("Ability {} L1 event={} detail={} cause={} owner=Actor#{} asset={}\n",
                              serial, event, detail, cause, Abilities().GetOwner().slot,
                              Built(definition)->Ability()->name);
    }

    StringBuilder<TextBytes> expected;
};

} // namespace

TEST(AbilityTrace_FollowsAnEffect) {
    TraceScene scene;
    const ObjectHandle burn = scene.assets.Effect();
    scene.assets.SetDuration(burn, 2.0f);
    AbilityEffect& data = scene.assets.Edit(burn);
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 2;
    data.denyOverflow = true;
    TraceRun run;
    CHECK(!scene.Apply(burn).effect.IsNull() && !scene.Apply(burn).effect.IsNull());
    CHECK(scene.Apply(burn).refusal == AbilityEffectRefusal::StackOverflow);
    REQUIRE(scene.world.Frame(2.5));
    scene.Effect("1 L1 x1", "Applied", "", burn);
    scene.Effect("1 L1 x2", "StacksChanged", "", burn);
    scene.Effect("1 L1 x2", "TimeChanged", "", burn);
    scene.Effect("1 L1 x2", "Applied", "", burn);
    scene.Effect("0 L1 x1", "Refused", "StackOverflow", burn);
    scene.Effect("1 L1 x2", "Removed", "Expired", burn);
    CHECK(TraceText(run, scene.world.system).Is(scene.expected.View()));
}

// 다른 컴포넌트가 건 효과도 대상의 기록 하나뿐이다.
TEST(AbilityTrace_WritesAnEffectOfAnotherOnce) {
    TraceScene scene;
    const ObjectHandle hurt = scene.assets.Effect();
    (void)scene.assets.Modifier(hurt, "health", AttributeOp::Add,
                                scene.assets.Leveled(hurt, -10.0f));
    const ObjectHandle other = scene.world.Make();
    TraceRun run;
    CHECK(scene.ApplyFrom(other, hurt).outcome == AbilityEffectOutcome::Executed);
    scene.Effect("0 L1 x1", "Executed", "", hurt, other);
    scene.Effect("0 L1 x1", "Applied", "", hurt, other);
    CHECK(TraceText(run, scene.world.system).Is(scene.expected.View()));
}

// 주기의 실행마다 하나씩 남는다. 붙으면서 한 실행은 그 효과의 Applied보다 먼저다.
TEST(AbilityTrace_WritesEveryPeriod) {
    TraceScene scene;
    const ObjectHandle poison = scene.assets.Effect();
    (void)scene.assets.Modifier(poison, "health", AttributeOp::Add,
                                scene.assets.Leveled(poison, -1.0f));
    scene.assets.SetDuration(poison, 2.5f);
    scene.assets.Edit(poison).period.value = 1.0f;
    TraceRun run;
    CHECK(!scene.Apply(poison).effect.IsNull());
    REQUIRE(scene.world.Frame(3.0));
    scene.Effect("1 L1 x1", "Executed", "", poison);
    scene.Effect("1 L1 x1", "Applied", "", poison);
    scene.Effect("1 L1 x1", "Executed", "", poison);
    scene.Effect("1 L1 x1", "Executed", "", poison);
    scene.Effect("1 L1 x1", "Removed", "Expired", poison);
    CHECK(TraceText(run, scene.world.system).Is(scene.expected.View()));
}

TEST(AbilityTrace_WritesInhibitionAndARenewedDuration) {
    TraceScene scene;
    const ObjectHandle needy = scene.Endless();
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(needy).ongoing.required, "Team");
    const ObjectHandle lasting = scene.assets.Effect();
    scene.assets.SetDuration(lasting, 1.0f);
    scene.assets.Edit(lasting).stacking = EffectStacking::ByTarget;
    scene.assets.Edit(lasting).stackExpiration = EffectStackExpiration::Refresh;
    TraceRun run;
    CHECK(!scene.Apply(needy).effect.IsNull());
    scene.AddOwned("Team");
    CHECK(!scene.Apply(lasting).effect.IsNull());
    REQUIRE(scene.world.Frame(1.5));
    scene.Effect("1 L1 x1 inhibited", "Applied", "", needy);
    scene.Effect("1 L1 x1", "InhibitionChanged", "", needy);
    scene.Effect("2 L1 x1", "Applied", "", lasting);
    scene.Effect("2 L1 x1", "TimeChanged", "", lasting);
    scene.Effect("2 L1 x1", "DurationEnded", "", lasting);
    CHECK(TraceText(run, scene.world.system).Is(scene.expected.View()));
}

// 효과가 준 능력과 이어서 건 효과는 그 효과의 기록보다 먼저 남는다.
TEST(AbilityTrace_PutsWhatAnEffectBringsBeforeIt) {
    TraceScene scene;
    const ObjectHandle parent = scene.Endless();
    const ObjectHandle child = scene.Endless();
    const ObjectHandle definition = scene.Definition();
    EffectGrantAbilities& grants = scene.assets.AddRule<EffectGrantAbilities>(parent);
    const ObjectHandle grant = scene.assets.Sub<EffectAbilityGrant>(grants.Handle());
    scene.assets.Link<EffectAbilityGrant>(
        grant, scene.assets.Get<EffectAbilityGrant>(grant).ability, definition);
    scene.assets.Append<EffectGrantAbilities>(grants.Handle(), grants.grants, grant);
    scene.assets.AddLink(scene.assets.AddRule<EffectAdditional>(parent), child).endWithOwner = true;
    TraceRun run;
    const AbilityEffectApplied applied = scene.Apply(parent);
    REQUIRE(scene.Abilities().RemoveEffect(applied.effect));
    scene.Ability(1, "Granted", "", "", definition);
    scene.Effect("2 L1 x1", "Applied", "", child);
    scene.Effect("1 L1 x1", "Applied", "", parent);
    scene.Ability(1, "Removed", "", "", definition);
    scene.Effect("2 L1 x1", "Removed", "Removed", child);
    scene.Effect("1 L1 x1", "Removed", "Removed", parent);
    CHECK(TraceText(run, scene.world.system).Is(scene.expected.View()));
}

TEST(AbilityTrace_WritesARestoredEffect) {
    SaveScene scene;
    const ObjectHandle buff = scene.Buff("maxHealth", 25.0f);
    scene.Start();
    (void)scene.Attach(scene.owner, buff);
    const AbilitySaveState state = scene.Save(scene.owner);
    const ObjectHandle other = scene.Fresh();
    TraceRun run;
    CHECK(scene.Restore(other, state).IsClean());
    const TraceText text(run, scene.world.system);
    CHECK(text.count == 1 &&
          text.lines.View().StartsWith("Effect 1 L1 x1 event=Restored detail= "));
}

TEST(AbilityTrace_TellsWhyAnEffectWasRefused) {
    TraceScene scene;
    const ObjectHandle picky = scene.assets.Effect();
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(picky).application.required,
                        "Team");
    const ObjectHandle immunity = scene.Endless();
    const ObjectHandle fire = scene.assets.Effect();
    scene.assets.AddTag(scene.assets.AddRule<EffectAssetTags>(fire).tags, "State.Rooted");
    scene.assets.AddTag(
        scene.assets.AddQuery(scene.assets.AddRule<EffectImmunity>(immunity).queries)
            .assetTags.required,
        "State.Rooted");
    CHECK(!scene.Apply(immunity).effect.IsNull());
    TraceRun run;
    CHECK(scene.Apply(picky).refusal == AbilityEffectRefusal::Rule);
    // 면역이 막은 것은 막은 효과의 번호를 적고 한 번만 남는다.
    CHECK(scene.Apply(fire).refusal == AbilityEffectRefusal::Immune);
    scene.Effect("0 L1 x1", "Refused", "Rule", picky);
    scene.Effect("1 L1 x1", "Refused", "Immune", fire);
    CHECK(TraceText(run, scene.world.system).Is(scene.expected.View()));
}

// 걸려던 수를 적는다. 이미 쌓인 것과 더한 수가 아니다.
TEST(AbilityTrace_CountsOnlyTheRefusedStacks) {
    TraceScene scene;
    AbilityLogs logs;
    const ObjectHandle burn = scene.Endless();
    AbilityEffect& data = scene.assets.Edit(burn);
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 5;
    const ObjectHandle magnitude = scene.assets.Sub<CallerMagnitude>(burn);
    scene.assets.Get<CallerMagnitude>(magnitude).name = scene.assets.Text("Amount");
    (void)scene.assets.Modifier(burn, "mana", AttributeOp::Add, magnitude);
    TraceRun run;
    for (const bool hasAmount : {true, true, false}) {
        auto spec = scene.Abilities().MakeEffectSpec(scene.assets.Built(burn),
                                                     AbilityTemplateSet::Root, 1.0f);
        REQUIRE(spec);
        if (hasAmount) {
            REQUIRE(spec.Value().SetCallerValue(scene.assets.Text("Amount"), -1.0f));
        }

        const auto applied = scene.Abilities().ApplyEffect(spec.Value());
        REQUIRE(applied);
        CHECK((applied.Value().refusal == AbilityEffectRefusal::InvalidMagnitude) == !hasAmount);
    }

    CHECK(logs.Took(1));
    scene.Effect("1 L1 x1", "Applied", "", burn);
    scene.Effect("1 L1 x2", "StacksChanged", "", burn);
    scene.Effect("1 L1 x2", "Applied", "", burn);
    scene.Effect("0 L1 x1", "Refused", "InvalidMagnitude", burn);
    CHECK(TraceText(run, scene.world.system).Is(scene.expected.View()));
}

TEST(AbilityTrace_WritesWhatStartedAnAbility) {
    TraceScene scene;
    const ObjectHandle passive = scene.Definition();
    scene.Edit(passive).passive = true;
    const ObjectHandle stunned = scene.Definition();
    AbilityTrigger trigger;
    trigger.kind = AbilityTriggerKind::TagAdded;
    trigger.tag = scene.assets.Tag("State.Stunned");
    REQUIRE(scene.Edit(stunned).triggers.TryPushBack(trigger));
    TraceRun run;
    (void)scene.Give(passive);
    (void)scene.Give(stunned);
    scene.AddOwned("State.Stunned");
    scene.Ability(1, "Granted", "", "", passive);
    scene.Ability(1, "Activated", "", "Passive", passive);
    scene.Ability(2, "Granted", "", "", stunned);
    scene.Ability(2, "Activated", "", "TagAdded", stunned);
    CHECK(TraceText(run, scene.world.system).Is(scene.expected.View()));
}

// 너무 깊어 거절한 시작은 알리지 않지만 남긴다.
TEST(AbilityTrace_WritesAStartThatWasTooDeep) {
    TraceScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Definition();
    const AbilityHandle ability = scene.Give(definition);
    AbilitySystemComponent& abilities = scene.Abilities();
    REQUIRE(abilities.SetActivationInhibited(true));
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEvent& event) noexcept {
        if (event.kind == AbilityEventKind::Failed) {
            (void)abilities.TryActivate(ability);
        }
    });
    TraceRun run;
    CHECK(scene.Refused(ability, AbilityFailure::Inhibited));
    CHECK(logs.Took(1, 0, "start each other too deep"));
    for (uint32 depth = 0; depth < detail::AbilityWorldState::MaxDepth; ++depth) {
        scene.Ability(1, "Failed", "Inhibited", "Code", definition);
    }

    scene.Ability(1, "Failed", "Rejected", "Code", definition);
    CHECK(TraceText(run, scene.world.system).Is(scene.expected.View()));
}

TEST(AbilityTrace_FollowsAnAbility) {
    TraceScene scene;
    const ObjectHandle definition = scene.Definition();
    TraceRun run;
    const AbilityHandle ability = scene.Give(definition);
    REQUIRE(scene.Abilities().SetActivationInhibited(true));
    // 묻기만 한 것은 남지 않는다.
    CHECK(scene.Abilities().CanActivate(ability).Value() == AbilityFailure::Inhibited);
    StringBuilder<> why(scene.world.system);
    CHECK(scene.Abilities().ExplainActivation(ability, why));
    CHECK(scene.Refused(ability, AbilityFailure::Inhibited));
    REQUIRE(scene.Abilities().SetActivationInhibited(false));
    CHECK(scene.Started(ability) && scene.Object(ability).Commit());
    REQUIRE(scene.Abilities().CancelAbility(ability));
    CHECK(scene.Started(ability));
    REQUIRE(scene.Object(ability).End());
    REQUIRE(scene.Abilities().RemoveAbility(ability));
    scene.Ability(1, "Granted", "", "", definition);
    scene.Ability(1, "Failed", "Inhibited", "Code", definition);
    scene.Ability(1, "Activated", "", "Code", definition);
    scene.Ability(1, "Committed", "", "", definition);
    scene.Ability(1, "Ended", "Cancelled", "", definition);
    scene.Ability(1, "Activated", "", "Code", definition);
    scene.Ability(1, "Ended", "", "", definition);
    scene.Ability(1, "Removed", "", "", definition);
    CHECK(TraceText(run, scene.world.system).Is(scene.expected.View()));
}

// 알림을 들은 코드가 건 효과는 그 알림보다 뒤에 남는다.
TEST(AbilityTrace_KeepsTheOrderOfWhatHappened) {
    TraceScene scene;
    const ObjectHandle first = scene.Endless();
    const ObjectHandle second = scene.Endless();
    bool answered = false;
    auto watcher = AbilitySystemComponent::EffectWatcher::TryCreate(
        scene.world.system, [&](const AbilityEffectEvent&) noexcept {
            if (!answered) {
                answered = true;
                (void)scene.Apply(second);
            }
        });
    REQUIRE(watcher);
    const auto watch = scene.Abilities().WatchEffects(Move(watcher.Value()));
    REQUIRE(watch);
    TraceRun run;
    (void)scene.Apply(first);
    scene.Effect("1 L1 x1", "Applied", "", first);
    scene.Effect("2 L1 x1", "Applied", "", second);
    CHECK(TraceText(run, scene.world.system).Is(scene.expected.View()));
}

TEST(AbilityTrace_WritesOnlyWhileTheChannelIsOn) {
    TraceScene scene;
    const ObjectHandle effect = scene.Endless();
    TraceRun run(false);
    (void)scene.Apply(effect);
    REQUIRE(run.session.SetChannelEnabled(ChannelName, true));
    (void)scene.Apply(effect);
    REQUIRE(run.session.SetChannelEnabled(ChannelName, false));
    (void)scene.Apply(effect);
    scene.Effect("2 L1 x1", "Applied", "", effect);
    CHECK(TraceText(run, scene.world.system).Is(scene.expected.View()));
    // 세션이 끝난 뒤에도 게임은 된다.
    CHECK(!scene.Apply(effect).effect.IsNull());
}

TEST(AbilityTrace_RegistersOnce) {
    TraceRun run;
    CHECK(RegisterAbilityTraceTypes(run.session).Error() == ErrorCode::AlreadyExists);
    REQUIRE(UnregisterAbilityTraceTypes(run.session));
    CHECK(!UnregisterAbilityTraceTypes(run.session));
    REQUIRE(RegisterAbilityTraceTypes(run.session));
}

} // namespace ability_trace_tests_file

} // namespace rocks::test
