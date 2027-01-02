#include "../../ScriptRuntime/Tests/ScriptRuntimeTestSupport.h"
#include "../../ScriptWorld/Tests/ScriptWorldTestSupport.h"
#include "../../WorldIntegration/Tests/RuntimeMaterialTestSupport.h"
#include "../../WorldIntegration/Tests/TextureRenderCacheRig.h"

#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <MaterialSchema/ScalarCollectionParameter.h>
#include <MaterialSchema/VectorCollectionParameter.h>
#include <Object/PropertyPath.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptRendering/ScriptRenderingBridge.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptRenderingSystem.generated.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldContext.generated.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <Texture/Texture.generated.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/World.h>
#include <WorldIntegration/Materials/ParameterCollectionSubsystem.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>
#include <WorldIntegration/Rendering/RenderTargetScene.h>

// Sparks 렌더링 bridge 시험이다(Docs/Design/RenderTargetTexture 13.5절): 쿠킹한 패키지 넷
// (`/Game/P1` render target 32×16, `/Game/P2` 머티리얼, `/Game/P3` 텍스처, `/Game/P4` 컬렉션)을
// 올린 AssetManager와 텍스처 캐시, 가짜 렌더 자원의 장면 연결, 게임 World에서 스크립트 component가
// `World.Rendering`을 부른다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
using rocks::asset_test::FixedId;
using rocks::test::render_scene_test_support::SceneRig;
using rocks::test::render_scene_test_support::SceneRigSubsystemCount;
using rocks::test::runtime_material_test_support::ParentMaterial;
using rocks::texture_cache_test::RenderTargetNode;
using rocks::texture_cache_test::TextureNode;
using rocks::texture_cache_test::TextureRenderCacheRig;

namespace script_rendering_tests_file {

namespace {

constexpr uint64 TargetPackage = 1;
constexpr uint64 MaterialPackage = 2;
constexpr uint64 TexturePackage = 3;
constexpr uint64 CollectionPackage = 4;
// 스크립트가 처음 쥔 값(첫 칸, 첫 세대)의 host 값 번호다(ScriptRenderingBridge의 HoldSlotBits).
constexpr uint64 FirstHold = uint64(1) << 16;
constexpr uint32 AssetWidth = 32;
constexpr uint32 AssetHeight = 16;
constexpr double RenderingFrameSeconds = 1.0 / 60.0;
constexpr uint32 FormatCount = static_cast<uint32>(RenderTargetTextureFormat::R32Uint) + 1;

// `World.Rendering`은 ScriptRenderingSystem(문맥 필드 `rendering`)이고, 함수와 유지 자원은
// ScriptRendering.sparkbind.json5의 ID다.
constexpr StringView RenderingSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object" },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "MaterialBase", "id": @{MaterialBase}, "kind": "asset" },
{ "name": "Texture", "id": @{Texture}, "kind": "asset" },
{ "name": "ParameterCollection", "id": @{ParameterCollection}, "kind": "asset" },
{ "name": "RenderTargetTexture2D", "id": @{RenderTargetTexture2D}, "kind": "asset", "base": "Texture" },
{ "name": "RenderTargetTextureFormat", "id": @{RenderTargetTextureFormat}, "kind": "enum", "cases": [ "R8", "RG8", "RGBA8", "RGBA8Srgb", "R16Float", "RG16Float", "RGBA16Float", "R32Float", "RG32Float", "RGBA32Float", "RGB10A2", "R32Sint", "R32Uint" ] },
{ "name": "RenderTarget", "id": "0000000053524e440000005254475401", "kind": "object", "held": true, "functions": [
  { "name": "Width", "id": "0000000053524e440000005744544801", "returns": "int", "pure": true },
  { "name": "Height", "id": "0000000053524e440000004847485401", "returns": "int", "pure": true },
  { "name": "IsReady", "id": "0000000053524e440000004952445901", "returns": "bool", "pure": true },
  { "name": "Resize", "id": "0000000053524e440000005253495a01", "parameters": [ { "name": "width", "type": "int" }, { "name": "height", "type": "int" } ] },
  { "name": "Clear", "id": "0000000053524e44000000434c455201", "parameters": [ { "name": "color", "type": "Color" } ] },
  { "name": "Draw", "id": "0000000053524e440000004452415701", "parameters": [ { "name": "material", "type": "DynamicMaterial?" } ] } ] },
{ "name": "DynamicMaterial", "id": "0000000053524e44000000444d415401", "kind": "object", "held": true, "functions": [
  { "name": "SetScalar", "id": "0000000053524e440000005353434c01", "parameters": [ { "name": "name", "type": "string" }, { "name": "value", "type": "float" } ] },
  { "name": "SetVector", "id": "0000000053524e440000005356454301", "parameters": [ { "name": "name", "type": "string" }, { "name": "value", "type": "Color" } ] },
  { "name": "SetTexture", "id": "0000000053524e440000005354455801", "parameters": [ { "name": "name", "type": "string" }, { "name": "texture", "type": "Texture" } ] },
  { "name": "SetRenderTarget", "id": "0000000053524e440000005354475401", "parameters": [ { "name": "name", "type": "string" }, { "name": "target", "type": "RenderTarget?" } ] } ] },
{ "name": "RenderingSystem", "id": @{RenderingSystem}, "kind": "object", "functions": [
  { "name": "CreateRenderTarget", "id": "0000000053524e440000004352455401", "parameters": [ { "name": "width", "type": "int" }, { "name": "height", "type": "int" }, { "name": "format", "type": "RenderTargetTextureFormat" } ], "returns": "RenderTarget?", "effects": [ "acquire" ] },
  { "name": "OpenRenderTarget", "id": "0000000053524e440000004f50454e01", "parameters": [ { "name": "asset", "type": "RenderTargetTexture2D" } ], "returns": "RenderTarget?", "effects": [ "acquire" ] },
  { "name": "CreateMaterial", "id": "0000000053524e44000000434d415401", "parameters": [ { "name": "parent", "type": "MaterialBase" } ], "returns": "DynamicMaterial?", "effects": [ "acquire" ] },
  { "name": "SetCollectionScalar", "id": "0000000053524e440000005343534c01", "parameters": [ { "name": "collection", "type": "ParameterCollection" }, { "name": "name", "type": "string" }, { "name": "value", "type": "float" } ] },
  { "name": "SetCollectionVector", "id": "0000000053524e440000005343564301", "parameters": [ { "name": "collection", "type": "ParameterCollection" }, { "name": "name", "type": "string" }, { "name": "value", "type": "Color" } ] },
  { "name": "GetCollectionScalar", "id": "0000000053524e440000004743534c01", "parameters": [ { "name": "collection", "type": "ParameterCollection" }, { "name": "name", "type": "string" } ], "returns": "float?" },
  { "name": "GetCollectionVector", "id": "0000000053524e440000004743564301", "parameters": [ { "name": "collection", "type": "ParameterCollection" }, { "name": "name", "type": "string" } ], "returns": "Color?" },
  { "name": "ResetCollection", "id": "0000000053524e4400000052434f4c01", "parameters": [ { "name": "collection", "type": "ParameterCollection" } ] },
  { "name": "IsCollectionReady", "id": "0000000053524e440000004943525901", "parameters": [ { "name": "collection", "type": "ParameterCollection" } ], "returns": "bool" } ] },
{ "name": "World", "id": @{World}, "kind": "object", "fields": [
  { "name": "Rendering", "computed": true, "getter": @{World:Rendering}, "type": "RenderingSystem", "access": "read" } ], "events": [
  { "name": "GameStarted", "id": @{World.gameStarted} } ] }
] })";

