using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

public static partial class PolicyChecks
{
    private const string ModuleApiMacroRule = "module-api-macro";

    // 주석·리터럴을 지운 텍스트의 모듈 API 매크로 토큰이다(ROCKS_<MODULE>_API).
    private static readonly Regex ModuleApiMacroToken = new(@"\bROCKS_([A-Z0-9]+)_API\b", RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);

    /// <summary>
    /// 비공개 헤더지만 선언에 API 매크로를 붙이는 내부 헤더다(Docs/Design/BuildTargets 3.8절 BS8d2 규칙 5의 예외). 둘이다:
    /// <list type="bullet">
    /// <item>규칙 파일이 비공개 include 디렉터리로 다른 모듈에 일부러 보여 주는 헤더 — 다른 모듈이 링크한다(BS8d2 — AsyncCompression이 같은
    /// 코덱·블록 인코딩을 쓴다).</item>
    /// <item>시험이 부르는 내부 선언의 헤더 — Modular에서 시험은 호스트 공유 라이브러리 하나에 있으므로 그 모듈이 export해야 한다(BS8d5 —
    /// 사용자 결정: 시험용 내부 export). Modular는 개발 구성만이라 출시 게임(Release·Monolithic)에는 나가지 않는다(Editor·SDK 개발 라이브러리에는 실린다 — 한계).</item>
    /// </list>
    /// 목록에 없는 비공개 헤더의 매크로는 오류다.
    /// </summary>
    public static readonly IReadOnlyList<string> ExportedPrivateHeaders =
    [
        "Core/Source/Runtime/Compression/Private/CompressionInternal.h",
        "Core/Source/Runtime/Compression/Private/CompressedBlocksInternal.h",
        "Core/Source/Runtime/ContentHashing/Private/Blake3Kernels.h",
        "Core/Source/Runtime/Core/Private/App/CommandLineStorage.h",
        "Core/Source/Runtime/Core/Private/Diagnostics/LogInternal.h",
        "Core/Source/Runtime/Core/Private/Hash/Sha256Kernels.h",
        "Core/Source/Runtime/Core/Private/Memory/AddressLedger.h",
        "Core/Source/Runtime/Core/Private/Memory/BinnedAllocatorTestHooks.h",
        "Core/Source/Runtime/Core/Private/Text/DecimalConversion.h",
        "Core/Source/Runtime/Crypto/Private/AeadInternal.h",
        "Core/Source/Runtime/Crypto/Private/Aes/AesKernels.h",
        "Core/Source/Runtime/Crypto/Private/Aes/AesModesInternal.h",
        "Core/Source/Runtime/Crypto/Private/AsyncCryptoInternal.h",
        "Core/Source/Runtime/Crypto/Private/ChannelInternal.h",
        "Core/Source/Runtime/Crypto/Private/SecretArena.h",
        "Core/Source/Runtime/Crypto/Private/SegmentStreamInternal.h",
        "Core/Source/Runtime/Launch/Private/AutoLoadChoice.h",
        "Core/Source/Runtime/Launch/Private/BuildIdentity.h",
        "Core/Source/Runtime/Launch/Private/PluginExclusion.h",
        "Core/Source/Runtime/Launch/Private/TerminationRequest.h",
        "Core/Source/Runtime/ModuleLoader/Private/ModuleManifest.h",
        "Core/Source/Runtime/PlatformBase/Private/Common/CrashReportingInternal.h",
        "Core/Source/Runtime/PlatformBase/Private/Common/DirectoryWatchInternal.h",
        "Core/Source/Runtime/PlatformBase/Private/Common/ProcessEntryInternal.h",
        "Core/Source/Runtime/PlatformBase/Private/Common/Sync/QueueMutex.h",
        "Core/Source/Runtime/PlatformBase/Private/Common/Sync/SyncSeams.h",
        "Core/Source/Runtime/PlatformBase/Private/Common/VirtualMemoryBackend.h",
        "Core/Source/Runtime/PlatformBase/Private/Win64/CrashFiles.h",
        "Core/Source/Runtime/PlatformBase/Private/Win64/CrashHelper.h",
        "Core/Source/Runtime/ReflectionText/Private/TextAssignInternal.h",
        "Engine/Plugins/Importers/UnrealExchange/Source/UnrealExchange/Private/ExchangeFieldReader.h",
        "Engine/Source/Developer/AssetDatabase/Private/AssetImportCompanionPath.h",
        "Engine/Source/Developer/AssetDatabase/Private/AssetImportInspect.h",
        // 시험이 하위 face의 entry 이름 규칙을 직접 본다(Font 14.4절).
        "Engine/Source/Developer/FontTools/Private/FontEntryNames.h",
        "Engine/Source/Developer/MeshTools/Private/MeshCookVersions.h",
        "Engine/Source/Developer/SparksTools/Private/DapFollowedProcesses.h",
        "Engine/Source/Developer/TerrainTools/Private/Patch/TerrainPatchBase.h",
        "Engine/Source/Developer/TerrainTools/Private/ScriptBrush/TerrainBrushStageInputs.h",
        "Engine/Source/Developer/TerrainTools/Private/Spline/TerrainSplineRaster.h",
        "Engine/Source/Developer/TerrainTools/Private/Spline/TerrainSplineSockets.h",
        "Engine/Source/Developer/TerrainTools/Private/World/TerrainEditLayerOpsShared.h",
        "Engine/Source/Developer/TerrainTools/Private/World/TerrainVertexSource.h",
        "Engine/Source/Developer/TerrainTools/Private/World/TerrainWeightPlaneOps.h",
        "Engine/Source/Developer/TerrainTools/Private/World/TerrainWorldEditLayers.h",
        "Engine/Source/Developer/TextureTools/Private/VdbSources.h",
        "Engine/Source/Developer/ToolElements/Private/Time/TrackSnap.h",
        "Engine/Source/Developer/VdbCodec/Private/VdbInternal.h",
        "Engine/Source/Runtime/Abilities/Private/AbilityList.h",
        "Engine/Source/Runtime/Abilities/Private/Script/AbilityRestoreBoard.h",
        "Engine/Source/Runtime/Ai/Private/Debugger/EqsItemMarks.h",
        "Engine/Source/Runtime/AssetRuntime/Private/CookedManifestFileInternal.h",
        "Engine/Source/Runtime/AssetRuntime/Private/PackageInternal.h",
        "Engine/Source/Runtime/AudioMiniaudio/Private/MiniaudioSupport.h",
        "Engine/Source/Runtime/EngineAssets/Private/EngineAssetsInternal.h",
        // 시험이 명령줄 언어의 그룹 규칙을 직접 본다(Localization LZ11).
        "Engine/Source/Runtime/EngineAssets/Private/AssetCultureGroups.h",
        "Engine/Source/Runtime/NetGame/Private/NetReplicatedTypes.h",
        "Engine/Source/Runtime/Prefab/Private/PrefabArchetypeFinish.h",
        "Engine/Source/Runtime/Prefab/Private/PrefabBodyNodes.h",
        "Engine/Source/Runtime/Prefab/Private/PrefabOverrideApply.h",
        "Engine/Source/Runtime/EngineAudio/Private/AudioChunkCache.h",
        // 시험이 창의 요소와 높이 조절을 직접 본다(Docs/Design/GameConsole.ko.md 7장).
        "Engine/Source/Runtime/GameConsole/Private/GameConsoleHandle.h",
        "Engine/Source/Runtime/GameConsole/Private/GameConsoleRoot.h",
        "Engine/Source/Runtime/GameConsole/Private/GameConsoleWindow.h",
        // 시험이 handshake·상태 wire·World 복제를 세션 없이 직접 돌린다(GameNetworking — EngineModular 링크).
        "Engine/Source/Runtime/NetBots/Private/NetBotGroup.h",
        "Engine/Source/Runtime/NetDiagnostics/Private/NetMetricsText.h",
        "Engine/Source/Runtime/NetReplication/Private/NetClientReferences.h",
        "Engine/Source/Runtime/NetReplication/Private/NetCompareReferences.h",
        "Engine/Source/Runtime/NetReplication/Private/NetLevelWire.h",
        "Engine/Source/Runtime/NetReplication/Private/NetOriginWire.h",
        "Engine/Source/Runtime/NetReplication/Private/NetPartialReferences.h",
        "Engine/Source/Runtime/NetReplication/Private/NetPlacedNames.h",
        "Engine/Source/Runtime/NetReplication/Private/NetRpcArguments.h",
        "Engine/Source/Runtime/NetReplication/Private/NetRpcRates.h",
        "Engine/Source/Runtime/NetReplication/Private/NetRpcWire.h",
        "Engine/Source/Runtime/NetReplication/Private/NetSendOrder.h",
        "Engine/Source/Runtime/NetReplication/Private/NetStateTextParts.h",
        "Engine/Source/Runtime/NetReplication/Private/NetStateWire.h",
        "Engine/Source/Runtime/NetReplication/Private/NetTokenTable.h",
        "Engine/Source/Runtime/NetReplication/Private/NetTrafficMeter.h",
        "Engine/Source/Runtime/NetTransport/Private/NetHandshakeClient.h",
        "Engine/Source/Runtime/NetTransport/Private/NetHandshakeServer.h",
        "Engine/Source/Runtime/NetTransport/Private/NetReceiveLane.h",
        "Engine/Source/Runtime/NetGame/Private/NetPlacedParts.h",
        "Engine/Source/Runtime/NetGame/Private/NetPlacementWriter.h",
        "Engine/Source/Runtime/NetGame/Private/NetPrefabStore.h",
        "Engine/Source/Runtime/NetGame/Private/NetRosterText.h",
        "Engine/Source/Runtime/NetGame/Private/NetSchemaCompare.h",
        "Engine/Source/Runtime/NetGame/Private/NetSchemaDigest.h",
        "Engine/Source/Runtime/NetGame/Private/NetServerBots.h",
        "Engine/Source/Runtime/NetGame/Private/NetWorldReceiver.h",
        "Engine/Source/Runtime/NetGame/Private/NetWorldReplication.h",
        // 시험이 OS 파일 끌기 단계 규칙(Enter·Over·Leave·Drop)을 OLE 없이 직접 돌린다(UiToolkit 36장).
        "Engine/Source/Runtime/PlatformWindow/Private/Common/OsFileDragSession.h",
        // 시험이 부팅 값·품질 묶음 CVar를 직접 읽는다(AU9c — EngineModular 링크).
        "Engine/Source/Runtime/EngineAudio/Private/AudioEngineSettingsInternal.h",
        // 시험이 박자 스케줄러를 직접 돌린다(AU10a2).
        "Engine/Source/Runtime/EngineAudio/Private/AudioBeatScheduler.h",
        // 시험이 모듈레이션 routing 표를 직접 푼다(AU10b4).
        "Engine/Source/Runtime/EngineAudio/Private/AudioModulationRouting.h",
        // 시험이 Send·Receive 채널 표를 직접 잡는다(AU10f7b — EngineModular 링크).
        "Engine/Source/Runtime/EngineAudio/Private/AudioGraphTransmitter.h",
        "Engine/Source/Runtime/EngineAudio/Private/StreamedBulkPayload.h",
        // 시험이 감쇠 모양을 직접 구한다(EngineModular 링크).
        "Engine/Source/Runtime/EngineAudio/Private/AttenuationArea.h",
        "Engine/Source/Runtime/Renderer/Private/RendererMeshDraw.h",
        "Engine/Source/Runtime/Renderer/Private/RendererSimpleElements.h",
        "Engine/Source/Runtime/ScriptGame/Private/ScriptDirectorAssets.h",
        "Engine/Source/Runtime/ScriptGame/Private/ScriptHeldAssets.h",
        "Engine/Plugins/Importers/UnrealExchange/Source/UnrealExchange/Private/UnrealRigFunctions.h",
        "Engine/Source/Developer/MaterialCompiler/Private/Translation/UsesTextureMips.h",
        "Engine/Source/Developer/MeshTools/Private/MeshUvDensityCook.h",
        "Engine/Source/Developer/SparksTools/Private/LspText.h",
        "Engine/Source/Runtime/EnginePlume/Private/PlumeMeshUvMapping.h",
        "Engine/Source/Runtime/EnginePlume/Private/PlumeSkinningDataCache.h",
        "Engine/Source/Runtime/EnginePlume/Private/PlumeUvMappingCache.h",
        "Engine/Source/Runtime/EnginePlume/Private/PlumeUvQuadTree.h",
        "Engine/Source/Runtime/EnginePlume/Private/PlumeUvTriangleSearch.h",
        "Engine/Source/Runtime/EnginePlume/Private/SkeletalMeshPortMeshFill.h",
        "Engine/Source/Runtime/EnginePlume/Private/SkeletalMeshPortTransforms.h",
        "Engine/Source/Runtime/EnginePlume/Private/StaticMeshPortMeshData.h",
        "Engine/Source/Runtime/EnginePlume/Private/StaticMeshPortTransforms.h",
        "Engine/Source/Runtime/Renderer/Private/RecordedTextureImport.h",
        "Engine/Source/Runtime/Renderer/Private/TextureContents.h",
        "Engine/Source/Runtime/TextureStreaming/Private/ResidencyMath.h",
        "Engine/Source/Runtime/WorldIntegration/Private/Materials/MaterialTextureScales.h",
        "Engine/Source/Runtime/WorldIntegration/Private/Materials/MaterialTextureUsers.h",
        "Engine/Source/Runtime/WorldIntegration/Private/Rendering/TerrainTargetPlan.h",
        "Engine/Source/Runtime/WorldIntegration/Private/Rendering/TerrainTextureEdits.h",
        // 시험이 문화권 CVar를 직접 등록한다(EngineModular 링크).
        "Engine/Source/Runtime/TextCatalog/Private/TextCatalogSettings.h",
        // 시험이 굽기의 가리는 모양을 쿠킹 함수로 만든 메시와 견준다(Ignis — EngineModular 링크).
        "Engine/Source/Developer/MeshTools/Private/MeshDisplacementInput.h",
        "Engine/Source/Developer/MeshTools/Private/StaticMeshCookReference.h",
        // 시험이 화소 모양이 바뀌는 머티리얼을 IR에서 직접 가려낸다(VirtualShadows 9.7절 — EngineModular 링크).
        "Engine/Source/Developer/MaterialCompiler/Private/Generation/PixelShapeQueries.h",
        // 시험이 가상 그림자의 래스터 입력을 만들고 마스크를 쓰는 광원을 직접 고른다(VirtualShadows 6.1절 — EngineModular 링크).
        "Engine/Source/Runtime/Renderer/Private/EngineComputeDispatch.h",
        "Engine/Source/Runtime/Renderer/Private/SlottedComputeGpu.h",
        "Engine/Source/Runtime/Renderer/Private/PostPassHelpers.h",
        "Engine/Source/Runtime/Renderer/Private/VirtualShadowMaskLights.h",
        // NetWorldReplication.h의 inline 함수가 부른다(GameNetworking 7.28절 — EngineModular 링크).
        "Engine/Source/Runtime/NetGame/Private/NetActorDependencies.h",
        // 시험이 클립보드의 DIB를 OS 없이 바꿔 본다(EngineModular 링크).
        "Engine/Source/Runtime/PlatformWindow/Private/Common/ClipboardDib.h",
        // 시험이 복제 컨테이너의 같음을 세션 없이 견준다(ScriptRuntime 56장 — EngineModular 링크).
        "Engine/Source/Runtime/SparksVm/Private/VmValues.h",
        // 시험이 글꼴 페이지 머티리얼의 수명을 컴포넌트 없이 돌린다(Font 18.5절 — EngineModular 링크).
        "Engine/Source/Runtime/WorldText/Private/TextRenderPageMaterials.h",
        // 시험이 식생 타입의 에셋 hook을 모듈 로드 없이 건다(Foliage 8.8절 — EngineModular 링크).
        "Engine/Plugins/Runtime/Foliage/Source/FoliageTools/Private/Cook/FoliageTypeHooks.h",
        // 시험이 식생 칸·획·뿌리기의 계산을 에디터 없이 직접 돌린다(Foliage — EngineModular 링크).
        "Engine/Plugins/Runtime/Foliage/Source/FoliageTools/Private/Cells/FoliageCellTable.h",
        "Engine/Plugins/Runtime/Foliage/Source/FoliageTools/Private/Edit/FoliageBaseMotion.h",
        "Engine/Plugins/Runtime/Foliage/Source/FoliageTools/Private/Placement/FoliageGroundAlign.h",
        "Engine/Plugins/Runtime/Foliage/Source/FoliageTools/Private/Spawn/FoliageRivalGrid.h",
        "Engine/Plugins/Runtime/Foliage/Source/FoliageTools/Private/Spawn/FoliageSpawnGrid.h",
        "Engine/Plugins/Runtime/Foliage/Source/FoliageTools/Private/Stroke/FoliageStrokeActors.h",
        "Engine/Plugins/Runtime/Foliage/Source/FoliageTools/Private/Stroke/FoliageStrokeEdits.h",
        // 시험이 나무의 성장, 몸통, 분포와 내보내기의 단계를 하나씩 직접 돌린다(PlantGraph — EngineModular 링크).
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphExport/Private/PlantBarkMaterial.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphExport/Private/PlantExportArguments.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphExport/Private/PlantExportContext.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphTools/Private/Body/PlantShaping.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphTools/Private/Body/PlantSubdividing.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphTools/Private/Body/PlantThickness.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphTools/Private/Distribution/PlantGraftAttaching.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphTools/Private/Distribution/PlantGraftJoining.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphTools/Private/Distribution/PlantGraftStock.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphTools/Private/Edits/PlantMeasures.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphTools/Private/Export/PlantSlotList.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphTools/Private/Growth/PlantBoxTree.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphTools/Private/Growth/PlantGrowthState.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphTools/Private/Growth/PlantLeafing.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphTools/Private/Growth/PlantLightEstimate.h",
        "Engine/Plugins/Editor/PlantGraph/Source/PlantGraphTools/Private/Growth/PlantRandom.h",
        // 시험이 임포터의 읽기 함수를 직접 부른다(EngineModular 링크).
        "Engine/Plugins/Importers/GltfImporter/Source/GltfImporter/Private/GltfDocument.h",
        "Engine/Plugins/Importers/GltfImporter/Source/GltfImporter/Private/GltfMeshReader.h",
        "Engine/Plugins/Importers/UnrealExchange/Source/UnrealExchange/Private/ExchangePhysicsAsset.h",
        "Engine/Plugins/Importers/UsdImporter/Source/UsdImporter/Private/UsdMeshReader.h",
        // 시험이 콘솔 영역과 CVar를 직접 등록한다(StateTree SR6a — EngineModular 링크).
        "Engine/Source/Runtime/GameplayStateTree/Private/GameplayStateTreeSettings.h",
        // 시험이 게임플레이 디버거의 AI 항목을 모듈 로드 없이 만든다(AiRuntime 15.10절).
        "Engine/Source/Runtime/Ai/Private/Debugger/AiDebuggerCategories.h",
        // 시험이 AI 모듈의 콘솔 영역과 CVar를 직접 등록한다(AiRuntime 15.10절).
        "Engine/Source/Runtime/Ai/Private/AiVariables.h",
        // 시험이 할당 실패를 넣어 단계를 직접 만든다(AiRuntime 17.7절 — EngineModular 링크).
        "Engine/Source/Runtime/Ai/Private/BehaviorTree/Debugger/BehaviorTreeStepWriter.h",
        // 시험이 접근성 발행의 차이와 글 단위 계산을 OS 없이 직접 부른다(UiToolkit 53.14.5·53.14.6절).
        "Engine/Source/Runtime/PlatformWindow/Private/Common/AccessibilityChanges.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/AccessibilityTextView.h",
        // 시험이 콘솔 영역과 디버그 표시 CVar를 직접 등록한다(Navigation 9.5절 — EngineModular 링크).
        "Engine/Source/Runtime/Navigation/Private/NavDebugConfig.h",
        // 시험이 해상도를 바꾼 창의 떠남 판정을 모니터 없이 직접 부른다(UiToolkit 19.2절).
        "Engine/Source/Runtime/PlatformWindow/Private/Common/DisplayFocus.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/DisplayMode.h",
        // 시험이 요소 색인, 질의 비용, 비동기 질의 문맥을 직접 돌린다(Navigation 3.6·4.10·6.5절 — EngineModular 링크).
        "Engine/Source/Runtime/Navigation/Private/NavElementIndex.h",
        "Engine/Source/Runtime/Navigation/Private/NavFilterCosts.h",
        "Engine/Source/Runtime/Navigation/Private/NavMeshAsyncQuery.h",
        // 시험이 설정과 CVar를 직접 등록한다(EngineRuntime 45.2절, TouchInput 5.3절 — EngineModular 링크).
        "Engine/Source/Runtime/World/Private/Debug/DebugTextSettings.h",
        "Engine/Source/Runtime/UiWorld/Private/PlayerTouchControlsCVars.h",
        // 시험이 쿠킹된 컴포넌트 데이터를 레벨 로드 없이 적용한다(LevelPackage 7.6절 — EngineModular 링크).
        "Engine/Source/Runtime/LevelAssets/Private/LevelLoaderComponentData.h",
        // 시험이 접속할 때 견주는 콘텐츠 해시를 칸마다 바꿔 본다(GameNetworking 6.69절 — EngineModular 링크).
        "Engine/Source/Developer/LevelAssetsEditor/Private/LevelContentHash.h",
        "Engine/Source/Developer/PrefabEditor/Private/PrefabContentHash.h",
        // 시험이 셀 표를 쿠킹 없이 만들어 칸마다 어긋내 본다(WorldStreaming 3.12절 — EngineModular 링크).
        "Engine/Source/Developer/LevelAssetsEditor/Private/StreamingCellTableBuilder.h",
        // 시험이 레벨 메시 묶기의 기록과 묶는 규칙, 명령 인수를 직접 돌린다(Prefab 35장 — EngineModular 링크).
        "Engine/Source/Developer/LevelMeshBatching/Private/MeshBatchGroups.h",
        "Engine/Source/Developer/LevelMeshBatching/Private/MeshBatchRecord.h",
        "Engine/Source/Developer/LevelMeshBatchingCommandlets/Private/LevelMeshBatchArguments.h",
        // 시험이 Pose Retarget 노드의 CVar를 직접 등록한다(PoseRetarget 5.3절 — EngineModular 링크).
        "Engine/Source/Runtime/PoseRetargetAnimation/Private/PoseRetargetAnimationSettings.h",
        // 시험이 IK Rig 노드의 CVar를 직접 등록한다(IkRig 5.2절 — EngineModular 링크).
        "Engine/Source/Runtime/IkRigAnimation/Private/IkRigAnimationSettings.h",
        // 시험이 클립 리타깃 명령의 보고 글을 직접 만든다(PoseRetarget 6.5절 — EngineModular 링크).
        "Engine/Source/Developer/PoseRetargetCommandlets/Private/ClipRetargetReport.h",
        "Engine/Source/Developer/PoseRetargetCommandlets/Private/ClipRetargetSources.h",
        // 시험이 클립 리타깃 계획의 순서를 파일 없이 정한다(PoseRetarget 6.5절 — EngineModular 링크).
        "Engine/Source/Developer/PoseRetargetTools/Private/PlanOrder.h",
        // 시험이 편집 메시의 그리기 배치·충돌 면·저장 덩어리를 컴포넌트 없이 만든다(DynamicMesh 6장 — EngineModular 링크).
        "Engine/Source/Runtime/DynamicMeshFramework/Private/DynamicMeshBlocks.h",
        "Engine/Source/Runtime/DynamicMeshFramework/Private/DynamicMeshCollisionFaces.h",
        "Engine/Source/Runtime/DynamicMeshFramework/Private/DynamicMeshConfig.h",
        "Engine/Source/Runtime/DynamicMeshFramework/Private/DynamicMeshDrawLayout.h",
        "Engine/Source/Runtime/DynamicMeshFramework/Private/DynamicMeshDrawVertices.h",
        "Engine/Source/Runtime/DynamicMeshFramework/Private/DynamicMeshDrawing.h",
        // 시험이 놓은 글의 메시와 상자를 컴포넌트 없이 만든다(Font 18.5절 — EngineModular 링크).
        "Engine/Source/Runtime/WorldText/Private/TextRenderGeometry.h",
        // 시험이 IK 목표 기록을 그래프 없이 돌린다(IkRig 5장 — EngineModular 링크).
        "Engine/Source/Runtime/IkRigAnimation/Private/IkGoalRecorder.h",
        // 시험이 솔버를 IK Rig 에셋 없이 하나씩 돌린다(IkRig 3·4장 — EngineModular 링크).
        "Engine/Source/Runtime/IkRig/Private/BodyMoverIkSolver.h",
        "Engine/Source/Runtime/IkRig/Private/FullBodyIkSolver.h",
        "Engine/Source/Runtime/IkRig/Private/LimbIkSolver.h",
        "Engine/Source/Runtime/IkRig/Private/PoleIkSolver.h",
        "Engine/Source/Runtime/IkRig/Private/SetTransformIkSolver.h",
        "Engine/Source/Runtime/IkRig/Private/StretchLimbIkSolver.h",
        // 시험이 리타깃 디버그 하위 시스템의 등록 상태를 본다(PoseRetarget 5장 — EngineModular 링크).
        "Engine/Source/Runtime/PoseRetargetAnimation/Private/PoseRetargetDebugSubsystem.h",
        "Engine/Source/Runtime/PoseRetargetAnimation/Private/PoseRetargetDebugView.h",
        // 시험이 리타깃 단계를 하나씩 만들고 필터와 발 고정을 직접 돌린다(PoseRetarget 3·4장 — EngineModular 링크).
        "Engine/Source/Runtime/PoseRetarget/Private/AdditivePoseStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/AlignPoleStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/BlendToSourceGoalStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/ChainGoalStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/ChainRetargetStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/CopySourcePoseStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/FilterBoneStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/FloorGoalStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/IkRetargetStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/OffsetGoalStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/OneEuroFilter.h",
        "Engine/Source/Runtime/PoseRetarget/Private/OneEuroRotationFilter.h",
        "Engine/Source/Runtime/PoseRetarget/Private/PelvisRetargetStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/PinBoneStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/PlantedGoal.h",
        "Engine/Source/Runtime/PoseRetarget/Private/RootMotionStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/ScaleGoalStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/SpeedPlantGoalStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/StretchChainStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/StrideWarpGoalStep.h",
        "Engine/Source/Runtime/PoseRetarget/Private/WeaponGoalStep.h",
        // 시험이 절단 계획과 볼록 검사를 직접 돌리고 충돌 굽기의 순서를 붙잡는다(DynamicMesh 4장 — EngineModular 링크).
        "Engine/Source/Runtime/ProceduralMesh/Private/MeshSlice.h",
        "Engine/Source/Runtime/ProceduralMesh/Private/ProceduralDrawVertices.h",
        "Engine/Source/Runtime/ProceduralMesh/Private/RuntimeCollisionCookSubsystem.h",
        "Engine/Source/Runtime/ProceduralMesh/Private/RuntimeCollisionCookTestHooks.h",
        "Engine/Source/Runtime/ProceduralMesh/Private/SolidShapeChecks.h",
        // 시험이 Motion Warping의 CVar를 직접 등록한다(MotionWarping 4.5절 — EngineModular 링크).
        "Engine/Source/Runtime/MotionWarpingWorld/Private/MotionWarpingSettings.h",
        // 시험이 화면 크기로 정하는 pose 간격을 World 없이 돌린다(AnimationBudget 6.5절 — EngineModular 링크).
        "Engine/Source/Runtime/WorldIntegration/Private/Components/PoseUpdateRate.h",
        // 시험이 애니메이션 예산의 배분과 묶음을 World 없이 돌리고, CVar를 등록하고, 시계를 바꾸고, 디버그 글을 만든다(AnimationBudget 5.1절 — EngineModular 링크).
        "Engine/Source/Runtime/AnimationBudget/Private/AnimationBudgetClock.h",
        "Engine/Source/Runtime/AnimationBudget/Private/AnimationBudgetDebugText.h",
        "Engine/Source/Runtime/AnimationBudget/Private/AnimationBudgetEntry.h",
        "Engine/Source/Runtime/AnimationBudget/Private/AnimationBudgetGroups.h",
        "Engine/Source/Runtime/AnimationBudget/Private/AnimationBudgetPlanner.h",
        "Engine/Source/Runtime/AnimationBudget/Private/AnimationBudgetSettings.h",
        "Engine/Source/Runtime/AnimationBudget/Private/AnimationBudgetTrace.h",
        // 시험이 RenderTrace의 CVar를 직접 등록한다(MaterialSystem 21.11절 — EngineModular 링크).
        "Engine/Plugins/Runtime/RenderTrace/Source/RenderTrace/Private/RenderTraceSettings.h",
        // 시험이 화면 기록과 에셋 사용을 창 없이 직접 본다(ScreenCanvas 10장 — EngineModular 링크).
        "Engine/Plugins/Runtime/ScreenCanvas/Source/ScreenCanvas/Private/ScreenCanvasCVars.h",
        "Engine/Plugins/Runtime/ScreenCanvas/Source/ScreenCanvas/Private/ScreenCanvasComponentPainter.h",
        "Engine/Plugins/Runtime/ScreenCanvas/Source/ScreenCanvas/Private/ScreenCanvasDrawing.h",
        "Engine/Plugins/Runtime/ScreenCanvas/Source/ScreenCanvas/Private/ScreenCanvasFonts.h",
        "Engine/Plugins/Runtime/ScreenCanvas/Source/ScreenCanvas/Private/ScreenCanvasImages.h",
        "Engine/Plugins/Runtime/ScreenCanvas/Source/ScreenCanvas/Private/ScreenCanvasLayer.h",
        "Engine/Plugins/Runtime/ScreenCanvas/Source/ScreenCanvas/Private/ScreenCanvasTargetDraw.h",
        "Engine/Plugins/Runtime/ScreenCanvas/Source/ScreenCanvas/Private/ScreenHitList.h",
        // 시험이 옮긴 그래프의 해시를 임포트 명령 없이 견준다(UnrealExchange 28.5절 — EngineModular 링크).
        "Engine/Plugins/Importers/UnrealExchange/Source/UnrealExchange/Private/ExchangeRigGraphHash.h",
        // 시험이 Control Rig 노드의 CVar를 등록하고 디버그 기록과 표시를 직접 돌린다(ControlRig 11.7절 — EngineModular 링크).
        "Engine/Source/Runtime/ControlRigAnimation/Private/ControlRigAnimationSettings.h",
        "Engine/Source/Runtime/ControlRigAnimation/Private/ControlRigDebugRecorder.h",
        "Engine/Source/Runtime/ControlRigAnimation/Private/ControlRigDebugSubsystem.h",
        "Engine/Source/Runtime/ControlRigAnimation/Private/ControlRigDebugView.h",
        // 시험이 기억한 답을 그래프 없이 묻는다(ControlRig 11.8절 — EngineModular 링크).
        "Engine/Source/Runtime/ControlRigAnimation/Private/ControlRigAnswer.h",
        // 시험이 컴포넌트와 요소의 자리, 가중, 입력 쓰기를 World 없이 돌리고 rig의 표를 World에 넣는다(ControlRig 12.8절 — EngineModular 링크).
        "Engine/Source/Runtime/ControlRigAnimation/Private/ControlRigDriverSubsystem.h",
        "Engine/Source/Runtime/ControlRigAnimation/Private/ControlRigElementValue.h",
        "Engine/Source/Runtime/ControlRigAnimation/Private/ControlRigInputWriter.h",
        "Engine/Source/Runtime/ControlRigAnimation/Private/ControlRigLinkMath.h",
        "Engine/Source/Runtime/ControlRigAnimation/Private/ControlRigMeshPose.h",
        "Engine/Source/Runtime/ControlRigAnimation/Private/ControlRigMoveCheck.h",
        // 시험이 클립 리타깃 명령의 인수와 게임 값 읽기를 직접 돌린다(PoseRetarget 6.5절 — EngineModular 링크).
        "Engine/Source/Developer/PoseRetargetCommandlets/Private/ClipRetargetArguments.h",
        "Engine/Source/Developer/PoseRetargetCommandlets/Private/RetargetGameValueText.h",
        // 시험이 게임플레이 디버거의 navmesh 항목을 모듈 로드 없이 만든다(GameplayDebugger 4.7절).
        "Engine/Source/Runtime/Navigation/Private/Debugger/NavigationDebuggerCategories.h",
        // 시험이 새 정의의 기본 정책 설정을 직접 등록한다(Smart Object SMO2 — EngineModular 링크).
        "Engine/Source/Runtime/SmartObjects/Private/SmartObjectsSettingsRegistration.h",
        // 시험이 게임플레이 디버거의 Smart Object 항목을 모듈 로드 없이 만든다(GameplayDebugger 4.7절).
        "Engine/Source/Runtime/SmartObjects/Private/Debugger/SmartObjectDebuggerCategories.h",
        // 시험이 게임플레이 디버거의 Animation 항목을 모듈 로드 없이 만든다(AnimationGraph 20.5절).
        "Engine/Source/Runtime/AnimationDebug/Private/AnimationDebuggerCategories.h",
        // 시험이 IO 스레드의 요청 순서와 실패를 시험용 저장소로 직접 돌린다(SaveGame SV2 — EngineModular 링크).
        "Engine/Source/Runtime/SaveGame/Private/SaveRequest.h",
        "Engine/Source/Runtime/SaveGame/Private/SaveRequestQueue.h",
        // 시험이 저장 필드의 Record와 World 상태의 형식을 직접 쓰고 읽는다(SaveGame SV5 — EngineModular 링크).
        "Engine/Source/Runtime/WorldSave/Private/SavedChildren.h",
        "Engine/Source/Runtime/WorldSave/Private/SavedFields.h",
        "Engine/Source/Runtime/WorldSave/Private/SavedWorldFormat.h",
        // 시험이 천 인스턴스와 천 로드 사본을 컴포넌트 없이 직접 만든다(EngineModular 링크).
        "Engine/Source/Runtime/WorldIntegration/Private/Components/SkeletalMeshClothInstance.h",
        "Engine/Source/Runtime/WorldIntegration/Private/Components/SkinnedMeshClothRead.h",
        "Engine/Source/Runtime/ModularGameplay/Private/ActorExtensionCommands.h",
        // 시험이 설정과 콘솔 명령을 직접 등록한다(ModularGameplay MG6c — EngineModular 링크).
        "Engine/Source/Runtime/GameFeatures/Private/GameFeatureSettings.h",
        // 시험이 게임플레이 디버거의 능력 항목을 모듈 로드 없이 만든다(GameplayDebugger 4.7절).
        "Engine/Source/Runtime/Abilities/Private/Debugger/AbilitiesDebuggerCategories.h",
        // 시험이 콘솔 명령을 직접 등록하고 묶는다(Abilities AB10b — EngineModular 링크).
        "Engine/Source/Runtime/Abilities/Private/AbilityCommands.h",
        "Engine/Source/Runtime/Abilities/Private/AbilityConsole.h",
        "Engine/Source/Runtime/Abilities/Private/AbilityConsoleSubsystem.h",
        // 시험이 명령을 직접 등록하고, 키와 항목의 상태를 게임 없이 돌린다(GameplayDebugger GD2 — EngineModular 링크).
        "Engine/Source/Runtime/GameplayDebugger/Private/DebuggerCommands.h",
        "Engine/Source/Runtime/GameplayDebugger/Private/DebuggerConsole.h",
        "Engine/Source/Runtime/GameplayDebugger/Private/DebuggerGameSubsystem.h",
        "Engine/Source/Runtime/GameplayDebugger/Private/DebuggerInput.h",
        "Engine/Source/Runtime/GameplayDebugger/Private/DebuggerKeys.h",
        "Engine/Source/Runtime/GameplayDebugger/Private/DrawReport.h",
        // 시험이 자유 카메라의 이동과 조작을 게임 없이 돌린다(GameplayDebugger 5.8절).
        "Engine/Source/Runtime/GameplayDebugger/Private/FlyCamera.h",
        "Engine/Source/Runtime/GameplayDebugger/Private/ReadFlyCameraInput.h",
        // 시험이 저장한 상태의 글을 직접 쓰고 읽는다(Abilities AB8c — EngineModular 링크).
        "Engine/Source/Runtime/Abilities/Private/Script/AbilityStateText.h",
        // 시험이 수치의 합산과 다시 세는 순서, 태그의 수, 적용 값의 셈, 효과의 일정을 직접 돌린다(Abilities AB1·AB2 — EngineModular 링크).
        "Engine/Source/Runtime/Abilities/Private/AbilitySystemAccess.h",
        "Engine/Source/Runtime/Abilities/Private/AbilitySystemState.h",
        "Engine/Source/Runtime/Abilities/Private/ActiveEffectList.h",
        "Engine/Source/Runtime/Abilities/Private/AttributeAggregate.h",
        "Engine/Source/Runtime/Abilities/Private/AttributeTable.h",
        "Engine/Source/Runtime/Abilities/Private/CapturedAttribute.h",
        "Engine/Source/Runtime/Abilities/Private/EffectSchedule.h",
        "Engine/Source/Runtime/Abilities/Private/EffectSpecState.h",
        "Engine/Source/Runtime/Abilities/Private/TagCountMap.h",
        // 시험이 쿠킹 검사의 태그 사전을 직접 만든다(Abilities AB2d3).
        "Engine/Source/Developer/ProductCookProcessors/Private/CookTagDictionary.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/GamepadMotorMapping.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/GamepadSlotTable.h",
        // 시험이 iOS·Mac·Android 입력 변환을 Windows에서 직접 푼다.
        "Engine/Source/Runtime/PlatformWindow/Private/Common/AndroidInputMapping.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/AndroidKeyConverter.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/AndroidPadState.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/AndroidPointerConverter.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/AndroidTextComposer.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/IosInputMapping.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/MacInputMapping.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/ModifierLatch.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/PointerLock.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/PointerTouchMapping.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/RawMouseDelta.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/TextInputDocument.h",
        "Engine/Source/Runtime/PlatformWindow/Private/Common/TextInputSession.h",
        // 시험이 Embree 질의를 추정식 없이 직접 돌린다(Ignis IG5d — 14.10.11절).
        "Engine/Source/Developer/IgnisCpu/Private/CpuRayScene.h",
        "Engine/Source/Developer/IgnisRunner/Private/BakeDenoiser.h",
        "Engine/Source/Developer/IgnisRunner/Private/BakeFinisher.h",
        "Engine/Source/Developer/IgnisRunner/Private/BakeLightmapQueue.h",
        "Engine/Source/Developer/IgnisRunner/Private/BakeVolumeFinisher.h",
        "Engine/Source/Developer/IgnisRunner/Private/WorkerPreviewLink.h",
        // 시험이 머티리얼 계산·표면·텍스처·지문·굽기 세션의 조각을 직접 돌린다(EngineModular 링크).
        "Engine/Source/Developer/Ignis/Private/Bulk/BakeBulk.h",
        "Engine/Source/Developer/Ignis/Private/Extract/Cache/BakeAssetStamps.h",
        "Engine/Source/Developer/Ignis/Private/Extract/Cache/BakeExtractCache.h",
        "Engine/Source/Developer/Ignis/Private/Extract/ExtractGameLane.h",
        "Engine/Source/Developer/Ignis/Private/Extract/ExtractScene.h",
        "Engine/Source/Developer/Ignis/Private/Extract/ExtractSurfaceNuggets.h",
        "Engine/Source/Developer/Ignis/Private/Fingerprint/BakeFingerprints.h",
        "Engine/Source/Developer/Ignis/Private/Lightmap/SplitBakedVolume.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeCloudMedium.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeCloudProgram.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeCloudSupply.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeContextTable.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeHlodProgram.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeHlodRoots.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeHlodSupply.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeHlodSurfaceReader.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeMaterialConstantBlock.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeMaterialContextValues.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeMaterialEvalFunctions.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeMaterialEvaluator.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeMaterialNoise.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeMaterialOperations.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeMaterialScan.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeMaterialStageReach.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeMaterialSupply.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeMaterialTarget.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeMaterialTranslation.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeMaterialValueBuild.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeSkyCamera.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeSkyEmission.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeSkyProgram.h",
        "Engine/Source/Developer/Ignis/Private/Material/BakeSkySupply.h",
        "Engine/Source/Developer/Ignis/Private/Material/PlaceBakePointQuad.h",
        "Engine/Source/Developer/Ignis/Private/Preview/BakePreviewFeed.h",
        "Engine/Source/Developer/Ignis/Private/Preview/MakePreviewVolume.h",
        "Engine/Source/Developer/Ignis/Private/Preview/PreparedBakePreview.h",
        "Engine/Source/Developer/Ignis/Private/Preview/PreviewTileWriter.h",
        "Engine/Source/Developer/Ignis/Private/Session/ApplyLightingData.h",
        "Engine/Source/Developer/Ignis/Private/Session/BakeRevisionFolder.h",
        "Engine/Source/Developer/Ignis/Private/Session/BakeSessionFolder.h",
        "Engine/Source/Developer/Ignis/Private/Session/BakeSessionProgress.h",
        "Engine/Source/Developer/Ignis/Private/Session/Follow/AdoptSceneValues.h",
        "Engine/Source/Developer/Ignis/Private/Session/Follow/BakeEdits.h",
        "Engine/Source/Developer/Ignis/Private/Session/Follow/BakeFollowStep.h",
        "Engine/Source/Developer/Ignis/Private/Session/Follow/BakedMeshWatch.h",
        "Engine/Source/Developer/Ignis/Private/Surface/BakeGridGeometry.h",
        "Engine/Source/Developer/Ignis/Private/Surface/BakeGridTriangle.h",
        "Engine/Source/Developer/Ignis/Private/Surface/BakeSurfaceEvaluate.h",
        "Engine/Source/Developer/Ignis/Private/Surface/BakeSurfaceGrid.h",
        "Engine/Source/Developer/Ignis/Private/Surface/BakeSurfaceNeighbors.h",
        "Engine/Source/Developer/Ignis/Private/Surface/BakeSurfacePlan.h",
        "Engine/Source/Developer/Ignis/Private/Surface/BakeSurfaceTexel.h",
        "Engine/Source/Developer/Ignis/Private/Surface/BakeSurfaceVertices.h",
        "Engine/Source/Developer/Ignis/Private/Texture/BakeTextureBatches.h",
        "Engine/Source/Developer/Ignis/Private/Texture/BakeTextureBuild.h",
        "Engine/Source/Developer/Ignis/Private/Texture/BakeTextureInput.h",
        "Engine/Source/Developer/Ignis/Private/Texture/BakeTextureSample.h",
        "Engine/Source/Developer/Ignis/Private/Texture/BakeTextureSampler.h",
        "Engine/Source/Developer/Ignis/Private/Texture/BakeTextureSource.h",
        "Engine/Source/Developer/Ignis/Private/Texture/CheckBakeTexture.h",
        "Engine/Source/Developer/IgnisCommandlets/Private/BakeLightingArguments.h",
        "Engine/Source/Developer/IgnisCommandlets/Private/BakeLightingReport.h",
        "Engine/Source/Developer/MeshTools/Private/MeshBuildInternal.h",
        // 시험이 천 매핑의 삼각형 격자와 Polyte 짓기를 직접 돌린다(EngineModular 링크).
        "Engine/Source/Developer/MeshTools/Private/Clothing/ClothTriangleGrid.h",
        "Engine/Source/Developer/MeshTools/Private/MeshPolyteBuild.h",
        // 시험이 라이트맵 UV 배치를 빌더 없이 직접 돌린다(Ignis IG2a — 14.7.5절).
        "Engine/Source/Developer/MeshTools/Private/LightmapUvLayout.h",
        "Engine/Source/Developer/MeshTools/Private/LightmapUvScan.h",
        // 시험이 cluster 삼각형의 줄세우기를 부호화 없이 직접 본다(Docs/Design/Polyte 4장).
        "Engine/Source/Developer/PolyteBuild/Private/PolyteWindowOrder.h",
        // 시험이 본 집합과 영향의 양자화를 page 없이 직접 본다(Docs/Design/Polyte 8.3절).
        "Engine/Source/Developer/PolyteBuild/Private/PolyteBoneSet.h",
        "Engine/Source/Developer/PolyteBuild/Private/PolyteInfluenceCode.h",
        // 시험이 Plume 컴파일러 내부 단계(보간 생성 link·즉시 상수 읽기·수 출력 타입·시스템 결합·컴파일 키 byte)를 직접 부른다
        // (Plume PU5g·PU4 — 공유 라이브러리 빌드에서도 시험이 링크되게, BD27).
        "Engine/Source/Developer/PlumeCompiler/Private/PlumeInterpolatedSpawnLink.h",
        "Engine/Source/Developer/PlumeCompiler/Private/PlumeLiveConstantValuesRead.h",
        "Engine/Source/Developer/PlumeCompiler/Private/PlumeNumericOutput.h",
        // 시험이 연산 낮추기 표가 연산 표 100개를 덮는지 직접 본다(Plume PU4b2 — 6.12.5절).
        "Engine/Source/Developer/PlumeCompiler/Private/PlumeOpLowering.h",
        // 시험이 시스템 결합·컴파일 키 byte를 직접 부른다(Plume PU5g — 위 첫 Plume 묶음과 같은 까닭, BD27).
        "Engine/Source/Developer/PlumeCompiler/Private/PlumeSystemBindings.h",
        "Engine/Source/Developer/PlumeCompiler/Private/PlumeSystemCompileKeyBytes.h",
        // 시험이 너겟 위 컴파일 캐시를 쿠킹 처리기 없이 직접 만든다(Plume PU5h3b2 — 8.22.12절).
        "Engine/Source/Developer/PlumeCook/Private/PlumeNuggetCompileCache.h",
        // 시험이 컬렉션 읽기 모으기와 미리 연 해석기를 직접 부른다(Plume PU11a1 — 12.11절, EngineModular 링크).
        "Engine/Source/Developer/PlumeCook/Private/PlumeCookCollectionReads.h",
        "Engine/Source/Developer/PlumeCook/Private/PlumeCookCollectionResolver.h",
        // 시험이 ParticleRead 실행 객체를 실패하는 할당자로 직접 만든다(Plume PU8f5 — 9.16.11절, EngineModular 링크).
        "Engine/Source/Runtime/Plume/Private/PlumeParticleReadPortRuntime.h",
        // 시험이 Camera 실행 객체를 실패하는 할당자로 직접 만든다(Plume PU8g1 — 9.18.10절, 위 ParticleRead와 같은 까닭).
        "Engine/Source/Runtime/EnginePlume/Private/CameraPortRuntime.h",
        // 시험이 DebugDraw 실행 객체를 실패하는 할당자로 직접 만들고 World 공급자 목록·CVar를 본다(Plume PU8g2 — 9.19.11절, 위와 같은 까닭).
        "Engine/Source/Runtime/EnginePlume/Private/DebugDrawPortRuntime.h",
        "Engine/Source/Runtime/EnginePlume/Private/EnginePlumeVariables.h",
        "Engine/Source/Runtime/EnginePlume/Private/PlumeDebugLineSource.h",
        // 시험이 StaticMesh 실행 객체·채우기 함수·포트 난수를 직접 부른다(Plume PU8g3b — 9.20.10절, 위와 같은 까닭).
        "Engine/Source/Runtime/EnginePlume/Private/PlumePortRandom.h",
        "Engine/Source/Runtime/EnginePlume/Private/StaticMeshPortMeshFill.h",
        "Engine/Source/Runtime/EnginePlume/Private/StaticMeshPortRuntime.h",
        // 시험이 SkeletalMesh 실행 객체를 직접 만들어 초기화·tick·다시 만들기를 부른다(Plume PU8g4b — 9.21.12절, 위와 같은 까닭).
        "Engine/Source/Runtime/EnginePlume/Private/SkeletalMeshPortRuntime.h",
        // 시험이 CollisionQuery 실행 객체를 실패하는 할당자로 직접 만들고 앞 tick·뒤 tick·프레임 끝을 부른다(Plume PU8g5b — 9.22.8절, 위와 같은 까닭).
        "Engine/Source/Runtime/EnginePlume/Private/CollisionQueryPortRuntime.h",
        // 시험이 MousePosition 실행 객체와 서술을 직접 쓴다(Plume PU8h2 — 9.23.7절, 위와 같은 까닭).
        "Engine/Plugins/Samples/PlumeMousePositionSample/Source/PlumeMousePositionSample/Private/MousePositionPortDesc.h",
        "Engine/Plugins/Samples/PlumeMousePositionSample/Source/PlumeMousePositionSample/Private/MousePositionPortRuntime.h",
        "Engine/Source/Developer/TextureTools/Private/TextureBuildSteps.h",
        "Engine/Source/Developer/TextureTools/Private/TextureImportInternal.h",
        "Engine/Source/Developer/ToolElements/Private/Charts/ChartLegendItem.h",
        "Engine/Source/Developer/ToolElements/Private/Charts/ChartOverlay.h",
        "Engine/Source/Developer/ToolElements/Private/Charts/FlameHighlight.h",
        // 시험이 찾기 칸의 단추·진단 옮기기·접선 손잡이 계산을 직접 부른다(UiToolkit 53.12·53.13절).
        "Engine/Source/Developer/ToolElements/Private/Code/CodeDiagnostics.h",
        "Engine/Source/Developer/ToolElements/Private/Code/CodeFindBar.h",
        "Engine/Source/Developer/ToolElements/Private/Curves/CurveTangentHandles.h",
        // 시험이 디테일 격자 행의 편집 조건·되돌리기 단추를 직접 누른다(UW4d3).
        "Engine/Source/Developer/ToolElements/Private/PropertyGrid/PropertyGridPropertyRow.h",
        "Engine/Source/Developer/ToolElements/Private/PropertyGrid/PropertyGridRow.h",
        // 시험이 Tryout 셀 공급자를 직접 만든다(WorldStreaming 4.12절).
        "Engine/Source/Editor/EditorBackend/Private/Tryout/TryoutCellSource.h",
        // 시험이 라이트맵 항목의 깊은 복사를 직접 돌린다.
        "Engine/Source/Runtime/StaticLightingWorld/Private/LevelLightingCopy.h",
        // 시험이 typeface 이름 테이블을 따로 만들어 가득 찬 때를 본다(UiToolkit 53.21.3절).
        "Engine/Source/Runtime/UiCore/Private/Styles/TypefaceNameTable.h",
        "Engine/Source/Runtime/UiFramework/Private/Text/Markdown/Md4cFaults.h",
        // 시험이 에셋을 만들지 않고 파일 해석과 메시 변환만 직접 본다(GltfDocumentTests·GltfGeometryTests·UsdGeometryTests).
        "Engine/Plugins/Importers/GltfImporter/Source/GltfImporter/Private/GltfDocument.h",
        "Engine/Plugins/Importers/GltfImporter/Source/GltfImporter/Private/GltfMeshReader.h",
        "Engine/Plugins/Importers/UsdImporter/Source/UsdImporter/Private/UsdMeshReader.h",
        // 시험이 객체 배열 필드 읽기와 접근성 형식 옮기기를 직접 부른다(UiToolkit 53.7.4·53.14.5절).
        "Engine/Source/Runtime/UiWidget/Private/Core/ObjectArrayField.h",
        "Engine/Source/Runtime/UiWindowHost/Private/Services/AccessibilityConversion.h",
        // 시험이 지형 pass의 자원 자리 찾기를 장치 없이 직접 본다(Renderer 45.2.10절).
        "Engine/Source/Runtime/Renderer/Private/RendererMaterialDraw.h",
        // 시험이 천 솔버의 단계와 볼록 껍질 셈을 하나씩 직접 부른다(Cloth — EngineModular 링크).
        "Engine/Source/Runtime/Cloth/Private/ClothCollisionCcd.h",
        "Engine/Source/Runtime/Cloth/Private/ClothConvexBuilder.h",
        "Engine/Source/Runtime/Cloth/Private/ClothConvexHull.h",
        "Engine/Source/Runtime/Cloth/Private/ClothExactOrient.h",
        "Engine/Source/Runtime/Cloth/Private/ClothSolverInternal.h",
        // 시험이 전환 판정을 월드 스트리밍과 렌더 장면 없이 직접 돌린다(Hlod 6.1–6.6절).
        "Engine/Source/Runtime/Hlod/Private/HlodTransition.h",
        // 시험이 월드 위젯 면의 정점을 직접 본다(UiToolkit 53.11.7절 UH6e3).
        "Engine/Source/Runtime/UiWorld/Private/WidgetSurfaceShape.h",
        // 시험이 부채꼴 소스의 선과 상태별 셀 계수를 직접 본다(WorldStreaming 4.13절).
        "Engine/Source/Runtime/WorldStreaming/Private/StreamingDebugDraw.h",
        "Engine/Source/Runtime/WorldStreaming/Private/WorldStreamingTrace.h",
        // 시험이 새 글꼴·메시 조립·Polyte 부품·가상 그림자 규칙을 직접 부른다(EngineModular 링크).
        "Engine/Source/Developer/FontTools/Private/Prebaked/PrebakedCharacterSet.h",
        "Engine/Source/Developer/FontTools/Private/Prebaked/PrebakedGlyphCells.h",
        "Engine/Source/Developer/FontTools/Private/Prebaked/PrebakedOptions.h",
        "Engine/Source/Developer/FontTools/Private/Prebaked/PrebakedPageLayout.h",
        "Engine/Source/Developer/FontTools/Private/Prebaked/PrebakedPagePixels.h",
        "Engine/Source/Developer/Ignis/Private/Preview/BakePreviewLayout.h",
        "Engine/Source/Developer/MeshTools/Private/MeshAssemblyCollect.h",
        "Engine/Source/Developer/MeshTools/Private/MeshAssemblyPlacement.h",
        "Engine/Source/Developer/MeshTools/Private/MeshCookPolyte.h",
        "Engine/Source/Developer/MeshTools/Private/MeshPolyteAssembly.h",
        "Engine/Source/Developer/MeshTools/Private/MeshPolyteSettings.h",
        "Engine/Source/Developer/MeshTools/Private/MeshPolyteSource.h",
        "Engine/Source/Developer/MeshTools/Private/SkinBoneReplacement.h",
        "Engine/Source/Developer/MeshTools/Private/SkinnedMeshPolyteAssembly.h",
        "Engine/Source/Developer/MeshTools/Private/StaticMeshCookAssembly.h",
        "Engine/Source/Developer/PolyteBuild/Private/PolyteBoxPartition.h",
        "Engine/Source/Developer/PolyteBuild/Private/PolyteBoxTree.h",
        "Engine/Source/Developer/PolyteBuild/Private/PolyteSggx.h",
        "Engine/Source/Developer/PolyteBuild/Private/PolyteVoxelBricks.h",
        "Engine/Source/Developer/PolyteBuild/Private/PolyteVoxelCode.h",
        "Engine/Source/Developer/PolyteBuild/Private/PolyteVoxelFill.h",
        "Engine/Source/Developer/PolyteBuild/Private/PolyteVoxelMeasure.h",
        "Engine/Source/Developer/PolyteBuild/Private/PolyteVoxelSource.h",
        "Engine/Source/Developer/PolyteBuild/Private/PolyteVoxelSurroundings.h",
        "Engine/Source/Developer/PolyteBuild/Private/PolyteVoxelThin.h",
        "Engine/Source/Developer/PolyteBuild/Private/PolyteWorkMesh.h",
        "Engine/Source/Runtime/NetGame/Private/NetComponentWriter.h",
        "Engine/Source/Runtime/PlumeRender/Private/PlumeRendererStates.h",
        "Engine/Source/Runtime/PlumeRender/Private/PlumeParticleFrameBuilder.h",
        // 시험이 World 등록부 에셋 찾기와 Ribbon 정점 다시 만들기를 직접 부른다(Plume PU6 — 10.21절, EngineModular 링크).
        "Engine/Source/Runtime/PlumeRender/Private/PlumeRegistryAssetLookup.h",
        "Engine/Source/Runtime/PlumeRender/Private/PlumeRegistryAssetMeshInfo.h",
        "Engine/Source/Runtime/PlumeRender/Private/PlumeRibbonVertexUpdate.h",
        "Engine/Source/Runtime/Renderer/Private/RendererVirtualShadowDraws.h",
        "Engine/Source/Runtime/TextLayoutBackend/Private/TextLibraries.h",
        "Engine/Source/Runtime/WebBrowserChromium/Private/ChromiumFactory.h",
        "Engine/Source/Runtime/WorldIntegration/Private/Rendering/VirtualTexturePageTexels.h",
    ];

