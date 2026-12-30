#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../ScriptRuntime/Tests/EngineSchemaTestSupport.h"
#include "../../ScriptWorld/Tests/ScriptWorldTestSupport.h"

#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Object/EditorScriptScope.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptRendering/ScriptRenderingBridge.h>
#include <ScriptTerrain/ScriptTerrainBridge.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <Terrain/Brushes/TerrainBrushLayer.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/Rendering/RenderTargetScene.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// Sparks 지형 brush의 시험이다(Docs/Design/Terrain 18.4절, 18.8절): 빌드가 만든 schema로 컴파일한
// `TerrainBrush` 파생을 편집 World에 놓고 에디터처럼 부른다. 렌더 연결은 없다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_terrain_bridge_tests_file {

namespace {

constexpr uint32 BrushSizeX = 9;
constexpr uint32 BrushSizeY = 5;
constexpr double BrushFrame = 1.0 / 60.0;

// 부른 것을 필드에 적는다. Mode가 1이면 그리다 0으로 나눈다.
constexpr StringView BrushProgram = R"(class Probe : TerrainBrush {
    var Mode: int = 0;
    var Side: int = 0;
    var Placed: int = 0;
    var InputWide: int = -1;
    var OutputHigh: int = -1;
    var Holes: int = 0;
    var Ticks: int = 0;
    var Empty: int = 0;
    var InputTarget: RenderTarget? = null;
    var OutputTarget: RenderTarget? = null;

    override fn ReceivePlaced(): Result<void> {
        Placed += 1;
    }

    override fn ReceiveInitialize(area: TerrainBrushArea): Result<void> {
        Side = int(area.SizeX);
    }

    override fn ReceiveRenderLayer(layer: TerrainBrushLayer): Result<void> {
        InputTarget = Input();
        OutputTarget = Output();
        InputWide = InputTarget?.Width() ?? -1;
        OutputHigh = OutputTarget?.Height() ?? -1;
        if (layer.Target == TerrainBrushTarget.Visibility) { Holes += 1; }
        if (Mode == 1) { Side = Math.Div(Side, Mode - 1); }
    }

    override fn ReceiveEditorTick(_: float32): Result<void> {
        Ticks += 1;
        InputTarget = Input();
        OutputTarget = Output();
        if (InputTarget == null && OutputTarget == null) { Empty += 1; }
        RequestUpdate();
    }
}
)";

constexpr StringView BrushNames[] = {
    "Probe",           "Probe.Mode",        "Probe.Side",        "Probe.Placed",
    "Probe.InputWide", "Probe.OutputHigh",  "Probe.Holes",       "Probe.Ticks",
    "Probe.Empty",     "Probe.InputTarget", "Probe.OutputTarget"};

constexpr NamedProgram BrushSource{.text = BrushProgram, .names = BrushNames};

// 프로그램이 쓰는 엔진 모듈의 선언이다.
constexpr StringView BrushSchemas[] = {"ScriptRuntime.sparkbind.json5",
                                       "Collision.sparkbind.json",
                                       "World.sparkbind.json",
                                       "ScriptWorld.sparkbind.json",
                                       "ScriptWorld.sparkbind.json5",
                                       "Texture.sparkbind.json",
                                       "Material.sparkbind.json",
                                       "AnimationGraph.sparkbind.json",
                                       "Animation.sparkbind.json",
                                       "VirtualTextureTypes.sparkbind.json",
                                       "WorldIntegration.sparkbind.json",
                                       "Terrain.sparkbind.json",
                                       "ScriptRendering.sparkbind.json5",
                                       "ScriptTerrain.sparkbind.json5"};

// 편집 World와 session, bridge 한 벌이다. 소멸은 World 끝내기 → session → 타입 순이다.
struct BrushFixture {
    // withRendering이 거짓이면 렌더링 bridge를 넣지 않는다.
    explicit BrushFixture(bool withRendering = true) noexcept
        : types(allocator), modules(types, allocator), names(allocator), compiled(allocator),
          assets(nullptr), rendering(assets), terrain(rendering), session(allocator) {
        ready = Prepare(withRendering);
    }

