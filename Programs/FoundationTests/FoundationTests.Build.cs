using Rocks.Build;
using Rocks.Build.Rules;

/// <summary>
/// Rule that bundles engine module tests into one executable. Builds each module's Tests/ folder, the test runner (this folder's
/// Private/) and the test support code (Core/Source/Developer/TestSupport) together.
/// To add tests of a new module, put the module name in the list of its layer (RuntimeTestModules, ObjectTestModules, EngineTestModules or
/// EditorTestModules).
/// </summary>
public abstract class TestsModule : ModuleRules
{
    /// <summary>
    /// Layer included by a test executable. A higher layer includes all tests of the lower layers, except Editor: the EditorTests runner
    /// (a CompileWithEditor program, Docs/Design/RocksStrata section 6.4) builds the Core layer tests (the runner's Main calls their
    /// negative controls and process probes) and the Editor group module tests on the Foundation dependencies (plus EditorTestDependencies), not
    /// the Object or Engine layer tests.
    /// </summary>
    protected enum TestLayer { Core, Foundation, Engine, Editor }

    // Tests of Editor group modules (Engine/Source/Editor), run by EditorTests only.
    private static readonly string[] EditorTestModules = ["EditorBackend", "EditorFramework", "AssetBrowser", "LevelEditor", "Inspector", "SettingsEditor", "GraphView", "SourceCodeAccess", "VirtualTextureEditor", "TerrainEditor", "EditorMaterial", "EditorMesh", "EditorAnimation", "EditorTexture", "EditorFont", "EditorAudio", "EditorThumbnails", "EditorViewport", "EditorProceduralMesh", "EditorInputActions", "TranslationEditor", "LevelMeshBatchingEditor", "EditorCurves"];

    // Modules EditorTests compiles against beside the tested Editor modules. The asset session group copy test (Docs/Design/Prefab/31-GroupDuplicate.ko.md
    // section 16.39 PA1f3c3) registers the product type hooks like the editor shell and saves a prefab and a level that places it. The shell asset
    // source test (Docs/Design/RocksStrata section 39.4 ES4a) compares the editor asset source context constants with the shell context. The level
    // editor Sparks owner tests (Docs/Design/ScriptRuntime/38-EI6f3b.ko.md section 32.128) compile Sparks sources (test only; the editor runs the
    // compiler as a separate tool, SR-D1). The placement Shapes tests (Docs/Design/RocksStrata section 36.3 item 24) register the
    // WorldIntegration types for StaticMeshActor and its root StaticMeshComponent.
    // The foliage editor tests open cooked foliage types with the AI scene support (AiCookedSceneSupport.h).
    private static readonly string[] EditorTestDependencies = ["PrefabEditor", "ProductAssetHooks", "EditorAssetSourceHost", "SparksCompiler", "WorldIntegration", "Ai"];

    // Tests of runtime modules outside the Object family.
    private static readonly string[] RuntimeTestModules = ["Base", "Core", "PlatformBase", "Launch", "Task", "Localization", "Serialization", "Compression", "AsyncCompression", "Crypto", "ContentHashing", "DeterministicMath", "TraceCapture", "ModuleLoader", "Progress", "Projects"];

    // Tests of Core layer development tool modules (Core/Source/Developer) (included in every test executable).
    private static readonly string[] DeveloperTestModules = ["CompressionTraining", "TraceAnalysis"];

    // Development tool modules the Object family tests use (FoundationTests and EngineTests link them). GcSoak: long-running GC smoke simulator.
    private static readonly string[] ObjectDeveloperModules = ["GcSoak"];

    // Tests of Object family modules (included in FoundationTests and EngineTests).
    private static readonly string[] ObjectTestModules = ["MetaSchema", "ObjectRuntime", "ObjectSerialization", "ReflectionText", "Config", "LogHost", "TraceControl", "HostConfig", "Curves"];

    // Tests of engine layer modules (EngineTests only). Paths are Group/Module under Engine/Source.
    private static readonly string[] EngineTestModules = ["Runtime/Attenuation", "Runtime/SaveGame", "Runtime/VoiceChat", "Runtime/VirtualTextureTypes", "Runtime/Font", "Runtime/Hlod", "Runtime/GameFonts", "Runtime/WorldSave", "Runtime/NetBase", "Runtime/NetSocket", "Runtime/NetTransport", "Runtime/NetSession", "Runtime/NetReplication", "Runtime/NetPrediction", "Runtime/NetBots", "Runtime/NetGame", "Runtime/ModularGameplay", "Runtime/ProceduralMesh", "Runtime/GameplayDebugger", "Runtime/GameFeatures", "Developer/GameFeaturesCook", "Runtime/Abilities", "Runtime/AbilityCues", "Runtime/AbilityFeatures", "Developer/AbilitiesCook", "Developer/ProductCookProcessors", "Runtime/NetDiagnostics", "Runtime/DedicatedServer", "Developer/NetCommandlets", "Developer/NetLoad", "Developer/NetBotTool", "Developer/IgnisCommandlets", "Runtime/HttpRequest", "Runtime/HttpCache", "Runtime/RemoteImage", "Runtime/UiRemoteImage", "Runtime/RasterCodec", "Runtime/UiCore", "Runtime/UiFramework", "Runtime/ConsoleUi", "Runtime/GameConsole", "Developer/ToolElements", "Runtime/UiRender", "Runtime/UiWidget", "Runtime/UiScreens", "Runtime/UiWebBrowser", "Runtime/WebBrowserChromium", "Runtime/UiWorld", "Runtime/SubtitleUi", "Runtime/Input", "Runtime/InputActions", "Runtime/CurveAssets", "Runtime/LevelAssets", "Runtime/Prefab", "Developer/PrefabEditor", "Developer/LevelAssetsEditor", "Developer/WorldStreamingEditor", "Developer/HlodBuildInterface", "Runtime/WorldStreaming", "Developer/CurveAssetTools", "Developer/FontTools", "Developer/CurveAtlasTools", "Runtime/PlatformWindow", "Runtime/Collision", "Runtime/PhysicsAssets", "Runtime/World", "Runtime/WorldIntegration", "Runtime/AnimationDebug", "Runtime/Physics", "Runtime/Navigation", "Runtime/Terrain", "Developer/TerrainMaterial", "Developer/TerrainTools", "Runtime/StaticLightingTypes", "Runtime/StaticLighting", "Runtime/StaticLightingWorld", "Developer/StaticLightingCook", "Developer/IgnisCore", "Developer/IgnisCpu", "Developer/IgnisRunner", "Developer/Ignis", "Runtime/Engine", "Runtime/Gameplay", "Runtime/GameplayTasks", "Runtime/Ai", "Runtime/StateTree", "Runtime/GameplayStateTree", "Runtime/WorldConditions", "Runtime/SmartObjects", "Runtime/GameplayInteractions", "Runtime/GraphicsTypes", "Runtime/Graphics", "Runtime/RenderBase", "Runtime/RenderGraph", "Runtime/RendererShaders", "Runtime/Renderer", "Runtime/AssetRuntime", "Runtime/EngineAssets", "Developer/AssetDatabase", "Developer/AssetCommandlets", "Developer/AssetNugget", "Developer/AssetCooker", "Developer/EditorAssetSource", "Developer/EditorAssetSourceHost", "Developer/TargetProfiles", "Developer/AssetTools", "Runtime/Texture", "Runtime/TextureStreaming", "Developer/ImageCodec", "Developer/VdbCodec", "Developer/TextureTools", "Runtime/ShaderCore", "Developer/ThirdPartyStore", "Developer/PinnedWarp", "Developer/ShaderToolTable", "Developer/ShaderToolLoader", "Developer/ShaderCompilerCommon", "Developer/ShaderCompiler", "Developer/ShaderFormatVulkan", "Runtime/VulkanGraphics", "Runtime/OpenGLGraphics", "Runtime/SpatialIndex", "Runtime/DynamicMesh", "Runtime/DynamicMeshFramework", "Runtime/MotionWarping", "Runtime/AnimationBudget", "Runtime/IkRig", "Runtime/IkRigAnimation", "Runtime/PoseRetarget", "Runtime/PoseRetargetAnimation", "Developer/PoseRetargetTools", "Runtime/Tags", "Runtime/PolyteData", "Runtime/MeshSource", "Runtime/Mesh", "Developer/MeshTools", "Developer/MeshReduction", "Developer/PolyteBuild", "Developer/MeshRepresentation", "Runtime/Cloth", "Runtime/Animation", "Developer/AnimationTools", "Runtime/AnimationRuntime", "Runtime/AnimationGraph", "Developer/AnimationGraphTools", "Runtime/Material", "Runtime/MaterialSchema", "Developer/MaterialCompiler", "Developer/MaterialCook", "Runtime/MaterialRuntime", "Runtime/SparksVm", "Runtime/SparksCompiler", "Developer/SparksTestHost", "Developer/SparksTools", "Developer/SparksDictionaryExport", "Runtime/ScriptRuntime", "Runtime/ScriptWorld", "Runtime/ScriptInput", "Runtime/ScriptAudio", "Runtime/ScriptRendering", "Runtime/ScriptSave", "Runtime/ScriptAssets", "Runtime/ScriptPrefab", "Runtime/ScriptStreaming", "Runtime/ScriptTerrain", "Runtime/ScriptGame", "Runtime/ScriptModules", "Runtime/ScriptEval", "Runtime/SparksDebugLink", "Runtime/ScriptDebug", "Developer/ScriptLevelHooks", "Runtime/Audio", "Runtime/AudioMiniaudio", "Runtime/EngineAudio", "Runtime/GameplayAudio", "Runtime/SoundGraph", "Developer/SoundGraphTools", "Runtime/PlumeVm", "Runtime/Plume", "Runtime/PlumeSchema", "Developer/PlumeCompiler", "Developer/PlumeCook", "Developer/PlumeTools", "Runtime/EnginePlume", "Runtime/PlumeRender", "Developer/AudioTools", "Developer/DialogueTools", "Runtime/NodeGraph", "Developer/NodeGraphTools", "Runtime/TextLayout", "Runtime/TextLayoutBackend", "Runtime/TextCatalog", "Runtime/SplashScreen", "Runtime/UiWindowHost", "Developer/ToolFontSet", "Developer/DesktopDialogs", "Developer/LocalizationTools", "Developer/AssetTextSource", "Developer/UiBudgetAnalysis", "Developer/UiBudgetModels", "Developer/UiSampleContent", "Developer/UiAssetTools", "Developer/MeshComponentCook", "Developer/LevelMeshBatching", "Developer/LevelMeshBatchingCommandlets", "Developer/MeshCommandlets", "Developer/PlumeCommandlets", "Developer/PoseRetargetCommandlets", "Runtime/MotionWarpingWorld", "Runtime/ControlRig", "Runtime/ControlRigAnimation", "Developer/ControlRigTools", "Runtime/WorldText"];

    // Engine plugin modules whose tests EngineTests runs (Docs/Design/BuildTargets section 3.9 BD40), as "<plugin path under Engine/Plugins>/<module>".
    // The tests live in <plugin>/Source/<module>/Tests/ and include module Private headers as <Module/Private/...> through <plugin>/Source. The
    // EngineTests target enables these plugins (EngineTestsTarget.Plugins); EngineTests links their modules.
    private static readonly string[] PluginTestModules = ["Importers/UnrealExchange/UnrealExchange", "Importers/GltfImporter/GltfImporter", "Importers/UsdImporter/UsdImporter", "Samples/UiInventorySample/UiInventorySample", "Samples/UiInventorySample/UiInventorySampleTools", "Samples/UiConversationSample/UiConversationSample", "Samples/UiConversationSample/UiConversationSampleTools", "Runtime/RenderTrace/RenderTrace", "Runtime/RenderTrace/RenderTraceMaterial", "Runtime/ScreenCanvas/ScreenCanvas", "Samples/PlumeMousePositionSample/PlumeMousePositionSample", "Runtime/Foliage/Foliage", "Runtime/Foliage/FoliageTools", "Editor/PlantGraph/PlantGraph", "Editor/PlantGraph/PlantGraphTools", "Editor/PlantGraph/PlantGraphExport", "Editor/HlodBuilder/HlodBuild", "Editor/TextureGraph/TextureGraph", "Editor/TextureGraph/TextureGraphTools"];

    // Editor plugin modules whose tests EditorTests runs, spelled like PluginTestModules. The EditorTests target enables these plugins.
    private static readonly string[] EditorPluginTestModules = ["Editor/EditorAgent/EditorAgent", "Runtime/Foliage/FoliageEditor", "Editor/MeshModeling/MeshModelingTools",
        "Editor/MeshModeling/MeshOperations", "Editor/MeshModeling/MeshModelingEditor", "Editor/HlodBuilder/HlodEditor", "Editor/TextureGraph/TextureGraphGpu", "Editor/TextureGraph/EditorTextureGraph"];

    // Engine modules EngineTests links (only the top modules tests use; lower dependencies propagate).
    private static readonly string[] EngineTestDependencies = ["Attenuation", "SaveGame", "VoiceChat", "VirtualTextureTypes", "Font", "Hlod", "GameFonts", "WorldSave", "NetBase", "NetSocket", "NetTransport", "NetSession", "NetReplication", "NetPrediction", "NetBots", "NetGame", "ModularGameplay", "ProceduralMesh", "GameplayDebugger", "GameFeatures", "GameFeaturesCook", "Abilities", "AbilityCues", "AbilityFeatures", "AbilitiesCook", "ProductCookProcessors", "NetDiagnostics", "DedicatedServer", "IgnisCommandlets", "ProductAssetHooks", "NetCommandlets", "NetLoad", "NetBotTool", "NetTestFixtures", "HttpRequest", "HttpCache", "RasterCodec", "RemoteImage", "UiRemoteImage", "PlatformWindowTestFixtures", "UiCore", "UiFramework", "ConsoleUi", "GameConsole", "ToolElements", "UiRender", "UiWidget", "UiScreens", "WebBrowser", "UiWebBrowser", "WebBrowserChromium", "UiWorld", "SubtitleUi", "PlatformWindow", "Physics", "Navigation", "Terrain", "TerrainMaterial", "TerrainTools", "StaticLightingTypes", "StaticLighting", "StaticLightingWorld", "StaticLightingCook", "IgnisCore", "IgnisCpu", "IgnisRunner", "Ignis", "InputActions", "CurveAssets", "CurveAssetTools", "FontTools", "CurveAtlas", "CurveAtlasTools", "Engine", "Gameplay", "GameplayTasks", "Ai", "PropertyBinding", "StateTree", "StateTreeDebug", "BehaviorTreeDebug", "GameplayStateTree", "WorldConditions", "SmartObjects", "GameplayInteractions", "WorldIntegration", "Graphics", "RenderBase", "RenderGraph", "RendererShaders", "Renderer", "ShaderCore", "ThirdPartyStore", "PinnedWarp", "ShaderToolLoader", "ShaderCompiler", "DevelopmentShaderProvider", "ShaderFormatVulkan", "VulkanGraphics", "OpenGLGraphics", "D3D12Graphics", "SpatialIndex", "DynamicMesh", "DynamicMeshFramework", "MotionWarping", "AnimationBudget", "IkRig", "IkRigAnimation", "PoseRetarget", "PoseRetargetAnimation", "PoseRetargetTools", "Tags", "PolyteData", "MeshSource", "MeshTools", "MeshReduction", "PolyteBuild", "MeshRepresentation", "Cloth", "Animation", "AnimationTools", "AnimationRuntime", "AnimationGraph", "AnimationGraphTools", "AnimationDebug", "Material", "MaterialSchema", "MaterialCompiler", "MaterialCook", "MaterialRuntime", "Texture", "TextureStreaming", "ImageCodec", "VdbCodec", "TextureTools", "SparksTestHost", "SparksTools", "SparksDictionaryExport", "ScriptRuntime", "ScriptWorld", "ScriptInput", "ScriptAudio", "ScriptRendering", "ScriptSave", "ScriptAssets", "ScriptPrefab", "ScriptStreaming", "ScriptTerrain", "ScriptGame", "ScriptModules", "ScriptEval", "ScriptLevelHooks", "EngineAssets", "AssetDatabase", "AssetCommandlets", "AssetNugget", "AssetCooker", "EditorAssetSource", "EditorAssetSourceHost", "TargetProfiles", "Audio", "AudioOpus", "AudioMiniaudio", "EngineAudio", "GameplayAudio", "SoundGraph", "SoundGraphTools", "PlumeVm", "Plume", "PlumeSchema", "PlumeCompiler", "PlumeCook", "PlumeTools", "EnginePlume", "PlumeRender", "AudioTools", "DialogueTools", "NodeGraph", "NodeGraphTools", "TextLayoutBackend", "TextCatalog", "SplashScreen", "UiWindowHost", "ToolFontSet", "Prefab", "PrefabEditor", "WorldStreamingEditor", "HlodBuildInterface", "WorldStreaming", "DesktopDialogs", "LocalizationTools", "AssetTextSource", "UiBudgetAnalysis", "UiBudgetModels", "UiSampleContent", "UiAssetTools", "MeshComponentCook", "LevelMeshBatching", "LevelMeshBatchingCommandlets", "MeshCommandlets", "PlumeCommandlets", "PoseRetargetCommandlets", "MotionWarpingWorld", "ControlRig", "ControlRigAnimation", "ControlRigTools", "WorldText"];