    /// <summary>
    /// 클래스 전체를 export해야 하는 비리플렉션 클래스다(Docs/Design/BuildTargets 3.8절 BS8d3). 리플렉션 클래스의 루트 rocks::Object는
    /// 모든 모듈의 리플렉션 클래스가 상속하지만 리플렉션 타입이 아니어서 메타 컴파일러의 상속 export 진단(RMC2002)이 보지 못한다.
    /// </summary>
    public static readonly IReadOnlyList<(string Path, string Class)> RequiredClassExports =
    [
        ("Core/Source/Runtime/ObjectRuntime/Public/Object/Object.h", "Object")
    ];

    /// <summary>
    /// 모듈 API 매크로의 쓰임을 검사한다(Docs/Design/BuildTargets 3.8절 BD27·BS8d2, 규칙 <c>module-api-macro</c>). 엔진 소유 모듈
    /// (<c>&lt;루트&gt;/Source/&lt;그룹&gt;/&lt;모듈&gt;/</c>, 서드파티 제외)과 엔진 플러그인 모듈의 소스·헤더에서:
    /// <list type="bullet">
    /// <item>다른 모듈 이름의 매크로(<c>ROCKS_&lt;다른 모듈&gt;_API</c>)를 쓰면 오류다 — 매크로는 그 선언을 정의하는 모듈의 것이어야 한다
    /// (Modular에서 다른 모듈 매크로는 import가 되어 정의가 export되지 않는다).</item>
    /// <item>비공개 헤더(<c>Private/</c>)의 매크로는 오류다(공개 API만 export한다). 예외는 <see cref="ExportedPrivateHeaders"/>다.</item>
    /// <item>소스(<c>.cpp</c>)의 매크로는 오류다 — 선언의 속성이 정의에 이어지므로 정의에는 붙이지 않는다.</item>
    /// </list>
    /// 주석·문자열·문자 리터럴은 보지 않는다. 사용 예: <c>PolicyChecks.ModuleApiMacros(root)</c>.
    /// </summary>
    public static IReadOnlyList<CheckFailure> ModuleApiMacros(string root, IReadOnlyList<string>? exportedPrivateHeaders = null,
        IReadOnlyList<(string Path, string Class)>? requiredClassExports = null)
    {
        exportedPrivateHeaders ??= ExportedPrivateHeaders;
        requiredClassExports ??= RequiredClassExports;
        List<CheckFailure> failures = [];
        // 필수 클래스 export: 그 모듈의 매크로가 클래스 선언부에 있어야 한다(파일이 없으면 검사할 저장소가 아니다 — 시험 루트).
        foreach ((string required, string className) in requiredClassExports)
        {
            string path = Path.Combine(root, required);
            if (!File.Exists(path) || ModuleFolderOf(required) is not (string owner, _))
            {
                continue;
            }

            string code = WithoutCommentsAndLiterals(PolicySources.ReadText(path));
            string macro = "ROCKS_" + owner.ToUpperInvariant() + "_API";
            if (!Regex.IsMatch(code, @"\bclass\s+" + macro + @"\s+" + Regex.Escape(className) + @"\b", RegexOptions.CultureInvariant,
                RegexLimits.MatchTimeout))
            {
                failures.Add(new(required, 1, ModuleApiMacroRule,
                    $"class {className} must be exported as a whole (class {macro} {className}): every module's reflected classes derive from it"));
            }
        }

        foreach (string path in NativeSources(root, OwnedSourceRoots))
        {
            string relative = Relative(root, path);
            if (ModuleFolderOf(relative) is not (string module, string folder))
            {
                continue;
            }

            string code = WithoutCommentsAndLiterals(PolicySources.ReadText(path));
            bool header = relative.EndsWith(".h", StringComparison.Ordinal);
            foreach (Match match in ModuleApiMacroToken.Matches(code))
            {
                int line = 1 + code.AsSpan(0, match.Index).Count('\n');
                string owner = module.ToUpperInvariant();
                if (match.Groups[1].Value != owner)
                {
                    failures.Add(new(relative, line, ModuleApiMacroRule,
                        $"{match.Value} belongs to another module; a declaration of module {module} uses ROCKS_{owner}_API (the macro of the " +
                        "module that defines it)"));
                }
                else if (!header)
                {
                    failures.Add(new(relative, line, ModuleApiMacroRule,
                        $"{match.Value} is not used in a source file; put it on the declaration in the public header (the definition inherits it)"));
                }
                else if (folder == "Private" && !exportedPrivateHeaders.Contains(relative, StringComparer.Ordinal))
                {
                    failures.Add(new(relative, line, ModuleApiMacroRule,
                        $"{match.Value} is not used in a private header; only public declarations are exported (move the declaration to Public/)"));
                }
            }
        }

        return failures;
    }

    // 엔진 소유 모듈 파일의 (모듈 이름, 모듈 아래 첫 폴더)다: <루트>/Source/<그룹>/<모듈>/<폴더>/… (그룹이 ThirdParty면 아니다) 또는 엔진 플러그인
    // 모듈의 Source/<모듈>/<폴더>/…. 아니면 null이다.
    private static (string Module, string Folder)? ModuleFolderOf(string relative)
    {
        string[] parts = relative.Split('/');
        if (parts.Length > 5 && parts[1] == "Source" && parts[2] != "ThirdParty")
        {
            return (parts[3], parts[4]);
        }

        if (parts.Length >= 7 && parts[0] == "Engine" && parts[1] == "Plugins")
        {
            for (int index = 3; index + 3 < parts.Length; ++index)
            {
                if (parts[index] == "Source")
                {
                    return (parts[index + 1], parts[index + 2]);
                }
            }
        }

        return null;
    }
}
