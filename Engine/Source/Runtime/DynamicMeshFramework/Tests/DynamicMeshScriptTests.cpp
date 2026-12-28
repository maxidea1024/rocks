// Sparks가 부르는 편집 메시 함수의 시험이다(Docs/Design/DynamicMesh 6.6절). 확인은 Sparks가 하고,
// 여기서는 모두 했고 모두 맞았는지와 C++에서 본 결과를 확인한다.
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/Color.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <DynamicMeshFramework/DynamicMeshComponent.generated.h>
#include <DynamicMeshFramework/DynamicMeshComponent.h>
#include <DynamicMeshFramework/DynamicMeshFrameworkModule.h>
#include <Material/MaterialBase.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <PhysicsAssets/SimpleCollision.generated.h>
#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

using namespace rocks;

namespace dynamic_mesh_script_tests_file {
namespace {

using rocks::test::script_runtime::FailWith;
using rocks::test::script_runtime::NamedProgram;
using rocks::test::script_runtime::NamedTypeId;

constexpr double FrameSeconds = 1.0 / 60.0;
// 스크립트의 on Start가 돌고 끝나는 frame 수다.
constexpr int StartFrames = 2;
constexpr Guid RockId{0x5eed0001ull, 0x21ull};

// 편집 메시를 쓰는 Sparks에 보이는 것이다. 생성한 schema와 같고 쓰지 않는 멤버만 뺐다.
constexpr StringView Schema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "MaterialBase", "id": @{MaterialBase}, "kind": "asset" },
{ "name": "CollisionComplexity", "id": @{CollisionComplexity}, "kind": "enum", "cases": [ "Default", "SimpleAndComplex", "SimpleAsComplex", "ComplexAsSimple" ] },
{ "name": "DynamicMeshColorMode", "id": @{DynamicMeshColorMode}, "kind": "enum", "cases": [ "None", "VertexColors", "Groups", "Constant" ] },
{ "name": "DynamicMeshTangentMode", "id": @{DynamicMeshTangentMode}, "kind": "enum", "cases": [ "FromMesh", "Computed", "None" ] },
{ "name": "DynamicMeshVertexColorSpace", "id": @{DynamicMeshVertexColorSpace}, "kind": "enum", "cases": [ "Unchanged", "LinearToSrgb", "SrgbToLinear" ] },
{ "name": "DynamicMeshComponent", "id": @{DynamicMeshComponent}, "kind": "object", "base": "Component", "functions": [
  { "name": "FitMaterialSlots", "id": @{DynamicMeshComponent:FitMaterialSlots}, "returns": "Result<void>" },
  { "name": "Tangents", "id": @{DynamicMeshComponent:Tangents}, "returns": "DynamicMeshTangentMode", "pure": true },
  { "name": "SetTangents", "id": @{DynamicMeshComponent:SetTangents}, "parameters": [ { "name": "mode", "type": "DynamicMeshTangentMode" } ] },
  { "name": "UsesFlatShading", "id": @{DynamicMeshComponent:UsesFlatShading}, "returns": "bool", "pure": true },
  { "name": "SetFlatShading", "id": @{DynamicMeshComponent:SetFlatShading}, "parameters": [ { "name": "enabled", "type": "bool" } ] },
  { "name": "IsTwoSided", "id": @{DynamicMeshComponent:IsTwoSided}, "returns": "bool", "pure": true },
  { "name": "SetTwoSided", "id": @{DynamicMeshComponent:SetTwoSided}, "parameters": [ { "name": "enabled", "type": "bool" } ] },
  { "name": "ColorOverride", "id": @{DynamicMeshComponent:ColorOverride}, "returns": "DynamicMeshColorMode", "pure": true },
  { "name": "SetColorOverride", "id": @{DynamicMeshComponent:SetColorOverride}, "parameters": [ { "name": "mode", "type": "DynamicMeshColorMode" } ] },
  { "name": "ConstantColor", "id": @{DynamicMeshComponent:ScriptConstantColor}, "returns": "Color", "pure": true },
  { "name": "SetConstantColor", "id": @{DynamicMeshComponent:ScriptSetConstantColor}, "parameters": [ { "name": "color", "type": "Color" } ] },
  { "name": "VertexColorSpace", "id": @{DynamicMeshComponent:VertexColorSpace}, "returns": "DynamicMeshVertexColorSpace", "pure": true },
  { "name": "SetVertexColorSpace", "id": @{DynamicMeshComponent:SetVertexColorSpace}, "parameters": [ { "name": "space", "type": "DynamicMeshVertexColorSpace" } ] },
  { "name": "IsSecondaryVisible", "id": @{DynamicMeshComponent:IsSecondaryVisible}, "returns": "bool", "pure": true },
  { "name": "SetSecondaryVisible", "id": @{DynamicMeshComponent:SetSecondaryVisible}, "parameters": [ { "name": "visible", "type": "bool" } ] },
  { "name": "UsesComplexCollision", "id": @{DynamicMeshComponent:UsesComplexCollision}, "returns": "bool", "pure": true },
  { "name": "SetComplexCollision", "id": @{DynamicMeshComponent:SetComplexCollision}, "parameters": [ { "name": "enabled", "type": "bool" } ] },
  { "name": "Complexity", "id": @{DynamicMeshComponent:Complexity}, "returns": "CollisionComplexity", "pure": true },
  { "name": "SetCollisionComplexity", "id": @{DynamicMeshComponent:SetCollisionComplexity}, "parameters": [ { "name": "complexity", "type": "CollisionComplexity" } ] },
  { "name": "SetComplexAsSimpleCollision", "id": @{DynamicMeshComponent:SetComplexAsSimpleCollision}, "parameters": [ { "name": "enabled", "type": "bool" } ] },
  { "name": "ClearSimpleCollision", "id": @{DynamicMeshComponent:ClearSimpleCollision}, "returns": "Result<void>" },
  { "name": "DefersCollisionUpdates", "id": @{DynamicMeshComponent:DefersCollisionUpdates}, "returns": "bool", "pure": true },
  { "name": "SetDeferCollisionUpdates", "id": @{DynamicMeshComponent:SetDeferCollisionUpdates}, "parameters": [ { "name": "enabled", "type": "bool" } ] },
  { "name": "HoldCollisionUpdates", "id": @{DynamicMeshComponent:HoldCollisionUpdates}, "parameters": [ { "name": "hold", "type": "bool" } ] },
  { "name": "UpdateCollision", "id": @{DynamicMeshComponent:UpdateCollision} },
  { "name": "DisablesUvHitResults", "id": @{DynamicMeshComponent:DisablesUvHitResults}, "returns": "bool", "pure": true },
  { "name": "SetDisableUvHitResults", "id": @{DynamicMeshComponent:SetDisableUvHitResults}, "parameters": [ { "name": "disabled", "type": "bool" } ] },
  { "name": "TriangleFromCollisionFace", "id": @{DynamicMeshComponent:TriangleFromCollisionFace}, "parameters": [ { "name": "face", "type": "int32" } ], "returns": "int32", "pure": true },
  { "name": "ResetMesh", "id": @{DynamicMeshComponent:ResetMesh}, "returns": "Result<void>" },
  { "name": "ResetMeshToCube", "id": @{DynamicMeshComponent:ResetMeshToCube}, "returns": "Result<void>" },
  { "name": "IsMeshEmpty", "id": @{DynamicMeshComponent:IsMeshEmpty}, "returns": "bool", "pure": true },
  { "name": "MeshTriangleCount", "id": @{DynamicMeshComponent:MeshTriangleCount}, "returns": "int32", "pure": true },
  { "name": "ConfigureMaterials", "id": @{DynamicMeshComponent:ScriptConfigureMaterials}, "parameters": [ { "name": "materials", "type": "Array<Soft<MaterialBase>>" } ], "returns": "Result<void>" },
  { "name": "SetOverrideRenderMaterial", "id": @{DynamicMeshComponent:ScriptSetOverrideRenderMaterial}, "parameters": [ { "name": "material", "type": "Soft<MaterialBase>?" } ] },
  { "name": "SetSecondaryRenderMaterial", "id": @{DynamicMeshComponent:ScriptSetSecondaryRenderMaterial}, "parameters": [ { "name": "material", "type": "Soft<MaterialBase>?" } ] } ] }
] })";