    // Libraries included by the EngineTests shader tool external library tests (Programs/FoundationTests/Engine), the MeshTools MikkTSpace reference
    // comparison test, the font library tests (Docs/Design/Font section 8.5, FT1), the Jolt physics link test (Docs/Design/PhysicsJoltAdapter.ko.md
    // section 10.5, JL1), the DetourCrowd tests (Docs/Design/Navigation section 7.7, NV7a1, NV7a2), the Embree link test (Docs/Design/Ignis section
    // 14.10.2, IG5a), the case mapping comparison against ICU (Docs/Design/Localization section 5.10, LZ12) and the ImageCodec JPEG tests that write
    // fixtures through libjpeg. Headers enter only through this executable's Private includes (adapter approach) and must produce zero warnings under the engine warning rules (Docs/Design/ShaderSystem section 8). libtiff and OpenEXRCore
    // have process-wide state, so only ImageCodec depends on them (BD29) and the TIFF and EXR tests write fixtures through the ImageCodec encode API
    // (Docs/Design/AssetSystem section 12.10.1).
    private static readonly string[] EngineThirdPartyHeaders = ["VulkanHeaders", "SpirvReflect", "SpirvCross", "SpirvTools", "MikkTSpace", "FreeType", "LibPng", "Msdfgen", "Jolt", "LibJpegTurbo", "Recast", "Embree", "Icu"];

    // Third-party libraries with process-wide state (ThirdParty.json globalState) among EngineThirdPartyHeaders, and the test sources that use them
    // directly. Physics owns Jolt, Navigation owns Recast, IgnisCpu owns Embree and TextLayoutBackend owns Icu; only the Monolithic engine runner may consume them beside their
    // owners (GlobalStateTestConsumer — Docs/Design/BuildTargets section 3.8 BD29 test executable exception, revision 38). The Modular runner leaves
    // the libraries off and skips these sources (the Monolithic runner runs them).
    private static readonly string[] GlobalStateThirdPartyHeaders = ["Jolt", "Recast", "Embree", "Icu"];

    private static readonly string[] GlobalStateDirectSources =
    [
        "Programs/FoundationTests/Engine/ThirdPartyEmbreeTests.cpp",
        "Programs/FoundationTests/Engine/ThirdPartyJoltTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsAdapterTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsArticulatedSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsBodyDisableSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsBodyValueSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsBodyValueSetterSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsComponentQueryTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsCompoundSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsConstraintBreakTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsConstraintDriveTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsConstraintSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsConstraintRadialLimitTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsConstraintRestitutionTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsConstraintSoftLimitTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsContactSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsCookedShapeTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsCylinderTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsDeformableMeshSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsDofSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsFaceIndexTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsForceSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsHeightfieldCookTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsHeightfieldSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsIndexedBodyTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsMaterialMaskTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsMaterialTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsSharedShapeSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsSleepSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsSweepFaceTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsTriangleMeshSceneTests.cpp",
        "Engine/Source/Runtime/Physics/Tests/PhysicsWeldSceneTests.cpp",
        "Engine/Source/Runtime/Navigation/Tests/NavCrowdUpstreamTests.cpp",
        "Engine/Source/Runtime/Navigation/Tests/NavCrowdPatchTests.cpp",
        "Engine/Source/Runtime/Navigation/Tests/NavCrowdAvoidanceTests.cpp",
        "Engine/Source/Runtime/Navigation/Tests/NavCrowdPathTests.cpp",
        "Engine/Source/Runtime/Navigation/Tests/NavCrowdBoundaryTests.cpp",
        "Engine/Source/Runtime/Navigation/Tests/NavCrowdQueryTests.cpp",
        "Engine/Source/Runtime/Navigation/Tests/NavEqsQueryTests.cpp",
        "Engine/Source/Runtime/Navigation/Tests/NavDebugDrawInputsTests.cpp",
        "Engine/Source/Runtime/Navigation/Tests/NavDebugDrawTests.cpp",
        "Engine/Source/Runtime/Navigation/Tests/NavDebugLabelsTests.cpp",
        "Engine/Source/Runtime/Navigation/Tests/NavSurfaceRebuildTests.cpp",
        "Engine/Source/Runtime/Navigation/Tests/NavTileRasterTests.cpp",
        "Engine/Source/Runtime/TextLayoutBackend/Tests/CaseMappingIcuTests.cpp"
    ];

    // Unity build (Docs/Design/UnityBuildPch.ko.md section 9.3). Test sources keep their file-local helpers and TEST bodies in a namespace
    // unique to the file (<file>_file), so helpers with the same name in two sources never meet in one batch. The sources below stay standalone
    // translation units: their helpers are used from another namespace of the same file (specializations of rocks templates for test types,
    // host service macros, probes called from the runner), so they cannot be enclosed mechanically.
    private static readonly string[] UnityStandaloneSources =
    [
        "Core/Source/Runtime/Base/Tests/BaseTests.cpp",
        "Core/Source/Runtime/Config/Tests/ConsoleInputTests.cpp",
        "Core/Source/Runtime/Core/Tests/BinnedAllocatorFailureControls.cpp",
        "Core/Source/Runtime/Core/Tests/LogSystemTests.cpp",
        "Core/Source/Runtime/Core/Tests/LogTemplateLocationProbe.cpp",
        "Core/Source/Runtime/Core/Tests/LogTemplateTests.cpp",
        "Core/Source/Runtime/Core/Tests/MemoryAllocatorEdgeTests.cpp",
        "Core/Source/Runtime/Core/Tests/OperatorNewCounter.cpp",
        "Core/Source/Runtime/Core/Tests/StackAllocatorTests.cpp",
        "Core/Source/Runtime/Core/Tests/StringFormatTests.cpp",
        "Core/Source/Runtime/MetaSchema/Tests/LaneTransferTests.cpp",
        "Core/Source/Runtime/ModuleLoader/Tests/ModuleLoaderFailureControls.cpp",
        "Core/Source/Runtime/ModuleLoader/Tests/ModuleLoaderTests.cpp",
        "Core/Source/Runtime/ObjectRuntime/Tests/DestroyRequestedFailureTests.cpp",
        "Core/Source/Runtime/ObjectRuntime/Tests/ObjectDiscardTests.cpp",
        "Core/Source/Runtime/ObjectRuntime/Tests/Reflection/PropertyPathTests.cpp",
        "Core/Source/Runtime/ObjectRuntime/Tests/Reflection/RequiredCheckContextTests.cpp",
        "Core/Source/Runtime/ObjectRuntime/Tests/TypeConvenienceTests.cpp",
        "Core/Source/Runtime/ObjectSerialization/Tests/ArrayGraphTests.cpp",
        "Core/Source/Runtime/ObjectSerialization/Tests/StructGraphTests.cpp",
        "Core/Source/Runtime/PlatformBase/Tests/FileFailureControls.cpp",
        "Core/Source/Runtime/PlatformBase/Tests/ProcessProbe.cpp",
        "Engine/Source/Runtime/RenderBase/Tests/GpuTraceTests.cpp",
        "Engine/Source/Runtime/RenderBase/Tests/RenderLaneTests.cpp",
        "Engine/Source/Runtime/RenderBase/Tests/RenderSettingsTests.cpp",
        "Engine/Source/Runtime/RenderGraph/Tests/RenderGraphLifecycleTests.cpp",
        "Engine/Source/Runtime/RenderGraph/Tests/RenderGraphReuseTests.cpp",
        "Engine/Source/Runtime/RenderGraph/Tests/RenderGraphSharedDataTests.cpp",
        "Engine/Source/Runtime/World/Tests/WorldReflectionTests.cpp",
        // Jolt headers bring STL headers and std names into the JPH namespace; keep them out of the unity batches of other tests.
        "Programs/FoundationTests/Engine/ThirdPartyJoltTests.cpp",
        "Programs/FoundationTests/Private/LoggerProcessProbe.cpp",
        "Programs/FoundationTests/Private/NumberCorpus.cpp",
    ];

