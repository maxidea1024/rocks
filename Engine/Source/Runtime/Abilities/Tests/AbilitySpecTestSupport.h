#pragma once

#include "../Private/AttributeAggregate.h"
#include "../Private/EffectContributionSource.h"
#include "../Private/EffectSpecAccess.h"
#include "../Private/EffectSpecState.h"
#include "AbilityEffectTestSupport.h"
#include "AbilityTestSupport.h"

#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/EffectModifierTemplate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Platform/Fatal.h>
#include <Tags/ResolvedTagRequirements.h>
#include <Tags/TagIdSet.h>
#include <Tags/TagRequirements.h>

// 적용 값을 다루는 시험의 환경이다(Docs/Design/Abilities 11.4절).
namespace rocks::ability_test {

// 체력 100, 마나 50인 컴포넌트 둘과 효과 에셋이다.
struct SpecScene {
    SpecScene() noexcept
        : assets(&world.dictionary, PackageKind::Editor, &world.names),
          source(world.MakeWith<TestVitalsSet>()), target(world.MakeWith<TestVitalsSet>()),
          effect(assets.Effect()) {
    }

    // 붙은 효과가 assets의 메모리로 만든 사본을 쥐고 있으므로 World를 먼저 끝낸다.
    ~SpecScene() {
        world.End();
    }

    SpecScene(const SpecScene&) = delete;
    SpecScene& operator=(const SpecScene&) = delete;

    AbilitySystemComponent& Source() noexcept {
        return world.Abilities(source);
    }

    AbilityEffectSpec Spec(float level = 1.0f) noexcept {
        auto made = Source().MakeEffectSpec(assets.Built(effect), AbilityTemplateSet::Root, level);
        if (!made) {
            platform::Fatal("Test effect spec could not be made");
        }

        return Move(made.Value());
    }

    // 대상까지 잡고 크기를 셈한다.
    Result<void> Calculate(AbilityEffectSpec& spec) noexcept {
        detail::EffectSpecState& state = detail::EffectSpecAccess::State(spec);
        detail::AbilitySystemState& component = world.State(target);
        if (auto captured = state.CaptureTarget(component); !captured) {
            return captured;
        }

        return state.CalculateModifiers(component);
    }

    // 하나뿐인 변경의 크기다. 셈하지 못하면 Fatal이다.
    float Magnitude(AbilityEffectSpec& spec) noexcept {
        if (!Calculate(spec)) {
            platform::Fatal("Test effect magnitude could not be calculated");
        }

        return detail::EffectSpecAccess::State(spec).Modifiers()[0].magnitude;
    }

    Result<float> Duration(AbilityEffectSpec& spec) noexcept {
        detail::EffectSpecState& state = detail::EffectSpecAccess::State(spec);
        if (auto captured = state.CaptureTarget(world.State(target)); !captured) {
            return Result<float>::Failure(captured.Error());
        }

        return state.CalculateDuration(world.State(target));
    }

    // component의 수치 key에 살아 있는 변경을 붙인다.
    void Contribute(ObjectHandle component, const AttributeKey& key,
                    const detail::AttributeAggregate::Contribution& contribution) noexcept {
        detail::AttributeTable& table = world.State(component).Attributes();
        auto node = table.FindOrAdd(key);
        if (!node || !table.AddContribution(*node.Value(), contribution) || !table.Settle()) {
            platform::Fatal("Test contribution could not be added");
        }
    }

    void Contribute(ObjectHandle component, const AttributeKey& key, AttributeOp op,
                    float magnitude, uint8 channel = 0) noexcept {
        Contribute(component, key, {.op = op, .channel = channel, .magnitude = magnitude});
    }

    // 원본이나 대상이 태그를 가져야 듣는 변경의 데이터다. 빈 이름은 조건이 아니다.
    EffectModifierTemplate Needs(StringView sourceTag, StringView targetTag) noexcept {
        EffectModifierTemplate modifier(world.dictionary, world.system);
        Require(modifier.sourceTags, sourceTag);
        Require(modifier.targetTags, targetTag);
        return modifier;
    }

    // 원본이 태그 tag를 가진 효과의 적용이다. 빈 이름이면 태그가 없다.
    SharedPtr<const detail::EffectContributionSource> From(StringView tag) noexcept {
        tags::TagIdSet owned(world.dictionary, world.system);
        if (!tag.IsEmpty() && !owned.TryAdd(world.Tag(tag))) {
            platform::Fatal("Test tag set could not be filled");
        }

        auto made = SharedPtr<detail::EffectContributionSource>::TryMake(
            world.system, SharedPtr<const AbilityTemplateSet>{}, Move(owned),
            tags::TagIdSet(world.dictionary, world.system));
        if (!made) {
            platform::Fatal("Test effect source could not be made");
        }

        return SharedPtr<const detail::EffectContributionSource>(Move(made.Value()));
    }

    // out을 태그 tag가 있어야 하는 조건으로 바꾼다. 빈 이름이면 조건이 없다.
    void Require(tags::ResolvedTagRequirements& out, StringView tag) noexcept {
        tags::TagRequirements requirements(world.system);
        if (!tag.IsEmpty()) {
            assets.AddTag(requirements.required, tag);
        }

        if (!out.Read(requirements)) {
            platform::Fatal("Test tag condition could not be read");
        }
    }

    AbilityScene world;
    EffectScene assets;
    ObjectHandle source;
    ObjectHandle target;
    ObjectHandle effect;
    VitalKeys keys;
};

} // namespace rocks::ability_test
