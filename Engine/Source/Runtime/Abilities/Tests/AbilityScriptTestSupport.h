#pragma once

#include "AbilityListTestSupport.h"

#include <Abilities/AbilityHandle.h>
#include <Abilities/AbilityInstancing.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <World/World.h>

// Sparks로 만든 능력을 시험하는 환경이다(Docs/Design/Abilities 9장, 11.4절).
namespace rocks {

class AssetManager;

namespace ability_test {

using test::script_runtime::NamedProgram;

// 프로그램 하나와 그것을 World와 에셋 Registry에 붙이는 session들이다. World보다 오래 산다. World의
// 스크립트 객체를 만들고 그 필드를 읽고 쓴다.
struct AbilityScripts {
    explicit AbilityScripts(const NamedProgram& used) noexcept
        : program(used), compiled(allocator), reloaded(allocator), session(allocator),
          assetSession(allocator) {
    }

    AbilityScripts(const AbilityScripts&) = delete;
    AbilityScripts& operator=(const AbilityScripts&) = delete;

    // World가 바깥 계층에서 session과 assetManager를 찾는 길이다.
    OuterSubsystemLookup Outer() const noexcept;

    // 스크립트를 쓰는 World가 더 만들 Subsystem이다.
    static Span<const WorldSubsystemType> Subsystems() noexcept;

    // Outer와 Subsystems로 만든 target에 프로그램을 붙인다. target이 끝날 때 뗀다. 실패하면 까닭을
    // 출력하고 거짓이다.
    bool AttachTo(AbilityScene& target) noexcept;

    // 붙인 World의 프로그램을 next로 바꾼다. 다음 Frame의 끝에 바뀐다.
    bool Reload(const NamedProgram& next) noexcept;

    // className의 Actor를 만든다. 실패하면 Fatal이다.
    ObjectHandle SpawnScript(StringView className) noexcept;

    // object의 정수 필드 name("클래스.필드")이 expected인지다. 다르면 값을 출력한다.
    bool IntIs(ObjectHandle object, StringView name, int64 expected) noexcept {
        return test::script_runtime::IntFieldIs(Used().Objects(), Used().Access(), allocator,
                                                object, program.IdOf(name), expected);
    }

    // object의 정수 필드 name의 값이다. 읽지 못하면 Fatal이다.
    int64 ReadInt(ObjectHandle object, StringView name) noexcept;

    // 필드에 쓴다. 실패하면 Fatal이다.
    void SetInt(ObjectHandle object, StringView name, int32 value) noexcept;
    void SetBool(ObjectHandle object, StringView name, bool value) noexcept;
    void SetObject(ObjectHandle object, StringView name, ObjectHandle value) noexcept;
    void SetClass(ObjectHandle object, StringView name, TypeId value) noexcept;
    void SetAsset(ObjectHandle object, StringView name, AssetId value) noexcept;

    SystemAllocator allocator;
    NamedProgram program;
    test::script_runtime::Compiled compiled;
    // 다시 읽은 프로그램이다. 읽을 때마다 하나씩이고, 모듈을 쓰는 session보다 오래 산다.
    Array<UniquePtr<test::script_runtime::Compiled>> reloaded;
    ScriptSession session;
    // 에디터처럼 정의를 검사하고 사본을 만들 때 스크립트 클래스를 찾는 곳이다.
    ScriptSession assetSession;
    // 스크립트가 에셋을 찾을 곳이다. World보다 오래 산다. null이면 없다.
    AssetManager* assetManager = nullptr;
    // 프로그램을 붙인 곳과 붙인 모듈이다. 모듈은 compiled가 갖는다.
    AbilityScene* attached = nullptr;
    const sparks::BytecodeModule* loaded = nullptr;

private:
    World& Used() noexcept {
        return *attached->world;
    }

    void Set(ObjectHandle object, StringView name, const FieldValue& value) noexcept;
};

// 프로그램의 클래스로 능력을 만드는 AbilityListScene이다. 능력은 비용과 효과를 정의에 적어 쓴다.
struct ScriptAbilityScene : AbilityScripts, AbilityListScene {
    using AbilityScripts::IntIs;

    explicit ScriptAbilityScene(const NamedProgram& used, bool withPhysics = false) noexcept;
    ~ScriptAbilityScene();

    // 클래스가 className인 능력의 정의다.
    ObjectHandle ScriptDefinition(StringView className) noexcept {
        const ObjectHandle made = Definition();
        Edit(made).ability = ClassRef<Ability>(program.ClassId(className));
        return made;
    }

    // 클래스가 className인 능력을 준다.
    AbilityHandle GiveScript(StringView className) noexcept {
        return Give(ScriptDefinition(className));
    }

    // 시작하면 스스로를 확인하는 능력(Checker 파생)이 checks개를 모두 확인했고 모두 맞았는지다.
    bool Passes(const AbilityHandle& ability, int32 checks) noexcept {
        return Started(ability) && Checked(ability, checks);
    }

    bool Checked(const AbilityHandle& ability, int32 checks) noexcept {
        return IntIs(ability, "Checker.Failed", 0) && IntIs(ability, "Checker.Checks", checks);
    }

    bool IntIs(const AbilityHandle& ability, StringView name, int64 expected) noexcept {
        return IntIs(Abilities().AbilityObject(ability), name, expected);
    }

    // 컴파일해 붙였는지다.
    bool ready = false;

private:
    bool Attach() noexcept;
};

} // namespace ability_test
} // namespace rocks