    // Modules the tests of a module may use besides that module's compile environment (Docs/Design/BuildTargets section 3.5 BS1b): fixture modules,
    // test-only tools and modules an integration test exercises. The include ownership check lets the tests in <module>/Tests include only headers of
    // the module, the public and Tests areas of the modules its compile environment sees, and the public and Tests areas of these modules (with the
    // public areas of their public environment). Keep each list to what the tests include.
    private static readonly Dictionary<string, string[]> TestGroupModules = new(StringComparer.Ordinal)
    {
        // The blackboard asset tests (Docs/Design/AiRuntime section 2.11) save and load blackboard packages with the asset test scene support,
        // hold the fixture struct ComboPoint in Struct keys and bind the world's ComponentAssetLoader to their AssetManager.
        // The AI move task tests (Docs/Design/AiRuntime section 7.10) put the NavigationWorldSubsystem in the game world.
        // The sight tests (Docs/Design/AiRuntime section 9.14) put the PhysicsWorldSubsystem in the game world to block line traces.
        // The script node tests (Docs/Design/AiRuntime section 14.12) compile Sparks classes (test only, SR-D1) with the script runtime and script
        // world test support and run them in a world with the ScriptWorldSubsystem.
        // The default tree sound test (Docs/Design/AudioSystem section 3.60.4) cooks its clip data with AudioTools.
        // The behavior tree step tests (Docs/Design/AiRuntime section 17.7) record and browse the steps with BehaviorTreeDebug.
        ["Ai"] = ["AiTestFixtures", "AssetTestFixtures", "AudioTools", "BehaviorTreeDebug", "ConfigTestFixtures", "ContentHashing", "EngineAssets", "ObjectSerialization", "Navigation", "Physics",
            "ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost", "ReflectionTestFixtures"],
        // The event settings tests (Docs/Design/AnimationComposition section 8.8) store the fixture settings in clips and compositions.
        ["Animation"] = ["AnimationTestFixtures", "AssetTestFixtures", "ContentHashing"],
        // The composition data tests (Docs/Design/AnimationComposition) cook their clips with the asset test scene support of Animation/Tests.
        ["AnimationRuntime"] = ["AnimationTestFixtures", "AssetTestFixtures", "ContentHashing"],
        // CompositionDataTestSupport.h: the window tests read their settings from cooked compositions (Docs/Design/MotionWarping section 4.7).
        ["MotionWarping"] = ["AnimationTestFixtures", "AssetTestFixtures", "ContentHashing", "Mesh", "ModuleLoader"],
        // The component tests move meshes with the scenes of the WorldIntegration tests and characters with the scene of the Gameplay tests, and
        // set targets from a Sparks script. The load tests read cooked compositions.
        ["MotionWarpingWorld"] = ["Ai", "AnimationGraph", "AssetRuntime", "AssetTestFixtures", "Config", "ConfigTestFixtures", "ContentHashing",
            "CurveAssets", "Engine", "EngineAssets", "Gameplay", "Mesh", "Navigation", "ObjectSerialization", "Physics", "ReflectionTestFixtures", "ScriptRuntime", "ScriptWorld", "SparksCompiler",
            "SparksTestHost"],
        // The world tests (Docs/Design/AnimationBudget section 5.1) move meshes with the scenes of the WorldIntegration tests, look at them with a
        // player, set the parameters through the config test support and turn the budget on from a Sparks script.
        ["AnimationBudget"] = ["AssetRuntime", "AssetTestFixtures", "Config", "ConfigTestFixtures", "ContentHashing", "CurveAssets", "EngineAssets",
            "Gameplay", "Mesh", "ModuleLoader", "ObjectSerialization", "Physics", "ReflectionTestFixtures", "ScriptRuntime", "ScriptWorld",
            "SparksCompiler", "SparksTestHost", "WorldIntegration", "WorldTestFixtures"],
        // The StateTree compile tests (Docs/Design/StateTree section 3.10) build trees from the fixture nodes and round trip the asset package.
        // The trace tests (section 14.9) read the recorded runs back with StateTreeDebug.
        ["StateTree"] = ["StateTreeTestFixtures", "AssetTestFixtures", "ContentHashing", "StateTreeDebug", "TraceAnalysis", "TraceCapture"],
        // The world condition tests (Docs/Design/SmartObject section 2.7) build and evaluate expressions of the fixture conditions.
        ["WorldConditions"] = ["WorldConditionsTestFixtures", "AssetRuntime", "AssetTestFixtures", "ContentHashing"],
        // The smart object tests (Docs/Design/SmartObject section 3.7) build templates from the fixture behaviors, round trip the asset package
        // and set the default policies through the config test support. The runtime tests (sections 4.10 and 4.11) test the tags of the fixture tag
        // owner actor, load cooked definitions into a world with the cooked scene support of the AI tests and edit the component definition field.
        // The entrance tests (section 5.5) use a world with physics, a navmesh and a character. The collection tests (section 7.4)
        // save a level with an editor-only actor. The drawing tests (section 8.9) mark components as selected in the render scene.
        ["SmartObjects"] = ["SmartObjectsTestFixtures", "WorldConditionsTestFixtures", "Ai", "AiTestFixtures", "AssetTestFixtures", "Config", "ConfigTestFixtures",
            "ContentHashing", "EngineAssets", "Gameplay", "Navigation", "Physics", "WorldIntegration", "WorldTestFixtures"],
        // The IK rig tests (Docs/Design/IkRig section 5.5) build rig assets, among them one with the solver of the fixture module, and round
        // trip the asset package.
        ["IkRig"] = ["IkRigTestFixtures", "AssetRuntime", "AssetTestFixtures", "ContentHashing"],
        // The IK rig node tests (Docs/Design/IkRig section 5.5) play graphs with the scenes of the AnimationGraph tests, compile a graph that uses
        // a rig asset with the scenes of the AnimationGraphTools tests and turn the node off through the config test support. The component tests
        // attach skeletal meshes with the scenes of the WorldIntegration tests and give goals from a Sparks script.
        ["IkRigAnimation"] = ["AnimationGraphTools", "AnimationTools", "AssetTestFixtures", "Config", "ConfigTestFixtures", "ContentHashing",
            "ObjectSerialization", "Physics", "ReflectionTestFixtures", "ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost",
            "WorldIntegration", "WorldTestFixtures"],
        // The control rig asset tests (Docs/Design/ControlRig section 8.11) save, cook and load rig packages with the asset test scene support.
        ["ControlRig"] = ["AssetRuntime", "AssetTestFixtures", "ContentHashing"],
        ["ControlRigTools"] = ["AssetTestFixtures", "ContentHashing"],
        // The control rig node tests (Docs/Design/ControlRig section 11.7) play graphs with the scenes of the AnimationGraph tests, compile a graph
        // that uses a rig asset, turn the node off through the config test support and attach meshes with the component scene of IkRigAnimation. The component
        // tests cook a rig with the cooked scene of the Ai tests, place a prefab that holds a rig, drive one with input actions and capture warnings with
        // WarpWarningLog.h of the MotionWarpingWorld tests.
        ["ControlRigAnimation"] = ["Ai", "AnimationGraphTools", "AnimationTools", "AssetRuntime", "AssetTestFixtures", "Config", "ConfigTestFixtures",
            "ContentHashing", "ControlRig", "Gameplay", "IkRigAnimation", "Input", "InputActions", "MotionWarpingWorld", "ObjectSerialization", "Physics", "Prefab", "ReflectionTestFixtures", "ScriptRuntime",
            "ScriptWorld", "SparksCompiler", "SparksTestHost", "WorldIntegration", "WorldTestFixtures"],
        ["PoseRetarget"] = ["PoseRetargetTestFixtures", "IkRigTestFixtures", "AssetRuntime", "AssetTestFixtures", "ContentHashing"],
        // The pose retarget node tests (Docs/Design/PoseRetarget section 5.3) play graphs with the scenes of the AnimationGraph tests, compile a graph
        // that uses a retarget asset, turn the node off through the config test support and attach meshes with the component scene of IkRigAnimation.
        ["PoseRetargetAnimation"] = ["PoseRetargetTestFixtures", "IkRigTestFixtures", "Ai", "AnimationGraphTools", "AnimationTools", "AssetRuntime",
            "AssetTestFixtures", "Config", "ConfigTestFixtures", "ContentHashing", "Engine", "EngineAssets", "Gameplay", "IkRig", "IkRigAnimation",
            "ObjectSerialization", "Physics", "PoseRetarget", "ReflectionTestFixtures", "ScriptRuntime", "ScriptWorld", "SparksCompiler",
            "SparksTestHost", "WorldIntegration", "WorldTestFixtures"],
        ["PoseRetargetTools"] = ["PoseRetargetTestFixtures", "IkRigTestFixtures", "AnimationTestFixtures", "AssetDatabase", "AssetRuntime", "AssetTestFixtures", "ContentHashing",
            "Curves"],
        // The gameplay interaction tests (Docs/Design/SmartObject section 6.6) run trees of the StateTree test scene on slots of the smart object
        // test world. The AI and behavior tree task tests move an agent on a navigation mesh with the scenes of the Ai and GameplayStateTree tests.
        // The Sparks tests (section 7.2) compile programs (test only, SR-D1) and run them in that world with a script session.
        ["GameplayInteractions"] = ["SmartObjects", "SmartObjectsTestFixtures", "WorldConditions", "WorldConditionsTestFixtures", "StateTree", "StateTreeTestFixtures",
            "GameplayStateTree", "GameplayStateTreeTestFixtures", "Ai", "AiTestFixtures", "AssetTestFixtures", "Config", "ConfigTestFixtures", "ContentHashing",
            "EngineAssets", "Gameplay", "Navigation", "Physics", "ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost"],
        // The saved world state tests (Docs/Design/SaveGame.ko.md section 7) take level bodies of the world fixture actors down and up.
        // The blocked place test respawns saved actors inside a colliding box (Docs/Design/PhysicsModule section 5.7).
        ["WorldSave"] = ["LevelAssets", "ObjectSerialization", "Physics", "SaveGame", "SaveGameTestFixtures", "WorldTestFixtures"],
        // The save game tests (Docs/Design/SaveGame.ko.md, SV1 to SV3) store the fixture save classes, rewrite file headers with their own hash and
        // set save.directory through the config test support.
        ["SaveGame"] = ["SaveGameTestFixtures", "Config", "ConfigTestFixtures", "ContentHashing", "ObjectSerialization", "Task"],
        // The gameplay state tree tests (Docs/Design/StateTree chapter 12) build trees with the StateTree test scene and run them on actors.
        // The component asset tests load cooked trees into a world and read a cooked level body back. The AI task tests move an agent on a
        // navigation mesh and run environment queries. The script node tests (section 13.10) compile Sparks classes (test only, SR-D1) with the
        // script runtime and script world test support and run them in a world with the ScriptWorldSubsystem.
        ["GameplayStateTree"] = ["GameplayStateTreeTestFixtures", "StateTreeTestFixtures", "AssetTestFixtures", "ConfigTestFixtures", "ContentHashing",
            "EngineAssets", "LevelAssets", "WorldBody", "AiTestFixtures", "Navigation", "ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost",
            "StateTreeDebug", "TraceAnalysis", "TraceCapture"],
        ["AnimationTools"] = ["AnimationRuntime", "AnimationTestFixtures", "AssetTestFixtures"],
        // The animation graph asset tests (Docs/Design/AnimationGraph section 13.13) cook the clips and blends of the Animation test scene.
        ["AnimationGraphTools"] = ["AnimationTools", "AssetTestFixtures", "ContentHashing", "NodeGraphTools"],
        // The model tests reuse the editor asset session scene (EditorBackend/Tests/EditorAssetSessionTestSupport.h).
        // The Advanced Copy plan tests (Docs/Design/RocksStrata section 36.3 item 23) create a level with the level asset hooks to see it filtered.
        // The create menu test (Docs/Design/RocksStrata section 33.12 item 9) shapes menu labels with the GraphView test shaper.
        // The unknown type tests (Docs/Design/BuildTargets section 3.15) resolve the plugins of a project with ProjectPluginSet.
        ["AssetBrowser"] = ["AssetTestFixtures", "Curves", "GraphView", "LevelAssetsEditor", "Projects"],
        // The plugin processor cook test (Docs/Design/BuildTargets section 3.13) registers its set through ProductCookProcessors.
        ["AssetCommandlets"] = ["AssetTestFixtures", "CoreTypeBindings", "Curves", "ProductCookProcessors"],
        ["AssetCooker"] = ["AssetTestFixtures", "CoreTypeBindings", "Curves"],
        // The two-AssetManager tests (Docs/Design/AssetSystem section 22.4.1 AS5e3) build each AssetManager with CreateEngineAssetManager, the
        // rule the editor shell viewport shares with EngineAssets.
        // The type update tests (Docs/Design/ScriptRuntime/54-EI11.ko.md section 54.7) add and remove the types of a second fixture module.
        ["EditorAssetSource"] = ["AssetTestFixtures", "CoreTypeBindings", "CurveAssets", "CurveAssetsTestFixtures", "Curves", "EngineAssets", "ReflectionTestFixtures"],
        // The source host tests (Docs/Design/RocksStrata section 39.4 ES2) reuse the editor asset source scene and open a project on disk with the
        // command scene support; the context test compares with the command asset context. The product processor test registers
        // ProductCookProcessors with the host settings and checks the terrain and spline mesh level cookers (Docs/Design/Terrain section 9.7.5).
        // The script tests (Docs/Design/ScriptRuntime/54-EI11.ko.md section 54.7) compile a Sparks program with the script level hook test support
        // and cook with it on the prepare thread.
        // The created asset test (Docs/Design/RocksStrata section 33.12 item 16) cooks assets with default values through the asset commands.
        ["EditorAssetSourceHost"] = ["AssetCommandlets", "AssetTestFixtures", "CoreTypeBindings", "Curves", "ContentHashing", "HostConfig", "LevelAssets",
            "ObjectSerialization", "ProductAssetHooks", "ProductCookProcessors", "ReflectionTestFixtures", "ScriptGame", "ScriptLevelHooks", "ScriptRuntime", "ScriptWorld",
            "SparksCompiler", "SparksTestHost", "SparksVm", "TerrainTools", "World", "WorldBody", "WorldIntegration", "WorldTestFixtures"],
        ["AssetDatabase"] = ["AssetTestFixtures", "CoreTypeBindings", "Curves"],
        ["AssetNugget"] = ["AssetDatabase", "AssetRuntime", "AssetTestFixtures", "ObjectSerialization"],
        // The package event binding tests put the reflection fixture's event publisher and call target in a package (Docs/Design/EventReflection EV3a2).
        ["AssetRuntime"] = ["AssetTestFixtures", "CoreTypeBindings", "Curves", "ReflectionTestFixtures"],
        // The voice chat tests send packets of the Opus voice codec through the sender and receiver (Docs/Design/AudioSystem section 3.69.9).
        ["VoiceChat"] = ["AudioOpus"],
        // The Opus codec tests round-trip the AudioTools encoder through the AudioOpus decoder (AudioTools itself does not depend on it).
        // The dialogue package tests gather the localizable texts of the loaded packages (Docs/Design/AudioSystem section 3.59.6).
        ["AudioTools"] = ["AudioOpus", "LocalizationTools"],
        // The dialogue script command tests run the commands on a disk project, read the clips and lines back and write translation files
        // (Docs/Design/AudioSystem section 3.59.6).
        ["DialogueTools"] = ["AssetCommandlets", "AssetDatabase", "AssetTestFixtures", "AudioAssets", "AudioTools", "CoreTypeBindings", "Curves",
            "LocalizationTools", "TextCatalog"],
        ["Base"] = ["Core"],
        ["Compression"] = ["AsyncCompression", "Task"],
        ["CompressionTraining"] = ["Task"],
        // The cloth collision extraction tests build physics assets in test packages (ClothSimulation 11.2.5).
        ["Cloth"] = ["AssetTestFixtures", "ContentHashing"],
        ["Collision"] = ["ConfigTestFixtures"],
        // The font asset tests (Docs/Design/Font section 10 FV8) save and load packages with the asset test support.
        // The foliage type tests round trip foliage packages with the asset fixtures, and the settings tests read a Config test fixture context
        // (Docs/Design/Foliage/08-Fl1Details.ko.md). The cook processor tests classify dependencies of an index entry for target profiles.
        ["Foliage"] = ["Ai", "AssetTestFixtures", "Collision", "ConfigTestFixtures", "ContentHashing", "Engine", "EngineAssets", "Gameplay", "ObjectSerialization", "Physics", "WorldIntegration"],
        // The plant mesh tests cook meshes with the AI scene support (AiCookedSceneSupport.h).
        // The plant export tests write to a project in a memory file system and import a leaf mesh from a mesh source.
        ["PlantGraphExport"] = ["Animation", "AssetCommandlets", "AssetCooker", "AssetNugget", "AssetTestFixtures", "Material", "Mesh", "MeshSource", "MeshTools", "NodeGraph", "ObjectSerialization", "PhysicsAssets", "ProductAssetHooks"],
        ["PlantGraphTools"] = ["Ai", "AssetTestFixtures", "ConfigTestFixtures", "Engine", "EngineAssets", "Gameplay", "ObjectSerialization", "World"],
        // The foliage tool tests build on the display bench of the Foliage tests, which runs a game with cooked assets (Ai to Gameplay).
        ["FoliageTools"] = ["Ai", "AssetCooker", "AssetDatabase", "AssetNugget", "AssetTestFixtures", "Collision", "ConfigTestFixtures", "ContentHashing", "Engine", "EngineAssets", "Gameplay", "LevelAssets", "LevelAssetsEditor",
            "Material", "Mesh", "MeshSource", "ModuleLoader", "ObjectSerialization", "PhysicsAssets", "ProductCookProcessors", "TargetProfiles"],
        // The editor tests of foliage paint with the stroke benches of the FoliageTools tests and open levels with the EditorBackend session test
        // support.
        ["FoliageEditor"] = ["Ai", "AssetDatabase", "AssetTestFixtures", "Collision", "Config", "ConfigTestFixtures", "ContentHashing", "Engine", "EngineAssets", "Gameplay",
            "LevelAssets", "LevelAssetsEditor", "Material", "Mesh", "MeshSource", "ObjectSerialization", "Physics", "ProceduralMesh", "Tags", "Terrain",
            "WorldIntegration", "WorldTestFixtures"],
        // The bake-hlod tests open levels with the EditorBackend session test support.
        ["HlodEditor"] = ["AssetDatabase", "AssetTestFixtures", "HlodBuildInterface", "LevelAssets", "LevelAssetsEditor", "TargetProfiles", "WorldTestFixtures"],
        ["Font"] = ["AssetTestFixtures", "ContentHashing"],
        ["Config"] = ["ConfigTestFixtures", "CoreTypeBindings"],
        // The segment stream negative tests compress their payloads.
        ["Crypto"] = ["Compression"],
        ["Curves"] = ["CoreTypeBindings", "CurvesTestFixtures", "ObjectSerialization", "ReflectionText"],
        // The curve source tests hold the sources in a reflected fixture asset (CurveAssetsTestFixtures — reference structs live only in owners).
        ["CurveAssets"] = ["CurveAssetsTestFixtures"],
        // The curve table cook tests write and load packages with the asset test support (AssetTestSupport.h uses the fixture types).
        ["CurveAssetTools"] = ["AssetTestFixtures"],
        // The font importer tests (Docs/Design/Font section 14.11) import into the AssetDatabase test scene and open the files with
        // TextLayoutBackend. The cook tests (section 14.5) write packages with the font asset test scene and load them in an asset manager.
        // The prebaked font importer tests (section 16.10) cancel an import (Progress).
        ["FontTools"] = ["AssetTestFixtures", "ContentHashing", "CoreTypeBindings", "Curves", "Progress", "TextLayoutBackend"],
        // The game font service tests read the ui.font settings from a Config test fixture context (Docs/Design/Font section 15.6).
        ["GameFonts"] = ["AssetTestFixtures", "ConfigTestFixtures", "ContentHashing", "Font", "TextLayoutBackend"],
        // The console tests build their settings from a Config test fixture context.
        ["GameConsole"] = ["ConfigTestFixtures"],
        // The atlas cook test opens and saves editor packages with the AssetDatabase test scenes (Tests headers) and cooks the atlas with
        // the texture processor (CurveAssets 4.3, AssetSystem 12.14 A5j2c); the hook tests register the Texture hooks under the atlas hooks.
        ["CurveAtlasTools"] = ["AssetTestFixtures", "AssetDatabase", "AssetCooker", "TargetProfiles", "TextureTools", "CoreTypeBindings", "Curves"],
        // The structural edit tests build an editor world with the world fixture actors and components (Docs/Design/RocksStrata section 17.11).
        // The asset editing tests open test asset packages in an editor package set (Docs/Design/RocksStrata section 19.10).
        // The asset session group copy test (Docs/Design/Prefab/31-GroupDuplicate.ko.md section 16.39 PA1f3c3) includes the prefab and product hook headers.
        // The Tryout Sparks test (Docs/Design/ScriptRuntime/35-EI6f.ko.md section 32.93 f-D1) starts the script game service and checks the world service.
        // The Sparks button press test compiles a script class with the compiler and presses its button (section 18.6).
        ["EditorBackend"] = ["ObjectSerialization", "ReflectionTestFixtures", "WorldTestFixtures", "AssetTestFixtures", "ContentHashing", "Prefab", "PrefabEditor", "ProductAssetHooks", "ScriptGame", "ScriptWorld", "SparksCompiler", "StaticLightingWorld"],
        // The sound preview tests save sound packages in an editor asset session (EditorBackend/Tests/EditorAssetSessionTestSupport.h —
        // Docs/Design/AudioSystem section 3.60.5).
        ["EditorAudio"] = ["AssetTestFixtures", "ConfigTestFixtures"],
        // The graph screen session model tests open a graph test asset in an editor package set like the EditorBackend graph editing tests
        // (Docs/Design/NodeGraph section 11.4 NG5a).
        ["GraphView"] = ["ObjectSerialization", "AssetTestFixtures", "ContentHashing"],
        // The mesh details tests (Docs/Design/MeshEditor section 8.10) open mesh packages with the editor asset session test scene of EditorBackend.
        // The mask reader tests (MeshMaskReaderTests.cpp) load textures through the AssetRuntime manager test rig.
        ["EditorMesh"] = ["Animation", "AssetRuntime", "AssetTestFixtures"],
        // The blend edit tests (Docs/Design/AnimationBlend section 10.10) open blend packages with the same session test scene.
        // The blend grid tests record icons with the GraphView test icon probe (GraphViewTestIconProbe.h).
        // The event comparison tests (Docs/Design/AnimationComposition section 13.14.3) put the fixture settings into events.
        ["EditorAnimation"] = ["AnimationTestFixtures", "AssetTestFixtures", "GraphView"],
        // The static mesh draft tests (Docs/Design/DynamicMesh section 4.8) read a component of a physics world, save the asset with the
        // editor asset session test scene of EditorBackend and build it.
        ["DynamicMeshFramework"] = ["ConfigTestFixtures", "MeshTools", "ObjectSerialization", "Physics", "Projects", "ScriptRuntime", "ScriptWorld",
            "SparksCompiler", "SparksTestHost", "Task"],
        ["EditorProceduralMesh"] = ["AssetTestFixtures", "ContentHashing", "MeshTools", "Physics", "Task"],
        // The curve cell tests (Docs/Design/RocksStrata section 29.8, stage ST6d23) edit the curve sources of a fixture asset in the editor asset
        // session test scene of EditorBackend.
        ["EditorCurves"] = ["AssetTestFixtures", "ContentHashing", "CurveAssetsTestFixtures", "GraphView"],
        // The input asset duplicate tests (Docs/Design/InputActions/09-Editor.ko.md section 9.10) create and copy assets in the editor asset
        // session test scene of EditorBackend. The mapping row and cell tests measure text with the GraphView test shaper (GraphViewTestShaper.h).
        ["EditorInputActions"] = ["AssetTestFixtures", "ContentHashing", "EditorBackend", "GraphView"],
        // The mesh batch job tests (Docs/Design/RocksStrata section 56.6) batch levels of the editor level session test scene of EditorBackend.
        ["LevelMeshBatchingEditor"] = ["AssetTestFixtures", "Config", "ContentHashing", "LevelAssetsEditor", "Mesh", "PrefabEditor", "Tags", "WorldIntegration",
            "WorldTestFixtures"],
        // The mesh tool tests (Docs/Design/MeshModeling section 2.7) run fake tools on a dynamic mesh, a worker and an object registry.
        ["MeshModelingTools"] = ["Animation", "CurveAssets", "Input", "ReflectionTestFixtures", "Task"],
        // The Toolbox tests (Docs/Design/MeshModeling section 4.4) open the skeletal mesh editor window of EditorMesh on a mesh of the editor asset
        // session test scene.
        ["MeshModelingEditor"] = ["Animation", "AssetTestFixtures", "SkeletonView"],
        // The agent tool tests (Docs/Design/EditorAgent) edit levels of the editor level session test scene of EditorBackend.
        ["EditorAgent"] = ["AssetTestFixtures", "Config", "ContentHashing", "LevelAssetsEditor", "Tags", "WorldTestFixtures"],
        // The shell autosave tests write copies of test asset packages from an editor package set (Docs/Design/RocksStrata section 32.5).
        // The shell Sparks reload test (Docs/Design/ScriptRuntime/35-EI6f.ko.md section 32.98) starts a Tryout session with the EditorBackend
        // session test support and the script game service.
        // The level editor Sparks owner tests (Docs/Design/ScriptRuntime/38-EI6f3b.ko.md section 32.128) open a level session with the
        // EditorBackend level session test support, compile Sparks sources (test only, SR-D1) and write program folders with the script game
        // test support.
        // The asset thumbnail tests check thumbnail images (Docs/Design/RocksStrata section 52.6).
        // The shell WorldSettings class tests (Docs/Design/RocksStrata section 41.3) resolve the project class from a Config test fixture context.
        // The shell lighting build tests (Docs/Design/Ignis section 14.16.10) register the types a lighting build reads, copy the host target
        // profile and make a lighting data asset. PhysicsAssets: the shell asset kind tests create physical materials and masks.
        // The lighting view feed tests (Docs/Design/Ignis section 14.19.8, IG7g5b) adopt a level with baked lighting through the registry
        // fixture of StaticLightingWorld.
        // The class pick test (Docs/Design/RocksStrata section 33.12 item 16) creates an ability definition with an ability of the fixture.
        ["EditorFramework"] = ["Abilities", "AbilitiesTestFixtures", "AssetCooker", "AssetTestFixtures", "ConfigTestFixtures", "ContentHashing", "CoreTypeBindings", "Font", "Material",
            "ObjectSerialization", "PhysicsAssets", "RasterCodec", "ScriptDebug", "ScriptGame", "ScriptRuntime", "ScriptWorld", "SparksCompiler",
            "StaticLighting", "StaticLightingWorld", "Terrain", "Texture", "WorldTestFixtures"],
        ["Engine"] = ["ConfigTestFixtures", "WorldTestFixtures"],
        // The material preview tests edit a material package (EditorBackend documents) and store the preview shape in a Config test fixture
        // context (Docs/Design/MaterialEditor section 6.5). The pin element tests edit the TerrainMaterial nodes (section 7.7).
        ["EditorMaterial"] = ["AssetTestFixtures", "ConfigTestFixtures", "ContentHashing", "TerrainMaterial"],
        // The texture view tests upload cooked textures through the render caches (Docs/Design/TextureEditor.ko.md section 7.3).
        ["EditorTexture"] = ["AssetTestFixtures", "ContentHashing", "WorldIntegration"],
        // The font face tests import real font files into the editor asset session test scene of EditorBackend and open the font face
        // (Docs/Design/Font section 17.14).
        ["EditorFont"] = ["AssetTestFixtures", "ContentHashing", "FontTools", "WorldIntegration", "WorldText"],
        // The texture graph editor tests open packages in the editor asset session test scene of EditorBackend and show the graph with the
        // GraphView test commands and shaper (Docs/Design/TextureGraph.ko.md chapter 9).
        ["EditorTextureGraph"] = ["AssetTestFixtures", "ContentHashing"],
        // The texture graph shader test compiles the shaders of the plugin with the compile manager test support of ShaderCompiler
        // (Docs/Design/TextureGraph.ko.md section 10.7).
        ["TextureGraphGpu"] = ["ShaderCompiler", "ShaderCompilerCommon", "ObjectSerialization"],
        // The thumbnail load tests load cooked packages through the AssetRuntime manager test rig (Docs/Design/RocksStrata section 52.6). The
        // skeleton subject tests search the asset index of the EditorBackend session test support.
        ["EditorThumbnails"] = ["AssetTestFixtures", "ContentHashing", "EditorBackend"],
        // The renderer settings tests register the renderer CVars in a Config test fixture context (Docs/Design/Renderer section 22.9.2).
        // The OS file drop target round trip (Docs/Design/UiToolkit section 36.9).
        ["PlatformWindow"] = ["PlatformWindowTestFixtures"],
        // The volume lightmap table tests (Docs/Design/Renderer section 30.6.13) compare the merged bricks with the StaticLighting CPU
        // sampling.
        // The Polyte streaming tests encode meshes with the PolyteBuild test meshes (Docs/Design/Polyte section 7.2).
        ["Renderer"] = ["ConfigTestFixtures", "MeshReduction", "PolyteBuild", "PolyteData", "StaticLighting"],
        // Gameplay diagnostics tests drive the console commands through the Config test fixture context; the input asset tests
        // (InputActions IA6b) cook input context packages with the asset test scene support; the character movement collision tests
        // (Docs/Design/EngineRuntime section 35.11) put the PhysicsWorldSubsystem in the game world and the path following tests (section 39.7)
        // put the NavigationWorldSubsystem there (Gameplay itself depends on neither). The game start tests (Docs/Design/EngineRuntime
        // chapter 40 GM1a) boot HostSettings and read the LevelAssets MapsSettings section.
        // The haptic component tests (Docs/Design/InputActions section 10.8) load their assets with the ComponentAssetLoader of EngineAssets.
        // The character root motion tests (Docs/Design/AnimationComposition) put the root motion provider fixture component on a character.
        // The fixed step tests (Docs/Design/GameNetworking, network prediction) use the input and replicated types of the reflection fixture.
        ["Gameplay"] = ["AssetTestFixtures", "ConfigTestFixtures", "ContentHashing", "EngineAssets", "Physics", "Navigation", "HostConfig", "LevelAssets", "ReflectionTestFixtures", "WorldTestFixtures"],
        ["EngineAssets"] = ["AssetTestFixtures", "ConfigTestFixtures", "Curves", "ContentHashing"],
        // The EngineAudio settings test builds an engine on the Config test fixture context (audio.* CVars); the sidecar tests (AudioSystem 3.46 AU6b)
        // open a streamed bulk of an AssetManager test scene (AssetRuntime ManagerTestSupport.h uses the asset fixture types); the diagnostics
        // trace test (AudioSystem 3.49 AU8a) records into its own trace session and decodes it.
        ["EngineAudio"] = ["ConfigTestFixtures", "HostConfig", "AudioTools", "AudioOpus", "AssetTestFixtures", "TraceCapture", "TraceAnalysis"],
        // The player listener tests (Docs/Design/AudioSystem section 3.64.7, AU12) run a game with a local player on the null audio device.
        // The script tests (AU12c) share the script session of the GameplayInteractions tests.
        ["GameplayAudio"] = ["Engine", "EngineAudio", "Gameplay", "GameplayInteractions", "ModuleLoader", "ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost", "World"],
        ["ImageCodec"] = ["Compression", "ContentHashing"],
        // The subtitle display tests cook a WidgetAsset with the asset test scene support and register SubtitleUiSettings in a Config test
        // fixture context (Docs/Design/AudioSystem section 3.59.4).
        ["SubtitleUi"] = ["AssetTestFixtures", "ConfigTestFixtures", "ContentHashing"],
        // Input asset tests (InputActions IA6a) cook input asset packages with the asset test scene support; the function binding tests
        // (IA7) bind to the reflected handlers of InputActionsTestFixtures.
        ["InputActions"] = ["AssetTestFixtures", "InputActionsTestFixtures", "ContentHashing"],
        // The Inspector row tests show the world fixture components in an editor world document (Docs/Design/RocksStrata section 29.5); the asset reference
        // tests pick editable fixture assets from an editor asset session (section 29.8, ST6b3d detail 5). The World Settings panel tests
        // (section 41.3) open levels with the EditorBackend level session test support. The component catalog tests list the mesh component
        // types (WorldIntegration, section 47.6.1). The asset cell thumbnail tests fill raster images through the thumbnail test support
        // (section 52.6).
        // The editor button tests press the button fixture classes (section 29.8, ST6d).
        ["Inspector"] = ["WorldTestFixtures", "AssetTestFixtures", "Curves", "WorldIntegration", "RasterCodec", "ReflectionTestFixtures"],
        // The placement catalog tests list the world, gameplay and navigation actor types and the world fixture placement actors
        // (Docs/Design/RocksStrata section 36.4); the level viewport panel tests open a level in the editor asset session scene
        // (EditorBackend/Tests/EditorAssetSessionTestSupport.h — Docs/Design/RocksStrata section 37.12). The Shapes placement tests
        // place a StaticMeshActor and read its root StaticMeshComponent mesh (WorldIntegration — Docs/Design/RocksStrata section 36.3 item 24).
        // The level thumbnail test draws through the shell scene service on a recording device (Docs/Design/RocksStrata section 52.6).
        // The asset drop test fills the viewport scene view, which reads the render CVars of a Config test fixture context (section 42.10).
        // The level script reference test holds a value deeper than the path limit (Docs/Design/LevelScript section 11.10). The shared view
        // test reads the editor view of the effects World subsystem (EnginePlume — Docs/Design/RocksStrata section 37.21). The vertex snap
        // mesh tests load cooked meshes with the cooked scene of the Ai tests (Ai and Engine — Docs/Design/RocksStrata section 42.11).
        ["LevelEditor"] = ["WorldTestFixtures", "AssetTestFixtures", "ConfigTestFixtures", "ReflectionTestFixtures", "EnginePlume", "Gameplay", "Navigation", "WorldIntegration", "Graphics", "RenderBase",
            "UiRender", "SparksTools", "SourceCodeAccess", "Ai", "Engine"],
        // The metadata gather tests read the editor metadata fixture types (Docs/Design/Localization section 7.3 "LZ5a2d1 implementation rules").
        // The text-fix-ids tests compute the expected new ids with DeriveDuplicatedTextId ("LZ5c3e2a implementation rules").
        ["LocalizationTools"] = ["ReflectionTestFixtures", "AssetRuntime"],
        // The body gather tests encode World levels and prefab bodies with the WorldTestFixtures text actors
        // (Docs/Design/Localization section 7.3 "LZ5c3d2b implementation rules"). The editor package source tests reuse the AssetDatabase
        // test scene (AssetTestFixtures test assets, Curves values) to save level and prefab packages ("LZ5c3d2d", d2d3a). The session
        // tests point the engine folder at a temporary one (Projects SetEngineDirectoryOverride, d2d3b).
        ["AssetTextSource"] =
            ["WorldTestFixtures", "World", "LevelAssets", "LevelAssetsEditor", "Prefab", "ObjectSerialization", "Localization", "AssetTestFixtures",
             "Curves", "Projects"],
        // The settings screen tests register the world fixture settings structs in their own config context (Docs/Design/RocksStrata section 31.5).
        ["SettingsEditor"] = ["WorldTestFixtures"],
        // The translation panel tests write text files in a temporary repository with the LocalizationTools test support
        // (Docs/Design/Localization section 7.10, LZ18b).
        ["TranslationEditor"] = ["LocalizationTools"],
        // The sample command tests run the command in process with the asset command test scene (AssetCommandlets/Tests). TextureTools: the
        // texture importers the command imports the sample icon PNGs with (Docs/Design/UiToolkit/51-Ut5Completion/51.07-Ug3Design.ko.md UG3c4b).
        // FontTools and TextLayoutBackend: the font importer of the font commands (Docs/Design/Font sections 14.7 and 15.3). ToolFontSet: the
        // layout the engine font is compared with.
        ["UiSampleContent"] = ["AssetCommandlets", "AssetTestFixtures", "CoreTypeBindings", "Curves", "TextureTools", "FontTools", "TextLayoutBackend", "ToolFontSet"],
        // The inventory sample tests run the plugin command and validate --ui in process and open the written screen with a stand-in text shaper
        // (Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md UH3e3).
        ["UiInventorySampleTools"] = ["AssetCommandlets", "AssetTestFixtures", "CoreTypeBindings", "Curves", "ToolElements", "UiAssetTools", "UiWidget",
            "UiInventorySample", "UiScreens", "InputActions"],
        // The conversation sample tests drive the reel through a real World subtitle list (Docs/Design/UiToolkit/53-Ut6Completion/
        // 53.09-Uh4Design.ko.md section 53.9.6, UH4d), and the command tests open the written screens with a stand-in text shaper.
        ["UiConversationSample"] = ["ConfigTestFixtures", "World", "EngineAudio"],
        // The Plume mouse position sample tests compile a particle script that calls the port with the shared Plume compiler fixtures, run its
        // runtime on an effect instance of a game World (Engine, GameInstanceClient, PlayerController) built from the EnginePlume test
        // support's hand assembled system (asset and config fixtures, EngineAssets), and start the plugin module through ModuleLoader
        // (Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md section 9.23.7).
        ["PlumeMousePositionSample"] = ["PlumeTestFixtures", "PlumeCompiler", "PlumeSchema", "NodeGraph", "AssetTestFixtures", "ConfigTestFixtures",
            "ModuleLoader", "Engine", "EngineAssets"],
        ["UiConversationSampleTools"] = ["AssetCommandlets", "AssetTestFixtures", "CoreTypeBindings", "Curves", "ToolElements", "UiAssetTools", "UiWidget",
            "UiConversationSample", "UiScreens", "InputActions"],
        // The validate command and cook processor tests run the command and the cooker in process (AssetCommandlets/Tests).
        ["UiAssetTools"] = ["AssetCommandlets", "AssetTestFixtures", "CoreTypeBindings", "Curves", "UiWidget"],
        // The view model tests bind widget properties to the budget models (Docs/Design/UiToolkit/51-Ut5Completion/51.10-Ug6Design.ko.md UG6c).
        ["UiBudgetModels"] = ["UiWidget"],
        // MemoryFileSystem.h(AssetDatabase Tests — header only): the profile tests read layered JSON from memory.
        ["TargetProfiles"] = ["AssetDatabase"],
        // The sparse volume sequence import tests read the import progress through a progress hub (Docs/Design/Renderer section 48.11).
        ["TextureTools"] = ["AssetTestFixtures", "Compression", "CoreTypeBindings", "Curves", "Progress"],
        // The font text distance field tests (Docs/Design/UiToolkit section 49 UO1b) shape and place glyphs of the real Roboto face through the
        // TextLayoutBackend text libraries (TextLibrariesTestSupport.h); UiWindowHost itself never depends on the backend.
        // The accessibility tests read the window through the UI Automation client in PlatformWindowTestFixtures (section 53.14).
        // The font cache command tests run the console command on a Config test fixture context (Docs/Design/Font section 13).
        ["UiWindowHost"] = ["ConfigTestFixtures", "PlatformWindowTestFixtures", "TextLayoutBackend"],
        // The level body tests save and read the reflection fixture's declared-subobject owner (Docs/Design/LevelPackage 3.1). The WorldBody
        // commit root tests live here too: WorldBody has no World dependency, but its tests use Level objects and the world fixture types.
        ["LevelAssets"] = ["ReflectionTestFixtures", "WorldTestFixtures"],
        // The prefab body tests encode archetypes of the world fixture actors and read the bodies back with the graph loader.
        // The blocked place tests spawn prefabs inside a colliding box (Docs/Design/PhysicsModule section 5.7).
        ["Prefab"] = ["ContentHashing", "Physics", "ReflectionTestFixtures", "WorldTestFixtures"],
        // The prefab editor tests reuse the editor package set scenes of the AssetDatabase tests, and the game-form archetype cache test runs on
        // the AssetRuntime manager test rig (Docs/Design/Prefab section 11.5). The level placement tests save and open levels with prefab
        // placements through the level editor (Docs/Design/Prefab section 14.7 PF5e2).
        ["PrefabEditor"] = ["AssetTestFixtures", "ContentHashing", "CoreTypeBindings", "Curves", "Engine", "LevelAssets", "LevelAssetsEditor", "Physics", "ReflectionTestFixtures", "SaveGame", "WorldSave", "WorldStreaming", "WorldTestFixtures"],
        // The level mesh batching tests author levels with static mesh actors on the prefab placement scene, cook the batched prefab and trace
        // against it in a game world (Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md section 16.43.6).
        ["LevelMeshBatching"] = ["AssetTestFixtures", "ContentHashing", "CoreTypeBindings", "Curves", "LevelAssets", "LevelAssetsEditor",
            "LevelMeshBatchingTestFixtures", "Mesh", "Physics", "PrefabEditor", "WorldIntegration", "WorldTestFixtures"],
        // The HLOD source tests author levels with the mesh batching test scene and give its meshes material slots and a size
        // (Docs/Design/Hlod/04-Builders.ko.md section 4.1). The yard test saves a level in a project on disk (AssetCommandlets/Tests).
        ["HlodBuild"] = ["AssetCommandlets", "AssetDatabase", "AssetRuntime", "AssetTestFixtures", "ContentHashing", "CoreTypeBindings", "Curves", "Gameplay", "Hlod", "LevelAssets",
            "LevelAssetsEditor", "LevelMeshBatching", "LevelMeshBatchingTestFixtures", "Material", "Mesh", "Physics", "PrefabEditor", "ProductAssetHooks", "WorldIntegration",
            "TargetProfiles", "WorldTestFixtures"],
        // The level-mesh-batch tests author levels in a project on disk (AssetCommandlets/Tests) with the product asset hooks.
        ["LevelMeshBatchingCommandlets"] = ["AssetCommandlets", "AssetTestFixtures", "CoreTypeBindings", "Curves", "Gameplay", "LevelAssets",
            "LevelAssetsEditor", "Mesh", "Prefab", "PrefabEditor", "ProductAssetHooks", "WorldIntegration"],
        // The asset-import-lod tests import glTF files into a project on disk (AssetCommandlets/Tests) with the product asset hooks.
        ["MeshCommandlets"] = ["AssetCommandlets", "AssetDatabase", "AssetRuntime", "AssetTestFixtures", "ContentHashing", "Curves", "GltfImporter",
            "Mesh", "MeshSource", "MeshTools", "ProductAssetHooks"],
        // The clip-retarget tests put the assets of the PoseRetargetTools batch scene into a project on disk (AssetCommandlets/Tests).
        ["PoseRetargetCommandlets"] = ["PoseRetargetTools", "PoseRetargetTestFixtures", "IkRigTestFixtures", "AssetCommandlets", "AssetDatabase",
            "AssetRuntime", "AssetTestFixtures", "ContentHashing", "Curves", "ProductAssetHooks"],
        // The level editor tests reuse the editor package set scenes of the AssetDatabase tests (Docs/Design/LevelPackage 3.2).
        // The level travel tests put saved levels in a GameInstanceClient world (Docs/Design/WorldStreaming 4.3.1).
        // The cell engine tests stream a cooked map through a real engine asset manager (Docs/Design/WorldStreaming 4.7.3).
        // The level lighting cook tests author lighting data with atlas textures and its role tags (Docs/Design/Ignis section 14.17.8).
        ["LevelAssetsEditor"] = ["AssetTestFixtures", "ConfigTestFixtures", "ContentHashing", "CoreTypeBindings", "Curves", "EngineAssets", "Gameplay",
            "GraphicsTypes", "ReflectionTestFixtures", "StaticLightingCook", "StaticLightingWorld", "Texture", "WorldStreaming", "WorldTestFixtures"],
        // PhysicsAssets: the joined physical material table (Docs/Design/MaterialSystem section 21.5).
        ["Material"] = ["AssetTestFixtures", "ContentHashing", "PhysicsAssets"],
        // The dynamic pin tests write node properties with the reflection codec (SaveStructRecord) before reading them back as a node would.
        ["MaterialSchema"] = ["ObjectSerialization"],
        // The translator tests build material graphs whose node properties and pin values are written with the reflection codec; the MS2 completion
        // corpus compiles the generated material source with the shader compile manager and its test support (Docs/Design/MaterialSystem section 7.8).
        ["MaterialCompiler"] = ["ObjectSerialization", "RendererShaders", "ShaderCompiler"],
        // The material cook tests build editor packages with the asset test support and write node properties with the reflection codec
        // (Docs/Design/MaterialSystem section 12.8 MS3c), and tag real meshes with the mesh type hooks (section 12.8 MS3g). The development material
        // shader tests drive the development shader provider with cooked material bundles (section 11.6 SP-AS6). PhysicsAssets: the physical
        // materials that a physical material output lists (section 21.5).
        ["MaterialCook"] = ["AssetTestFixtures", "MaterialCompiler", "ShaderCompiler", "DevelopmentShaderProvider", "RendererShaders", "ShaderCompilerCommon", "ObjectSerialization", "CurveAssets", "CurveAtlas", "Curves", "Texture", "NodeGraph", "Mesh", "MeshTools", "PhysicsAssets", "UiRender"],
        ["Mesh"] = ["AssetTestFixtures", "MeshSource", "ContentHashing"],
        ["MeshSource"] = ["AssetTestFixtures", "CoreTypeBindings", "Mesh"],
        // The simple collision tests (moved from Mesh — PhysicsModule section 9.2 PH9a) store the shapes in a test asset fixture package; the
        // fixture header includes MeshSource and the asset test support includes ContentHashing. The physics asset tests (PH9b) use the same.
        ["PhysicsAssets"] = ["AssetTestFixtures", "MeshSource", "ContentHashing"],
        // The mesh type hook tests check the vertex input tag key and names (Docs/Design/MeshAnimationAssets section 5.6 MA8).
        // The static mesh cook physics tests (PhysicsModule 7.1.30 PH6e3b) compare cooked shapes with the Physics cook API, and the
        // project physics settings test (PH6e3c) reads them from a host settings context.
        // The distance field cook tests (Docs/Design/Renderer 37.5a) read the material types of the sections.
        ["MeshTools"] = ["AssetTestFixtures", "Cloth", "Compression", "CoreTypeBindings", "Curves", "Material", "MaterialSchema", "MeshRepresentation", "Physics", "Config", "HostConfig", "ImageCodec", "PolyteBuild", "Task"],
        // The spline mesh collision cooker tests (Docs/Design/EngineRuntime section 46.10 item 8) build editor mesh packages with the asset and mesh
        // source test support, cook a saved level and trace the cooked rows in the spline mesh world of the WorldIntegration tests.
        // The tag tests save a prefab that contains a spline mesh.
        ["MeshComponentCook"] = ["AnimationTools", "AssetTestFixtures", "ContentHashing", "CoreTypeBindings", "Curves", "LevelAssets", "MeshSource", "PhysicsAssets",
            "Prefab", "PrefabEditor", "WorldBody", "WorldIntegration"],
        // The distance field tests check thread independence with a worker scheduler; the BVH tests draw triangles from LcgFractionStream.
        ["MeshRepresentation"] = ["RenderBase", "Task"],
        // The cluster hierarchy tests check thread independence with a worker scheduler and find shared positions with MeshReduction.
        ["PolyteBuild"] = ["MeshReduction", "RenderBase", "Task"],
        // The lane transfer tests check the reflected fixture structs (Object references, weak references) against the schema rule.
        ["MetaSchema"] = ["ReflectionTestFixtures"],
        ["ModuleLoader"] = ["DynamicModuleTestApi"],
        // The publisher tests read the trace counters the registry owns (Docs/Design/GameNetworking section 10.2).
        ["NetBase"] = ["TraceCapture"],
        // The condition simulator tests run a server and clients on the in-process network test bed (Docs/Design/GameNetworking section 11.4).
        ["NetSocket"] = ["NetTestFixtures"],
        // The transport tests run endpoints on the in-process connection bed (Docs/Design/GameNetworking section 11.4) and read net.* values from a
        // sealed settings context.
        ["NetTransport"] = ["Config", "ConfigTestFixtures", "NetTestFixtures"],
        // The session tests join servers over the in-process network and read net.session values from a settings context.
        ["NetSession"] = ["Config", "ConfigTestFixtures", "NetTestFixtures"],
        // The registered type tests build schemas from the reflection fixture classes (Docs/Design/GameNetworking section 6.16). The object record
        // tests also run over the in-process connection bed (section 6.17).
        ["NetReplication"] = ["CoreTypeBindings", "Localization", "NetTestFixtures", "ReflectionTestFixtures"],
        // The world replication tests (Docs/Design/GameNetworking section 6.23) spawn the replicated fixture actors and place actors in a level
        // through the graph codec. A type registered after the world opened comes from the reflection fixture. The transform tests (section 6.36)
        // put the PhysicsWorldSubsystem in both worlds. The prefab tests (section 6.59) expand nested prefabs with the Prefab test scene, which
        // holds AssetTestFixtures packages. The content hash tests (section 6.70) start the engine on the cooked disk scene of the EngineAssets tests.
        ["NetGame"] = ["AssetTestFixtures", "Config", "ConfigTestFixtures", "ContentHashing", "Engine", "EngineAssets", "Gameplay", "Input", "NetReplication", "ObjectSerialization", "Physics", "ReflectionTestFixtures", "World", "WorldTestFixtures"],
        // The component request tests (Docs/Design/ModularGameplay section 3.8, MG2) run a game with the engine and the dump command in a
        // settings context. The init state tests (section 4.8, MG3) use the participants of the fixture module and
        // the script tests (MG4) compile Sparks sources against a session subsystem shared with the GameplayInteractions tests.
        ["ModularGameplay"] = ["Config", "ConfigTestFixtures", "Engine", "GameplayInteractions", "ModularGameplayTestFixtures", "ScriptRuntime", "ScriptWorld", "SparksCompiler",
            "SparksTestHost"],
        // The gameplay debugger tests (Docs/Design/GameplayDebugger section 3.8, GD2) run a game with a local player, key input and a settings
        // context that saves the user file. The free camera test (section 5.8, GD6) traces a wall in a World with the physics subsystem.
        ["GameplayDebugger"] = ["Config", "ConfigTestFixtures", "Engine", "GameFeatures", "Gameplay", "Input", "InputActions", "ModuleLoader", "Physics", "World"],
        // The game feature data tests (Docs/Design/ModularGameplay section 6.9, MG6b) build data assets with the actions of the fixture module in the
        // asset test registries, and the cook processor tests cook them like the asset cooker does.
        // The state machine tests (MG6c) run an engine with the feature subsystem on cooked data packages, a project descriptor and a settings context.
        // The game instance tests (MG6d) run a game with the actors and the script session of the ModularGameplay and GameplayInteractions tests.
        ["GameFeatures"] = ["AssetDatabase", "AssetTestFixtures", "Config", "ConfigTestFixtures", "ContentHashing", "Engine", "EngineAssets", "GameFeaturesTestFixtures",
            "GameplayInteractions", "InputActions", "ModuleLoader", "Projects", "ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost"],
        // The cooked game test (MG6d) cooks a plugin with the AssetCooker project scene and plays it with the GameFeatures game scene.
        ["GameFeaturesCook"] = ["AssetDatabase", "AssetTestFixtures", "Config", "ConfigTestFixtures", "ContentHashing", "CoreTypeBindings", "Engine", "EngineAssets",
            "GameFeatures", "GameFeaturesTestFixtures", "Gameplay", "ModularGameplay", "Projects", "TargetProfiles", "World"],
        // The ability system tests (Docs/Design/Abilities section 11.4, AB1) attach the attribute sets of the fixture module to actors of a world with
        // a tag dictionary and look for the abilities of a pawn in its player state. The preload tests load cooked effects with the cooked scene
        // support of the AI tests. The script tests (AB7a) compile Sparks abilities and bind them to the world and the asset registry.
        // The world save tests (AB8b) take level bodies down and up with the scene support of the WorldSave tests.
        // The trace tests (AB10c) read the records of the abilities channel back.
        ["Abilities"] = ["AbilitiesTestFixtures", "Ai", "AssetTestFixtures", "Collision", "Config", "ConfigTestFixtures", "ContentHashing", "Engine", "EngineAssets", "Gameplay", "Input",
            "InputActions", "LevelAssets", "ModuleLoader", "Physics", "SaveGame", "ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost", "TraceAnalysis", "TraceCapture", "WorldIntegration", "WorldSave", "WorldTestFixtures"],
        // The cue asset tests (AB6a) make cues with the effect test support and the elements of the fixture module.
        // The play tests (AB6b) read cooked cues with the cooked scene support of the AI tests. The element tests (AB6c) play cooked clips on the
        // deterministic audio engine and hand made Plume systems. The script tests (AB7f) bind Sparks cue actors with the script support of Abilities.
        ["AbilityCues"] = ["Abilities", "AbilitiesTestFixtures", "Ai", "AssetTestFixtures", "Audio", "AudioAssets", "AudioTools", "Collision", "Config", "ConfigTestFixtures", "ContentHashing",
            "CurveAssets", "Curves", "Engine", "EngineAssets", "EngineAudio", "EnginePlume", "Gameplay", "InputActions", "Localization", "ModuleLoader", "Plume", "PlumeTestFixtures", "PropertyBinding", "ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost", "World"],
        // The game feature action tests (AB10e) play a game with the GameFeatures game scene and make the ability kits with the effect test support.
        ["AbilityFeatures"] = ["Abilities", "AbilitiesTestFixtures", "AssetDatabase", "AssetTestFixtures", "Collision", "Config", "ConfigTestFixtures", "ContentHashing", "CurveAssets", "Curves",
            "Engine", "EngineAssets", "GameFeatures", "GameFeaturesTestFixtures", "Gameplay", "InputActions", "ModularGameplay", "ModuleLoader", "Projects", "PropertyBinding", "Tags", "World"],
        // The effect cook tests (AB2d3) make effects with the ability test support and cook them like the asset cooker does.
        ["AbilitiesCook"] = ["Abilities", "AbilitiesTestFixtures", "AbilityCues", "AssetDatabase", "AssetNugget", "AssetTestFixtures", "Collision", "Config", "ConfigTestFixtures", "ContentHashing", "CurveAssets", "Curves",
            "Gameplay", "InputActions", "PropertyBinding", "Tags", "TargetProfiles", "World"],
        // The cook tag dictionary tests (AB2d3) write tag sources of a project and its plugins to a temporary folder. The plugin cook
        // processor tests offer the registry as a host service of a module loader.
        ["ProductCookProcessors"] = ["AssetDatabase", "AssetTestFixtures", "ContentHashing", "ModuleLoader"],
        // The diagnostics tests watch the endpoints of the connection bed and run the net.* console commands in a settings context.
        ["NetDiagnostics"] = ["Config", "ConfigTestFixtures", "NetTestFixtures"],
        // The bot tests join a server session on the in-process network and replicate placed levels of the reflection fixture classes.
        ["NetBots"] = ["NetTestFixtures", "ReflectionTestFixtures"],
        // The bot tool tests serve their bots from a session on the in-process network (Docs/Design/GameNetworking section 7.58).
        // The sweep tests keep their files in memory (MemoryFileSystem.h of the AssetDatabase Tests, header only).
        ["NetBotTool"] = ["AssetDatabase", "NetTestFixtures"],
        // The input queue tests register the input and replicated types of the reflection fixture.
        ["NetPrediction"] = ["CoreTypeBindings", "ReflectionTestFixtures"],
        // The world navigation system tests (Docs/Design/Navigation 4.6 NV2e) read supported agents from a sealed settings context.
        // The gameplay debugger category tests (Docs/Design/GameplayDebugger section 4.5) look at characters of two agent sizes.
        ["Navigation"] = ["ConfigTestFixtures", "Gameplay", "ObjectSerialization"],
        // The terrain asset tests (Docs/Design/Terrain section 12.1, TN2a) use the asset test support, which includes ContentHashing. The
        // terrain actor tests (TN2b1) save and read the terrain actors with the graph codec. The terrain collision tests (TN3a) trace
        // the collision bodies in a World with the physics subsystem. The character walk test (TN3e) runs a game World with the Gameplay
        // character movement test support, which also includes Navigation. The render scene test (TN4b) connects a terrain to the real
        // RenderSceneSubsystem and render lane with the WorldIntegration scene test support, which includes the RenderBase recording device.
        // The combination tests (TN5e2) load derived materials through the component asset loader of EngineAssets.
        ["Terrain"] = ["AssetTestFixtures", "ConfigTestFixtures", "ContentHashing", "EngineAssets", "Gameplay", "Navigation", "ObjectSerialization", "Physics", "RenderBase", "WorldIntegration"],
        // The terrain material node tests (Docs/Design/Terrain section 14.6.3, TN5c1) compare the translation of the nodes with graphs of
        // built-in nodes through the translator test fixtures, and cook a terrain material for the real shader formats with the material
        // cook test support, so they use the same modules as the MaterialCook tests (that support header also includes Mesh, MeshTools,
        // NodeGraphTools and UiRender). PhysicsAssets: the referenced physical material.
        ["TerrainMaterial"] = ["AssetDatabase", "AssetTestFixtures", "ContentHashing", "Material", "MaterialCook", "Mesh", "MeshTools", "NodeGraph", "NodeGraphTools", "ObjectSerialization", "PhysicsAssets", "RendererShaders", "ShaderCompiler", "ShaderCompilerCommon", "Terrain", "Texture", "UiRender"],
        // The terrain tryout copy test (Docs/Design/Terrain section 12.1 "edit source hook", TN2f) encodes an edit World level with
        // LevelAssetsEditor and adopts it into a Tryout World with types registered by the asset test support; TN3c3 traces the copied
        // collision pairs in both Worlds with the physics subsystem. The editor display tests (section 7.8.6, TN6a3) draw a terrain with
        // the render send fixture of the Terrain tests, which registers the terrain console variables through a config fixture. The
        // spline mesh cook tests (section 8.13.9, TN10b2) cook a road mesh and its bent collision and load them into a game World.
        ["TerrainTools"] = ["AssetDatabase", "AssetTestFixtures", "ConfigTestFixtures", "ContentHashing", "EngineAssets", "LevelAssetsEditor",
            "MeshComponentCook", "MeshSource", "MeshTools", "ObjectSerialization", "Physics", "PhysicsAssets", "WorldIntegration"],
        // The lighting data asset tests (Docs/Design/Ignis section 14.6, IG1a) save and read LevelLightingData and its atlas texture
        // packages with the asset test support, which includes ContentHashing.
        ["StaticLighting"] = ["AssetTestFixtures", "ContentHashing", "ObjectSerialization"],
        // The registry tests cook lighting data and texture packages, adopt levels through a saved object graph and compare
        // copied entries field by field (SameValue needs the core value generated header) (Docs/Design/Ignis section 14.6.8 IG1b2).
        ["StaticLightingWorld"] = ["AssetTestFixtures", "ContentHashing", "CoreTypeBindings", "ObjectSerialization"],
        // The lighting data cook tests build lighting data and texture packages with the asset test support and read the cooked
        // package dependencies (Docs/Design/Ignis section 14.6.9 IG1c2a). The cook flow tests (IG1c2b) save a Cornell box level with
        // its lighting data, cook it with CookProject and the level cook processor, and load the cooked output through the AssetManager
        // test rig into a World with the level loader and the lighting registry.
        ["StaticLightingCook"] = ["AssetTestFixtures", "ContentHashing", "LevelAssets", "LevelAssetsEditor", "StaticLightingWorld", "World"],
        // The BakeScene format tests (Docs/Design/Ignis section 14.8.3, IG3c) take the chunks out of a written file and assemble damaged
        // files with valid hashes, so they compress chunks and hash them like the writer.
        ["IgnisCore"] = ["Compression", "ContentHashing"],
        // The bake scene extraction tests (Docs/Design/Ignis section 14.8.7, IG3d) build the Cornell box in an editor World with mesh
        // packages made in an editor package set (the asset database test support and the mesh tool test support build their sources), and
        // the sky cube and IES texture packages the texture decode reads (IG3d3). The material evaluator WARP comparison (Docs/Design/Ignis
        // section 14.9.2 IG4a2c, decision IGD52) compiles generated material sources with the shader compile test support
        // (ShaderManagerTestSupport.h) and draws them on a D3D12 WARP device through the Graphics device API.
        // Its cloud pass binds the renderer view constants and the shared shader parameter layouts (RenderData, RendererShaders).
        // The bake worker tests (section 14.10.12, IG5e) share the bake folder helper with the IgnisRunner tests. The publish tests (section 14.16.10,
        // IG7d2) save level assets and register the level asset hooks.
        // The bake-lighting tests build the Cornell box of the Ignis tests in a project on disk (Ignis/Tests, AssetCommandlets/Tests).
        ["IgnisCommandlets"] = ["AssetDatabase", "AssetRuntime", "AssetTestFixtures", "CoreTypeBindings", "Curves", "EnginePlume", "Gameplay", "GraphicsTypes", "IgnisCore",
            "LevelAssetsEditor", "Material", "MaterialSchema", "Mesh", "MeshSource", "MeshTools", "NodeGraph", "Prefab", "PrefabEditor", "ProductAssetHooks",
            "StaticLighting", "StaticLightingTypes", "Texture", "World", "WorldIntegration", "WorldStreaming"],
        // The preview feed tests (section 14.20, IG-V5) read the preview settings from a Config test fixture context.
        ["Ignis"] = ["AssetTestFixtures", "ConfigTestFixtures", "ContentHashing", "CoreTypeBindings", "Curves", "D3D12Graphics", "Graphics", "GraphicsTypes",
            "IgnisRunner", "ObjectSerialization", "LevelAssets", "LevelAssetsEditor", "Material", "MaterialRuntime", "Mesh", "MeshSource", "MeshTools", "PinnedWarp", "RenderData", "RendererShaders", "ShaderCompiler", "StaticLightingWorld", "Terrain", "Texture", "World",
            "WorldIntegration", "WorldTestFixtures"],
        // The bounds tests of the virtual texture volume (Docs/Design/VirtualTexture section 9.1.1) place boxes and a terrain in the level scene of
        // the terrain editor tests and look at the rows with the notification test shaper.
        ["VirtualTextureEditor"] = ["AssetDatabase", "AssetTestFixtures", "ConfigTestFixtures", "ContentHashing", "EngineAssets", "LevelAssets",
            "LevelAssetsEditor", "Material", "MaterialSchema", "Mesh", "ObjectSerialization", "PhysicsAssets", "Tags", "TerrainEditor", "TerrainTools", "Texture",
            "ToolElements", "WorldTestFixtures"],
        // The terrain editor drag merge tests (Docs/Design/Terrain section 5.7, TN2d4c2) turn the project setting
        // TerrainSettings::updateEditLayersDuringInteractiveChanges on through a config fixture (ConfigTestSupportSource). The world
        // service tests (TN2d4c3) open levels in the EditorBackend level session scene (EditorLevelSessionTestSupport.h — asset and
        // world fixtures, level assets, tags) and read layer info packages from its editor package set. The hole check tests (section 14.7.4
        // TN5f2) make material packages there. The edit mode tests (section 7.9.8 TN6b2) lay out a viewport element with a manual clock.
        // The layer thumbnail tests check thumbnail images (the EditorFramework thumbnail test support). The script brush code tests (section 18.7)
        // compile Sparks sources and bind them to an edited World.
        ["TerrainEditor"] = ["ConfigTestFixtures", "AssetTestFixtures", "WorldTestFixtures", "ContentHashing", "ObjectSerialization", "LevelAssets",
            "LevelAssetsEditor", "Tags", "AssetDatabase", "Material", "RasterCodec", "ScriptRuntime", "ScriptWorld", "SparksCompiler",
            "Texture", "TextureTools", "UiCore"],
        ["NodeGraph"] = ["ReflectionText"],
        ["NodeGraphTools"] = ["ReflectionTestFixtures"],
        ["ObjectRuntime"] = ["CoreTypeBindings", "GcSoak", "ObjectSerialization", "ReflectionTestFixtures"],
        ["ObjectSerialization"] = ["CoreTypeBindings", "ReflectionTestFixtures"],
        // The cooked shape tests (PhysicsModule 7.1.30 PH6e3a) recompute cooked byte hashes to reach the restore checks behind the hash check.
        // The spawn collision tests place the colliding box actor of the world fixtures (Docs/Design/PhysicsModule section 5.7).
        ["Physics"] = ["ConfigTestFixtures", "ContentHashing", "WorldTestFixtures"],
        ["PlatformBase"] = ["Core"],
        // The component tests trace against a real physics world, build a navmesh over the sections and save the component (Docs/Design/DynamicMesh
        // section 4.8). The script tests (section 4.5) compile Sparks programs (test only, SR-D1) and run them with a script session.
        ["ProceduralMesh"] = ["AssetTestFixtures", "ConfigTestFixtures", "ContentHashing", "Navigation", "ObjectSerialization", "Physics", "ScriptRuntime",
            "ScriptWorld", "SparksCompiler", "SparksTestHost", "Task"],
        ["ReflectionText"] = ["CoreTypeBindings", "ReflectionTestFixtures"],
        // The RenderBase tests also cover its integration with the engine (render settings through Config, GPU trace through TraceAnalysis, the
        // World render lane) and build resource maps from the generated shader parameter fixture structs (Docs/Design/ShaderSystem section 16.2 SSD64).
        ["RenderBase"] = ["Config", "ConfigTestFixtures", "CoreTypeBindings", "Engine", "ObjectRuntime", "ReflectionTestFixtures", "ReflectionText",
            "Serialization", "ShaderParameterTestFixtures", "TraceAnalysis", "World"],
        // The render graph parameter collector tests add passes from the generated shader parameter fixture structs (Docs/Design/ShaderSystem section
        // 16.2 SSD65).
        ["RenderGraph"] = ["ShaderParameterTestFixtures"],
        // The ShaderToolLoader tests drive the loaded tools through their C headers and hash fixture libraries.
        ["ShaderToolLoader"] = ["ContentHashing", "SpirvCross", "SpirvTools"],
        // The SoundGraph compiler tests write node property and pin value records with the reflection codec (Docs/Design/AudioSystem
        // section 3.57.17 AU10f3). The schema tests create every node type through the node menu (section 3.60a.6).
        ["SoundGraphTools"] = ["ObjectSerialization", "NodeGraphTools"],
        // The SoundGraph clip stream tests encode PCM16 platform data for resident compressed clips (Docs/Design/AudioSystem section 3.57.34
        // AU10f5e2).
        ["SoundGraph"] = ["AudioTools"],
        // The screen canvas text tests draw with the prebaked fonts of the world text test support (Docs/Design/ScreenCanvas.ko.md section 5.3).
        // The component tests compile Sparks with the engine schema (section 12.5).
        ["ScreenCanvas"] = ["AssetTestFixtures", "Font", "Gameplay", "ObjectSerialization", "ScreenCanvasBase", "ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost", "WorldText"],
        // The engine shader compile matrix (Docs/Design/EngineShaders section 7.6) compiles the engine shader types RenderBase registers; the shader
        // parameter struct tests compile the generated fixture structs (Docs/Design/ShaderSystem section 16.2 SSD58).
        // The renderer shader tests compile the mesh pass types with the shader compile manager test support (Docs/Design/Renderer section 21.11).
        ["RendererShaders"] = ["ShaderCompiler"],
        // The script runtime tests compile Sparks sources with the compiler (test only — ScriptRuntime does not depend on it, Docs/Design/
        // ScriptRuntime/README.ko.md SR-D1) and bind reflected fixture types and their generated binding schemas.
        ["ScriptRuntime"] = ["SparksCompiler", "SparksTestHost", "ReflectionTestFixtures", "AssetTestFixtures", "AssetRuntime", "ObjectSerialization", "CoreTypeBindings"],
        // The script world tests compile Sparks sources (test only, SR-D1) and reuse the script runtime test support (ScriptRuntimeTestSupport.h —
        // Tests header, Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md section 14 EI3b1c); the engine event tests publish from a reflected fixture
        // (EventBeacon — section 13 EI3d1a); the script trace tests decode the script channel (section 16 g3); the tag tests build the World tag
        // dictionary (section 22 a-D6) and bind the engine tag value fixture actor (section 22.5 EI5a2a); the CVar tests make a settings
        // context with the config test support (Docs/Design/ScriptRuntime/21-EI5d.ko.md section 25 d-D3); the World.System tests use the
        // systems of the script world fixture (section 19.16 of 15-EI3f.ko.md).
        ["ScriptWorld"] = ["ScriptRuntime", "SparksCompiler", "SparksTestHost", "ObjectSerialization", "ReflectionTestFixtures", "TraceCapture",
            "TraceAnalysis", "Tags", "WorldTestFixtures", "ConfigTestFixtures", "Physics", "LevelAssets", "WorldStreaming", "ScriptWorldTestFixtures"],
        // The script input tests compile Sparks sources (test only, SR-D1), reuse the script runtime and script world test support (Tests
        // headers), build the action name dictionary (Docs/Design/ScriptRuntime/20-EI5c.ko.md section 24.5 c2-D5) and cook InputContext
        // packages with the asset manager test rig (section 24.13 c4b-D7).
        ["ScriptInput"] = ["ScriptRuntime", "ScriptWorld", "ScriptAssets", "SparksCompiler", "SparksTestHost", "ObjectSerialization",
            "ReflectionTestFixtures", "AssetTestFixtures", "ContentHashing"],
        // The script audio tests compile Sparks sources (test only, SR-D1), reuse the script runtime, script world, asset manager and engine
        // audio test support (Tests headers) and cook SoundClip packages (Docs/Design/ScriptRuntime/26-EI5f.ko.md section 30.1 f-D9).
        ["ScriptAudio"] = ["ScriptRuntime", "ScriptWorld", "ScriptAssets", "SparksCompiler", "SparksTestHost", "ObjectSerialization",
            "ReflectionTestFixtures", "AssetTestFixtures", "AudioTools", "ContentHashing", "EngineAudio", "AudioAssets", "Engine", "ModuleLoader"],
        // The script rendering tests compile Sparks sources (test only, SR-D1), reuse the script runtime and script world test support and draw
        // through the render caches of the WorldIntegration test rigs (Docs/Design/RenderTargetTexture section 13.5).
        ["ScriptRendering"] = ["ScriptRuntime", "ScriptWorld", "ScriptAssets", "SparksCompiler", "SparksTestHost", "ObjectSerialization",
            "ReflectionTestFixtures", "AssetTestFixtures", "ContentHashing", "AssetRuntime", "Texture", "Material", "MaterialSchema", "Mesh",
            "Graphics", "RenderBase", "World", "WorldIntegration"],
        // The script save tests run compiled Sparks programs in a real engine with the script game and save game subsystems
        // (Docs/Design/SaveGame.ko.md section 8); they reuse the script program folder and save folder test support.
        ["ScriptSave"] = ["ScriptGame", "ScriptRuntime", "ScriptWorld", "SaveGame", "SaveGameTestFixtures", "SparksCompiler", "SparksTestHost", "Config",
            "ConfigTestFixtures", "ContentHashing", "ObjectSerialization", "Engine", "Gameplay", "World", "WorldSave", "LevelAssets",
            "WorldTestFixtures"],
        // The script asset tests compile Sparks sources (test only, SR-D1), reuse the script runtime and script world test support and cook
        // fixture asset packages with the asset test scene support (Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md section 29.5).
        ["ScriptAssets"] = ["ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost", "ObjectSerialization", "AssetTestFixtures", "ContentHashing"],
        // The script prefab tests compile Sparks sources (test only, SR-D1), reuse the script runtime and script world test support, encode a
        // fixture actor archetype and cook PrefabAsset packages with the asset manager test rig (Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md
        // section 29.21 b3-D5).
        ["ScriptPrefab"] = ["ScriptRuntime", "ScriptWorld", "ScriptAssets", "SparksCompiler", "SparksTestHost", "ObjectSerialization",
            "AssetTestFixtures", "ContentHashing", "WorldBody", "WorldTestFixtures"],
        // The script streaming tests compile Sparks sources (test only, SR-D1) and run them in the streaming world of the world streaming test
        // support, which runs with the physics world subsystem (Docs/Design/ScriptRuntime/52-EI4e.ko.md section 52.3).
        ["ScriptStreaming"] = ["ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost", "ScriptAssets", "WorldStreaming", "LevelAssets",
            "ObjectSerialization", "Physics", "WorldTestFixtures"],
        // The script terrain tests compile a script brush with the engine binding schemas (test only, SR-D1), reuse the script runtime and script
        // world test support and make render targets in the scene of an edited World (Docs/Design/Terrain section 18.8).
        ["ScriptTerrain"] = ["ScriptAssets", "ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost", "ObjectSerialization", "Texture",
            "WorldIntegration"],
        // The script program tests hash fixture module files for the program list (Docs/Design/ScriptRuntime/34-EI6e.ko.md section 32.92
        // EI6e2); the script game subsystem tests compile Sparks sources (test only, SR-D1), reuse the script runtime and script world test
        // support and set script.program_file through the config test support (EI6e3b). The edit bridge tests cook fixture asset packages
        // with the script asset test scene and build an action name dictionary (Docs/Design/ScriptRuntime/35-EI6f.ko.md section 32.111). The
        // engine example tests build the example package with the sparks command (Docs/Design/ScriptRuntime/53-EI12.ko.md section 53.5).
        ["ScriptGame"] = ["ContentHashing", "ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost", "ConfigTestFixtures",
            "ScriptAssets", "AssetTestFixtures", "ObjectSerialization", "InputActions", "SparksTools", "Projects"],
        // The script debugger tests compile Sparks sources and drive a real script game through the debug channel
        // (Docs/Design/SparksDebugger.ko.md section 8 DB4).
        ["ScriptDebug"] = ["ContentHashing", "ScriptRuntime", "ScriptWorld", "ScriptGame", "SparksCompiler", "SparksTestHost",
            "ConfigTestFixtures", "ReflectionTestFixtures", "Gameplay", "Tags"],
        // The external module tests write program lists with the script program test support and compile the modules they load into a
        // running game (Docs/Design/SparksRelease.ko.md section 7).
        ["ScriptModules"] = ["ContentHashing", "ScriptGame", "SparksVm", "AssetRuntime", "ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost", "ConfigTestFixtures", "Gameplay"],
        // The source eval tests write a program with its declarations and send source to a running game
        // (Docs/Design/SparksRelease.ko.md section 8).
        ["ScriptEval"] = ["ContentHashing", "ScriptGame", "SparksVm", "ScriptRuntime", "ScriptWorld", "SparksCompiler", "SparksTestHost", "ConfigTestFixtures", "Gameplay"],
        // The level hook tests compile Sparks sources (test only, SR-D1), reuse the script runtime, script world and script program folder
        // test support, register the asset fixture, reflection fixture and LevelAsset types and read class cook keys
        // (Docs/Design/ScriptRuntime/38-EI6f3b.ko.md section 32.129 EI6f3b2b). The Sparks level end-to-end tests save, cook and load levels
        // with world fixture actors and copy them into a Tryout world (Docs/Design/LevelPackage/03-SaveLoad.ko.md section 3.7 LP8b2).
        ["ScriptLevelHooks"] = ["ContentHashing", "ScriptRuntime", "ScriptWorld", "ScriptGame", "SparksCompiler", "SparksTestHost",
            "ReflectionTestFixtures", "AssetTestFixtures", "ObjectSerialization", "LevelAssets", "LevelAssetsEditor", "AssetNugget", "World",
            "Prefab", "PrefabEditor", "SparksVm", "WorldTestFixtures"],
        // The Plume VM tests measure the transcendental functions against the double reference (Docs/Design/Plume/07-PlumeVm.ko.md section 7.13)
        // and run the parallel chunk path on a worker scheduler (section 7.14).
        ["PlumeVm"] = ["DeterministicMath", "Task"],
        // The Plume asset tests write and read editor packages with the asset test rig (Docs/Design/Plume/04-AssetModel.ko.md section 4.11.5).
        // The simulation tests run the hand assembled system of the shared Plume test environment (PlumeTestFixtures PlumeHandSystem.h —
        // Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md section 8.22.11).
        ["Plume"] = ["AssetTestFixtures", "ContentHashing", "PlumeTestFixtures"],
        // The EnginePlume runtime data and World subsystem tests convert and run the hand assembled system (PlumeTestFixtures — section 8.22.11);
        // the PU7a renderer tests make mesh renderers and static meshes with the asset test rig (AssetTestFixtures, ContentHashing —
        // Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md section 10.14.9). The PU8g5 CollisionQuery port tests trace
        // against a physics World (Physics — Docs/Design/Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md section 9.22.8).
        // ModuleLoader: the port golden list starts the PlumeMousePositionSample plugin module to publish its port
        // (Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md section 9.23.4).
        ["EnginePlume"] = ["PlumeTestFixtures", "AssetTestFixtures", "ConfigTestFixtures", "ContentHashing", "Physics", "ModuleLoader"],
        // The Plume scene tests run effect components in a World with a render scene on the fake render resources of the WorldIntegration
        // render scene tests (RenderSceneTestSupport.h, RecordingDevice.h) and the hand assembled system of the EnginePlume tests
        // (Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md section 10.18.9).
        ["PlumeRender"] = ["PlumeTestFixtures", "AssetTestFixtures", "ConfigTestFixtures", "ContentHashing", "RenderBase", "MaterialSchema", "GraphicsTypes"],
        // The Plume schema tests write node property records (Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md section 6.11.6); the PU8a
        // port tests use the shared fixture ports and save graph owners with the asset test rig (Docs/Design/Plume/09-DataPorts/
        // 09.7-Pu8aPortFoundation.ko.md section 9.7.7).
        ["PlumeSchema"] = ["AssetTestFixtures", "ContentHashing", "ObjectSerialization", "PlumeTestFixtures"],
        // The Plume compiler tests build the system compile request from a system asset made with the asset test rig
        // (Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md PU4e2d) and assemble their graphs with the shared Plume test
        // environment (PlumeTestFixtures — Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md PU4f1c). The PU8d2b port
        // runtime tests run the simulation host on a worker scheduler (Task — Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md
        // section 9.10.9).
        ["PlumeCompiler"] = ["AssetTestFixtures", "ContentHashing", "PlumeTestFixtures", "Task"],
        // The Plume script source importer tests assemble their graphs with the shared Plume test environment (PlumeTestFixtures, PU4f1c); the system cook
        // processor tests (PU5h3b2) write and load cooked packages (ObjectSerialization, AssetTestFixtures, AssetRuntime, ContentHashing), use the nugget cache
        // (AssetNugget) and drive effect components in a World (EnginePlume, EngineAssets, World); the static mesh port cook tests place static mesh
        // actors as the port source (WorldIntegration — Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md PU8g3b).
        // The PU8g5c CollisionQuery cook tests run cooked systems in a physics World (PhysicsWorldSubsystem — Docs/Design/Plume/09-DataPorts/
        // 09.22-Pu8g5CollisionQueryPort.ko.md section 9.22.8). The PU6d3 static switch generator tests compile material variants with the material cook
        // test support (MaterialVariantSceneTestSupport.h through MaterialCookProcessorTestSupport.h: MeshTools, RendererShaders, UiRender — Docs/Design/
        // Plume/24-Revisions/24.183-Pu6d3StaticSwitchMaterial.ko.md). The effect channel script tests (PU11b1) run Sparks scripts in a
        // ScriptWorld session with the script world test support. The late write test sets a console variable with the config fixture.
        ["PlumeCook"] = ["PlumeTestFixtures", "ObjectSerialization", "ScriptWorld", "AssetTestFixtures", "ConfigTestFixtures", "EnginePlume", "EngineAssets", "AssetCooker", "AssetNugget", "AssetRuntime", "World", "ContentHashing", "WorldIntegration", "Physics", "MeshTools", "RendererShaders", "UiRender"],
        // The Plume tools tests make mesh renderers and static meshes in an editor package with the asset test rig and count the flipbook
        // warnings with the Plume log capture (PlumeTestFixtures — Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md section 10.17.8).
        ["PlumeTools"] = ["AssetTestFixtures", "ContentHashing", "PlumeTestFixtures"],
        ["ShaderCompiler"] = ["DeterministicMath", "DevelopmentShaderProvider", "RenderBase", "ShaderParameterTestFixtures"],
        // The replication size tests compare the compiler limits with the engine schema (NetReplication — Docs/Design/ScriptRuntime/56-EI7b.ko.md).
        ["SparksCompiler"] = ["Config", "HostConfig", "MetaSchema", "ModuleLoader", "NetReplication", "ObjectRuntime", "ReflectionText"],
        // The literal dictionary export tests build a settings context with the config test support and read the written file back with the
        // compiler reader (Docs/Design/ScriptRuntime/24-EI5h.ko.md section 28.6 h2-D3).
        ["SparksDictionaryExport"] = ["SparksCompiler", "ConfigTestFixtures"],
        ["SparksTestHost"] = ["Config", "HostConfig", "MetaSchema", "ModuleLoader", "ObjectRuntime", "ReflectionText"],
        ["SparksTools"] = ["Config", "HostConfig", "MetaSchema", "ModuleLoader", "ObjectRuntime", "ReflectionText", "ScriptDebug", "SparksDebugLink"],
        ["Task"] = ["TraceAnalysis"],
        // The startup culture tests call the module entry RegisterSettings on a config fixture (Docs/Design/Localization section 8.2).
        ["TextCatalog"] = ["Config", "ConfigTestFixtures", "ContentHashing", "CoreTypeBindings", "ModuleLoader"],
        ["Texture"] = ["AssetTestFixtures", "ObjectSerialization"],
        ["TraceCapture"] = ["TraceAnalysis"],
        ["TraceControl"] = ["ConfigTestFixtures", "CoreTypeBindings", "TraceAnalysis"],
        // The tool element tests reuse the UiFramework test benches (RichTextTestSupport.h, RegionMapCheck.h, BasicsBench.h — Tests headers).
        ["ToolElements"] = ["UiFramework"],
        // The material brush tests build UiMaterialDesc parameter tables (Docs/Design/UiToolkit section 41.4 b2).
        ["UiCore"] = ["MaterialSchema"],
        // The UI material pass filter tests write material shader traits (Docs/Design/UiToolkit section 41.4 b1). The UI renderer GPU trace
        // test reads the recorded GPU scopes through TraceAnalysis (Docs/Design/UiToolkit section 50.2 UB2).
        ["UiRender"] = ["MaterialRuntime", "TraceAnalysis"],
        // The widget event binding tests bind widget events to a reflected function of the reflection fixture (Docs/Design/UiToolkit section 21.5a).
        // The view model long source path tests bind through the UiWidget fixture view models (Docs/Design/UiToolkit section 53.5.3 item 6).
        // The template load tests cook widget assets with the asset test scene support and read them through a real AssetManager (Docs/Design/
        // UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md section 53.9.8, UH4e).
        ["UiWidget"] = ["AssetTestFixtures", "ContentHashing", "InputActions", "ReflectionTestFixtures", "UiWidgetTestFixtures"],
        // The asset brush resolver tests load cooked texture and material packages through the AssetRuntime loader test rig (Docs/Design/
        // UiToolkit section 41.16, AB3). The input icon tests build InputIconSettings from a Config test fixture context (Docs/Design/UiToolkit
        // section 51.7 UG3a).
        // The world widget interaction tests trace rays against a real physics world (section 53.11).
        // The world widget surface tests read the required engine content list from the engine directory (section 53.11.7).
        // The engine font settings tests shape text with the real text libraries through FontText (Docs/Design/Font section 15.6).
        ["UiWorld"] = ["AssetTestFixtures", "ConfigTestFixtures", "ContentHashing", "Physics", "Projects", "TextLayoutBackend", "UiWindowHost"],
        // The render trace request tests answer the requests of the WorldIntegration scene rig and load a cooked physical material (Docs/Design/
        // MaterialSystem section 21.11 item 8).
        ["RenderTrace"] = ["AssetTestFixtures", "ConfigTestFixtures", "ContentHashing", "Material", "Mesh", "ObjectSerialization", "WorldTestFixtures"],
        // The render trace node tests (Docs/Design/MaterialSystem section 21.11) translate graphs with the MaterialCompiler test fixtures.
        ["RenderTraceMaterial"] = ["MaterialCompiler", "NodeGraph", "NodeGraphTools", "ObjectSerialization"],
        // The terrain material tests register the TerrainMaterial nodes and compare the hole layer name with Terrain. The render trace
        // material tests register the RenderTraceMaterial node (Docs/Design/UnrealExchange section 8.7 item 15).
        ["UnrealExchange"] = ["Animation", "AnimationRuntime", "AssetTestFixtures", "CoreTypeBindings", "Curves", "Mesh", "MeshTools", "RenderTraceMaterial", "Terrain", "TerrainMaterial"],
        // The World collision tests build the profile table from a Config test fixture context (Docs/Design/CollisionData.ko.md CD2).
        ["World"] = ["ConfigTestFixtures", "ContentHashing", "ObjectSerialization", "Task", "WorldTestFixtures"],
        // The world streaming tests adopt cells whose actor calls a test hook when it wakes (PrefabHookActor).
        // The blocking tests change the world_streaming.* CVars in a Config test fixture context (Docs/Design/WorldStreaming 4.7.4).
        ["WorldStreaming"] = ["ConfigTestFixtures", "WorldTestFixtures"],
        // The texture render cache tests load cooked texture packages through the AssetRuntime loader test rig (Docs/Design/RenderBase section
        // 18.5 item 8). The static mesh collision tests load meshes into a world with a physics scene (Docs/Design/PhysicsModule section 7.1.26).
        // The composition script session tests (Docs/Design/AnimationComposition section 6.11) compile Sparks sources (test only, SR-D1) and run
        // them in a world with the script runtime and script world test support.
        // The sparse volume texture test imports OpenVDB files into an editor package, cooks it and streams it through the render cache
        // (Docs/Design/Renderer section 48.11; TextureTools and AssetDatabase test headers, VdbCodec test file writer).
        // The root motion modifier tests use the recording modifier of WorldTestFixtures (Docs/Design/MotionWarping section 4.1).
        // The spline mesh tests compare the component values with the renderer formulas and the navigation export (Docs/Design/Renderer chapter 56).
        ["WorldIntegration"] = ["AnimationTestFixtures", "AssetDatabase", "AssetTestFixtures", "ConfigTestFixtures", "Navigation", "Physics", "Renderer", "ScriptRuntime", "ScriptWorld", "SparksCompiler", "TextureTools", "VdbCodec", "WorldTestFixtures"],
        // The world text tests draw cooked fonts of the Font tests, and the override test edits a prefab in the scene of the PrefabEditor tests
        // (Docs/Design/Font section 18.11).
        ["WorldText"] = ["AssetTestFixtures", "PrefabEditor", "WorldTestFixtures"],
        // The debugger category tests (Docs/Design/AnimationGraph section 20.5) play graphs with the component rigs of the WorldIntegration tests.
        ["AnimationDebug"] = ["Animation", "AnimationGraph", "AnimationRuntime", "Config", "Mesh", "ModuleLoader", "ObjectSerialization", "World"]
    };