// Painter는 Enable에서 render target(Open이 1이면 에셋을 연다)과 머티리얼을 얻고, Tick마다 Act가
// 가리키는 일을 한 번 한 뒤 크기와 준비를 적는다. component는 붙으면서 바로 켜지므로 Open의 처음
// 값은 아무것도 얻지 않는 -1이다. Open이 2면 에셋을 연 자리에서 바로 지우고 그린다.
constexpr StringView RenderingProgram = R"(class Painter : ScriptableComponent {
    var Asked: int = 8;
    var Pixels: int = 6;
    var Open: int = -1;
    var Act: int = 0;
    var Wide: int = -1;
    var High: int = -1;
    var Ready: int = -1;
    var Target: RenderTarget? = null;
    var Paint: DynamicMaterial? = null;
    var NoTarget: RenderTarget? = null;
    var NoPaint: DynamicMaterial? = null;

    fn FormatAt(index: int): RenderTargetTextureFormat {
        if (index == 0) { return RenderTargetTextureFormat.R8; }
        if (index == 1) { return RenderTargetTextureFormat.RG8; }
        if (index == 2) { return RenderTargetTextureFormat.RGBA8; }
        if (index == 3) { return RenderTargetTextureFormat.RGBA8Srgb; }
        if (index == 4) { return RenderTargetTextureFormat.R16Float; }
        if (index == 5) { return RenderTargetTextureFormat.RG16Float; }
        if (index == 6) { return RenderTargetTextureFormat.RGBA16Float; }
        if (index == 7) { return RenderTargetTextureFormat.R32Float; }
        if (index == 8) { return RenderTargetTextureFormat.RG32Float; }
        if (index == 9) { return RenderTargetTextureFormat.RGBA32Float; }
        if (index == 10) { return RenderTargetTextureFormat.RGB10A2; }
        if (index == 11) { return RenderTargetTextureFormat.R32Sint; }
        return RenderTargetTextureFormat.R32Uint;
    }

    on Enable() {
        if (Open < 0) { return; }
        if (Open >= 1) {
            Target = World.Rendering.OpenRenderTarget(Asset("/Game/P1"));
        } else {
            Target = World.Rendering.CreateRenderTarget(Asked, 4, FormatAt(Pixels));
        }

        Paint = World.Rendering.CreateMaterial(Asset("/Game/P2"));
        if (Open == 2) {
            Target?.Clear(Color(R: 0.0, G: 1.0, B: 0.0, A: 1.0));
            Target?.Draw(Paint);
        }
    }

    on Tick() {
        if (Act == 1) { Target?.Clear(Color(R: 1.0, G: 0.5, B: 0.25, A: 1.0)); }
        if (Act == 2) {
            Paint?.SetScalar("Wetness", 0.75);
            Target?.Draw(Paint);
        }
        if (Act == 3) { Target?.Resize(16, 12); }
        if (Act == 4) { Target?.Resize(16, 0); }
        if (Act == 5) { Target?.Draw(NoPaint); }
        if (Act == 6) { Paint?.SetScalar("NoSuchParameter", 1.0); }
        if (Act == 7) { Paint?.SetScalar("Tint", 1.0); }
        if (Act == 8) {
            Paint?.SetVector("Tint", Color(R: 0.25, G: 0.5, B: 0.75, A: 1.0));
            Paint?.SetTexture("Weights", Asset("/Game/P3"));
        }
        if (Act == 9) { Paint?.SetRenderTarget("Weights", Target); }
        if (Act == 10) { Target = null; }
        if (Act == 11) { Paint = null; }
        if (Act == 12) { Paint?.SetRenderTarget("Weights", NoTarget); }
        if (Act == 13) { Paint?.SetScalar("", 1.0); }
        if (Act == 14) { Target?.Resize(16384, 4); }
        if (Act == 15) { Target?.Resize(16385, 4); }
        if (Act == 16) { Target?.Resize(4294967304, 4); }
        if (Act == 17) { Target?.Resize(-8, 4); }
        Act = 0;
        Wide = Target?.Width() ?? -1;
        High = Target?.Height() ?? -1;
        Ready = 0;
        if (Target?.IsReady() ?? false) { Ready = 1; }
    }
}

class Weather : ScriptableComponent {
    var Change: int = 0;
    var Fog: int = 0;
    var Green: int = 0;
    var Loaded: int = -1;

    on Tick() {
        let sky: ParameterCollection = Asset("/Game/P4");
        if (Change == 1) {
            World.Rendering.SetCollectionScalar(sky, "Fog", 0.5);
            World.Rendering.SetCollectionVector(sky, "Tint", Color(R: 0.25, G: 0.75, B: 0.5, A: 1.0));
        }
        if (Change == 2) { World.Rendering.ResetCollection(sky); }
        if (Change == 3) { World.Rendering.SetCollectionScalar(sky, "NoSuchParameter", 1.0); }
        if (Change == 4) { World.Rendering.SetCollectionScalar(sky, "Tint", 1.0); }
        if (Change == 5) { World.Rendering.SetCollectionScalar(sky, "", 1.0); }
        if (Change == 6) { _ = World.Rendering.GetCollectionScalar(sky, "NoSuchParameter"); }
        if (Change == 7) { _ = World.Rendering.GetCollectionVector(sky, "Fog"); }
        Change = 0;
        Fog = Math.RoundToInt((World.Rendering.GetCollectionScalar(sky, "Fog") ?? -1.0) * 100.0);
        let none = Color(R: 0.0, G: -1.0, B: 0.0, A: 0.0);
        let tint = World.Rendering.GetCollectionVector(sky, "Tint") ?? none;
        Green = Math.RoundToInt(tint.G * 100.0);
        Loaded = 0;
        if (World.Rendering.IsCollectionReady(sky)) { Loaded = 1; }
    }
}
)";

