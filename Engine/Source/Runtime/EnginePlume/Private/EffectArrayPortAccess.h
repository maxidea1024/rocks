#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/EffectComponent.h>
#include <Meta/TypeSchema.h>
#include <Plume/PlumeSimUserParameter.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeUserPortView.h>

namespace rocks::detail {

// 배열 포트 게임 API(EffectArrayPorts.cpp)가 효과 컴포넌트의 private 검사·읽기·설정 한 길을 부르는
// 자리다(EffectComponent의 friend — Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md
// 9.13.6절).
struct EffectArrayPortAccess {
    using ValueSwap = EffectComponent::UserPortValueSwap;

    static Result<const PlumeSimUserParameter*> Find(const EffectComponent& effect, StringView name,
                                                     TypeId portType, bool set) noexcept {
        return effect.FindArrayUserPort(name, portType, set);
    }

    static Result<PlumeUserPortView> View(const EffectComponent& effect,
                                          const PlumeSimUserParameter& declared,
                                          TypeId portType) noexcept {
        return effect.ArrayUserPortView(declared, portType);
    }

    static Result<void> Replace(EffectComponent& effect, const PlumeSimUserParameter& declared,
                                TypeId portType, ValueSwap swap, void* context) noexcept {
        return effect.ReplaceUserPortValues(declared, portType, swap, context);
    }

    static const PlumeSystemInstance* Instance(const EffectComponent& effect) noexcept {
        return effect.CurrentInstance();
    }
};

} // namespace rocks::detail