    // Modules whose private headers (test access headers) the tests of a module include (Docs/Design/BuildTargets section 3.5 BS1b). Each entry is
    // an explicit test access to another module's internals.
    private static readonly Dictionary<string, string[]> TestGroupInternals = new(StringComparer.Ordinal)
    {
        // PackageInternal.h: the package writer internals the asset tests build packages with.
        ["Abilities"] = ["AssetRuntime"],
        ["AbilityCues"] = ["Abilities", "AssetRuntime"],
        ["AbilityFeatures"] = ["Abilities", "AssetRuntime", "GameFeatures"],
        ["AbilitiesCook"] = ["Abilities", "AssetRuntime"],
        ["ProductCookProcessors"] = ["AssetRuntime"],
        ["Ai"] = ["AssetRuntime"],
        // The texture preview tests build a texture cache on cooked packages; the texture view shares the shell preview renderer bench.
        ["EditorFramework"] = ["AssetRuntime"],
        // ShellUnsavedEdits.h: the Apply tests drive the shell unsaved edits with the shell test support (Docs/Design/MaterialEditor chapter 12).
        ["EditorMaterial"] = ["AssetRuntime", "EditorFramework"],
        ["EditorTexture"] = ["AssetRuntime", "EditorFramework"],
        // InspectorSource.h: the text render details test shows a component in the rows of the real details view.
        ["EditorFont"] = ["AssetRuntime", "EditorFramework", "Inspector"],
        // ShellUnsavedEdits.h: the Apply tests and the preview window tests drive the shell unsaved edits with the shell test support
        // (Docs/Design/AnimationBlend section 10, Docs/Design/AnimationGraph section 23).
        ["EditorAnimation"] = ["EditorFramework"],
        // The asset drop test gives the viewport a render target through the shell preview renderer bench.
        ["LevelEditor"] = ["AssetRuntime", "EditorFramework"],
        ["EditorThumbnails"] = ["AssetRuntime"],
        ["EditorProceduralMesh"] = ["AssetRuntime"],
        // InspectorAssetMenu.h: the curve and action cell tests pick assets from the open asset menu of the Inspector.
        ["EditorInputActions"] = ["AssetRuntime", "Inspector"],
        ["LevelMeshBatchingEditor"] = ["AssetRuntime"],
        ["EditorCurves"] = ["AssetRuntime"],
        ["AssetCooker"] = ["AssetRuntime"],
        ["EditorAssetSource"] = ["AssetRuntime"],
        ["EditorAssetSourceHost"] = ["AssetRuntime", "EditorAssetSource"],
        ["EditorFramework"] = ["AssetRuntime"],
        ["AssetDatabase"] = ["AssetRuntime"],
        ["LevelAssetsEditor"] = ["AssetRuntime"],
        ["MeshComponentCook"] = ["AssetRuntime"],
        ["LevelMeshBatching"] = ["AssetRuntime"],
        ["HlodBuild"] = ["AssetRuntime"],
        // SavedWorldFormat.h: the prefab streaming tests read the saved world state (Docs/Design/SaveGame.ko.md section 7).
        ["PrefabEditor"] = ["AssetRuntime", "WorldSave"],
        ["ScriptLevelHooks"] = ["AssetRuntime"],
        ["EngineAssets"] = ["AssetRuntime"],
        ["EngineAudio"] = ["AssetRuntime"],
        ["Gameplay"] = ["AssetRuntime"],
        ["GameplayStateTree"] = ["AssetRuntime"],
        ["InputActions"] = ["AssetRuntime"],
        ["ScriptAssets"] = ["AssetRuntime"],
        ["ScriptInput"] = ["AssetRuntime"],
        ["ScriptAudio"] = ["AssetRuntime"],
        ["ScriptRendering"] = ["AssetRuntime"],
        ["ScriptSave"] = ["AssetRuntime"],
        ["ScriptPrefab"] = ["AssetRuntime"],
        ["ScriptStreaming"] = ["AssetRuntime"],
        ["ScriptGame"] = ["AssetRuntime"],
        // The font asset and font cook tests load cooked font packages with the manager test support (FontManagerRig.h).
        ["Font"] = ["AssetRuntime"],
        ["FontTools"] = ["AssetRuntime"],
        ["GameFonts"] = ["AssetRuntime"],
        ["UiWidget"] = ["AssetRuntime"],
        ["UiWorld"] = ["AssetRuntime"],
        ["SubtitleUi"] = ["AssetRuntime"],
        ["SmartObjects"] = ["AssetRuntime"],
        ["IkRig"] = ["AssetRuntime"],
        ["PoseRetarget"] = ["IkRig", "AssetRuntime"],
        // IkRigAnimationSettings.h: the component tests attach meshes with the component scene of the IkRigAnimation tests.
        ["PoseRetargetAnimation"] = ["AssetRuntime", "IkRigAnimation"],
        // The same component scene, and PackageInternal.h through the cooked scene of the Ai tests.
        ["ControlRigAnimation"] = ["AssetRuntime", "IkRigAnimation"],
        ["PoseRetargetTools"] = ["AssetRuntime"],
        ["MeshCommandlets"] = ["AssetRuntime"],
        ["PoseRetargetCommandlets"] = ["AssetRuntime"],
        ["WorldIntegration"] = ["AssetRuntime"],
        ["MotionWarpingWorld"] = ["AssetRuntime"],
        ["AnimationBudget"] = ["AssetRuntime"],
        ["RenderTrace"] = ["AssetRuntime"],
        ["ProceduralMesh"] = ["AssetRuntime", "Navigation"],
        ["DynamicMeshFramework"] = ["ProceduralMesh"],
        // The cooked fonts of the Font tests and the asset manager rig of the AssetRuntime tests.
        ["WorldText"] = ["AssetRuntime"],
        // The same cooked fonts through the world text test support.
        ["ScreenCanvas"] = ["AssetRuntime"],
        ["StaticLightingWorld"] = ["AssetRuntime"],
        ["Terrain"] = ["AssetRuntime"],
        ["VirtualTextureEditor"] = ["AssetRuntime"],
        // AssetThumbnailKey.h, AssetThumbnailStore.h: the layer thumbnail tests use the thumbnail test support of the shell.
        ["TerrainEditor"] = ["AssetRuntime", "EditorFramework"],
        ["TerrainTools"] = ["AssetRuntime"],
        ["Foliage"] = ["AssetRuntime"],
        ["FoliageTools"] = ["AssetRuntime"],
        ["PlantGraphExport"] = ["AssetRuntime"],
        ["PlantGraphTools"] = ["AssetRuntime"],
        ["FoliageEditor"] = ["AssetRuntime"],
        ["HlodEditor"] = ["AssetRuntime"],
        ["StaticLightingCook"] = ["AssetRuntime"],
        ["GameFeatures"] = ["AssetRuntime"],
        ["GameFeaturesCook"] = ["AssetRuntime"],
        ["Ignis"] = ["AssetRuntime"],
        ["PlumeCook"] = ["AssetRuntime"],
        // The static mesh port tests load cooked mesh packages with the loader test support (LoaderTestSupport.h through PackageEditing.h).
        ["EnginePlume"] = ["AssetRuntime"],
        // The render scene test support of the Plume scene tests includes the asset manager internals (as the WorldIntegration tests).
        ["PlumeRender"] = ["AssetRuntime"],
        // AssetThumbnailKey.h, AssetThumbnailStore.h: the asset cell thumbnail tests run the thumbnail service on the in-memory store of
        // the EditorFramework thumbnail tests (Docs/Design/RocksStrata section 52.6).
        ["Inspector"] = ["EditorFramework"],
        // LevelStripAccess.h: the placed reference tests edit the saved entity links of a level (Docs/Design/GameNetworking section 6.51).
        // PackageInternal.h: the Prefab test scene of the prefab tests.
        // NetRpcWire.h: the rogue peer of the RPC tests writes Rpc frames no client would send (Docs/Design/GameNetworking section 8.16).
        // ChannelTestAccess.h (through NetJobTestSupport.h): the job tests end connections by using up the packet numbers and by breaking the sealer
        // (Docs/Design/GameNetworking section 7.42).
        ["NetGame"] = ["AssetRuntime", "Crypto", "Gameplay", "NetReplication", "World"],
        ["NetTransport"] = ["Crypto"],
        // LevelGraphTestAccess.h: the level body tests build level graphs the World edit path rejects (Docs/Design/LevelScript section 11.8).
        ["LevelAssets"] = ["World"],
        // VirtualMemoryTestAccess.h: the access overlap checker tests drive the virtual memory backend.
        ["Core"] = ["PlatformBase"]
    };