// Painter.Act의 값이다.
enum class Act : int64 {
    Clear = 1,
    Draw,
    Resize,
    ResizeToZero,
    DrawNull,
    SetMissing,
    SetWrongType,
    SetVectorAndTexture,
    SetTarget,
    DropTarget,
    DropMaterial,
    SetNullTarget,
    SetUnnamed,
    ResizeToLimit,
    ResizePastLimit,
    ResizePast32Bits,
    ResizeNegative
};

constexpr TypeId PainterType{0, 0xd01};
constexpr Guid PainterAskedId{0, 0xd11};
constexpr Guid PainterFormatId{0, 0xd12};
constexpr Guid PainterOpenId{0, 0xd13};
constexpr Guid PainterActId{0, 0xd14};
constexpr Guid PainterWideId{0, 0xd15};
constexpr Guid PainterHighId{0, 0xd16};
constexpr Guid PainterReadyId{0, 0xd1b};

// Weather.Change의 값이다.
enum class Change : int64 {
    Set = 1,
    Reset,
    SetMissing,
    SetWrongType,
    SetUnnamed,
    GetMissing,
    GetWrongType
};

constexpr TypeId WeatherType{0, 0xd02};
constexpr Guid WeatherChangeId{0, 0xd21};
constexpr Guid WeatherFogId{0, 0xd22};
constexpr Guid WeatherGreenId{0, 0xd23};
constexpr Guid WeatherLoadedId{0, 0xd24};

// 컬렉션의 기본값과 스크립트가 정하는 값이다(Weather는 100배 한 정수로 적는다). 없으면 -100이다.
constexpr float DefaultFog = 0.25f;
constexpr LinearColor DefaultTint(0.0f, 0.5f, 0.0f, 1.0f);
constexpr int64 DefaultFogPercent = 25;
constexpr int64 DefaultGreenPercent = 50;
constexpr int64 ChangedFogPercent = 50;
constexpr int64 ChangedGreenPercent = 75;
constexpr int64 NoValuePercent = -100;

// Painter.Open의 값이다.
enum class Source : int64 {
    Create = 0,
    OpenAsset,
    OpenAssetAndDraw
};

constexpr StringView RenderingManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Painter", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Painter.Asked", "id": "00000000000000000000000000000d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Painter.Pixels", "id": "00000000000000000000000000000d12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Painter.Open", "id": "00000000000000000000000000000d13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Painter.Act", "id": "00000000000000000000000000000d14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Painter.Wide", "id": "00000000000000000000000000000d15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Painter.High", "id": "00000000000000000000000000000d16", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Painter.Target", "id": "00000000000000000000000000000d17", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Painter.Paint", "id": "00000000000000000000000000000d18", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Painter.NoTarget", "id": "00000000000000000000000000000d19", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Painter.NoPaint", "id": "00000000000000000000000000000d1a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Painter.Ready", "id": "00000000000000000000000000000d1b", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Weather", "id": "00000000000000000000000000000d02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Weather.Change", "id": "00000000000000000000000000000d21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Weather.Fog", "id": "00000000000000000000000000000d22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Weather.Green", "id": "00000000000000000000000000000d23", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Weather.Loaded", "id": "00000000000000000000000000000d24", "aliases": [], "retired": false }
] })json";

// 쿠킹 에셋 셋, 텍스처 캐시, 장면 연결, 스크립트 session과 게임 World 한 벌이다.
struct RenderingScene {
    ~RenderingScene() {
        EndWorld();
        CHECK(session.Close().IsOk());
        rendering.Reset();
        assets.Reset();
    }

