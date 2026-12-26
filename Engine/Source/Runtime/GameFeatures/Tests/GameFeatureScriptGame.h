#pragma once

#include "GameFeatureGameScene.h"

#include <Base/InitializerList.h>
#include <GameFeatures/GameFeatureScriptSubsystem.h>
#include <GameFeatures/GameFeatureState.generated.h>
#include <GameplayInteractions/Tests/InteractionScriptSession.h>
#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <World/World.h>

// 기능을 가진 게임에 Sparks 프로그램을 붙인 시험 장면이다(Docs/Design/ModularGameplay 6.9·7.4절).
namespace rocks::game_feature_test {

// 컴파일한 모듈은 게임보다 오래 산다. program과 schema는 이 객체보다 오래 살아야 한다.
struct FeatureScriptGame {
    FeatureScriptGame(const char* tag, const test::script_runtime::NamedProgram& namedProgram,
                      StringView schemaText) noexcept
        : program(namedProgram), schema(schemaText), compiled(allocator), game(tag) {
        static const WorldSubsystemType worldTypes[] = {ScriptWorldSubsystem::Type(),
                                                        GameFeatureScriptSubsystem::Type()};
        game.game.worldSubsystems = worldTypes;
    }

    // 게임을 띄우고 첫 World를 연 뒤 프로그램을 더한다.
    bool Begin(GameFeaturePolicy* policy = nullptr) noexcept {
        using interaction_test::InteractionScriptSession;
        static const EngineSubsystemType engineTypes[] = {
            MakeSubsystemType<EngineSubsystem, InteractionScriptSession>("FeatureScripts")};
        if (!game.Start({.policy = policy, .play = true, .subsystems = engineTypes})) {
            return false;
        }

        // 열거형은 도구 이름으로 찾을 수 없다.
        const test::script_runtime::NamedTypeId named[] = {
            {"GameFeatureState", TypeIdOf<GameFeatureState>()}};
        const sparks::BytecodeModule* const module = test::script_runtime::CompileProgram(
            game.Current().Objects().Types(), allocator, compiled, program, schema, named);
        auto* const scripts = game.engine->GetSubsystem<InteractionScriptSession>();
        if (module == nullptr || scripts == nullptr) {
            return false;
        }

        StringBuilder<256> reason(allocator);
        return scripts->Session().AddModule(*module, reason) ||
               test::script_runtime::FailWith("module", reason.View());
    }

    bool IntIs(ObjectHandle object, StringView name, int64 expected) noexcept {
        World& world = game.Current();
        return test::script_runtime::IntFieldIs(world.Objects(), world.Access(), allocator, object,
                                                program.IdOf(name), expected);
    }

    const test::script_runtime::NamedProgram& program;
    StringView schema;
    SystemAllocator allocator;
    test::script_runtime::Compiled compiled;
    FeatureGame game;
};

} // namespace rocks::game_feature_test