    // The asset test environment source (AssetEnv constructor) the editor runner compiles without the rest of the asset runtime tests.
    private const string AssetTestSupportDirectory = "Engine/Source/Runtime/AssetRuntime/Tests";

    private const string AssetTestSupportSource = AssetTestSupportDirectory + "/AssetTestSupport.cpp";

    // The config test fixture source (ConfigFixture constructor) the editor runner compiles without the rest of the config tests: the
    // terrain editor drag merge tests (Docs/Design/Terrain section 5.7, TN2d4c2) turn a project setting on through a config fixture.
    private const string ConfigTestSupportDirectory = "Core/Source/Runtime/Config/Tests";

    private const string ConfigTestSupportSource = ConfigTestSupportDirectory + "/ConfigTestSupport.cpp";

    // The recording device source the editor runner compiles without the rest of the RenderBase tests: the texture preview tests
    // (Docs/Design/TextureEditor.ko.md section 7.4) run the render lane on it, and the mesh editor section picking tests (Docs/Design/MeshEditor
    // chapter 13, MX5b) attach a stand-in renderer to the preview world.
    private const string RenderTestSupportDirectory = "Engine/Source/Runtime/RenderBase/Tests";

    private const string RenderTestSupportSource = RenderTestSupportDirectory + "/RecordingDevice.cpp";