    // 에셋을 쿠킹해 올리고 모듈을 컴파일해 session에 더한다. withAssets가 거짓이면 에셋 bridge를
    // 더하지 않는다.
    // hasCollectionFile이 거짓이면 `/Game/P4`는 쿠킹 목록에만 있고 파일이 없다. 목록에도 없는
    // 경로는 session을 묶을 때 거절되므로(에셋 literal) 부를 때까지 가지 않는다.
    bool Prepare(bool withAssets = true, bool hasCollectionFile = true) noexcept {
        RenderTargetNode target;
        target.id = TargetPackage;
        target.sizeX = AssetWidth;
        target.sizeY = AssetHeight;
        TextureNode texture;
        texture.id = TexturePackage;
        asset_test::TestBulkSource bulk;
        if (!parent.ready || !textures.ready || !rig.registered ||
            !RegisterWorldIntegrationTypes(textures.modules) ||
            !RegisterScriptWorldTypes(rig.modules) || !textures.AddRenderTarget(target) ||
            !textures.AddAsset<Material>(MaterialPackage, bulk,
                                         [](Material&) noexcept { return true; }) ||
            !textures.AddTexture(texture) || !AddCollection() || !textures.Start()) {
            return FailWith("rig", "cooked packages");
        }

        // 컬렉션은 마지막에 더한 패키지다.
        auto* const collectionFile = textures.io.FindFile(textures.paths.Last().View());
        if (collectionFile == nullptr) {
            return FailWith("rig", "collection file");
        }

        if (!hasCollectionFile) {
            collectionFile->completeError = ErrorCode::NotFound;
        }

        parent.Install(rig.resources);
        rig.resources.Ensure(FixedId(MaterialPackage)).state = MaterialRenderState::Ready;
        rig.resources.targetCache = textures.cache.Get();
        auto assetsMade = UniquePtr<ScriptAssetBridge>::TryMake(allocator, textures.manager.Get());
        if (!assetsMade) {
            return FailWith("bridge", "allocation");
        }

        assets = Move(assetsMade.Value());
        auto renderingMade = UniquePtr<ScriptRenderingBridge>::TryMake(allocator, *assets);
        if (!renderingMade) {
            return FailWith("bridge", "allocation");
        }

        rendering = Move(renderingMade.Value());
        const NamedTypeId named[] = {
            {"RenderingSystem", TypeIdOf<ScriptRenderingSystem>()},
            {"MaterialBase", TypeIdOf<MaterialBase>()},
            {"Texture", TypeIdOf<Texture>()},
            {"ParameterCollection", TypeIdOf<ParameterCollection>()},
            {"RenderTargetTexture2D", TypeIdOf<RenderTargetTexture2D>()},
            {"RenderTargetTextureFormat", GeneratedType<RenderTargetTextureFormat>::Id()}};
        if (!ExpandSchema(rig.types, named, RenderingSchema, schema)) {
            return FailWith("schema", schema.View());
        }

        const sparks::BytecodeModule* const module =
            compiled.Build(schema.View(), RenderingProgram, "Main.spark", RenderingManifest,
                           R"({ name: "Game", sparks: 1, profile: "full" })");
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if ((withAssets && !session.AddExtension(assets->Extension())) ||
            !session.AddExtension(rendering->Extension())) {
            return FailWith("extension", "bridges");
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    // 파라미터가 둘인 컬렉션을 쿠킹한다.
    bool AddCollection() noexcept {
        auto fog = textures.names.TryIntern("Fog");
        auto tint = textures.names.TryIntern("Tint");
        asset_test::TestBulkSource bulk;
        return fog && tint &&
               textures.AddAsset<ParameterCollection>(
                   CollectionPackage, bulk, [&](ParameterCollection& value) noexcept {
                       material::ScalarCollectionParameter scalar;
                       scalar.id = Guid{CollectionPackage, 1};
                       scalar.name = fog.Value();
                       scalar.defaultValue = DefaultFog;
                       material::VectorCollectionParameter vector;
                       vector.id = Guid{CollectionPackage, 2};
                       vector.name = tint.Value();
                       vector.defaultValue = DefaultTint;
                       return value.scalars.TryPushBack(scalar).IsOk() &&
                              value.vectors.TryPushBack(vector).IsOk();
                   });
    }

    // 컬렉션을 쓰는 World를 만들고 Weather를 붙인다. 컬렉션의 이름은 에셋의 pool에 있으므로 World도
    // 그 pool을 쓴다. readable이 거짓이면 컬렉션을 읽을 곳이 없다.
    bool MakeWeatherWorld(bool connected, bool readable = true) noexcept {
        usesAssetNames = true;
        if (!MakeWorld(connected) || (readable && !Collections().BindManager(*textures.manager))) {
            return FailWith("world", "collections");
        }

        auto spawned = rig.world->SpawnActor<Actor>();
        if (!spawned) {
            return false;
        }

        auto added = rig.world->AddComponent(spawned.Value(), WeatherType);
        if (!added) {
            return false;
        }

        painter = added.Value();
        return true;
    }

    ParameterCollectionSubsystem& Collections() noexcept {
        return *rig.world->GetSubsystem<ParameterCollectionSubsystem>();
    }

    // change를 한 번 하고 그 프레임을 끝낸다.
    bool Do(Change change) noexcept {
        return Write(WeatherChangeId, static_cast<int64>(change)) && Tick();
    }

    // 마지막 Tick에 Weather가 읽은 값이 맞는가다.
    bool Reads(int64 fog, int64 green, bool loaded) noexcept {
        return Read(WeatherFogId) == fog && Read(WeatherGreenId) == green &&
               Read(WeatherLoadedId) == (loaded ? 1 : 0);
    }

    // World를 만들어 시작한다. connected가 거짓이면 렌더 연결을 붙이지 않는다(전용 서버).
    // expectsRefusal이 참이면 bridge가 거절해 시작하지 못하는 것이 맞는 결과다.
    bool MakeWorld(bool connected = true) noexcept {
        subsystems[0] = ScriptWorldSubsystem::Type();
        for (usize index = 0; index < SceneRigSubsystemCount; ++index) {
            subsystems[index + 1] = rig.subsystems[index];
        }

        WorldDesc desc;
        desc.name = "ScriptRendering";
        desc.kind = WorldKind::Game;
        desc.context = {0x53524e44ull, ++worldSerial};
        desc.objects.names = usesAssetNames ? &textures.names : &parent.names;
        desc.timeStep = {RenderingFrameSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, SceneRigSubsystemCount + 1);
        desc.outerSubsystems = {&FindSession, &session};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, rig.types, desc);
        if (!made) {
            return FailWith("world", ErrorCodeName(made.Error()));
        }

        rig.world = Move(made.Value());
        if (connected) {
            const bool started = (rig.connection || rig.StartConnection()) && rig.AttachWorld();
            return started || expectsRefusal ? started : FailWith("world", "connection");
        }

        if (!rig.world->Initialize()) {
            return FailWith("world", "Initialize");
        }

        rig.scene = rig.world->GetSubsystem<RenderSceneSubsystem>();
        return rig.scene != nullptr && rig.world->BeginPlay().IsOk();
    }

    void EndWorld() noexcept {
        if (!rig.world) {
            return;
        }

        if (session.BoundWorld() == rig.world.Get()) {
            CHECK(rig.world->Shutdown().IsOk());
            CHECK(session.EndWorld(*rig.world).IsOk());
        }

        rig.scene = nullptr;
        rig.world.Reset();
    }

    // Painter를 가진 Actor를 만든다. 필드를 정한 뒤 켠다.
    bool AddPainter(int64 asked, int64 format, Source source) noexcept {
        auto spawned = rig.world->SpawnActor<Actor>();
        if (!spawned) {
            return false;
        }

        actor = spawned.Value();
        auto added = rig.world->AddComponent(actor, PainterType);
        if (!added) {
            return false;
        }

        painter = added.Value();
        // 붙이면서 켜졌으므로(아무것도 얻지 않았다) 끈 뒤 값을 정하고 다시 켠다.
        return Enable(false) && Write(PainterAskedId, asked) && Write(PainterFormatId, format) &&
               Write(PainterOpenId, static_cast<int64>(source)) && Enable(true);
    }

    bool Enable(bool enabled) noexcept {
        return rig.world
            ->With<Component>(
                painter, [enabled](Component& value) noexcept { return value.SetEnabled(enabled); })
            .IsOk();
    }

    bool Write(Guid id, int64 number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int64;
        value.signedInteger = number;
        const PathStep step{id};
        return PathWrite(rig.world->Objects(), rig.world->Access(), painter,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value)
            .IsOk();
    }

    int64 Read(Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        return PathRead(rig.world->Objects(), rig.world->Access(), painter,
                        PropertyPath{Span<const PathStep>(&step, 1)}, value)
                   ? value.signedInteger
                   : -100;
    }

    // World 한 프레임이다. 연결이 붙어 있으면 packet까지 만들어 받아들인다.
    bool Tick() noexcept {
        if (rig.scene->Connection() == nullptr) {
            return rig.world->Tick(RenderingFrameSeconds).IsOk() && textures.Settle();
        }

        RenderSceneFrame frame;
        if (!rig.Frame(frame)) {
            return false;
        }

        draws = 0;
        for (const render::RendererFramePacket& packet : frame.packets) {
            draws += packet.targetDraws.requests.Size();
        }

        rig.connection->Commit(true);
        return textures.RunFrame();
    }

    // act를 한 번 하고 그 프레임을 끝낸다.
    bool Do(Act act) noexcept {
        return Write(PainterActId, static_cast<int64>(act)) && Tick();
    }

    RuntimeRenderTargetStore& Targets() noexcept {
        return rig.scene->RenderTargets().Store();
    }

    // 이 World에서 처음 만든 render target과 머티리얼의 번호다.
    RuntimeRenderTargetId FirstTarget() noexcept {
        return RuntimeRenderTargetId{SlotHandle{0, 1}, Targets().StoreId()};
    }

    RuntimeMaterialId FirstMaterial() noexcept {
        return RuntimeMaterialId{SlotHandle{0, 1}, rig.scene->RuntimeMaterials().StoreId()};
    }

    Name NameOf(StringView text) noexcept {
        auto name = parent.names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    Name AssetName(StringView text) noexcept {
        auto name = textures.names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    usize Faults() noexcept {
        return session.Runtime()->Session().Faults().Size();
    }

    SystemAllocator allocator;
    TextureRenderCacheRig textures;
    ParentMaterial parent{allocator};
    SceneRig rig;
    WorldSubsystemType subsystems[SceneRigSubsystemCount + 1];
    UniquePtr<ScriptAssetBridge> assets;
    UniquePtr<ScriptRenderingBridge> rendering;
    StringBuilder<16384> schema{allocator};
    Compiled compiled{allocator};
    ScriptSession session{allocator};
    StringBuilder<256> reason{allocator};
    ObjectHandle actor;
    // Write와 Read의 대상이다(Painter나 Weather).
    ObjectHandle painter;
    uint64 worldSerial = 0;
    bool expectsRefusal = false;
    bool usesAssetNames = false;
    // 마지막 프레임에 실린 그리기 요청 수다.
    usize draws = 0;
};

} // namespace

// 만든 render target과 머티리얼은 스크립트 값이 사용자 하나이고, 값이 끝나면 지워진다. 크기를 묻고
// 바꾼다.
TEST(ScriptRendering_HoldsUsers) {
    Logs logs;
    RenderingScene scene;
    REQUIRE(scene.Prepare());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.AddPainter(8, 6, Source::Create));
    REQUIRE(scene.Tick());
    CHECK(scene.rendering->RenderTargetCount() == 1 && scene.rendering->MaterialCount() == 1);
    CHECK(scene.Targets().Count() == 1 && scene.rig.scene->RuntimeMaterials().Count() == 1);
    CHECK(scene.Read(PainterWideId) == 8 && scene.Read(PainterHighId) == 4);

    REQUIRE(scene.Do(Act::Resize));
    CHECK(scene.Read(PainterWideId) == 16 && scene.Read(PainterHighId) == 12);

    // 다른 bridge의 함수가 받은 인자다. 값이 끝나면 IsNull이고, 다른 종류면 오류다.
    const uint64 targetValue = MakeScriptHostValue(ScriptHostValueKind::RenderTarget, FirstHold);
    const uint64 materialValue =
        MakeScriptHostValue(ScriptHostValueKind::DynamicMaterial, FirstHold);
    const ScriptRenderingBridge& rendering = *scene.rendering;
    REQUIRE((rendering.TargetOf(targetValue).IsOk() && rendering.MaterialOf(materialValue).IsOk()));
    CHECK(rendering.TargetOf(targetValue).Value() == RenderTargetRef(scene.FirstTarget()));
    CHECK(rendering.MaterialOf(materialValue).Value() == scene.FirstMaterial());
    CHECK((rendering.TargetOf(0).IsOk() && rendering.TargetOf(0).Value().IsNull()));
    CHECK((rendering.MaterialOf(0).IsOk() && rendering.MaterialOf(0).Value().IsNull()));
    CHECK(rendering.TargetOf(materialValue).Error() == ErrorCode::TypeMismatch);
    CHECK(rendering.MaterialOf(targetValue).Error() == ErrorCode::TypeMismatch);

    REQUIRE(scene.Do(Act::DropTarget));
    CHECK((rendering.TargetOf(targetValue).IsOk() &&
           rendering.TargetOf(targetValue).Value().IsNull()));
    CHECK(scene.rendering->RenderTargetCount() == 0 && scene.Targets().Count() == 0);
    CHECK(scene.Read(PainterWideId) == -1);
    REQUIRE(scene.Do(Act::DropMaterial));
    CHECK(scene.rendering->MaterialCount() == 0);
    CHECK(scene.rig.scene->RuntimeMaterials().Count() == 0);

    // 켤 때 다시 얻고 Actor를 지우면 놓는다.
    REQUIRE((scene.Enable(false) && scene.Enable(true) && scene.Tick()));
    CHECK(scene.rendering->RenderTargetCount() == 1 && scene.Targets().Count() == 1);
    REQUIRE(scene.rig.world->DestroyActor(scene.actor));
    REQUIRE(scene.Tick());
    CHECK(scene.rendering->RenderTargetCount() == 0 && scene.Targets().Count() == 0);
    CHECK(scene.rendering->MaterialCount() == 0);
    CHECK(scene.rendering->Failures() == 0 && scene.Faults() == 0);
    CHECK(logs.Warnings() == 0);
}

// 스크립트의 형식 이름마다 같은 엔진 형식으로 만든다.
TEST(ScriptRendering_EveryFormat) {
    Logs logs;
    RenderingScene scene;
    REQUIRE(scene.Prepare());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.AddPainter(8, 0, Source::Create));
    for (uint32 format = 0; format < FormatCount; ++format) {
        REQUIRE((scene.Enable(false) && scene.Write(PainterFormatId, format) &&
                 scene.Enable(true) && scene.Tick()));
        CHECK(scene.Targets().Count() == 1);
        // 앞 값을 놓은 칸을 세대만 올려 다시 쓴다.
        const RuntimeRenderTargetStore::Record* record = nullptr;
        for (uint32 generation = 1; generation <= FormatCount + 2; ++generation) {
            const auto* found = scene.Targets().Find(
                RuntimeRenderTargetId{SlotHandle{0, generation}, scene.Targets().StoreId()});
            record = found != nullptr ? found : record;
        }

        REQUIRE(record != nullptr);
        CHECK(static_cast<uint32>(record->desc.format) == format);
        CHECK(record->desc.sizeX == 8 && record->desc.sizeY == 4 && record->users == 1);
    }