    ~BrushFixture() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world, ScriptWorldEnd::Travel).IsOk());
            }

            world.Reset();
        }

        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    bool Prepare(bool withRendering) noexcept {
        if (!names.Initialize() || !RegisterWorldTypes(modules) ||
            !RegisterScriptWorldTypes(modules) || !RegisterWorldIntegrationTypes(modules) ||
            !RegisterTerrainTypes(modules)) {
            return FailWith("register", "types");
        }

        for (const StringView file : BrushSchemas) {
            if (!rocks::test::script_runtime::detail::AddSchemaFile(allocator, compiled, file)) {
                return false;
            }
        }

        const sparks::BytecodeModule* const module =
            CompileNamed(allocator, compiled, BrushSource, StringView());
        StringBuilder<256> reason(allocator);
        if (module == nullptr || !session.AddExtension(assets.Extension()) ||
            (withRendering && !session.AddExtension(rendering.Extension())) ||
            !session.AddExtension(terrain.Extension()) || !session.AddModule(*module, reason)) {
            return FailWith("session", reason.View());
        }

        const WorldSubsystemType subsystems[] = {ScriptWorldSubsystem::Type(),
                                                 RenderSceneSubsystem::Type(),
                                                 TerrainWorldSubsystem::Type()};
        WorldDesc desc;
        desc.name = "ScriptTerrain";
        desc.context = {0x53545242ull, 1};
        desc.kind = WorldKind::Editor;
        desc.timeStep = {BrushFrame, 0.25, 8};
        desc.subsystems = subsystems;
        desc.objects.names = &names;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        return world->Initialize().IsOk() || FailWith("world", "Initialize");
    }

    RenderTargetScene& Targets() noexcept {
        return world->GetSubsystem<RenderSceneSubsystem>()->RenderTargets();
    }

    // 높이 한 장의 render target이다. 사용자는 이 시험 하나다.
    RenderTargetRef MakeTarget() noexcept {
        RenderTargetTextureDesc desc;
        desc.sizeX = BrushSizeX;
        desc.sizeY = BrushSizeY;
        desc.format = RenderTargetTextureFormat::R32Float;
        auto made = Targets().Create(desc);
        CHECK(made);
        return made ? RenderTargetRef(made.Value()) : RenderTargetRef{};
    }

    ObjectHandle Spawn() noexcept {
        auto spawned = world->SpawnActor(BrushSource.ClassId("Probe"));
        CHECK(spawned);
        return spawned ? spawned.Value() : ObjectHandle{};
    }

    int64 Read(ObjectHandle brush, StringView field) noexcept {
        const PathStep step{BrushSource.IdOf(field)};
        FieldValue value(allocator);
        CHECK((PathRead(world->Objects(), world->Access(), brush,
                        PropertyPath{Span<const PathStep>(&step, 1)}, value)));
        return value.signedInteger;
    }

    void Write(ObjectHandle brush, StringView field, int64 number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int64;
        value.signedInteger = number;
        CHECK(SetFieldValue(world->Objects(), world->Access(), brush, BrushSource.IdOf(field),
                            value));
    }

    // brush의 그리기를 부른다. 오류를 돌려준다.
    ErrorCode Render(ObjectHandle brush, TerrainBrushTarget target, const RenderTargetRef& input,
                     const RenderTargetRef& output) noexcept {
        TerrainBrushLayer layer(TerrainAllocator());
        layer.area.sizeX = static_cast<int32>(BrushSizeX);
        layer.area.sizeY = static_cast<int32>(BrushSizeY);
        layer.target = target;
        ErrorCode error = ErrorCode::None;
        CHECK(world->With<TerrainBrush>(brush, [&](TerrainBrush& value) noexcept {
            auto rendered = value.CallRenderLayer(layer, input, output);
            error = rendered ? ErrorCode::None : rendered.Error();
            CHECK(value.InputTarget().IsNull() && value.OutputTarget().IsNull());
        }));
        return error;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    Compiled compiled;
    ScriptAssetBridge assets;
    ScriptRenderingBridge rendering;
    ScriptTerrainBridge terrain;
    ScriptSession session;
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace

// 재정의한 함수가 편집 호출 구간 안에서 불리고, Input과 Output은 그리는 동안의 render target이다.
// 스크립트의 필드는 부름이 끝난 뒤에도 render target의 사용자다.
TEST(ScriptTerrain_BrushReadsTargetsWhileRendering) {
    Logs logs;
    BrushFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.session.BoundWorld() == fixture.world.Get());
    const ObjectHandle brush = fixture.Spawn();
    REQUIRE(!brush.IsNull());
    const RenderTargetRef input = fixture.MakeTarget();
    const RenderTargetRef output = fixture.MakeTarget();
    {
        EditorScriptScope scripts(fixture.world->Objects());
        TerrainBrushArea area;
        area.sizeX = static_cast<int32>(BrushSizeX);
        area.sizeY = static_cast<int32>(BrushSizeY);
        CHECK(fixture.world->With<TerrainBrush>(brush, [&](TerrainBrush& value) noexcept {
            CHECK(value.CallPlaced());
            CHECK(value.CallInitialize(area));
        }));
        CHECK(fixture.Render(brush, TerrainBrushTarget::Height, input, output) == ErrorCode::None);
        CHECK(fixture.Render(brush, TerrainBrushTarget::Visibility, input, output) ==
              ErrorCode::None);
    }

    CHECK(fixture.Read(brush, "Probe.Placed") == 1);
    CHECK(fixture.Read(brush, "Probe.Side") == BrushSizeX);
    CHECK(fixture.Read(brush, "Probe.InputWide") == BrushSizeX);
    CHECK(fixture.Read(brush, "Probe.OutputHigh") == BrushSizeY);
    CHECK(fixture.Read(brush, "Probe.Holes") == 1);
    CHECK(fixture.rendering.RenderTargetCount() == 2);
    // 에디터가 놓아도 필드가 쥔 동안 산다.
    CHECK(fixture.Targets().Release(input));
    CHECK(fixture.Targets().FindShape(input));
    CHECK(logs.Warnings() == 0);
    CHECK(fixture.Targets().Release(output));
}