    // The world text bench and the cooked fonts it draws, which the editor runner compiles without the rest of the WorldText and Font tests: the
    // text render details tests (Docs/Design/Font section 18.9) lay out a component that read a real font.
    private const string FontTestSupportDirectory = "Engine/Source/Runtime/Font/Tests";

    private const string WorldTextTestSupportDirectory = "Engine/Source/Runtime/WorldText/Tests";

    private static readonly string[] WorldTextTestSupportSources =
    [
        FontTestSupportDirectory + "/FontAssetScene.cpp", FontTestSupportDirectory + "/FontManagerRig.cpp",
        WorldTextTestSupportDirectory + "/TextRenderBench.cpp"
    ];

    // <plugin>/Source of a PluginTestModules entry ("Importers/UnrealExchange/UnrealExchange" -> "Engine/Plugins/Importers/UnrealExchange/Source").
    private static string PluginSourceDirectory(string module) => $"Engine/Plugins/{module[..module.LastIndexOf('/')]}/Source";

    // Module name of a PluginTestModules entry ("Importers/UnrealExchange/UnrealExchange" -> "UnrealExchange").
    private static string PluginModuleName(string module) => module[(module.LastIndexOf('/') + 1)..];

    protected abstract TestLayer Layer { get; }

    protected abstract string ExecutableName { get; }