    CHECK(scene.rendering->Failures() == 0 && scene.Faults() == 0);
    CHECK(logs.Warnings() == 0);
}

// 지우고 그리는 요청이 엔진에 간다. 그리기는 값을 바꾼 머티리얼과 함께 packet에 실린다.
TEST(ScriptRendering_ClearsAndDraws) {
    Logs logs;
    RenderingScene scene;
    REQUIRE(scene.Prepare());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.AddPainter(8, 6, Source::Create));
    REQUIRE((scene.Tick() && scene.Tick()));
    // GPU 텍스처는 처음 쓸 때 생긴다.
    REQUIRE(scene.Do(Act::Clear));
    TextureRenderInfo before;
    REQUIRE(scene.textures.cache->Find(scene.FirstTarget(), before));
    REQUIRE(scene.Do(Act::Clear));
    TextureRenderInfo after;
    REQUIRE(scene.textures.cache->Find(scene.FirstTarget(), after));
    CHECK(after.contentRevision > before.contentRevision);

    REQUIRE(scene.Do(Act::Draw));
    usize sent = scene.draws;
    for (uint32 frame = 0; frame < 4 && sent == 0; ++frame) {
        REQUIRE(scene.Tick());
        sent = scene.draws;
    }

    CHECK(sent == 1);
    auto wetness = scene.rig.world->GetRenderMaterialScene()->GetScalar(scene.FirstMaterial(),
                                                                        scene.NameOf("Wetness"));
    CHECK((wetness && wetness.Value() == 0.75f));
    CHECK(scene.rendering->Failures() == 0 && scene.Faults() == 0);
    CHECK(logs.Warnings() == 0);
}