// 그리는 동안이 아니면 둘 다 null이고 Warning이 남는다. RequestUpdate는 세어진다.
TEST(ScriptTerrain_TargetsAreNullOutsideRendering) {
    Logs logs;
    BrushFixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle brush = fixture.Spawn();
    REQUIRE(!brush.IsNull());
    const RenderTargetRef input = fixture.MakeTarget();
    const RenderTargetRef output = fixture.MakeTarget();
    EditorScriptScope scripts(fixture.world->Objects());
    CHECK(fixture.Render(brush, TerrainBrushTarget::Height, input, output) == ErrorCode::None);
    CHECK(fixture.world->With<TerrainBrush>(brush, [](TerrainBrush& value) noexcept {
        const uint32 before = value.UpdateRequests();
        CHECK(value.CallEditorTick(0.25));
        CHECK(value.UpdateRequests() == before + 1);
    }));
    CHECK(fixture.Read(brush, "Probe.Ticks") == 1);
    CHECK(fixture.Read(brush, "Probe.Empty") == 1);
    CHECK(fixture.rendering.RenderTargetCount() == 0);
    CHECK(logs.Errors() == 0 && logs.Warnings() == 2);
    CHECK(logs.Contains("'TerrainBrush.Input' gave null"));
    CHECK(logs.Contains("'TerrainBrush.Output' gave null"));
    CHECK(fixture.Targets().Release(input));
    CHECK(fixture.Targets().Release(output));
}

// 그리다 fault가 나면 그 부름이 실패한다. 고친 뒤에는 다시 된다.
TEST(ScriptTerrain_FaultFailsTheCall) {
    Logs logs;
    BrushFixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle brush = fixture.Spawn();
    REQUIRE(!brush.IsNull());
    const RenderTargetRef input = fixture.MakeTarget();
    const RenderTargetRef output = fixture.MakeTarget();
    EditorScriptScope scripts(fixture.world->Objects());
    fixture.Write(brush, "Probe.Mode", 1);
    CHECK(fixture.Render(brush, TerrainBrushTarget::Height, input, output) ==
          ErrorCode::DependencyFailed);
    CHECK(fixture.session.Runtime()->Session().Faults().Size() == 1);
    fixture.Write(brush, "Probe.Mode", 0);
    CHECK(fixture.Render(brush, TerrainBrushTarget::Height, input, output) == ErrorCode::None);
    CHECK(fixture.Targets().Release(input));
    CHECK(fixture.Targets().Release(output));
}

// 편집 호출 구간 밖에서는 Sparks가 돌지 않는다. fault가 난 것과 같은 실패다.
TEST(ScriptTerrain_BrushNeedsEditorScope) {
    BrushFixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle brush = fixture.Spawn();
    REQUIRE(!brush.IsNull());
    CHECK(
        (fixture.Render(brush, TerrainBrushTarget::Height, {}, {}) == ErrorCode::DependencyFailed));
}

// 렌더링 bridge가 먼저 없으면 편집 World는 스크립트 없이 열리고 까닭이 남는다.
TEST(ScriptTerrain_NeedsRenderingBridge) {
    Logs logs;
    BrushFixture fixture(false);
    REQUIRE(fixture.ready);
    CHECK(fixture.session.BoundWorld() == nullptr);
    CHECK(logs.Contains("needs the script rendering bridge installed first"));
}

} // namespace script_terrain_bridge_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
