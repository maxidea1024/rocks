#pragma once

// Sparks가 절차 메시를 쓰는 시험의 환경이다(Docs/Design/DynamicMesh 4.5절): 프로그램 하나를 붙인,
// 물리가 있는 World와 절차 메시 컴포넌트 하나.
#include "WarningCounter.h"

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace procedural_mesh_script_test_support {

using namespace rocks;
using rocks::test::script_runtime::NamedProgram;

// ProceduralMeshSystem이 남긴 실패 Warning을 센다.
struct SystemWarnings {
    SystemWarnings() noexcept;

    static LogSystemConfig Config() noexcept;
    // 지금까지의 실패 Warning 수다.
    uint32 Count() noexcept;

    procedural_mesh_test_support::WarningCounter counter{"'ProceduralMeshSystem."};
    SystemAllocator allocator;
    LogSystem logs;
    LogInstallScope installed;
    bool ready = false;
};

// 프로그램을 붙인 World다. mesh Actor에 빈 절차 메시(component)와 메시가 없는 정적 메시
// 컴포넌트(staticMesh)가 있다. 프로그램의 클래스는 "Checker"의 파생이고, 그 필드 Target에
// component를 넣고 시작한다. program은 이 객체보다 오래 산다.
//
// 사용 예:
//   ScriptedMesh scene(MeshProgram);
//   REQUIRE(scene.ready);
//   CHECK(scene.Passes("SectionMaker", 14));
struct ScriptedMesh {
    explicit ScriptedMesh(const NamedProgram& used) noexcept;
    ~ScriptedMesh();

    ScriptedMesh(const ScriptedMesh&) = delete;
    ScriptedMesh& operator=(const ScriptedMesh&) = delete;

    // className의 Actor를 fill(actor)로 채운 뒤 시작하고, on Start가 끝날 때까지 돌린다. 실패하면
    // null이다.
    template <class Fill>
    ObjectHandle Run(StringView className, Fill&& fill) noexcept {
        const auto made = world->SpawnActorDeferred(program.ClassId(className));
        if (!made || !SetObject(made.Value(), "Checker.Target", component) || !fill(made.Value()) ||
            !world->FinishSpawning(made.Value()) || !RunFrames()) {
            return {};
        }

        return made.Value();
    }

    // actor가 확인 checks개를 모두 하고 모두 맞았는지다.
    bool Passed(ObjectHandle actor, int32 checks) noexcept;
    bool Passes(StringView className, int32 checks) noexcept;

    // object의 필드 name("클래스.필드")을 쓰고 읽는다.
    bool SetObject(ObjectHandle object, StringView name, ObjectHandle target) noexcept;
    bool SetSoft(ObjectHandle object, StringView name, const Guid& asset) noexcept;
    bool ReadObject(ObjectHandle object, StringView name, ObjectHandle& out) noexcept;

    // World·session·타입보다 먼저 만들고 나중에 없앤다.
    SystemWarnings warnings;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamedProgram program;
    test::script_runtime::Compiled compiled;
    ScriptSession session;
    UniquePtr<World> world;
    ObjectHandle component;
    ObjectHandle staticMesh;
    bool ready = false;

private:
    bool Prepare() noexcept;
    bool RunFrames() noexcept;
};

} // namespace procedural_mesh_script_test_support