// 색과 텍스처와 render target을 머티리얼에 넣는다. 머티리얼이 render target의 사용자를 따로
// 더하므로 스크립트가 대상을 놓아도 남고, 머티리얼을 놓으면 지워진다.
TEST(ScriptRendering_MaterialValues) {
    Logs logs;
    RenderingScene scene;
    REQUIRE(scene.Prepare());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.AddPainter(8, 6, Source::Create));
    REQUIRE(scene.Tick());
    RenderMaterialScene* const materials = scene.rig.world->GetRenderMaterialScene();
    REQUIRE(materials != nullptr);
    REQUIRE(scene.Do(Act::SetVectorAndTexture));
    auto tint = materials->GetVector(scene.FirstMaterial(), scene.NameOf("Tint"));
    REQUIRE(tint);
    CHECK((tint.Value() == LinearColor(0.25f, 0.5f, 0.75f, 1.0f)));
    auto texture = materials->GetTexture(scene.FirstMaterial(), scene.NameOf("Weights"));
    CHECK((texture && texture.Value() == FixedId(TexturePackage)));

    REQUIRE(scene.Do(Act::SetTarget));
    auto target = materials->GetRenderTarget(scene.FirstMaterial(), scene.NameOf("Weights"));
    CHECK((target && target.Value() == scene.FirstTarget()));
    REQUIRE(scene.Do(Act::DropTarget));
    CHECK(scene.rendering->RenderTargetCount() == 0 && scene.Targets().Count() == 1);
    REQUIRE(scene.Do(Act::DropMaterial));
    REQUIRE(scene.Tick());
    CHECK(scene.Targets().Count() == 0);
    CHECK(scene.rendering->Failures() == 0 && scene.Faults() == 0);
    CHECK(logs.Warnings() == 0);
}

// 에셋도 같은 값으로 연다. 읽기 전에도 쿠킹한 크기를 답하고, 읽은 뒤에는 바꾼 크기를 답한다.
// 머티리얼에는 에셋으로 들어간다.
TEST(ScriptRendering_OpensAssets) {
    Logs logs;
    RenderingScene scene;
    REQUIRE(scene.Prepare());
    REQUIRE(scene.MakeWorld());
    AssetRequest request;
    request.id = FixedId(TargetPackage);
    auto ticket = scene.textures.manager->RequestAsset(request);
    REQUIRE((ticket && scene.textures.Settle()));
    REQUIRE(scene.AddPainter(8, 6, Source::OpenAsset));
    REQUIRE(scene.Tick());
    CHECK(scene.Targets().Count() == 0 && scene.rendering->RenderTargetCount() == 1);
    CHECK(scene.Read(PainterWideId) == AssetWidth && scene.Read(PainterHighId) == AssetHeight);
    REQUIRE((scene.Tick() && scene.Tick()));
    CHECK(scene.Read(PainterReadyId) == 1);
    REQUIRE(scene.Do(Act::Resize));
    CHECK(scene.Read(PainterWideId) == 16 && scene.Read(PainterHighId) == 12);

    REQUIRE(scene.Do(Act::SetTarget));
    RenderMaterialScene* const materials = scene.rig.world->GetRenderMaterialScene();
    auto texture = materials->GetTexture(scene.FirstMaterial(), scene.NameOf("Weights"));
    CHECK((texture && texture.Value() == FixedId(TargetPackage)));
    REQUIRE(scene.Do(Act::DropTarget));
    CHECK(scene.rendering->RenderTargetCount() == 0);
    CHECK(scene.rig.scene->RenderTargets().Release(FixedId(TargetPackage)).Error() ==
          ErrorCode::NotFound);
    CHECK(scene.rendering->Failures() == 0 && scene.Faults() == 0);
    CHECK(logs.Warnings() == 0);
}

// 연 자리에서 바로 지우고 그려도 에셋을 읽을 때까지 기다렸다가 부른 순서대로 나간다. 그때까지
// Resize는 Warning이고, 준비됐는지는 IsReady가 답한다.
TEST(ScriptRendering_WaitsForAssets) {
    Logs logs;
    RenderingScene scene;
    REQUIRE(scene.Prepare());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.AddPainter(8, 6, Source::OpenAssetAndDraw));
    CHECK(scene.rendering->RenderTargetCount() == 1 && scene.rendering->Failures() == 0);
    REQUIRE(scene.Write(PainterActId, static_cast<int64>(Act::Resize)));
    RenderSceneFrame first;
    REQUIRE(scene.rig.Frame(first));
    for (const render::RendererFramePacket& packet : first.packets) {
        CHECK(packet.targetDraws.requests.IsEmpty());
    }

    scene.rig.connection->Commit(true);
    CHECK(scene.Read(PainterReadyId) == 0 && scene.rendering->Failures() == 1);
    CHECK(logs.Contains("'RenderTarget.Resize' did nothing: the render target could not be "
                        "resized (NotReady)"));

    REQUIRE(scene.textures.RunFrame());
    usize sent = 0;
    for (uint32 frame = 0; frame < 6 && sent < 2; ++frame) {
        REQUIRE(scene.Tick());
        sent += scene.draws;
    }

    CHECK(sent == 2);
    CHECK(scene.Read(PainterReadyId) == 1);
    CHECK(scene.rendering->Failures() == 1 && scene.Faults() == 0);
}

