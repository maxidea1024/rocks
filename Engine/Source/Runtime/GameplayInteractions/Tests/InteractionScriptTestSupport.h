#pragma once

#include "GameplayInteractionTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Object/InstancedStruct.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <SmartObjects/SmartObjectActorUser.generated.h>
#include <SmartObjects/SmartObjectActorUser.h>

// Sparks가 Smart Object를 쓰는 시험의 공용 환경이다(Docs/Design/SmartObject 7.2절): 프로그램 하나를
// 붙인 상호작용 World(Scripted).
namespace rocks::interaction_test {

using test::script_runtime::NamedProgram;
using test::script_world::Logs;

// 스크립트의 on Start가 돌고 그 일이 끝나는 frame이다.
inline constexpr int ScriptStartFrames = 2;

// actor가 쓰는 쪽인 사용자 값을 out에 만든다.
inline bool MakeActorUser(InteractionWorld& world, ObjectHandle actor,
                          InstancedStruct<>& out) noexcept {
    if (!out.Emplace<SmartObjectActorUser>(world.Current().Objects().Types(), world.allocator)) {
        return false;
    }

    out.Get<SmartObjectActorUser>()->userActor = WeakObjectRef<Actor>(actor);
    return true;
}

// 프로그램 하나다. 클래스를 등록한 Engine보다 오래 산다.
struct InteractionScripts {
    explicit InteractionScripts(const NamedProgram& used) noexcept
        : program(used), compiled(scriptAllocator) {
    }

    InteractionScripts(const InteractionScripts&) = delete;
    InteractionScripts& operator=(const InteractionScripts&) = delete;

    // world를 시작하면 ScriptSession을 갖게 한다. 시작하기 전에 부른다.
    static void UseSession(InteractionWorld& world) noexcept;
    // 프로그램을 컴파일해 시작한 world의 session에 더한다.
    bool AttachTo(InteractionWorld& world) noexcept;

    // 프로그램보다 먼저 만들고 나중에 없앤다.
    SystemAllocator scriptAllocator;
    NamedProgram program;
    test::script_runtime::Compiled compiled;
};

// 프로그램을 붙인 Scene(InteractionScene이나 그 파생)이다.
template <class Scene>
struct Scripted : InteractionScripts, Scene {
    explicit Scripted(const NamedProgram& used) noexcept : InteractionScripts(used) {
        UseSession(this->world);
    }

    // 객체를 놓기 전에 붙인다. 놓을 때 스크립트 조건의 클래스를 찾는다.
    bool OnWorldStarted() noexcept override {
        return AttachTo(this->world);
    }

    // className의 Actor다. fill(actor)이 필드를 채운 뒤에 시작한다. 실패하면 빈 값이다.
    template <class Fill>
    ObjectHandle SpawnScript(StringView className, Fill&& fill) noexcept {
        World& current = this->world.Current();
        const auto made = current.SpawnActorDeferred(program.ClassId(className));
        if (!made || !fill(made.Value()) || !current.FinishSpawning(made.Value())) {
            return {};
        }

        return made.Value();
    }

    // object의 필드 name("클래스.필드")에 쓴다.
    bool SetInt(ObjectHandle object, StringView name, int32 number) noexcept {
        FieldValue value(scriptAllocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        return Set(object, name, value);
    }

    bool SetObject(ObjectHandle object, StringView name, ObjectHandle target) noexcept {
        FieldValue value(scriptAllocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = target;
        return Set(object, name, value);
    }

    bool SetClass(ObjectHandle object, StringView name, TypeId type) noexcept {
        FieldValue value(scriptAllocator);
        value.kind = ValueKind::ClassReference;
        value.guid = Guid{type.high, type.low};
        return Set(object, name, value);
    }

    bool IntIs(ObjectHandle object, StringView name, int64 expected) noexcept {
        World& current = this->world.Current();
        return test::script_runtime::IntFieldIs(current.Objects(), current.Access(),
                                                scriptAllocator, object, program.IdOf(name),
                                                expected);
    }

    // Checker 파생 className이 확인 checks개를 모두 하고 모두 맞았는지다.
    template <class Fill>
    bool Passes(StringView className, int32 checks, Fill&& fill) noexcept {
        const ObjectHandle actor = SpawnScript(className, fill);
        return !actor.IsNull() && this->world.Frames(ScriptStartFrames) &&
               IntIs(actor, "Checker.Failed", 0) && IntIs(actor, "Checker.Checks", checks);
    }

    bool Passes(StringView className, int32 checks) noexcept {
        return Passes(className, checks, [](ObjectHandle) noexcept { return true; });
    }

private:
    bool Set(ObjectHandle object, StringView name, const FieldValue& value) noexcept {
        World& current = this->world.Current();
        return test::script_runtime::SetFieldValue(current.Objects(), current.Access(), object,
                                                   program.IdOf(name), value);
    }
};

} // namespace rocks::interaction_test
