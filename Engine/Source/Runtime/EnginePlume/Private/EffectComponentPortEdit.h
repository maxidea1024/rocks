#pragma once

#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/EffectComponent.h>
#include <Object/ObjectRegistry.h>
#include <World/SoftEntityId.h>
#include <World/World.h>

// 효과 컴포넌트 User 포트 setter가 같이 쓰는 사본 고치기다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md 9.20.11절, 09.21.9-Pu8g4EditorTestsDecisions.ko.md
// 9.21.10절).
namespace rocks::effect_port_edit {

// 원천 Actor 칸을 비운다(PUD345).
inline void ClearSourceActor(SoftEntityId& actor) noexcept {
    actor.entity = Guid{};
    actor.subPath.Clear();
}

// effect의 name override 사본(Port — 아니면 TypeMismatch)을 edit로 고치고 다시 만든다. edit는
// Result<bool>을 낸다: 거짓이면 바꾼 것이 없어 다시 만들지 않는다. 오류: UserPortOverride·쓰기
// 빌리기 오류, edit 오류, RefreshUserPort 오류.
template <class Port, class Edit>
Result<void> EditUserPort(EffectComponent& effect, StringView name, Edit&& edit) noexcept {
    auto port = effect.UserPortOverride(name);
    if (!port) {
        return Result<void>::Failure(port.Error());
    }

    World& world = effect.GetWorld();
    bool changed = false;
    {
        auto writable = world.Objects().ResolveForWrite<Port>(world.Access(), port.Value());
        if (!writable) {
            return Result<void>::Failure(writable.Error());
        }

        auto pointer = writable.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        auto edited = edit(*pointer.Value());
        if (!edited) {
            return Result<void>::Failure(edited.Error());
        }

        changed = edited.Value();
    }

    if (!changed) {
        return Result<void>::Success();
    }

    return effect.RefreshUserPort(name);
}

} // namespace rocks::effect_port_edit