    // Whether this runner belongs to a Modular target (every library module a shared library).
    protected virtual bool Modular => false;

    // Whether the runner also runs the PluginTestModules tests (and links those plugin modules): both engine layer runners do. The Modular one
    // loads the plugin modules from their plugin binaries folders (Docs/Design/ModuleLoader section 3.15 ML5a).
    private bool PluginTests => Layer == TestLayer.Engine;

    public override NativeModuleInput Configure(BuildContext context)
    {
        const string support = "Core/Source/Developer/TestSupport";
        bool objects = Layer != TestLayer.Core;
        bool editor = Layer == TestLayer.Editor;
        var directories = new List<string> { "Programs/FoundationTests/Private" };
        directories.AddRange(RuntimeTestModules.Select(module => $"Core/Source/Runtime/{module}/Tests"));
        directories.AddRange(DeveloperTestModules.Select(module => $"Core/Source/Developer/{module}/Tests"));
        if (editor)
        {
            directories.AddRange(EditorTestModules.Select(module => $"Engine/Source/Editor/{module}/Tests"));
            directories.AddRange(EditorPluginTestModules.Select(module => $"{PluginSourceDirectory(module)}/{PluginModuleName(module)}/Tests"));
        }

        if (objects && !editor)
        {
            directories.AddRange(ObjectTestModules.Select(module => $"Core/Source/Runtime/{module}/Tests"));
        }

        if (Layer == TestLayer.Engine)
        {
            directories.AddRange(EngineTestModules.Select(module => $"Engine/Source/{module}/Tests")
                .Where(directory => Directory.Exists(context.PathInRoot(directory))));
            if (PluginTests)
            {
                directories.AddRange(PluginTestModules.Select(module => $"{PluginSourceDirectory(module)}/{PluginModuleName(module)}/Tests"));
            }

            directories.Add("Programs/FoundationTests/Engine");
        }

        // One source group per tested module (Docs/Design/BuildTargets section 3.5 BS1b): the folder of its tests, the module, and its extra modules.
        SourceGroup[] groups = [.. directories.Where(directory => directory.EndsWith("/Tests", StringComparison.Ordinal))
            .Select(directory =>
            {
                string target = directory[..^"/Tests".Length];
                target = target[(target.LastIndexOf('/') + 1)..];
                return new SourceGroup(directory, target, TestGroupModules.GetValueOrDefault(target, []), TestGroupInternals.GetValueOrDefault(target));
            }),
            // The test support code (crash and file probes) reads PlatformBase internals. Its group targets the runner, so it sees the runner's
            // three areas, the public and Tests areas of the modules the runner's compile environment sees, and the PlatformBase internals.
            new SourceGroup(support, ExecutableName, [], ["PlatformBase"]),
            // The editor runner's single asset runtime test source (AssetTestSupportSource) sees the asset runtime tests area like the asset
            // runtime test group.
            .. (editor ? [new SourceGroup(AssetTestSupportDirectory, "AssetRuntime", ["AssetTestFixtures", "ContentHashing"])] : Array.Empty<SourceGroup>()),
            // The editor runner's single config test source (ConfigTestSupportSource) sees the config tests area like the config test group.
            .. (editor ? [new SourceGroup(ConfigTestSupportDirectory, "Config", TestGroupModules["Config"])] : Array.Empty<SourceGroup>()),
            // The editor runner's single render test source (RenderTestSupportSource) sees the RenderBase tests area. It needs RenderBase only, not the
            // modules of the whole RenderBase test group (the shader parameter fixture is outside the EditorTests closure).
            .. (editor ? [new SourceGroup(RenderTestSupportDirectory, "RenderBase", [])] : Array.Empty<SourceGroup>()),
            // The editor runner's world text test sources (WorldTextTestSupportSources) see the modules of the Font test group; the prefab scene of
            // the WorldText test group is not among them.
            .. (editor
                ?
                [
                    new SourceGroup(FontTestSupportDirectory, "Font", TestGroupModules["Font"], TestGroupInternals["Font"]),
                    new SourceGroup(WorldTextTestSupportDirectory, "WorldText", ["AssetTestFixtures"], TestGroupInternals["WorldText"])
                ]
                : Array.Empty<SourceGroup>())];

        // POSIX platforms use the shared test support implementation. Private/Common holds the platform-independent support (the
        // interleaving step scheduler state, Docs/Design/Synchronization section 14.3).
        directories.Add(context.Platform == NativePlatform.Windows ? $"{support}/Private/Win64" : $"{support}/Private/Posix");
        directories.Add($"{support}/Private/Common");
        var sources = context.Sources(directories.ToArray()).ToList();
        if (Layer == TestLayer.Engine && Modular)
        {
            var skipped = GlobalStateDirectSources.Select(context.PathInRoot).ToHashSet(StringComparer.OrdinalIgnoreCase);
            sources.RemoveAll(skipped.Contains);
        }

        // The asset editing tests use the asset test environment (AssetEnv), whose constructor is defined next to the asset runtime tests.
        // The terrain editor tests use the config fixture (ConfigFixture), whose constructor is defined next to the config tests.
        // The mesh editor tests use the recording graphics device (RecordingDevice), defined next to the render tests.
        // The font editor tests use the world text bench (TextBench), defined next to the world text tests.
        if (editor)
        {
            sources.Add(context.PathInRoot(AssetTestSupportSource));
            sources.Add(context.PathInRoot(ConfigTestSupportSource));
            sources.Add(context.PathInRoot(RenderTestSupportSource));
            sources.AddRange(WorldTextTestSupportSources.Select(context.PathInRoot));
        }

        sources.Add(context.PathInRoot(context.Configuration == NativeConfiguration.Asan
            ? $"{support}/Private/Asan/Enabled.cpp" : $"{support}/Private/Asan/Disabled.cpp"));
        string[] dependencies = Layer switch
        {
            TestLayer.Core => ["Launch", "Task", "Localization", "Serialization", "Compression", "AsyncCompression", "Crypto", "ContentHashing", "TraceCapture", "ModuleLoader", "Progress", "Projects", .. DeveloperTestModules],
            TestLayer.Foundation => ["Launch", "ObjectSerialization", "ReflectionText", "Config", "LogHost", "TraceControl", "HostConfig", "Localization", "Compression", "AsyncCompression", "Crypto", "ContentHashing", "TraceCapture", "ModuleLoader", "Progress", "Projects", .. DeveloperTestModules, .. ObjectDeveloperModules],
            TestLayer.Editor => ["Launch", "ObjectSerialization", "ReflectionText", "Config", "LogHost", "TraceControl", "HostConfig", "Localization", "Compression", "AsyncCompression", "Crypto", "ContentHashing", "TraceCapture", "ModuleLoader", "Progress", "Projects", .. DeveloperTestModules, .. ObjectDeveloperModules, .. EditorTestModules, .. EditorPluginTestModules.Select(PluginModuleName), .. EditorTestDependencies],
            _ => ["Launch", "ObjectSerialization", "ReflectionText", "Config", "LogHost", "TraceControl", "HostConfig", "Localization", "Compression", "AsyncCompression", "Crypto", "ContentHashing", "TraceCapture", "ModuleLoader", "Progress", "Projects", .. DeveloperTestModules, .. ObjectDeveloperModules,
                .. EngineTestDependencies, .. (PluginTests ? PluginTestModules.Select(PluginModuleName).ToArray() : Array.Empty<string>())]
        };

        // Object family tests depend on the reflection fixture module (config layer tests on ConfigTestFixtures, curve tests on CurvesTestFixtures). Generated headers (<ReflectionTestFixtures/*.generated.h>)
        // propagate through that module's public includes. Engine layer tests also depend on the World reflection fixture (WorldTestFixtures: save and path
        // test types that derive from World types), the asset fixture (AssetTestFixtures: test asset classes that derive from AssetRuntime's Asset) and the
        // shader parameter fixture (ShaderParameterTestFixtures: generated shader parameter structs, Docs/Design/ShaderSystem section 16.2) and the
        // input actions fixture (InputActionsTestFixtures: reflected handlers for the function binding tests, Docs/Design/InputActions section 5.1) and the
        // curve assets fixture (CurveAssetsTestFixtures: an asset holding the curve sources, Docs/Design/CurveAssets section 3.1) and the AI fixture
        // (AiTestFixtures: behavior tree test nodes, Docs/Design/AiRuntime section 3.9) and the Plume fixture (PlumeTestFixtures: script graph
        // assembly and run helpers, Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md PU4f1c) and the StateTree fixture
        // (StateTreeTestFixtures: state tree test nodes, Docs/Design/StateTree section 3.10) and the UiWidget fixture (UiWidgetTestFixtures: view
        // model classes with notifying object references, Docs/Design/UiToolkit section 53.5.3 item 6), the gameplay state tree fixture
        // (GameplayStateTreeTestFixtures: AI and World nodes, Docs/Design/StateTree chapter 12) and the SaveGame fixture
        // (SaveGameTestFixtures: save classes the tests store and load, Docs/Design/SaveGame section 9 SV2) and the world condition and smart object
        // fixtures (WorldConditionsTestFixtures, SmartObjectsTestFixtures: test conditions and slot behaviors, Docs/Design/SmartObject sections 2.7
        // and 3.7) and the script world fixture (ScriptWorldTestFixtures: World.System test classes, Docs/Design/ScriptRuntime section 19.16) and the
        // modular gameplay fixture (ModularGameplayTestFixtures: init state participants, Docs/Design/ModularGameplay section 4.8) and the game
        // feature fixture (GameFeaturesTestFixtures: feature actions, section 6.9) and the ability fixture (AbilitiesTestFixtures: attribute sets,
        // Docs/Design/Abilities section 11.4) and the level mesh batching fixture (LevelMeshBatchingTestFixtures: a mesh component subclass,
        // Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md section 16.43.6) and the IK rig fixture (IkRigTestFixtures: a solver of another module,
        // Docs/Design/IkRig section 5.5) and the pose retarget fixture (PoseRetargetTestFixtures: steps of another module, Docs/Design/PoseRetarget
        // section 5.6) and the animation fixture
        // (AnimationTestFixtures: clip event settings, Docs/Design/AnimationComposition section 8.8).
        string[] fixtures = Layer switch
        {
            TestLayer.Core => [],
            TestLayer.Foundation => ["ReflectionTestFixtures", "ConfigTestFixtures", "CurvesTestFixtures"],
            // The editor runner also builds an editor world for the structural edit tests (Docs/Design/RocksStrata section 17.11) and test asset
            // packages for the asset editing tests (section 19.10) and edits the curve sources of an asset (section 29.8).
            // The composition edit tests compare events with the animation fixture settings. The class pick test picks an ability of the ability fixture.
            TestLayer.Editor => ["ReflectionTestFixtures", "ConfigTestFixtures", "CurvesTestFixtures", "WorldTestFixtures", "AssetTestFixtures",
                "CurveAssetsTestFixtures", "AnimationTestFixtures", "AbilitiesTestFixtures"],
            _ => ["ReflectionTestFixtures", "ConfigTestFixtures", "CurvesTestFixtures", "WorldTestFixtures", "AssetTestFixtures", "ShaderParameterTestFixtures",
                "InputActionsTestFixtures", "CurveAssetsTestFixtures", "AiTestFixtures", "PlumeTestFixtures", "StateTreeTestFixtures", "UiWidgetTestFixtures", "GameplayStateTreeTestFixtures",
                "SaveGameTestFixtures", "WorldConditionsTestFixtures", "SmartObjectsTestFixtures", "ScriptWorldTestFixtures",
                "ModularGameplayTestFixtures", "GameFeaturesTestFixtures", "AbilitiesTestFixtures", "LevelMeshBatchingTestFixtures", "IkRigTestFixtures",
                "PoseRetargetTestFixtures", "AnimationTestFixtures"]
        };
        return new()
        {
            Name = ExecutableName,
            ModuleDirectory = "Programs/FoundationTests",
            Kind = NativeModuleKind.Executable,
            Sources = sources,
            Unity = RepositoryUnity.Effective(UnityMode.On, context),
            UnityExclude = UnityStandaloneSources.Select(context.PathInRoot).ToArray(),
            // Core/Source/Runtime (and Core/Source/Developer, Engine/Source/Runtime and Engine/Source/Developer for the engine layer): tests include
            // module Private headers and other modules' test support with the <Module/Private/...> and <Module/Tests/...> spellings. The repository root is not included (so headers of gitignored outputs, user directories and
            // nested working copies do not enter the include inventory).
            PrivateIncludeDirectories = [context.PathInRoot("Core/Source/Runtime"), context.PathInRoot($"{support}/Public"),
                .. (Layer == TestLayer.Engine ? [context.PathInRoot("Core/Source/Developer"), context.PathInRoot("Engine/Source/Runtime"),
                    context.PathInRoot("Engine/Source/Developer"), context.PathInRoot("Engine/Shaders")]
                    : Array.Empty<string>()),
                .. (editor ? [context.PathInRoot("Engine/Source/Editor"), .. EditorPluginTestModules.Select(module => context.PathInRoot(PluginSourceDirectory(module)))]
                    : Array.Empty<string>()),
                .. (PluginTests ? PluginTestModules.Select(module => context.PathInRoot(PluginSourceDirectory(module))).ToArray() : Array.Empty<string>())],
            // ROCKS_TEST_EDITOR_RUNNER: whether this runner is the CompileWithEditor EditorTests (BuildInfo tests check the editor macro against it).
            PrivateDefines = ["ROCKS_TESTING=1", editor ? "ROCKS_TEST_EDITOR_RUNNER=1" : "ROCKS_TEST_EDITOR_RUNNER=0"],
            // Third-party libraries the engine runner's adapter tests include directly (Docs/Design/BuildTargets section 3.5 BS3a).
            PrivateDependencies = Layer != TestLayer.Engine ? [] :
                Modular ? EngineThirdPartyHeaders.Except(GlobalStateThirdPartyHeaders).ToArray() : EngineThirdPartyHeaders,
            GlobalStateTestConsumer = Layer == TestLayer.Engine && !Modular,
            // ModuleLoader tests load DynamicModuleTestFixture at run time (Docs/Design/ModuleLoader section 3.8): it is linked into this
            // executable and has a module table row, but its headers stay off this module's include path; tests use DynamicModuleTestApi.
            PublicDependencies = [.. dependencies, .. fixtures, "DynamicModuleTestApi"],
            DynamicModules = ["DynamicModuleTestFixture"],
            SourceGroups = groups
        };
    }
}

public sealed class FoundationTests : TestsModule
{
    protected override TestLayer Layer => TestLayer.Foundation;

    protected override string ExecutableName => "FoundationTests";
}

public sealed class CoreFoundationTests : TestsModule
{
    protected override TestLayer Layer => TestLayer.Core;

    protected override string ExecutableName => "CoreFoundationTests";
}

public sealed class EngineTests : TestsModule
{
    protected override TestLayer Layer => TestLayer.Engine;

    protected override string ExecutableName => "EngineTests";
}

// Editor module test runner (Docs/Design/RocksStrata section 6.4, ST1b): only the Editor group module tests, without a window or device.
public sealed class EditorTests : TestsModule
{
    protected override TestLayer Layer => TestLayer.Editor;

    protected override string ExecutableName => "EditorTests";
}

// Engine layer runner of the Modular engine test target (EngineModular): the EngineTests sources, engine plugin tests included (Docs/Design/BuildTargets
// section 3.8 BS8e, Docs/Design/ModuleLoader section 3.15 ML5a).
public sealed class EngineModularTests : TestsModule
{
    protected override TestLayer Layer => TestLayer.Engine;

    protected override string ExecutableName => "EngineModularTests";

    protected override bool Modular => true;
}