// 장치가 못 만드는 크기로 바꾸면 앞 크기로 남는다. 64비트에서만 큰 값도 잘리지 않는다.
TEST(ScriptRendering_ResizeLimits) {
    for (const bool isUsed : {false, true}) {
        Logs logs;
        RenderingScene scene;
        REQUIRE(scene.Prepare());
        REQUIRE(scene.MakeWorld());
        REQUIRE(scene.AddPainter(8, 6, Source::Create));
        REQUIRE(scene.Tick());
        if (isUsed) {
            REQUIRE(scene.Do(Act::Clear));
        }

        uint64 failures = 0;
        for (const Act act : {Act::ResizePastLimit, Act::ResizePast32Bits, Act::ResizeNegative}) {
            REQUIRE(scene.Do(act));
            CHECK(scene.rendering->Failures() == ++failures);
            CHECK(scene.Read(PainterWideId) == 8 && scene.Read(PainterHighId) == 4);
        }

        scene.textures.device.MutableCaps().limits.textureSize2D = 1024;
        REQUIRE(scene.Do(Act::ResizeToLimit));
        CHECK(scene.rendering->Failures() == ++failures);
        CHECK(scene.Read(PainterWideId) == 8 && scene.Read(PainterHighId) == 4);
        // 그 뒤에도 쓸 수 있다.
        REQUIRE(scene.Do(Act::Resize));
        CHECK(scene.Read(PainterWideId) == 16 && scene.Read(PainterHighId) == 12);
        REQUIRE(scene.Do(Act::Clear));
        CHECK(scene.rendering->Failures() == failures && scene.Faults() == 0);
    }
}

// 하지 못한 부름은 까닭마다 Warning이고 스크립트는 계속 돈다.
TEST(ScriptRendering_ReportsFailures) {
    Logs logs;
    RenderingScene scene;
    REQUIRE(scene.Prepare());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.AddPainter(0, 6, Source::Create));
    REQUIRE(scene.Tick());
    CHECK(scene.rendering->Failures() == 1 && scene.rendering->RenderTargetCount() == 0);
    CHECK(logs.Contains("'World.Rendering.CreateRenderTarget' did nothing: the size 0 x 4 is "
                        "outside 1 to 16384"));
    CHECK(scene.Read(PainterWideId) == -1);

    REQUIRE((scene.Enable(false) && scene.Write(PainterAskedId, 8) && scene.Enable(true)));
    // 그려야 장면이 부모를 알고, 그 뒤에는 부른 자리에서 이름을 판정한다.
    REQUIRE((scene.Do(Act::Draw) && scene.Tick() && scene.Tick()));
    CHECK(scene.rendering->Failures() == 1);
    struct Case {
        Act act;
        StringView text;
    };
    const Case cases[] = {
        {Act::ResizeToZero, "'RenderTarget.Resize' did nothing: the size 16 x 0"},
        {Act::DrawNull, "'RenderTarget.Draw' did nothing: the material is null"},
        {Act::SetNullTarget,
         "'DynamicMaterial.SetRenderTarget' did nothing: the render target is null"},
        {Act::SetMissing, "the material has no parameter 'NoSuchParameter'"},
        {Act::SetWrongType, "the material parameter 'Tint' has another type"},
        {Act::SetUnnamed, "the material parameter '' could not be set (InvalidArgument)"}};
    uint64 failures = 1;
    for (const Case& item : cases) {
        REQUIRE(scene.Do(item.act));
        CHECK(scene.rendering->Failures() == ++failures);
        CHECK(logs.Contains(item.text) ? true : FailWith("missing warning", item.text));
    }

    CHECK(scene.Read(PainterWideId) == 8 && scene.Read(PainterHighId) == 4);
    CHECK(scene.Faults() == 0);
    CHECK(logs.Errors() == 0);
}

// 렌더 연결이 없는 World(전용 서버)에서도 만들고 값을 바꾼다. 지우고 그리는 일은 Warning 없이 하지
// 않는다.
TEST(ScriptRendering_WithoutConnection) {
    for (const bool opensAsset : {false, true}) {
        Logs logs;
        RenderingScene scene;
        REQUIRE(scene.Prepare());
        REQUIRE(scene.MakeWorld(false));
        AssetRequest request;
        request.id = FixedId(TargetPackage);
        auto ticket = scene.textures.manager->RequestAsset(request);
        REQUIRE((ticket && scene.textures.Settle()));
        REQUIRE(scene.AddPainter(8, 6, opensAsset ? Source::OpenAsset : Source::Create));
        REQUIRE(scene.Tick());
        const uint32 width = opensAsset ? AssetWidth : 8;
        CHECK(scene.Read(PainterWideId) == width);
        for (const Act act : {Act::Clear, Act::Draw, Act::SetVectorAndTexture, Act::SetTarget}) {
            REQUIRE(scene.Do(act));
        }

        // 실행 중에 만든 것의 모양은 World가 갖고, 에셋의 모양은 렌더 연결이 갖는다.
        REQUIRE(scene.Do(Act::Resize));
        CHECK(scene.Read(PainterWideId) == (opensAsset ? AssetWidth : 16));
        CHECK(scene.rendering->Failures() == 0 && scene.Faults() == 0);
        CHECK(logs.Warnings() == 0);
    }
}

// 컬렉션 값을 읽고 바꾸고 되돌린다. 읽기 전에 정한 값은 읽은 뒤에 들어가고, 그때의 읽기는 Warning
// 없이 null이다. 렌더 연결이 없어도 같다.
TEST(ScriptRendering_CollectionValues) {
    for (const bool connected : {true, false}) {
        Logs logs;
        RenderingScene scene;
        REQUIRE(scene.Prepare());
        REQUIRE(scene.MakeWeatherWorld(connected));
        REQUIRE(scene.Do(Change::Set));
        CHECK(scene.Reads(NoValuePercent, NoValuePercent, false));
        REQUIRE(scene.Tick());
        CHECK(scene.Reads(ChangedFogPercent, ChangedGreenPercent, true));
        auto tint =
            scene.Collections().GetVector(FixedId(CollectionPackage), scene.AssetName("Tint"));
        CHECK((tint && tint.Value() == LinearColor(0.25f, 0.75f, 0.5f, 1.0f)));

        // 되돌리기와 바꾸기는 그 자리에서 보인다.
        REQUIRE(scene.Do(Change::Reset));
        CHECK(scene.Reads(DefaultFogPercent, DefaultGreenPercent, true));
        REQUIRE(scene.Do(Change::Set));
        CHECK(scene.Reads(ChangedFogPercent, ChangedGreenPercent, true));
        CHECK(scene.rendering->Failures() == 0 && scene.Faults() == 0);
        CHECK(logs.Warnings() == 0 && logs.Errors() == 0);
    }
}