constexpr StringView Text =
    R"spark(open class Checker : Actor {
    var Target: DynamicMeshComponent? = null;
    var Rock: Soft<MaterialBase>? = null;
    var Checks: int32 = 0;
    // 처음 틀린 확인의 번호다. 0이면 모두 맞았다.
    var Failed: int32 = 0;

    fn Expect(ok: bool) {
        Checks = Checks + 1;
        if (!ok && Failed == 0) {
            Failed = Checks;
        }
    }

    fn Near(value: float, expected: float): bool {
        return value > expected - 0.001 && value < expected + 0.001;
    }
}

class ShapeMaker : Checker {
    on Start() {
        let mesh = Target ?? return;
        Expect(mesh.IsMeshEmpty() && mesh.MeshTriangleCount() == 0);
        Expect(mesh.ResetMeshToCube().Error == null);
        Expect(!mesh.IsMeshEmpty() && mesh.MeshTriangleCount() == 12);
        Expect(mesh.ResetMesh().Error == null && mesh.IsMeshEmpty());
        Expect(mesh.ResetMeshToCube().Error == null);
    }
}

class Painter : Checker {
    on Start() {
        let mesh = Target ?? return;
        Expect(mesh.Tangents() == DynamicMeshTangentMode.FromMesh);
        mesh.SetTangents(DynamicMeshTangentMode.Computed);
        Expect(mesh.Tangents() == DynamicMeshTangentMode.Computed);
        mesh.SetFlatShading(true);
        mesh.SetTwoSided(true);
        Expect(mesh.UsesFlatShading() && mesh.IsTwoSided());
        mesh.SetColorOverride(DynamicMeshColorMode.Constant);
        mesh.SetVertexColorSpace(DynamicMeshVertexColorSpace.SrgbToLinear);
        Expect(mesh.ColorOverride() == DynamicMeshColorMode.Constant);
        Expect(mesh.VertexColorSpace() == DynamicMeshVertexColorSpace.SrgbToLinear);

        // 0.5는 128/255로 담긴다.
        mesh.SetConstantColor(Color(R: 1.0, G: 0.5, B: 0.0, A: 1.0));
        let color = mesh.ConstantColor();
        Expect(Near(color.R, 1.0) && Near(color.G, 0.50196) && Near(color.B, 0.0));

        mesh.SetSecondaryVisible(false);
        Expect(!mesh.IsSecondaryVisible());
        mesh.SetOverrideRenderMaterial(Rock);
        mesh.SetSecondaryRenderMaterial(Rock);
        mesh.SetSecondaryRenderMaterial(null);

        let material = Rock ?? return;
        _ = mesh.ResetMeshToCube();
        Expect(mesh.ConfigureMaterials([material, material, material]).Error == null);
    }
}

