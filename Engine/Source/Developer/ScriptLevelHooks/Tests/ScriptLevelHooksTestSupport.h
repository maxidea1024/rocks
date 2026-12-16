#pragma once

#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"

#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptGame/ScriptProgramHost.h>
#include <ScriptGame/Tests/ScriptProgramFolder.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// ScriptLevelHooks 시험의 공용 장면이다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 —
// EI6f3b2b): 에셋 시험 형(ScriptPack)·World·ScriptWorld·반사 fixture(CallTarget — WorldOnly가
// 아니라 World 없는 Registry에 만들 수 있다)·LevelAsset 형을 등록하고, Sparks 소스 하나를 컴파일해
// 프로그램 목록 폴더에 쓴다.
namespace rocks::test::script_level_hooks {

using script_runtime::Compiled;
using script_runtime::FailWith;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true },
{ "name": "ScriptPack", "id": @{ScriptPack}, "kind": "asset" }
] })";

// Score 초기값은 instancing이 채운다(편집 모드 — 생성자 밖 코드는 돌지 않는다).
constexpr StringView ProbeProgram = R"(class Probe : CallTarget {
    @save var Score: int = 2;
}
)";

constexpr StringView ProbeManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Probe", "id": "00000000000000000000000000001b01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.Score", "id": "00000000000000000000000000001b11", "aliases": [], "retired": false }
] })json";

// 액션 리터럴은 링크 때 액션 이름 사전을 본다(사전이 없으면 링크 거부).
constexpr StringView ActionProgram = R"(class Pressed : CallTarget {
    var Jump: InputAction = Action("Jump");
}
)";

constexpr StringView ActionManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Pressed", "id": "00000000000000000000000000001b02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pressed.Jump", "id": "00000000000000000000000000001b12", "aliases": [], "retired": false }
] })json";

// 에셋 리터럴은 링크 때 AssetManager를 본다(쿠킹에는 없다 — EI6f3b4).
constexpr StringView AssetProgram = R"(class Packed : CallTarget {
    var Pack: Soft<ScriptPack>? = Asset("/Game/P1");
}
)";

constexpr StringView AssetManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Packed", "id": "00000000000000000000000000001b03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Packed.Pack", "id": "00000000000000000000000000001b13", "aliases": [], "retired": false }
] })json";

constexpr TypeId ProbeType{0, 0x1b01};
constexpr Guid ScoreId{0, 0x1b11};
constexpr TypeId PressedType{0, 0x1b02};

// 시험 Registry 문맥의 상위 값이다.
constexpr uint64 HookContextHigh = 0x534c484bull;

// 형 등록과 schema다. 장면마다 하나다.
struct HookTypes {
    HookTypes() noexcept : schema(env.allocator) {
        prepared = Prepare();
    }

    bool Prepare() noexcept {
        if (!env.Ready() || !RegisterWorldTypes(env.modules) ||
            !RegisterScriptWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules) ||
            !generated::ReflectionTestFixtures::RegisterModuleTypes(env.modules)) {
            return FailWith("register", "types");
        }

        if (!script_runtime::ExpandSchema(env.types, Span<const script_runtime::NamedTypeId>(),
                                          SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        return true;
    }

    asset_test::AssetEnv env;
    StringBuilder<1024> schema;
    bool prepared = false;
};

// 소스 하나를 컴파일해 목록 폴더(`rocks-level-hooks-<tag>-<pid>`)에 쓴 프로그램이다.
struct HookProgram {
    HookProgram(HookTypes& types, const char* tag, StringView program, StringView manifest) noexcept
        : compiled(types.env.allocator), folder("level-hooks", tag) {
        const sparks::BytecodeModule* module =
            compiled.Build(types.schema.View(), program, "Main.spark", manifest);
        if (module == nullptr) {
            written = FailWith("compile", compiled.FirstDiagnostic());
            return;
        }

        const sparks::BytecodeModule* const modules[] = {module};
        written = (folder.made && folder.WriteProgram(modules, {})) ||
                  FailWith("folder", folder.listPath.View());
    }

    StringView ListPath() const noexcept {
        return folder.listPath.View();
    }

    Compiled compiled;
    script_game::ProgramFolderFiles folder;
    bool written = false;
};

// program을 bridge 없이 연 host다(쿠킹·셸 모양 — 액션 사전도 AssetManager도 없다). 소멸 때 닫는다.
struct OpenedHost {
    OpenedHost(Allocator& allocator, StringView listPath) noexcept : host(allocator) {
        auto opened = host.Open(listPath, ScriptProgramBridges{}, ScriptProgramMissing::Fail);
        ready = opened.IsOk() || FailWith("open", ErrorCodeName(opened.Error()));
    }

    ~OpenedHost() {
        CHECK(host.Close().IsOk());
    }

    ScriptProgramHost host;
    bool ready = false;
};

// object의 Score 값이 expected인지다.
inline bool ScoreIs(ObjectRegistry& registry, ObjectHandle object, int64 expected,
                    Allocator& allocator) noexcept {
    FieldValue value(allocator);
    const PathStep step{ScoreId};
    if (auto read = PathRead(registry, registry.OwnerAccess(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        !read) {
        return FailWith("read", ErrorCodeName(read.Error()));
    }

    return value.signedInteger == expected || FailWith("value", "Score");
}

// 붙잡은 Error 수가 `expected`인지 본다. 다르면 붙잡은 기록을 모두 찍는다(원인 보고 확인용).
inline bool ErrorsAre(script_world::Logs& logs, uint32 expected) noexcept {
    if (logs.Errors() == expected) {
        return true;
    }

    const script_world::WarningCapture& captured = script_world::CapturedWarnings;
    for (uint32 index = 0; index < captured.count; ++index) {
        static_cast<void>(FailWith("log", captured.messages[index]));
    }

    return FailWith("errors", "count differs");
}

// Probe 객체를 하나 만들어 Score가 `expected`인지 본다. 루트는 돌아오기 전에 놓으므로 뒤의
// Shutdown이 Busy가 되지 않는다.
inline bool NewProbeScores(ObjectRegistry& registry, int64 expected,
                           Allocator& allocator) noexcept {
    auto probe =
        registry.NewObject<reflection_fixture::CallTarget>(registry.OwnerAccess(), ProbeType);
    if (!probe) {
        return FailWith("new", ErrorCodeName(probe.Error()));
    }

    return ScoreIs(registry, probe.Value().Handle(), expected, allocator);
}

} // namespace rocks::test::script_level_hooks