// 하지 못한 컬렉션 부름은 원인 Warning 한 줄이고 값은 그대로다.
TEST(ScriptRendering_CollectionFailures) {
    Logs logs;
    RenderingScene scene;
    REQUIRE(scene.Prepare());
    REQUIRE(scene.MakeWeatherWorld(false));
    REQUIRE((scene.Tick() && scene.Tick()));
    REQUIRE(scene.Reads(DefaultFogPercent, DefaultGreenPercent, true));
    CHECK(scene.rendering->Failures() == 0);
    struct Case {
        Change change;
        StringView text;
    };
    const Case cases[] = {
        {Change::SetMissing,
         "'World.Rendering.SetCollectionScalar' did nothing: the collection has "
         "no parameter 'NoSuchParameter'"},
        {Change::SetWrongType, "the collection parameter 'Tint' has another type"},
        {Change::SetUnnamed, "the collection parameter '' could not be used (InvalidArgument)"},
        {Change::GetMissing,
         "'World.Rendering.GetCollectionScalar' did nothing: the collection has "
         "no parameter 'NoSuchParameter'"},
        {Change::GetWrongType, "the collection parameter 'Fog' has another type"}};
    uint64 failures = 0;
    for (const Case& item : cases) {
        REQUIRE(scene.Do(item.change));
        CHECK(scene.rendering->Failures() == ++failures);
        CHECK(logs.Contains(item.text) ? true : FailWith("missing warning", item.text));
    }

    CHECK(scene.Reads(DefaultFogPercent, DefaultGreenPercent, true));
    CHECK(scene.Faults() == 0 && logs.Errors() == 0);
}

// 컬렉션을 읽을 곳이 없는 World에서는 모든 읽기가 null이고 원인을 알린다.
TEST(ScriptRendering_UnreadableCollections) {
    Logs logs;
    RenderingScene scene;
    REQUIRE(scene.Prepare());
    REQUIRE(scene.MakeWeatherWorld(false, false));
    REQUIRE(scene.Tick());
    CHECK(scene.Reads(NoValuePercent, NoValuePercent, false));
    CHECK(scene.rendering->Failures() == 3);
    CHECK(logs.Contains("'World.Rendering.IsCollectionReady' did nothing: the collection could not "
                        "be read (Unsupported)"));
    CHECK(scene.Faults() == 0);
}

// 파일이 없는 컬렉션이면 파라미터가 아니라 컬렉션을 읽지 못했다고 알린다.
TEST(ScriptRendering_MissingCollection) {
    Logs logs;
    RenderingScene scene;
    REQUIRE(scene.Prepare(true, false));
    REQUIRE(scene.MakeWeatherWorld(false));
    REQUIRE((scene.Tick() && scene.Tick()));
    REQUIRE(scene.Do(Change::Set));
    CHECK(scene.Reads(NoValuePercent, NoValuePercent, false));
    CHECK(
        logs.Contains("'World.Rendering.SetCollectionScalar' did nothing: the collection could not "
                      "be read (NotFound)"));
    CHECK(
        logs.Contains("'World.Rendering.GetCollectionScalar' did nothing: the collection could not "
                      "be read (NotFound)"));
    CHECK(!logs.Contains("the collection has no parameter"));
    // 원인은 subsystem이 한 번만 남긴다.
    CHECK(logs.Errors() == 1 && scene.Faults() == 0);
}

// 같은 session을 다음 World에 묶으면 앞 World의 값은 남지 않고 다시 쓸 수 있다.
TEST(ScriptRendering_NextWorld) {
    Logs logs;
    RenderingScene scene;
    REQUIRE(scene.Prepare());
    for (uint32 turn = 0; turn < 2; ++turn) {
        REQUIRE(scene.MakeWorld());
        REQUIRE(scene.AddPainter(8, 6, Source::Create));
        REQUIRE((scene.Tick() && scene.Do(Act::Clear)));
        CHECK(scene.rendering->RenderTargetCount() == 1 && scene.rendering->MaterialCount() == 1);
        CHECK(scene.Targets().Count() == 1);
        scene.EndWorld();
        CHECK(scene.rendering->RenderTargetCount() == 0 && scene.rendering->MaterialCount() == 0);
    }

    CHECK(scene.rendering->Failures() == 0);
    CHECK(logs.Warnings() == 0);
}

// 에셋 bridge가 먼저 있어야 한다.
TEST(ScriptRendering_NeedsTheAssetBridge) {
    Logs logs;
    RenderingScene scene;
    REQUIRE(scene.Prepare(false));
    scene.expectsRefusal = true;
    CHECK(!scene.MakeWorld());
    CHECK(logs.Contains("needs the script asset bridge installed first"));
    CHECK(scene.rendering->Session() == nullptr);
}

// 한 bridge는 session 하나 전용이다. 다른 session이 넣으려 하면 거절하고 앞 session은 그대로 쓴다.
TEST(ScriptRendering_ServesOneSession) {
    Logs logs;
    RenderingScene scene;
    REQUIRE(scene.Prepare());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.AddPainter(8, 6, Source::Create));
    RegistryOptions options;
    options.names = &scene.parent.names;
    ObjectRegistry registry(scene.allocator, scene.rig.types, ContextId{0x53524e45ull, 1}, options);
    ScriptSession other(scene.allocator);
    REQUIRE(other.AddExtension(scene.rendering->Extension()));
    StringBuilder<256> why(scene.allocator);
    auto bound = other.BindRegistry(registry, registry.OwnerAccess(), ScriptRegistryContext{}, why);
    CHECK((!bound && bound.Error() == ErrorCode::InvalidArgument));
    CHECK(why.View().Find("already serves another script session") != StringView::NotFound);
    CHECK(registry.Shutdown(registry.OwnerAccess()).IsOk());
    CHECK(other.Close().IsOk());
    CHECK(scene.rendering->Session() == &scene.session);
    REQUIRE(scene.Tick());
    CHECK(scene.rendering->RenderTargetCount() == 1 && scene.Read(PainterWideId) == 8);
}

} // namespace script_rendering_tests_file