class Collider : Checker {
    on Start() {
        let mesh = Target ?? return;
        Expect(!mesh.UsesComplexCollision());
        Expect(mesh.Complexity() == CollisionComplexity.SimpleAsComplex);
        mesh.SetComplexAsSimpleCollision(true);
        Expect(mesh.UsesComplexCollision() && mesh.Complexity() == CollisionComplexity.ComplexAsSimple);
        mesh.SetComplexCollision(false);
        mesh.SetCollisionComplexity(CollisionComplexity.SimpleAndComplex);
        Expect(!mesh.UsesComplexCollision() && mesh.Complexity() == CollisionComplexity.SimpleAndComplex);
        mesh.SetDeferCollisionUpdates(true);
        mesh.HoldCollisionUpdates(true);
        mesh.UpdateCollision();
        Expect(mesh.DefersCollisionUpdates());
        Expect(mesh.ClearSimpleCollision().Error == null);
        Expect(mesh.TriangleFromCollisionFace(0) == -1);
        Expect(!mesh.DisablesUvHitResults());
        mesh.SetDisableUvHitResults(true);
        Expect(mesh.DisablesUvHitResults());
    }
}
)spark";

constexpr StringView Names[] = {"Checker",        "Checker.Target", "Checker.Rock",
                                "Checker.Checks", "Checker.Failed", "ShapeMaker",
                                "Painter",        "Collider"};

constexpr NamedProgram MeshProgram{Text, Names};

// 프로그램을 붙인 World와 편집 메시 하나다. 프로그램의 Actor는 필드 Target에 그 컴포넌트를,
// Rock에 머티리얼을 넣고 시작한다.
struct ScriptedMesh {
    ScriptedMesh() noexcept : types(allocator), modules(types, allocator), session(allocator) {
        ready = Prepare();
    }

    ~ScriptedMesh() {
        if (world) {
            CHECK(world->Shutdown());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world));
            }

            world.Reset();
        }

        CHECK(modules.Unregister());
    }

    ScriptedMesh(const ScriptedMesh&) = delete;
    ScriptedMesh& operator=(const ScriptedMesh&) = delete;

    // className의 Actor가 확인 checks개를 모두 하고 모두 맞았는지다.
    bool Passes(StringView className, int32 checks) noexcept {
        const auto made = world->SpawnActorDeferred(program.ClassId(className));
        if (!made || !SetFields(made.Value()) || !world->FinishSpawning(made.Value())) {
            return false;
        }

        for (int frame = 0; frame < StartFrames; ++frame) {
            if (!world->Tick(FrameSeconds)) {
                return false;
            }
        }

        const auto fieldIs = [&](StringView name, int64 expected) noexcept {
            return test::script_runtime::IntFieldIs(world->Objects(), world->Access(), allocator,
                                                    made.Value(), program.IdOf(name), expected);
        };
        return fieldIs("Checker.Failed", 0) && fieldIs("Checker.Checks", checks);
    }

    // World·session·타입보다 먼저 만들고 나중에 없앤다.
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamedProgram program = MeshProgram;
    test::script_runtime::Compiled compiled{allocator};
    ScriptSession session;
    UniquePtr<World> world;
    ObjectHandle component;
    bool ready = false;

private:
    bool Prepare() noexcept {
        if (!RegisterScriptWorldTypes(modules) || !RegisterDynamicMeshFrameworkTypes(modules)) {
            return FailWith("register", "types");
        }

        const NamedTypeId named[] = {
            {"CollisionComplexity", TypeIdOf<CollisionComplexity>()},
            {"DynamicMeshColorMode", TypeIdOf<DynamicMeshColorMode>()},
            {"DynamicMeshTangentMode", TypeIdOf<DynamicMeshTangentMode>()},
            {"DynamicMeshVertexColorSpace", TypeIdOf<DynamicMeshVertexColorSpace>()}};
        const sparks::BytecodeModule* const module = test::script_runtime::CompileProgram(
            types, allocator, compiled, program, Schema, named);
        StringBuilder<256> reason(allocator);
        if (module == nullptr || !session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        const WorldSubsystemType subsystems[] = {ScriptWorldSubsystem::Type()};
        WorldDesc desc;
        desc.name = "DynamicMeshScript";
        desc.context = {0x444d5343, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        desc.outerSubsystems = {&test::script_world::FindSession, &session};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize()) {
            return FailWith("world", "start");
        }

        world = Move(made.Value());
        if (!world->BeginPlay()) {
            return FailWith("world", "play");
        }

        const auto actor = world->SpawnActor<Actor>();
        const auto mesh = actor ? world->AddComponent<DynamicMeshComponent>(actor.Value())
                                : Result<ObjectHandle>::Failure(actor.Error());
        if (!mesh) {
            return FailWith("spawn", ErrorCodeName(mesh.Error()));
        }

        component = mesh.Value();
        return true;
    }

    bool SetFields(ObjectHandle actor) noexcept {
        FieldValue target(allocator);
        target.kind = ValueKind::WeakObjectReference;
        target.reference = component;
        FieldValue rock(allocator);
        rock.kind = ValueKind::SoftObjectReference;
        rock.guid = RockId;
        return test::script_runtime::SetFieldValue(world->Objects(), world->Access(), actor,
                                                   program.IdOf("Checker.Target"), target) &&
               test::script_runtime::SetFieldValue(world->Objects(), world->Access(), actor,
                                                   program.IdOf("Checker.Rock"), rock);
    }
};

} // namespace

TEST(DynamicMeshScript_MakesShapes) {
    ScriptedMesh scene;
    REQUIRE(scene.ready);
    CHECK(scene.Passes("ShapeMaker", 5));
    CHECK(scene.world->With<DynamicMeshComponent>(
        scene.component, [](DynamicMeshComponent& mesh) noexcept {
            CHECK(mesh.GetMesh().VertexCount() == 8 && mesh.GetMesh().IsClosed());
        }));
}

TEST(DynamicMeshScript_ChangesDrawingSettings) {
    ScriptedMesh scene;
    REQUIRE(scene.ready);
    CHECK(scene.Passes("Painter", 8));
    CHECK(scene.world->With<DynamicMeshComponent>(
        scene.component, [](DynamicMeshComponent& mesh) noexcept {
            CHECK(mesh.ConstantColor() == Color(255, 128, 0));
            REQUIRE(mesh.NumMaterials() == 3);
            const SoftObjectRef<MaterialBase>* const last = mesh.OverrideMaterial(2);
            CHECK(last != nullptr && last->asset.value == RockId);
        }));
}

TEST(DynamicMeshScript_ChangesCollisionSettings) {
    ScriptedMesh scene;
    REQUIRE(scene.ready);
    CHECK(scene.Passes("Collider", 9));
}

} // namespace dynamic_mesh_script_tests_file
