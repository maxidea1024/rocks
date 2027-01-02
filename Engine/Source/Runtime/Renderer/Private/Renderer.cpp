#include <Renderer/Renderer.h>

#include <Renderer/TemporalAA.h>
#include <Renderer/TemporalSuperResolutionMath.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/ScopeExit.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/AlphaHoldout.h>
#include <Renderer/HeightFog.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/InstanceVisibility.h>
#include <Renderer/PathTracing.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/PostExposure.h>
#include <Renderer/PostLens.h>
#include <Renderer/PostVisualizeMotion.h>
#include <Renderer/ReflectionCaptureCost.h>
#include <Renderer/SkyAtmosphere.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneConstantsSetup.h>
#include <Renderer/SceneVisibility.h>
#include <Renderer/SkyLightGpu.h>
#include <Renderer/TemporalUpscalerSelection.h>
#include <Renderer/TerrainDraws.h>
#include <Shared/AlphaHoldoutDefinitions.h>
#include <Shared/EditorPickLayout.h>
#include <Shared/RadiaLightingLayout.h>
#include <Shared/ViewFlagDefinitions.h>
#include <TraceCapture/TraceCpuScope.h>

namespace rocks::render {

// primitive alpha holdout bit(HLSL Shared/AlphaHoldoutDefinitions.h — 46.5절 HO2)와 같은 값이다.
static_assert(ViewFlagPrimitiveAlphaHoldout == VIEW_FLAG_PRIMITIVE_ALPHA_HOLDOUT);
static_assert(MeshDrawFlagAlphaHoldout == MESH_DRAW_FLAG_ALPHA_HOLDOUT);
static_assert(MeshDrawFlagTranslucentHoldoutPass == MESH_DRAW_FLAG_TRANSLUCENT_HOLDOUT_PASS);
// drawFlags의 12번 bit부터는 편집 hit proxy pass의 LOD와 섹션 번호다(49.10절 SP-RN2d).
static_assert((MeshDrawFlagReceivesDecals | MeshDrawFlagCastContactShadow |
               MeshDrawFlagAlphaHoldout | MeshDrawFlagTranslucentHoldoutPass |
               MeshDrawFlagSelfShadowOnly | MeshDrawFlagParticleIdentity | MeshDrawFlagObjectRow |
               MeshDrawFlagPixelAnimation | MeshDrawFlagVelocityFromDepth) <
              (1u << EditorPickDrawLodShift));
static_assert(EditorPickMaxLodValue <= EditorPickDrawLodMask);
static_assert(ViewFlagPropagateAlpha == VIEW_FLAG_PROPAGATE_ALPHA);
static_assert(ViewFlagSkyAtmosphereHoldout == VIEW_FLAG_SKY_ATMOSPHERE_HOLDOUT);
static_assert(ViewFlagVolumetricCloudHoldout == VIEW_FLAG_VOLUMETRIC_CLOUD_HOLDOUT);
static_assert(ViewFlagHeightFogHoldout == VIEW_FLAG_HEIGHT_FOG_HOLDOUT);
// view 종류 bit(HLSL Shared/ViewFlagDefinitions.h — 51.5.9절 PP2d)도 같다.
static_assert(ViewFlagDeferred == VIEW_FLAG_DEFERRED);
static_assert(ViewFlagMirrored == VIEW_FLAG_MIRRORED);
static_assert(ViewFlagRadiaGather == VIEW_FLAG_RADIA_GATHER);
static_assert(ViewFlagBakedLighting == VIEW_FLAG_BAKED_LIGHTING);
static_assert(ViewFlagLayeredRoughRefraction == VIEW_FLAG_LAYERED_ROUGH_REFRACTION);
static_assert(ViewFlagRoughDiffuse == VIEW_FLAG_ROUGH_DIFFUSE);
static_assert(ViewFlagVirtualTextureNoise == VIEW_FLAG_VIRTUAL_TEXTURE_NOISE);

Renderer::Renderer(Allocator& allocator, const RendererDesc& desc) noexcept
    : allocator_(&allocator), scheduler_(desc.scheduler), frameSlots_(desc.frameSlots),
      meshes_(allocator), lightmapAtlases_(allocator), subsurfaceProfiles_(allocator),
      toonProfiles_(allocator), specularProfiles_(allocator), materials_(allocator),
      sparseVolumeTextures_(allocator), sparseVolumeTextureStreaming_(allocator),
      distanceFields_(allocator), polyte_(allocator), virtualShadows_(allocator), radia_(allocator),
      rayScenes_(allocator), radiaLighting_(allocator), scenes_(allocator), gpuScenes_(allocator),
      instanceIndices_(allocator), instanceCandidates_(allocator), editorPicks_(allocator),
      terrainGrassMaps_(allocator), surfaceMaterialTraces_(allocator),
      surfaceTraceDraws_(allocator), targetDrawRequests_(allocator),
      editorPickInstanceIds_(allocator), editorSelectedRows_(allocator), editorPickRows_(allocator),
      listMeshRows_(allocator), loweredViews_(allocator), gpuSceneCapacity_(desc.gpuSceneCapacity),
      gpuSceneGrowthRows_(desc.gpuSceneGrowthRows), maxInstanceIndices_(desc.maxInstanceIndices),
      maxSimpleElementVertices_(desc.maxSimpleElementVertices), lightGrid_(desc.lightGrid),
      maxLightGridEntries_(desc.maxLightGridEntries), volumetricFog_(desc.volumetricFog),
      localFogVolume_(desc.localFogVolume), heterogeneousVolume_(desc.heterogeneousVolume),
      translucencyLightingVolume_(desc.translucencyLightingVolume), debugPrint_(desc.debugPrint),
      lightShaft_(desc.lightShaft), roughRefraction_(desc.roughRefraction),
      layeredRoughRefraction_(desc.layeredRoughRefraction), roughDiffuse_(desc.roughDiffuse),
      volumetricCloud_(desc.volumetricCloud), views_(allocator), history_(allocator),
      heterogeneousVolumeGrid_(allocator), shadowSettings_(desc.shadows),
      occlusion_(desc.occlusion), supportPrimitiveAlphaHoldout_(desc.supportPrimitiveAlphaHoldout),
      shadowAtlasMaxSize_(desc.shadows.atlasMaxSize), lightAtlases_(desc.lightAtlases),
      shadows_(allocator), translucentShadows_(allocator), terrain_(allocator),
      terrainPolyte_(allocator), rayTerrainLods_(allocator), rayShadowViews_(allocator),
      terrainVoxelLods_(allocator), terrainCardLods_(allocator), particles_(allocator),
      capturePlan_(allocator), reflectionCaptures_(allocator), rectLightAtlasSources_(allocator),
      rectLightAtlas_(allocator), rectLightAtlasSlotOfRow_(allocator),
      lightProfileAtlas_(allocator), lightProfileSliceOfRow_(allocator),
      lightFunctionSlots_(allocator), lightFunctionSlotOfRow_(allocator),
      lightFunctionCandidates_(allocator), lightFunctionReported_(allocator),
      postMaterialReported_(allocator), maxReflectionCaptures_(desc.maxReflectionCaptures),
      reflectionCaptureResolution_(0), reflectionCapturesPerFrame_(desc.reflectionCapturesPerFrame),
      reflectionCaptureUpdate_(desc.reflectionCaptureUpdate) {
    materials_.SetSubsurfaceProfiles(&subsurfaceProfiles_);
    materials_.SetToonProfiles(&toonProfiles_);
    materials_.SetSpecularProfiles(&specularProfiles_);
    materials_.SetSparseVolumeTextures(&sparseVolumeTextures_);
    // capture cube 크기(30.3절 — sky light와 같은 규칙: 2의 거듭제곱으로 올림, [16, 1024])다.
    bool clamped = false;
    reflectionCaptureResolution_ =
        ResolveSkyLightCubemapResolution(desc.reflectionCaptureResolution, clamped);
    if (clamped || reflectionCaptureResolution_ != desc.reflectionCaptureResolution) {
        Log::Warning(LogRenderer,
                     "Reflection capture resolution {Requested} is not a power of two in "
                     "[16, 1024]; {Resolution} is used",
                     desc.reflectionCaptureResolution, reflectionCaptureResolution_);
    }

    // desc 값은 CVar 범위를 거치지 않는다(52.6절 개정 562 — 범위 밖 Dim은 매 프레임 clear 실패다).
    if (ClampDebugPrintSettings(debugPrint_)) {
        Log::Warning(LogRenderer, "RendererDesc::debugPrint has values outside the CVar ranges; "
                                  "they were clamped");
    }

    if (ClampTranslucencyLightingVolumeSettings(translucencyLightingVolume_)) {
        Log::Warning(LogRenderer,
                     "Translucency lighting volume settings are outside the CVar ranges; they are "
                     "clamped (dim {Dim})",
                     translucencyLightingVolume_.dim);
    }

    if (desc.scheduler == nullptr || desc.frameSlots < MinFrameSlots ||
        desc.frameSlots > MaxFrameSlots || desc.gpuSceneCapacity == 0 ||
        desc.gpuSceneGrowthRows == 0 || desc.maxInstanceIndices == 0) {
        platform::Fatal(
            "RendererDesc needs a scheduler, frameSlots in MinFrameSlots..MaxFrameSlots, a GPU "
            "Scene capacity and growth rows, and an instance index limit");
    }

    if (desc.lightGrid.pixelSize == 0 || desc.lightGrid.sizeZ < 2 ||
        desc.lightGrid.maxLightsPerCell == 0 || !(desc.lightGrid.maxCullingDistance > 0.0) ||
        desc.maxLightGridEntries == 0) {
        platform::Fatal("RendererDesc light grid needs a pixel size, at least two depth slices, "
                        "a per-cell list size, a culling distance and a list entry limit");
    }
}

void Renderer::SetSystemSettings(const RendererSystemSettings& settings) noexcept {
    shadowSettings_ = settings.shadows;
    shadowAtlasMaxSize_ = settings.shadows.atlasMaxSize;
    SetShadowAtlasDeviceLimit(shadowAtlasDeviceLimit_);
    occlusion_ = settings.occlusion;
    lightGrid_.contactShadows = settings.contactShadows;
    lightGrid_.unbuiltShadows = settings.shadows.unbuilt;
    volumetricFog_ = settings.volumetricFog;
    localFogVolume_ = settings.localFogVolume;
    lightShaft_ = settings.lightShaft;
    roughRefraction_ = settings.roughRefraction;
    layeredRoughRefraction_ = settings.layeredRoughRefraction;
    roughDiffuse_ = settings.roughDiffuse;
    heterogeneousVolume_ = settings.heterogeneousVolume;
    translucencyLightingVolume_ = settings.translucencyLightingVolume;
    debugPrint_ = settings.debugPrint;
    voxelConeTracing_ = settings.voxelConeTracing;
    reflectionCapturesPerFrame_ = settings.reflectionCapturesPerFrame;
    reflectionCaptureUpdate_ = settings.reflectionCaptureUpdate;
    skyLightTimeSlice_ = settings.skyLightTimeSlice;
    lightAtlases_ = settings.lightAtlases;
    lightDistance_ = settings.lightDistance;
    viewDistanceScale_ = settings.viewDistanceScale;
    lightmapDensity_ = settings.lightmapDensity;
    // 범위 안의 두 CVar도 서로 뒤바뀔 수 있다.
    if (!IsValidLightmapDensitySettings(lightmapDensity_)) {
        lightmapDensity_ = LightmapDensitySettings{};
        if (!lightmapDensityReported_) {
            lightmapDensityReported_ = true;
            Log::Warning(LogRenderer,
                         "render.lightmap_density.ideal must be greater than 0 and less than "
                         "render.lightmap_density.max; the default values are used");
        }
    } else {
        lightmapDensityReported_ = false;
    }
    virtualTextureEnabled_ = settings.virtualTexture.enabled;
    particleSettings_ = settings.particles;
    distanceFields_.SetSettings(settings.distanceFields);
    polyte_.SetSettings(settings.polyte);
    virtualShadows_.SetSettings(settings.virtualShadows);
    radia_.SetSettings(settings.radia);
    rayScenes_.SetSettings(settings.rayScene);
    rayShadows_ = settings.rayShadows;
    rayTracedGi_ = settings.rayTracedGi;
    pathTracing_ = settings.pathTracing;
    rayScenes_.SetPathTracingEnabled(settings.pathTracing.enabled);
    rayScenes_.SetRadia(settings.radia.rayTracing);

    // CVar에서 온 값은 이미 범위 안이다. 코드가 만든 값만 여기서 잘린다.
    const bool printClamped = ClampDebugPrintSettings(debugPrint_);
    const bool volumeClamped = ClampTranslucencyLightingVolumeSettings(translucencyLightingVolume_);
    if ((printClamped || volumeClamped) && !systemSettingsClampReported_) {
        systemSettingsClampReported_ = true;
        Log::Warning(LogRenderer, "Renderer system settings have values outside the CVar ranges; "
                                  "they were clamped (reported once)");
    }
}

Renderer::~Renderer() {
    // 장면이 먼저 메시·머티리얼 사용자 수를 내린다(테이블 검사와 맞춘다).
    for (UniquePtr<RenderScene>& scene : scenes_) {
        scene->Clear(meshes_, materials_);
    }
}

namespace {

// changes에서 처리하지 않은 추가(앞의 consumed개 뒤)의 스트리밍 소스를 놓는다.
void ReleaseStreamSources(const SceneChangeList& changes, usize consumedVolumes,
                          usize consumedMeshes) noexcept {
    const Span<const RenderSparseVolumeTextureAdd> volumes = changes.sparseVolumeTextureAdds;
    for (usize add = consumedVolumes; add < volumes.Size(); ++add) {
        if (volumes[add].desc.streamSource != nullptr) {
            volumes[add].desc.streamSource->OnRendererReleased();
        }
    }

    const Span<const RenderMeshAdd> meshes = changes.meshAdds;
    for (usize add = consumedMeshes; add < meshes.Size(); ++add) {
        const RenderMeshDistanceFieldDesc* field = meshes[add].desc.distanceField;
        if (field != nullptr && field->source != nullptr) {
            field->source->OnRendererReleased();
        }

        const RenderMeshPolyteDesc* polyte = meshes[add].desc.polyte;
        if (polyte != nullptr && polyte->source != nullptr) {
            polyte->source->OnRendererReleased();
        }
    }
}

} // namespace

void ReleaseUnappliedStreamSources(const RendererFramePacket& packet) noexcept {
    ReleaseStreamSources(packet.changes, 0, 0);
}

void RejectUnappliedVolumeLightmaps(const RendererFramePacket& packet) noexcept {
    for (const RenderVolumeLightmapAdd& add : packet.changes.volumeLightmapAdds) {
        if (add.desc.status != nullptr) {
            add.desc.status->PublishRejected(ErrorCode::DependencyFailed);
        }
    }
}

Result<void> Renderer::CopySurfaceMaterialTraces(
    Span<const RenderSurfaceMaterialTraceRequest> requests) noexcept {
    usize drawCount = 0;
    for (const RenderSurfaceMaterialTraceRequest& request : requests) {
        drawCount += request.draws.Size();
    }

    // 요청이 이 배열을 가리키므로 먼저 모두 확보한다(자리가 옮겨지지 않는다).
    if (auto reserved = surfaceTraceDraws_.TryReserve(drawCount); !reserved) {
        return reserved;
    }

    if (auto copied = surfaceMaterialTraces_.TryAppend(requests); !copied) {
        return copied;
    }

    for (RenderSurfaceMaterialTraceRequest& request : surfaceMaterialTraces_) {
        const usize first = surfaceTraceDraws_.Size();
        if (auto copied = surfaceTraceDraws_.TryAppend(request.draws); !copied) {
            return copied;
        }

        request.draws = surfaceTraceDraws_.View().Slice(first, request.draws.Size());
    }

    return Result<void>::Success();
}

Result<void> Renderer::ApplyFrame(const RendererFramePacket& packet, uint64 frameNumber) noexcept {
    ROCKS_TRACE_CPU_SCOPE("Renderer.ApplyFrame");
    // 넘겨받은 스트리밍 소스(SVT·메시 거리장)는 추가를 거쳐 관리자가 갖거나 그 자리에서 놓는다.
    // 추가 전에 실패해 돌아가면 남은 추가의 소스를 놓는다(48.9절 1 수명 — 어느 길에서도 정확히 한
    // 번).
    usize sparseVolumeTextureAddsConsumed = 0;
    usize meshAddsConsumed = 0;
    ROCKS_ON_SCOPE_EXIT {
        ReleaseStreamSources(packet.changes, sparseVolumeTextureAddsConsumed, meshAddsConsumed);
    };
    // 입자 표는 packet의 묶음을 가리키므로 실패해 돌아가도 비운다(53.13절).
    bool particlesFinished = false;
    ROCKS_ON_SCOPE_EXIT {
        if (!particlesFinished) {
            particles_.Clear();
        }
    };
    // 볼륨 라이트맵 추가도 적용 전에 실패해 돌아가면 거부로 알린다(30.6.10절).
    bool areVolumeLightmapsApplied = false;
    ROCKS_ON_SCOPE_EXIT {
        if (!areVolumeLightmapsApplied) {
            RejectUnappliedVolumeLightmaps(packet);
        }
    };
    viewCount_ = 0;
    virtualShadows_.ClearFrame();
    instanceIndices_.Clear();
    instanceCandidates_.Clear();
    editorPicks_.Clear();
    terrainGrassMaps_.Clear();
    surfaceMaterialTraces_.Clear();
    surfaceTraceDraws_.Clear();
    targetDrawRequests_.Clear();
    targetDrawsOldestLive_ = 0;
    editorPickInstanceIds_.Clear();
    sceneConstants_ = SceneConstants{};
    // 프레임 번호는 장면마다 단조 증가한다(장면을 만들거나 메시를 추가하기 전에 본다 — 실패하면
    // 아무것도 바꾸지 않는다).
    const RenderScene* existing = FindScene(packet.scene);
    if (frameNumber == 0 || (existing != nullptr && frameNumber <= existing->LastFrame())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 볼륨을 받기 전에 실패하면 packet의 미리 부르기와 준비 요청도 그 까닭으로 끝난다.
    const auto refuse = [&packet](ErrorCode error) noexcept {
        for (const RenderVirtualTexturePreload& preload : packet.changes.virtualTexturePreloads) {
            preload.source->Fail(error);
        }

        for (const RenderInstanceMeshPrepare& prepare : packet.changes.meshPrepares) {
            prepare.source->Fail(error);
        }

        return Result<void>::Failure(error);
    };
    auto found = FindOrCreateScene(packet.scene);
    if (!found) {
        return refuse(found.Error());
    }

    RenderScene& scene = *scenes_[found.Value()];
    GpuScene& gpuScene = *gpuScenes_[found.Value()];
    // 장면 행·메시 테이블 용량을 먼저 확보한다(할당 실패면 packet 전체가 바뀌지 않는다 — 22.3절
    // 개정 23).
    scene.LightmapTexels().SetMaxElements(maxLightmapTexelElements_);
    if (auto reserved = scene.Reserve(packet.changes); !reserved) {
        return refuse(reserved.Error());
    }

    // 쌓은 결과는 장면이 바뀌면 버린다. 아래 어디서 실패해도 일부는 바뀌었을 수 있으므로 먼저
    // 올린다. 한 프레임에 한 번만 올린다.
    bool pathTracingInvalidated = false;
    const auto invalidatePathTracing = [&]() noexcept {
        pathTracingInvalidation_ += pathTracingInvalidated ? 0 : 1;
        pathTracingInvalidated = true;
    };
    if (HasDrawnSceneChanges(packet.changes)) {
        invalidatePathTracing();
    }

    // 가상 텍스처 볼륨(Docs/Design/VirtualTexture 5.3절 — 제거 → 추가 → 값 교체)과 그 요청이다.
    // 다른 것을 읽지 않고 실패하지 않으므로, 게임이 다시 보내지 않는 요청을 먼저 받는다.
    scene.VirtualTextureVolumes().Apply(packet.changes);
    scene.ParameterCollections().Apply(packet.changes.parameterCollectionUpdates);
    scene.ApplyVirtualTextureRequests(packet.changes);

    if (auto copied = terrainGrassMaps_.TryAppend(packet.terrainGrassMaps); !copied) {
        return copied;
    }

    if (auto copied = CopySurfaceMaterialTraces(packet.surfaceMaterialTraces); !copied) {
        return copied;
    }

    if (auto copied = targetDrawRequests_.TryAppend(packet.targetDraws.requests); !copied) {
        return copied;
    }

    targetDrawsOldestLive_ = packet.targetDraws.oldestLive;

    if (auto reserved = meshes_.Reserve(packet.changes.meshAdds); !reserved) {
        return reserved;
    }

    if (auto reserved = lightmapAtlases_.Reserve(packet.changes.lightmapAtlasAdds); !reserved) {
        return reserved;
    }

    if (auto reserved = materials_.Reserve(packet.changes.materialAdds); !reserved) {
        return reserved;
    }

    if (auto reserved = subsurfaceProfiles_.Reserve(packet.changes.subsurfaceProfileAdds);
        !reserved) {
        return reserved;
    }

    if (auto reserved = toonProfiles_.Reserve(packet.changes.toonProfileAdds); !reserved) {
        return reserved;
    }

    if (auto reserved = specularProfiles_.Reserve(packet.changes.specularProfileAdds); !reserved) {
        return reserved;
    }

    if (auto reserved = sparseVolumeTextures_.Reserve(packet.changes.sparseVolumeTextureAdds);
        !reserved) {
        return reserved;
    }

    // 23.4절 적용 순서: profile 추가·갱신(32.6.5절) → SVT 추가(48.8절 2) → 머티리얼 추가·교체·갱신
    // → 라이트맵 atlas 추가·교체 → 메시 추가 → 장면(인스턴스 제거·추가·변환·플래그·머티리얼 배정) →
    // 메시·라이트맵 atlas 제거 → 머티리얼 제거
    // → SVT 제거 → profile 제거.
    const uint64 frame = frameNumber;
    if (auto updated = AddAndUpdateProfiles(packet.changes); !updated) {
        return updated;
    }

    if (auto added = AddSparseVolumeTextures(packet.changes, sparseVolumeTextureAddsConsumed);
        !added) {
        return added;
    }

    // 스트리밍 요청(48.9절 2 — 같은 packet의 SVT 추가 뒤)이다. 다음 Update가 계획한다.
    for (const RenderSparseVolumeTextureRequest& request :
         packet.changes.sparseVolumeTextureRequests) {
        sparseVolumeTextureStreaming_.Request(request);
    }

    if (auto updated = AddAndUpdateMaterials(packet.changes); !updated) {
        return updated;
    }

    // 엔진 기본 머티리얼(23.6절 — 같은 packet의 머티리얼 추가 뒤)이다.
    if (const RenderMaterialId engineDefault = packet.changes.engineDefaultMaterial;
        !engineDefault.IsNull()) {
        if (auto set = materials_.SetEngineDefault(engineDefault); !set) {
            if (set.Error() == ErrorCode::OutOfMemory) {
                return set;
            }

            ++materialContractViolations_;
            Log::Error(LogRenderer,
                       "Render engine default material ignored for material "
                       "{Index}:{Generation}: {Error}",
                       engineDefault.slot.index, engineDefault.slot.generation,
                       ErrorCodeName(set.Error()));
        }
    }

    // 텍스처 Pending → Ready 등 기다리던 머티리얼을 다시 판정한다(인스턴스 적용 전 — 이번 프레임
    // 항목이 새 판정을 쓴다).
    materials_.RefreshWaiting();
    if (auto added = AddAndReplaceLightmapAtlases(packet.changes); !added) {
        return added;
    }

    if (auto added = AddMeshes(packet.changes, meshAddsConsumed); !added) {
        return added;
    }

    // 볼륨 라이트맵(30.6.10절 RS7e4 — 제거 → 추가 → 켜기)이다. 인스턴스와 광원의 구운 결과가 같은
    // packet에서 바뀐다.
    scene.VolumeLightmaps().Apply(packet.changes);
    areVolumeLightmapsApplied = true;
    scene.SetViewDistanceScale(viewDistanceScale_);
    scene.SetPolyteOverrideRules(polyte_.OverrideRules());
    // 메시와 머티리얼은 장면들이 함께 쓴다. 다른 장면의 요청이 끝난 것도 이 packet이 지울 수 있다.
    for (UniquePtr<RenderScene>& each : scenes_) {
        each->ReleaseSettledMeshPrepares(meshes_, materials_);
    }

    if (auto applied = scene.ApplyInstanceChanges(packet.changes, meshes_, materials_, frame);
        !applied) {
        return applied;
    }

    // 광원(24.2절 — 제거 → 추가 → 값 교체 → 변환 → sky light, 용량은 위 scene.Reserve가 확보)이다.
    scene.Lights().Apply(packet.changes);
    scene.LightmapTexels().Apply(packet.changes);
    scene.SetPendingLoads(packet.changes.pendingLoads);
    scene.SetTexturesSettling(packet.changes.texturesSettling);
    // 반사 capture(30.3절 RS7b — 제거 → 추가 → 값 교체 → 다시 찍기 요청)다.
    scene.ReflectionCaptures().Apply(packet.changes);
    // decal(30.5절 RS7d — 제거 → 추가 → 값 교체)이다.
    scene.Decals().Apply(packet.changes);
    // 지역 안개 볼륨(40.5e절 LFV1 — 제거 → 추가 → 값 교체)이다.
    scene.LocalFogVolumes().Apply(packet.changes);
    // 이종 볼륨(47.5a절 HV1 — 제거 → 추가 → 값 교체)이다.
    scene.HeterogeneousVolumes().Apply(packet.changes);
    // 지형 component(45.2.3절 TNR1 — 제거 → 추가 → 값 교체, 머티리얼 제거 앞)다. GPU Scene 바깥
    // 행은 아래 gpuScene.Update가 올린다.
    scene.ApplyTerrains(packet.changes, materials_, gpuScene);
    RemoveMeshes(packet.changes);
    RemoveLightmapAtlases(packet.changes);
    RemoveMaterials(packet.changes);
    RemoveSparseVolumeTextures(packet.changes);
    RemoveProfiles(packet.changes);
    ApplyMaterialChanges(packet.scene);
    if (scene.ClothChangeFrame() == frame) {
        invalidatePathTracing();
    }

    // 입자 묶음(53.13절 FU13)이다. 머티리얼 판정 뒤, 행 상태를 올리는 GPU Scene 갱신 앞이다.
    if (auto built = particles_.Build(packet.particles, particleSettings_, maxParticleDataElements_,
                                      meshes_, materials_, scene, frame);
        !built) {
        gpuScene.RequestResync();
        return built;
    }

    frame_ = frame;
    lastScene_ = packet.scene;
    // Polyte page(Docs/Design/Polyte 4.1절)다. 그릴 수 있는 메시를 그리기 목록보다 먼저 정한다.
    if (auto updated = polyte_.Update(frame); !updated) {
        gpuScene.RequestResync();
        return updated;
    }

    // Polyte를 쓸 때만 만드는 볼륨이 있으므로 위 갱신 뒤에 고른다.
    scene.VirtualTextureVolumes().Choose(polyte_.IsUsable());
    // 가상 텍스처에만 그릴 물체를 플래그에서 지운다. 플래그를 읽는 아래 갱신보다 앞이다.
    bool showsVirtualTextureOnly = false;
    for (const ViewDesc& view : packet.views) {
        showsVirtualTextureOnly =
            showsVirtualTextureOnly || (view.editorView && view.showVirtualTexturePrimitives);
    }

    const bool drawsVirtualTextures = virtualTextureSupported_ && virtualTextureEnabled_;
    const bool mainPassChanged =
        scene.UpdateVirtualTexturePrimitives(drawsVirtualTextures, showsVirtualTextureOnly);
    if (mainPassChanged) {
        invalidatePathTracing();
    }

    scene.CollectVirtualTextureDamage(materials_);
    if (!drawsVirtualTextures) {
        scene.FailVirtualTexturePreloads(ErrorCode::Unsupported);
    }

    // 섹션 상태 표의 자리를 GPU Scene 항목이 갖는다.
    if (auto updated = polyte_.UpdateSections(scene, meshes_, materials_); !updated) {
        gpuScene.RequestResync();
        return updated;
    }

    if (polyte_.FindSections(scene.Id())->TakeRecovered()) {
        gpuScene.RequestResync();
    }

    scene.UpdateTerrainWorldOffsets(materials_, gpuScene);
    // GPU Scene 행·업로드 목록(22.7절)과 Scene 상수다. 메시 제거 뒤라도 살아 있는 행의 메시는
    // 남는다.
    if (auto updated = gpuScene.Update(scene, meshes_, frame, polyte_.FindSections(scene.Id()));
        !updated) {
        return updated;
    }

    // 지형 묶음을 무엇으로 그릴지다(지형 16.6절). 메시 page, 섹션 상태, GPU 행이 모두 정해진 뒤다.
    if (auto chosen =
            terrainPolyte_.Update(scene, PolyteRowSource(scene, gpuScene, meshes_, polyte_),
                                  terrainSettings_.renderPolyte);
        !chosen) {
        return chosen;
    }

    particles_.SetGpuRows(gpuScene);
    // 설정으로 끈 방식은 장면을 켜지 않는다. 아래 두 갱신과 BuildViews가 같은 값을 본다.
    const IndirectLightingCaps indirectCaps = EffectiveIndirectLightingCaps();
    distanceFields_.SetIndirectLightingCaps(indirectCaps);
    radia_.SetIndirectLightingCaps(indirectCaps);
    rayScenes_.SetIndirectLightingCaps(indirectCaps);
    auto lowered = LowerPathTracedViews(packet.views);
    if (!lowered) {
        viewCount_ = 0;
        return Result<void>::Failure(lowered.Error());
    }

    const Span<const ViewDesc> views = lowered.Value();
    // 장면 거리장(37.5b절 3.3)이다. GPU Scene 행을 쓰므로 그 갱신 뒤다.
    if (auto updated = distanceFields_.Update(scene, gpuScene, views, frame); !updated) {
        return updated;
    }

    // Radia 장면(37.5f절 3.5)이다. 전역 거리장의 범위를 쓰므로 그 갱신 뒤다.
    if (auto updated = radia_.Update(scene, materials_, distanceFields_, views, frame); !updated) {
        return updated;
    }

    sceneConstants_ = ComputeSceneConstants(scene.Lights(), gpuScene.InstanceCount());
    sceneConstants_.lightmapDensityIdealSquaredBits =
        platform::BitCast<uint32>(lightmapDensity_.ideal * lightmapDensity_.ideal);
    sceneConstants_.lightmapDensityMaxSquaredBits =
        platform::BitCast<uint32>(lightmapDensity_.max * lightmapDensity_.max);
    // sky light 프레임 값과 장면 capture sky 계획(30.3절 RS7b5c2 — sky face view가 BuildViews에서
    // 반사 capture view 앞에 덧붙는다)이다.
    BuildSkyLightFrame(scene);
    // 반사 capture 계획(30.3절 RS7b2 — capture view가 BuildViews에서 덧붙는다)이다.
    if (auto planned = PlanReflectionCaptures(scene, views); !planned) {
        viewCount_ = 0;
        return planned;
    }

    // rect light source texture atlas 배치(32.14.5절 RS9e2c — 광원 데이터 칸 8·5.w가 쓴다)다.
    if (auto atlas = BuildRectLightAtlas(scene); !atlas) {
        viewCount_ = 0;
        return atlas;
    }

    // 광원 profile atlas 배치(32.14.6절 RS9e3 — 광원 데이터 칸 7.z가 쓴다)다.
    if (auto profiles = BuildLightProfileAtlas(scene); !profiles) {
        viewCount_ = 0;
        return profiles;
    }

    // 광원 함수 slot(32.14.7절 RS9e4 — 광원 profile atlas IES 뒤 slice, 광원 칸 7.w)이다.
    if (auto functions = BuildLightFunctionAtlas(packet, scene); !functions) {
        viewCount_ = 0;
        return functions;
    }

    if (auto built = BuildViews(packet, views, scene, gpuScene, frame); !built) {
        viewCount_ = 0;
        instanceIndices_.Clear();
        instanceCandidates_.Clear();
        shadows_.views.Clear();
        shadows_.groups.Clear();
        shadows_.batches.Clear();
        shadows_.ranges.Clear();
        shadows_.terrainDraws.Clear();
        terrain_.Clear();
        return built;
    }

    if (packet.polyteReport != nullptr) {
        packet.polyteReport->Write(packet.scene.index, polyte_.Use());
    }

    if (auto lit = BuildRadiaLighting(scene); !lit) {
        viewCount_ = 0;
        return lit;
    }

    if (auto lit = BuildRayHitLighting(scene); !lit) {
        viewCount_ = 0;
        return lit;
    }

    BuildSimpleElements(packet);
    // 그림자가 voxel 단계의 LOD 블록을 읽으므로 먼저 만든다(45.2.12절 TNR1d3b).
    auto shadows = BuildTerrainVoxelLods(scene);
    if (shadows) {
        // 앞 프레임에 센 것을 게임 lane에 넘긴 뒤 이번 프레임을 시작한다.
        if (packet.idleMovableReport != nullptr && scene.IdleMovables().HasNewReport()) {
            packet.idleMovableReport->Write(packet.scene.index, scene.IdleMovables().Report());
        }

        if (viewCount_ != 0) {
            scene.IdleMovables().BeginFrame(static_cast<double>(views_[0].view.time), frame,
                                            shadowSettings_.idleMovables);
        }

        shadows = BuildShadows(scene, gpuScene);
    }

    if (shadows) {
        shadows = BuildTranslucentShadows(scene, gpuScene);
    }

    if (!shadows) {
        translucentShadows_.shadows.Clear();
        translucentShadows_.batches.Clear();
        translucentShadows_.ranges.Clear();
        translucentShadows_.atlasCount = 0;
        viewCount_ = 0;
        instanceIndices_.Clear();
        instanceCandidates_.Clear();
        shadows_.views.Clear();
        shadows_.groups.Clear();
        shadows_.batches.Clear();
        shadows_.ranges.Clear();
        shadows_.terrainDraws.Clear();
        terrain_.Clear();
        return shadows;
    }

    if (auto volumeShadows = BuildHeterogeneousVolumeShadows(scene); !volumeShadows) {
        viewCount_ = 0;
        instanceIndices_.Clear();
        instanceCandidates_.Clear();
        shadows_.views.Clear();
        shadows_.groups.Clear();
        shadows_.batches.Clear();
        shadows_.ranges.Clear();
        shadows_.terrainDraws.Clear();
        terrain_.Clear();
        return volumeShadows;
    }

    // 지형 프레임 자료(45.2.9절 TNR1b3 — view LOD 블록과 레코드)다.
    if (auto terrain = BuildTerrain(scene); !terrain) {
        viewCount_ = 0;
        instanceIndices_.Clear();
        instanceCandidates_.Clear();
        shadows_.views.Clear();
        shadows_.groups.Clear();
        shadows_.batches.Clear();
        shadows_.ranges.Clear();
        shadows_.terrainDraws.Clear();
        terrain_.Clear();
        return terrain;
    }

    // 다음 적용이 페이지의 지형을 다시 정한다(Docs/Design/VirtualTexture 8.3절).
    scene.TerrainVirtualTextures().SetOverLimit(terrain_.overLimit);
    if (auto updated = UpdateRayScenes(views, scene, gpuScene, frame); !updated) {
        viewCount_ = 0;
        instanceIndices_.Clear();
        instanceCandidates_.Clear();
        shadows_.views.Clear();
        shadows_.groups.Clear();
        shadows_.batches.Clear();
        shadows_.ranges.Clear();
        shadows_.terrainDraws.Clear();
        terrain_.Clear();
        return updated;
    }

    if (auto finished = particles_.EndFrame(); !finished) {
        viewCount_ = 0;
        instanceIndices_.Clear();
        instanceCandidates_.Clear();
        shadows_.views.Clear();
        shadows_.groups.Clear();
        shadows_.batches.Clear();
        shadows_.ranges.Clear();
        shadows_.terrainDraws.Clear();
        terrain_.Clear();
        return finished;
    }

    particlesFinished = true;
    return Result<void>::Success();
}

// 광선 추적 장면(Docs/Design/RayScene 4장)이다. GPU Scene 행, 머티리얼 판정과 지형 LOD 블록 뒤다.
Result<void> Renderer::UpdateRayScenes(Span<const ViewDesc> views, RenderScene& scene,
                                       const GpuScene& gpuScene, uint64 frame) noexcept {
    ROCKS_TRACE_CPU_SCOPE("Renderer.RayScenes");
    rayTerrainLods_.Clear();
    for (usize index = 0; index < viewCount_ && !terrain_.data.IsEmpty(); ++index) {
        const RenderViewResult& result = views_[index];
        const RayTerrainViewLods lods{result.view.id, static_cast<uint32>(index),
                                      result.terrainLods.View()};
        if (auto pushed = rayTerrainLods_.TryPushBack(lods); !pushed) {
            return pushed;
        }
    }

    rayShadowViews_.Clear();
    for (usize index = 0; index < viewCount_; ++index) {
        const RenderViewResult& result = views_[index];
        if (result.rayShadows.IsEmpty()) {
            continue;
        }

        if (auto pushed = rayShadowViews_.TryPushBack(result.view.id); !pushed) {
            return pushed;
        }
    }

    return rayScenes_.Update(scene, gpuScene, meshes_, materials_, views, rayTerrainLods_.View(),
                             frame, rayShadowViews_.View(), scene.MeshPrepares());
}

// 광선 추적 그림자를 쓰는 광원을 고른다(Docs/Design/RayScene 7.1절). light grid 뒤다.
Result<void> Renderer::SelectViewRayShadows(const RenderScene& scene, bool capture,
                                            RenderViewResult& result) noexcept {
    result.rayShadows.Clear();
    if (capture || !rayScenes_.CanTrace() || !ViewReadsRayShadows(result.view)) {
        return Result<void>::Success();
    }

    uint32 dropped = 0;
    if (auto selected =
            SelectRayShadowLights(result.view, result.lights, scene.Lights(), rayShadows_,
                                  result.lightGrid, result.rayShadows, dropped);
        !selected) {
        return selected;
    }

    if (dropped > 0 && !rayShadowLimitReported_) {
        rayShadowLimitReported_ = true;
        Log::Warning(LogRenderer,
                     "{Dropped} lights of a view read shadow maps instead of ray traced shadows "
                     "because render.ray_shadows.max_lights is {Limit} (reported once)",
                     dropped, rayShadows_.maxLights);
    }

    return Result<void>::Success();
}

Result<void> Renderer::RemoveScene(RenderSceneId id) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->Id() == id) {
            scenes_[index]->Clear(meshes_, materials_);
            distanceFields_.RemoveScene(id);
            radia_.RemoveScene(id);
            rayScenes_.RemoveScene(id);
            polyte_.RemoveScene(id);
            virtualShadows_.RemoveScene(id);
            terrainPolyte_.RemoveScene(id);
            (void)gpuScenes_.TryRemoveAt(index);
            usize kept = 0;
            for (usize entry = 0; entry < history_.Size(); ++entry) {
                if (!(history_[entry].scene == id)) {
                    history_[kept++] = history_[entry];
                }
            }

            (void)history_.TryResize(kept);
            return scenes_.TryRemoveAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

const RenderScene* Renderer::FindScene(RenderSceneId id) const noexcept {
    for (const UniquePtr<RenderScene>& scene : scenes_) {
        if (scene->Id() == id) {
            return scene.Get();
        }
    }

    return nullptr;
}

RenderScene* Renderer::FindScene(RenderSceneId id) noexcept {
    for (UniquePtr<RenderScene>& scene : scenes_) {
        if (scene->Id() == id) {
            return scene.Get();
        }
    }

    return nullptr;
}

Result<usize> Renderer::FindOrCreateScene(RenderSceneId id) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->Id() == id) {
            return Result<usize>::Success(index);
        }
    }

    if (auto reserved = scenes_.TryEnsureCapacity(scenes_.Size() + 1); !reserved) {
        return Result<usize>::Failure(reserved.Error());
    }

    if (auto reserved = gpuScenes_.TryEnsureCapacity(gpuScenes_.Size() + 1); !reserved) {
        return Result<usize>::Failure(reserved.Error());
    }

    auto created = UniquePtr<RenderScene>::TryMake(*allocator_, *allocator_, id);
    if (!created) {
        return Result<usize>::Failure(created.Error());
    }

    created.Value()->SetLightmapAtlases(&lightmapAtlases_);
    auto gpu = UniquePtr<GpuScene>::TryMake(
        *allocator_, *allocator_,
        GpuSceneDesc{gpuSceneCapacity_, frameSlots_, maxSceneBufferElements_, gpuSceneGrowthRows_});
    if (!gpu) {
        return Result<usize>::Failure(gpu.Error());
    }

    created.Value()->SetScheduler(scheduler_);
    gpu.Value()->SetScheduler(scheduler_);
    (void)scenes_.TryPushBack(Move(created.Value()));
    (void)gpuScenes_.TryPushBack(Move(gpu.Value()));
    return Result<usize>::Success(scenes_.Size() - 1);
}

GpuScene* Renderer::FindGpuScene(RenderSceneId id) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->Id() == id) {
            return gpuScenes_[index].Get();
        }
    }

    return nullptr;
}

RenderVolumeLightmapTable* Renderer::FindVolumeLightmaps(RenderSceneId id) noexcept {
    for (UniquePtr<RenderScene>& scene : scenes_) {
        if (scene->Id() == id) {
            return &scene->VolumeLightmaps();
        }
    }

    return nullptr;
}

const GpuScene* Renderer::FindGpuScene(RenderSceneId id) const noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->Id() == id) {
            return gpuScenes_[index].Get();
        }
    }

    return nullptr;
}

Result<void> Renderer::AddMeshes(const SceneChangeList& changes, usize& consumed) noexcept {
    ROCKS_TRACE_CPU_SCOPE("Renderer.AddMeshes");
    for (const RenderMeshAdd& add : changes.meshAdds) {
        ++consumed;
        const RenderMeshDistanceFieldDesc* field = add.desc.distanceField;
        const RenderMeshPolyteDesc* polyte = add.desc.polyte;
        auto added = meshes_.Add(add.id, add.desc);
        const bool inserted = static_cast<bool>(added);
        if (added && add.desc.cards != nullptr) {
            added = radia_.TrackMesh(add.id.slot.index, *add.desc.cards, add.desc.shapeKey);
        }

        // 스트리밍이 받은 소스는 그쪽이 놓는다. 어느 하나라도 받지 못하면 메시도 뺀다.
        bool polyteTracked = false;
        if (added && polyte != nullptr) {
            added = polyte_.TrackMesh(add.id.slot.index, *polyte);
            polyteTracked = static_cast<bool>(added);
            if (added) {
                meshes_.SetPolyteRow(add.id, polyte_.RowOf(add.id.slot.index),
                                     polyte_.AttachmentsOf(add.id.slot.index));
            }
        }

        if (added && field != nullptr) {
            added = distanceFields_.TrackMesh(add.id.slot.index, *field, add.desc.shapeKey);
        }

        if (added) {
            continue;
        }

        if (inserted) {
            radia_.UntrackMesh(add.id.slot.index);
            polyte_.UntrackMesh(add.id.slot.index);
            (void)meshes_.Remove(add.id);
        }

        if (field != nullptr && field->source != nullptr) {
            field->source->OnRendererReleased();
        }

        if (polyte != nullptr && polyte->source != nullptr && !polyteTracked) {
            polyte->source->OnRendererReleased();
        }

        if (added.Error() == ErrorCode::OutOfMemory) {
            return added;
        }

        ++meshContractViolations_;
        Log::Error(LogRenderer, "Render mesh add ignored for mesh {Index}:{Generation}: {Error}",
                   add.id.slot.index, add.id.slot.generation, ErrorCodeName(added.Error()));
    }

    return Result<void>::Success();
}

void Renderer::RemoveMeshes(const SceneChangeList& changes) noexcept {
    for (const RenderMeshId id : changes.meshRemoves) {
        if (auto removed = meshes_.Remove(id); !removed) {
            // Busy = 살아 있는 인스턴스가 쓰는 메시(메시는 남는다), StaleHandle = 없는 id.
            ++meshContractViolations_;
            Log::Error(LogRenderer,
                       "Render mesh remove ignored for mesh {Index}:{Generation}: {Error}",
                       id.slot.index, id.slot.generation, ErrorCodeName(removed.Error()));
        } else {
            distanceFields_.UntrackMesh(id.slot.index);
            polyte_.UntrackMesh(id.slot.index);
            radia_.UntrackMesh(id.slot.index);
            rayScenes_.RemoveMesh(id);
        }
    }
}

void Renderer::SetMaterialContext(const RendererMaterialContext* context) noexcept {
    materials_.SetContext(context);
}

Result<void> Renderer::AddAndUpdateMaterials(const SceneChangeList& changes) noexcept {
    ROCKS_TRACE_CPU_SCOPE("Renderer.Materials");
    for (const RenderMaterialAdd& add : changes.materialAdds) {
        auto added = materials_.Add(add.id, add.desc);
        if (added) {
            continue;
        }

        if (added.Error() == ErrorCode::OutOfMemory) {
            return added;
        }

        ++materialContractViolations_;
        Log::Error(LogRenderer,
                   "Render material add ignored for material {Index}:{Generation}: {Error}",
                   add.id.slot.index, add.id.slot.generation, ErrorCodeName(added.Error()));
    }

    Result<void> replaces = Result<void>::Success();
    for (const RenderMaterialAdd& replace : changes.materialReplaces) {
        auto replaced = materials_.Replace(replace.id, replace.desc);
        if (replaced) {
            continue;
        }

        // 보낸 쪽은 바뀐 줄 알고 옛 쿠킹 데이터를 곧 놓는다. 빌린 데이터를 남기지 않는다(메모리가
        // 모자라도 남은 항목까지 모두 본다).
        materials_.DropContent(replace.id);
        Log::Error(LogRenderer,
                   "Render material replace failed for material {Index}:{Generation}: {Error}; the "
                   "engine default material is drawn instead",
                   replace.id.slot.index, replace.id.slot.generation,
                   ErrorCodeName(replaced.Error()));
        if (replaced.Error() != ErrorCode::OutOfMemory) {
            ++materialContractViolations_;
        } else if (replaces) {
            replaces = Move(replaced);
        }
    }

    if (!replaces) {
        return replaces;
    }

    for (const RenderMaterialUpdate& update : changes.materialUpdates) {
        auto updated = materials_.Update(update);
        if (updated) {
            continue;
        }

        if (updated.Error() == ErrorCode::OutOfMemory) {
            return updated;
        }

        ++materialContractViolations_;
        Log::Error(LogRenderer,
                   "Render material update ignored for material {Index}:{Generation}: {Error}",
                   update.id.slot.index, update.id.slot.generation, ErrorCodeName(updated.Error()));
    }

    return Result<void>::Success();
}

void Renderer::RemoveMaterials(const SceneChangeList& changes) noexcept {
    if (changes.releaseEngineDefaultMaterial) {
        materials_.ReleaseEngineDefault();
    }

    for (const RenderMaterialId id : changes.materialRemoves) {
        if (auto removed = materials_.Remove(id); !removed) {
            // Busy = section이 쓰는 머티리얼(남는다), StaleHandle = 없는 id.
            ++materialContractViolations_;
            Log::Error(LogRenderer,
                       "Render material remove ignored for material {Index}:{Generation}: {Error}",
                       id.slot.index, id.slot.generation, ErrorCodeName(removed.Error()));
        }
    }
}

Result<void> Renderer::AddAndReplaceLightmapAtlases(const SceneChangeList& changes) noexcept {
    for (const RenderLightmapAtlasAdd& add : changes.lightmapAtlasAdds) {
        auto added = lightmapAtlases_.Add(add.id, add.desc);
        if (added) {
            continue;
        }

        if (added.Error() == ErrorCode::OutOfMemory) {
            return added;
        }

        Log::Error(LogRenderer,
                   "Render lightmap atlas add ignored for atlas {Index}:{Generation}: {Error}",
                   add.id.slot.index, add.id.slot.generation, ErrorCodeName(added.Error()));
    }

    for (const RenderLightmapAtlasAdd& replace : changes.lightmapAtlasReplaces) {
        if (auto replaced = lightmapAtlases_.Replace(replace.id, replace.desc); !replaced) {
            Log::Error(LogRenderer,
                       "Render lightmap atlas replace ignored for atlas {Index}:{Generation}: "
                       "{Error}",
                       replace.id.slot.index, replace.id.slot.generation,
                       ErrorCodeName(replaced.Error()));
        }
    }

    return Result<void>::Success();
}

void Renderer::RemoveLightmapAtlases(const SceneChangeList& changes) noexcept {
    for (const RenderLightmapAtlasId id : changes.lightmapAtlasRemoves) {
        if (auto removed = lightmapAtlases_.Remove(id); !removed) {
            // Busy = 인스턴스가 쓰는 atlas(남는다), StaleHandle = 없는 id.
            Log::Error(LogRenderer,
                       "Render lightmap atlas remove ignored for atlas {Index}:{Generation}: "
                       "{Error}",
                       id.slot.index, id.slot.generation, ErrorCodeName(removed.Error()));
        }
    }
}

Result<void> Renderer::AddSparseVolumeTextures(const SceneChangeList& changes,
                                               usize& consumed) noexcept {
    for (const RenderSparseVolumeTextureAdd& add : changes.sparseVolumeTextureAdds) {
        ++consumed;
        auto added = sparseVolumeTextures_.Add(add.id, add.desc);
        if (added) {
            // 관리자가 소스를 받는다. 받지 못하면 행도 빼고 소스를 놓는다.
            auto tracked = sparseVolumeTextureStreaming_.Track(*sparseVolumeTextures_.Find(add.id));
            if (tracked) {
                continue;
            }

            (void)sparseVolumeTextures_.Remove(add.id);
            added = Move(tracked);
        }

        if (add.desc.streamSource != nullptr) {
            add.desc.streamSource->OnRendererReleased();
        }

        if (added.Error() == ErrorCode::OutOfMemory) {
            return added;
        }

        // UE는 잘못된 SVT를 경고로 건너뛴다. 그 SVT를 쓰는 머티리얼은 그대로 그리고 검정 볼륨을
        // 읽는다.
        if (auto refused = sparseVolumeTextures_.Refuse(add.id);
            !refused && refused.Error() == ErrorCode::OutOfMemory) {
            return refused;
        }

        Log::Warning(LogRenderer,
                     "Sparse volume texture add ignored for texture {Index}:{Generation}: {Error}",
                     add.id.slot.index, add.id.slot.generation, ErrorCodeName(added.Error()));
    }

    return Result<void>::Success();
}

void Renderer::RemoveSparseVolumeTextures(const SceneChangeList& changes) noexcept {
    for (const RenderSparseVolumeTextureId id : changes.sparseVolumeTextureRemoves) {
        // 진행 읽기를 Cancel하고 소스를 놓을 차례에 둔다(행을 지우기 전 — 48.9절 3).
        if (sparseVolumeTextures_.Find(id) != nullptr) {
            sparseVolumeTextureStreaming_.Untrack(id.slot.index);
        }

        if (auto removed = sparseVolumeTextures_.Remove(id); !removed) {
            Log::Warning(LogRenderer,
                         "Sparse volume texture remove ignored for texture {Index}:{Generation}: "
                         "{Error}",
                         id.slot.index, id.slot.generation, ErrorCodeName(removed.Error()));
        }
    }
}

namespace {

// profile 표 하나(subsurface·toon)에 추가와 값 교체를 적용한다. 계약 위반은 그 change만 무시하고
// violations를 올린다(Error 로그). 오류: 할당 실패.
template <typename Table, typename Add, typename Update>
Result<void> ApplyProfileChanges(Table& table, Span<const Add> adds, Span<const Update> updates,
                                 const char* kind, uint64& violations) noexcept {
    for (const Add& add : adds) {
        auto added = table.Add(add.id, add.desc);
        if (added) {
            continue;
        }

        if (added.Error() == ErrorCode::OutOfMemory) {
            return added;
        }

        ++violations;
        Log::Error(LogRenderer,
                   "Render {Kind} profile add ignored for profile {Index}:{Generation}: {Error}",
                   kind, add.id.slot.index, add.id.slot.generation, ErrorCodeName(added.Error()));
    }

    for (const Update& update : updates) {
        auto updated = table.Update(update.id, update.desc);
        if (updated) {
            continue;
        }

        if (updated.Error() == ErrorCode::OutOfMemory) {
            return updated;
        }

        ++violations;
        Log::Error(LogRenderer,
                   "Render {Kind} profile update ignored for profile {Index}:{Generation}: {Error}",
                   kind, update.id.slot.index, update.id.slot.generation,
                   ErrorCodeName(updated.Error()));
    }

    return Result<void>::Success();
}

// profile 표 하나에서 지운다(머티리얼 제거 뒤). 못 지운 것은 남고 violations를 올린다.
template <typename Table, typename Id>
void RemoveProfileIds(Table& table, Span<const Id> ids, const char* kind,
                      uint64& violations) noexcept {
    for (const Id id : ids) {
        if (auto removed = table.Remove(id); !removed) {
            // Busy = 머티리얼이 쓰는 profile(남는다), StaleHandle = 없는 id.
            ++violations;
            Log::Error(LogRenderer,
                       "Render {Kind} profile remove ignored for profile {Index}:{Generation}: "
                       "{Error}",
                       kind, id.slot.index, id.slot.generation, ErrorCodeName(removed.Error()));
        }
    }
}

} // namespace

Result<void> Renderer::AddAndUpdateProfiles(const SceneChangeList& changes) noexcept {
    if (auto applied = ApplyProfileChanges(subsurfaceProfiles_, changes.subsurfaceProfileAdds,
                                           changes.subsurfaceProfileUpdates, "subsurface",
                                           materialContractViolations_);
        !applied) {
        return applied;
    }

    if (auto applied =
            ApplyProfileChanges(toonProfiles_, changes.toonProfileAdds, changes.toonProfileUpdates,
                                "toon", materialContractViolations_);
        !applied) {
        return applied;
    }

    return ApplyProfileChanges(specularProfiles_, changes.specularProfileAdds,
                               changes.specularProfileUpdates, "specular",
                               materialContractViolations_);
}

void Renderer::RemoveProfiles(const SceneChangeList& changes) noexcept {
    RemoveProfileIds(subsurfaceProfiles_, changes.subsurfaceProfileRemoves, "subsurface",
                     materialContractViolations_);
    RemoveProfileIds(toonProfiles_, changes.toonProfileRemoves, "toon",
                     materialContractViolations_);
    RemoveProfileIds(specularProfiles_, changes.specularProfileRemoves, "specular",
                     materialContractViolations_);
}

void Renderer::ApplyMaterialChanges(RenderSceneId applying) noexcept {
    // 머티리얼은 렌더러 전역이라 모든 장면의 행에 옮긴다(이번 packet 장면만이 아니다).
    for (UniquePtr<RenderScene>& scene : scenes_) {
        scene->ApplyMaterialChanges(materials_, scene->Id() == applying);
    }

    materials_.ClearChanged();
    // 대체할 기본 머티리얼이 없는 그리기는 계약 위반이다(쿠킹 완결 검사와 시작 gate를 지킨
    // 게임에서는 일어나지 않는다 — 21.4·23.6절).
    for (const UniquePtr<RenderScene>& scene : scenes_) {
        if (scene->MissingDefaultSections() != 0) {
            Log::Fatal(
                LogRenderer,
                "Render scene has {Count} sections that need the engine default material, "
                "but none is set or it cannot be drawn (send engineDefaultMaterial after the "
                "engine start gate loads it)",
                scene->MissingDefaultSections());
        }
    }
}

bool Renderer::CheckView(const RendererFramePacket& packet, usize index) noexcept {
    const ViewDesc& desc = packet.views[index];
    const char* reason = ValidateViewDesc(desc);
    for (usize earlier = 0; reason == nullptr && earlier < index; ++earlier) {
        if (packet.views[earlier].id == desc.id) {
            reason = "view id appears twice in one packet";
        }
    }

    if (reason == nullptr) {
        return true;
    }

    ++viewContractViolations_;
    Log::Error(LogRenderer, "Render view {Index}:{Generation} ignored: {Reason}",
               desc.id.slot.index, desc.id.slot.generation, reason);
    return false;
}

namespace {

// sky light capture 노출의 2 지수(UE r.EyeAdaptation.CachedLightingPreExposure 4 — real-time만)와
// capture 근평면(UE GReflectionCaptureNearPlane 5 cm)이다.
// 반사 축 낮춤 마커의 bit 시작(GI 축은 0부터 — 35.2절 RS11a)이다.
constexpr uint32 IndirectLoweringReflectionShift = 8;
constexpr uint32 IndirectLoweringForwardBit = 1u << 16;
constexpr int32 SkyLightCaptureExposureLog2 = 4;
constexpr double SkyLightCaptureNearPlane = 5.0;

// 안개가 받는 대기 몫이다(28.8절 RS5g — UE SkyAtmosphereHeightFogContribution·대기 광원 지면 뒤
// 조도·방향, 대기가 없으면 기본값).
HeightFogAtmosphereInputs HeightFogAtmosphereOf(const RenderLightTable& lights) noexcept {
    HeightFogAtmosphereInputs inputs;
    const RenderSkyAtmosphereDesc& atmosphere = lights.SkyAtmosphere();
    if (!atmosphere.present) {
        return inputs;
    }

    inputs.heightFogContribution = atmosphere.heightFogContribution;
    for (uint32 index = 0; index < RenderAtmosphereLightCount; ++index) {
        const RenderLightDesc* light = lights.AtmosphereLight(index);
        if (light != nullptr) {
            inputs.lightPresent[index] = true;
            inputs.lightIlluminanceOnGround[index] =
                lights.AtmosphereLightIlluminanceOnGround(index);
            inputs.lightDirection[index] = light->direction;
        }
    }

    return inputs;
}

// 안개 방향성 inscattering 광원이다(28.8.1절): 대기 광원 0, 없으면 장면 대표 directional(UE
// AtmosphereLights[0], 없으면 SimpleDirectionalLight — view 안개와 sky light capture 안개가 같다).
const RenderLightDesc* HeightFogSunOf(const RenderLightTable& lights) noexcept {
    const RenderLightDesc* sun = lights.AtmosphereLight(0);
    return sun != nullptr ? sun : lights.FirstDirectionalLight();
}

// 구름 view 입력의 대기 광원이다(44.5b절 VC2·44.5f절 VC6f — UE :644–663). 표본마다 대기
// 투과율(구름 usePerSampleAtmosphericLightTransmittance ∧ 대기 있음)이면 raw 조도는 대기 밖 조도,
// 아니면 지면 투과율 뒤 조도이고, 구름 조도는 raw × 광원 구름 산란 배율(대기 광원 표본을 끄면
// 0)이다. 주 view와 실시간 capture face가 같다.
void FillVolumetricCloudLights(const RenderLightTable& lights,
                               const RenderVolumetricCloudDesc& cloud,
                               const VolumetricCloudSettings& settings,
                               VolumetricCloudViewInputs& view) noexcept {
    view.perSampleAtmosphereTransmittance =
        VolumetricCloudUsesPerSampleAtmosphere(cloud, lights.SkyAtmosphere());
    for (uint32 index = 0; index < RenderAtmosphereLightCount; ++index) {
        const RenderLightDesc* light = lights.AtmosphereLight(index);
        if (light == nullptr) {
            continue;
        }

        const Vec3d raw = view.perSampleAtmosphereTransmittance
                              ? lights.AtmosphereLightIlluminanceOuterSpace(index)
                              : lights.AtmosphereLightIlluminanceOnGround(index);
        view.lights[index] = MakeVolumetricCloudLight(*light, raw, settings);
    }
}

} // namespace

bool SameSkyLightCapture(const RenderSkyLightDesc& left, const RenderSkyLightDesc& right) noexcept {
    const bool positioned = left.source != RenderSkyLightSource::SpecifiedCubemap;
    // 문턱은 장면 capture view의 near에만 쓴다(지정 cube·실시간은 비교하지 않는다 — 리뷰 반영).
    const bool sceneViews = positioned && !left.realTimeCapture;
    return left.present == right.present &&
           left.lowerHemisphereIsBlack == right.lowerHemisphereIsBlack &&
           left.lowerHemisphereColor.x == right.lowerHemisphereColor.x &&
           left.lowerHemisphereColor.y == right.lowerHemisphereColor.y &&
           left.lowerHemisphereColor.z == right.lowerHemisphereColor.z &&
           left.lowerHemisphereCoverage == right.lowerHemisphereCoverage &&
           (!positioned || (left.capturePosition.x == right.capturePosition.x &&
                            left.capturePosition.y == right.capturePosition.y &&
                            left.capturePosition.z == right.capturePosition.z)) &&
           left.realTimeCapture == right.realTimeCapture &&
           left.cubemapResolution == right.cubemapResolution && left.source == right.source &&
           left.cubemap == right.cubemap && left.cubemapMips == right.cubemapMips &&
           left.cubemapContentRevision == right.cubemapContentRevision &&
           left.sourceCubemapAngle == right.sourceCubemapAngle &&
           (!sceneViews || (left.skyDistanceThreshold == right.skyDistanceThreshold &&
                            left.captureRevision == right.captureRevision));
}

uint32 Renderer::WaitingPolyteMeshes() const noexcept {
    return polyte_.IsActive() ? polyte_.Streaming().WaitingRootMeshes() : 0u;
}

void Renderer::BuildSkyLightFrame(RenderScene& scene) noexcept {
    const RenderSkyLightDesc& sky = scene.Lights().SkyLight();
    SkySceneCaptureState& planned = scene.SkySceneCapture();
    // 앞 프레임에 찍은 것이 모자랐으면 GPU 쪽이 captured를 이미 지웠다.
    planned.shown = planned.shown || planned.captured;
    skyLight_ = SkyLightFrame{};
    if (!sky.present) {
        planned = SkySceneCaptureState{};
        return;
    }

    const bool specified = sky.source == RenderSkyLightSource::SpecifiedCubemap;
    if (specified && sky.cubemap.IsNull()) {
        // 쓸 수 있는 cube가 없으면 sky light 없음이다(게임 lane이 원인을 Warning으로 남겼다 —
        // 30.3절 RS7b5a).
        planned = SkySceneCaptureState{};
        return;
    }

    skyLight_.present = true;
    skyLight_.desc = sky;
    // 지정 cube는 실시간 갱신이 없다(UE도 — desc가 바뀔 때만 다시 처리한다, 30.3절 RS7b5b).
    if (specified) {
        skyLight_.desc.realTimeCapture = false;
    }

    bool clamped = false;
    skyLight_.resolution = ResolveSkyLightCubemapResolution(sky.cubemapResolution, clamped);
    if (clamped && skyLightClampedResolution_ != sky.cubemapResolution) {
        Log::Warning(LogRenderer,
                     "Sky light cubemap resolution {Requested} is outside 16 to 1024; it captures "
                     "at {Used}",
                     sky.cubemapResolution, skyLight_.resolution);
    }

    skyLightClampedResolution_ = clamped ? sky.cubemapResolution : 0u;
    // real-time capture는 고정 노출 2⁻⁴로 찍고 셰이딩 색을 2⁴배 한다(UE CachedLightingPreExposure).
    skyLight_.exposure = skyLight_.desc.realTimeCapture
                             ? 1.0f / static_cast<float>(1 << SkyLightCaptureExposureLog2)
                             : 1.0f;
    skyLight_.colorScale = 1.0f / skyLight_.exposure;
    // 하늘 메시가 있는 실시간 sky는 대기 계산 대신 그 메시를 찍는다(53.2절 FU2 — UE
    // ReflectionEnvironmentRealTimeCapture.cpp:743).
    skyLight_.skyMeshes = !specified && skyLight_.desc.realTimeCapture && scene.HasSkySections();
    skyLight_.sceneCapture = !specified && (!skyLight_.desc.realTimeCapture || skyLight_.skyMeshes);
    if (!skyLight_.sceneCapture) {
        planned = SkySceneCaptureState{};
    }

    if (specified) {
        // 원본이 cube라 capture 위치의 대기·안개 상수를 쓰지 않는다.
        return;
    }

    if (skyLight_.skyMeshes) {
        // 시간 분할이면 한 바퀴(12프레임)마다, 아니면 매 프레임이다. 장면 적재를 기다리지 않는다
        // (대기 capture와 같다 — 다음 주기에 갱신한다).
        const bool restart = !planned.captured || planned.resolution != skyLight_.resolution ||
                             !planned.desc.realTimeCapture;
        ++planned.framesSinceCapture;
        if (restart || !skyLightTimeSlice_.enabled ||
            planned.framesSinceCapture >= SkyLightTimeSliceStateCount) {
            planned.captured = true;
            planned.framesSinceCapture = 0;
            planned.resolution = skyLight_.resolution;
            skyLight_.captureNearPlane = SkyLightCaptureNearPlane;
            skyLight_.captureViews = true;
        }

        planned.desc = skyLight_.desc;
        return;
    }

    if (skyLight_.sceneCapture) {
        // 장면 capture sky(30.3절 RS7b5c2)는 capture view가 장면·하늘·안개를 찍으므로 capture 위치
        // 대기·안개 상수를 만들지 않는다. 마지막으로 찍게 한 값과 다를 때 장면이 준비되면(반사
        // capture와 같은 적재 대기 조건 — 30.3절 RS7b4) 이번 프레임에 face view 6개로 찍는다.
        const bool changed = !planned.captured || planned.resolution != skyLight_.resolution ||
                             !SameSkyLightCapture(planned.desc, skyLight_.desc);
        // 보이던 그림이 없을 때만 텍스처의 큰 mip까지 기다린다.
        const bool texturesReady = planned.shown || !scene.TexturesSettling();
        const uint32 polyteWaiting = WaitingPolyteMeshes();
        const bool sceneReady = scene.WaitingSections() == 0 && scene.PendingLoads() == 0 &&
                                polyteWaiting == 0 && texturesReady;
        if (changed && !sceneReady && !planned.deferredReported) {
            planned.deferredReported = true;
            Log::Info(LogRenderer,
                      "The sky light scene capture waits for the scene to load: {Sections} "
                      "sections wait for materials, {Loads} instances or cubemaps and {Polyte} "
                      "Polyte meshes are still loading, textures are {Textures}",
                      scene.WaitingSections(), scene.PendingLoads(), polyteWaiting,
                      texturesReady ? "ready" : "still sharpening");
        }

        planned.deferredReported = planned.deferredReported && changed && !sceneReady;
        if (changed && sceneReady) {
            // near는 문턱 거리다(문턱 안 메시는 잘린다 — UE SkyLightNearPlane). 컴포넌트는 0을
            // 허용하지만 투영이 퇴화하므로 capture 근평면보다 작으면 근평면으로 찍는다(장면마다
            // Warning 한 번).
            const double threshold = skyLight_.desc.skyDistanceThreshold;
            const bool nearClamped = !(threshold >= SkyLightCaptureNearPlane);
            if (nearClamped && !planned.nearClampReported) {
                Log::Warning(LogRenderer,
                             "Sky light distance threshold {Threshold} cm is below the capture "
                             "near plane of {Near} cm; the sky light scene capture uses the near "
                             "plane",
                             threshold, SkyLightCaptureNearPlane);
            }

            planned.nearClampReported = nearClamped;
            skyLight_.captureNearPlane = nearClamped ? SkyLightCaptureNearPlane : threshold;
            skyLight_.captureViews = true;
            planned.captured = true;
            planned.desc = skyLight_.desc;
            planned.resolution = skyLight_.resolution;
        }

        return;
    }

    const RenderSkyAtmosphereDesc& atmosphere = scene.Lights().SkyAtmosphere();
    if (atmosphere.present) {
        const SkyAtmosphereLight lights[RenderAtmosphereLightCount] = {
            MakeSkyAtmosphereLight(scene.Lights().AtmosphereLight(0)),
            MakeSkyAtmosphereLight(scene.Lights().AtmosphereLight(1))};
        const SkyAtmosphereViewData view = ComputeSkyAtmosphereViewData(
            atmosphere, sky.capturePosition, Vec3d(1.0, 0.0, 0.0), SkyLightCaptureNearPlane);
        skyLight_.atmosphere = true;
        skyLight_.atmosphereView = view;
        skyLight_.atmosphereConstants = ComputeSkyAtmosphereConstants(atmosphere, view, lights);
        // sky light capture는 반사 capture view다(표면 AP — 44.5f절).
        skyLight_.atmosphereConstants.atmosphereFlags.x |=
            SkyAtmosphereFlagAerialPerspectiveOnSurfaces;
    }

    const RenderHeightFogDesc& fog = scene.Lights().HeightFog();
    // 실시간 capture는 안개의 실시간 capture 표시를 본다(44.5f절 VC6c1 — UE FogRendering.cpp:135,
    // 비실시간 capture는 위에서 돌아갔다).
    if (fog.present && fog.visibleInRealTimeSkyCaptures) {
        skyLight_.fog = true;
        skyLight_.fogConstants =
            ComputeHeightFogConstants(fog, sky.capturePosition.z, HeightFogSunOf(scene.Lights()),
                                      HeightFogAtmosphereOf(scene.Lights()));
    }

    BuildSkyCloudCaptureFaces(scene);
}

void Renderer::BuildSkyCloudCaptureFaces(const RenderScene& scene) noexcept {
    const RenderLightTable& lights = scene.Lights();
    const RenderVolumetricCloudDesc& cloud = lights.VolumetricCloud();
    // UE는 표시 끔이면 저해상도 텍스처를 (0, 0, 0, 1)로 지워 합성한다(:681) — 구름 없음과 같다.
    skyLight_.cloud = cloud.present && cloud.visibleInRealTimeSkyCaptures &&
                      volumetricCloud_.enabled && !cloud.material.IsNull();
    if (!skyLight_.cloud) {
        return;
    }

    skyLight_.cloudMaterial = cloud.material;
    skyLight_.cloudSettings = volumetricCloud_;
    const Vec3d capture = skyLight_.desc.capturePosition;
    // 추적 안 height fog는 장면 height fog 있음만 본다(UE :744 — 안개 표시 마커를 보지 않는다).
    const RenderHeightFogDesc& fog = lights.HeightFog();
    if (fog.present) {
        skyLight_.cloudFogConstants = ComputeHeightFogConstants(
            fog, capture.z, HeightFogSunOf(lights), HeightFogAtmosphereOf(lights));
    }

    const RenderSkyAtmosphereDesc& atmosphere = lights.SkyAtmosphere();
    // face 크기는 cube 크기 ÷ 나눔(UE 정수 나눗셈, 하한 1)이다.
    const uint32 divider = math::Clamp(volumetricCloud_.skyCaptureResolutionDivider, 1u,
                                       VolumetricCloudSkyCaptureMaxResolutionDivider);
    const int32 size = static_cast<int32>(math::Max(1u, skyLight_.resolution / divider));
    VolumetricCloudViewInputs cloudView;
    cloudView.cameraLocationCm = capture;
    cloudView.traceSize = IntVec2(size, size);
    // 반사 표본 수(UE :2352–2362 — 실시간 capture도 반사 렌더링)다.
    cloudView.reflection = true;
    FillVolumetricCloudLights(lights, cloud, volumetricCloud_, cloudView);

    const VolumetricCloudRenderTarget target =
        VolumetricCloudDirectTargetOf(IntVec2(), IntVec2(size, size));
    for (uint32 face = 0; face < ReflectionCaptureFaceCount; ++face) {
        // UE 저해상도 capture view(주 view snapshot, 90°, near GReflectionCaptureNearPlane)다.
        // 노출은 capture 노출(UE RealTimeReflectionCapturePreExposure)이다.
        ViewDesc desc;
        desc.id = ViewId{SlotHandle{RenderIdIndexLimit + face, 2}};
        desc.cameraLocation = capture;
        desc.horizontalFov = math::HalfPi<double>;
        desc.nearPlane = ReflectionCaptureNearPlane;
        desc.renderSize = IntVec2(size, size);
        desc.bufferSize = IntVec2(size, size);
        desc.outputSize = IntVec2(size, size);
        desc.preExposure = skyLight_.exposure;
        desc.renderPath = RenderPath::ForwardPlus;
        desc.post.antiAliasing = AntiAliasingMethod::None;
        auto made = MakeRenderView(desc, ReflectionCaptureFaceRotation(face));
        if (!made) {
            if (!skyCloudViewReported_) {
                skyCloudViewReported_ = true;
                Log::Error(LogRenderer,
                           "The real-time sky light capture cloud views could not be made "
                           "({Error}); the capture has no clouds",
                           ErrorCodeName(made.Error()));
            }

            skyLight_.cloud = false;
            return;
        }

        SkyCloudCaptureFace& out = skyLight_.cloudFaces[face];
        out.view = made.Value();
        FillViewConstants(out.view, out.view, frame_, out.constants);
        out.constants.msaaSampleCount = 1;
        // 구름 머티리얼의 반사 capture pass 조건이 참이다(53.2절 RS-T28).
        out.constants.reflectionCaptureParameters.x = 1u;
        out.cloudConstants =
            ComputeVolumetricCloudConstants(cloud, atmosphere, volumetricCloud_, cloudView);
        // 직접 배치·jitter 없음(첫 표본 0.5 × step — UE VolumetricCloud.usf:797–805)이다.
        VolumetricCloudReconstructInputs inputs;
        inputs.jitter = false;
        inputs.clipToTranslatedWorld = out.view.clipToTranslatedWorldNoJitter;
        ApplyVolumetricCloudRenderTarget(out.cloudConstants, target, volumetricCloud_, inputs);
        // 추적 안 height fog만(UE :2377–2381 — 늦은 적용 없음, 볼륨 안개 끔, LFV 없음)이다.
        ApplyVolumetricCloudFog(out.cloudConstants, volumetricCloud_, fog.present, fog.present,
                                false, target.mode);
        out.cloudConstants.cloudFog.w = static_cast<float>(VolumetricCloudSkyCaptureMaxEmissive);
    }

    // 공중 원근은 capture 위치 360 방식 AP 볼륨이다(44.5f절 VC6d2 — UE :613–622). capture
    // SkyAtmosphere 상수(capture CS·구름 face가 같이 묶는다 — CS는 AP 볼륨을 읽지 않는다)에 360
    // 마커를 켜고, 분리 표지는 켜지 않는다(UE :1725 — 360 볼륨은 분리하지 않는다).
    if (skyLight_.atmosphere) {
        skyLight_.atmosphereConstants.atmosphereFlags.x |= SkyAtmosphereFlag360AerialPerspective;
    }
}

Result<RenderViewResult*> Renderer::NextViewResult() noexcept {
    if (viewCount_ == views_.Size()) {
        if (auto pushed = views_.TryPushBack(RenderViewResult(*allocator_)); !pushed) {
            return Result<RenderViewResult*>::Failure(pushed.Error());
        }
    }

    return Result<RenderViewResult*>::Success(&views_[viewCount_++]);
}

Renderer::ViewHistoryEntry* Renderer::FindHistory(RenderSceneId scene, ViewId view) noexcept {
    for (ViewHistoryEntry& entry : history_) {
        if (entry.scene == scene && entry.view == view) {
            return &entry;
        }
    }

    return nullptr;
}

void Renderer::BuildSimpleElements(const RendererFramePacket& packet) noexcept {
    // 거부할 집합(유한하지 않은 값·음수 두께·크기 < 1)과 packet에 없는 view를 가리키는 집합을
    // 알린다(한 번씩 — 그 집합은 그리지 않는다, 39.5a절 RS13a).
    for (const RenderSimpleElementSet& set : packet.simpleElements) {
        if (!IsValidSimpleElementSet(set) && !simpleElementInvalidReported_) {
            simpleElementInvalidReported_ = true;
            Log::Error(LogRenderer, "A simple element set has a non-finite position, a negative "
                                    "thickness, a point size below 1 or occludes its group outside "
                                    "the debug and editor foreground; the set is not drawn");
        }

        bool known = set.view.IsNull();
        for (const ViewDesc& view : packet.views) {
            known = known || (view.id.slot.index == set.view.slot.index &&
                              view.id.slot.generation == set.view.slot.generation);
        }

        if (!known && !simpleElementViewReported_) {
            simpleElementViewReported_ = true;
            Log::Error(LogRenderer, "A simple element set names a view that is not in the frame "
                                    "packet; the set is not drawn");
        }
    }

    uint32 outOfRange = 0;
    for (uint32 index = 0; index < viewCount_; ++index) {
        RenderViewResult& result = views_[index];
        result.hitProxyElements.Clear();
        result.hitProxyElementMax = 0;
        if (result.reflectionCapture) {
            result.simpleElements.Clear();
            continue;
        }

        // 일반 경로(Normal, 디버그 그리기 빌드가 아니면 Debug도)는 render 크기, 합성(PC9b
        // Debug·PC9a Editor — 39.5b절 RS13b)은 출력 크기 기준이다.
        const uint32 normalMask =
            SimpleElementCollectionBit(RenderSimpleElementCollection::Normal) |
            (ROCKS_DEBUG_DRAWING
                 ? 0u
                 : SimpleElementCollectionBit(RenderSimpleElementCollection::Debug));
        // 색 보정 가시화(51.8.7절 PP5b)는 장면 색만 보이게 합성 요소를 그리지 않는다.
        const uint32 compositeMask =
            result.view.visualizeColorGrading
                ? 0u
                : (ROCKS_DEBUG_DRAWING
                       ? SimpleElementCollectionBit(RenderSimpleElementCollection::Debug)
                       : 0u) |
                      (result.view.editorView
                           ? SimpleElementCollectionBit(RenderSimpleElementCollection::Editor)
                           : 0u);
        const IntVec2 outputSize = result.view.outputSize.x > 0 && result.view.outputSize.y > 0
                                       ? result.view.outputSize
                                       : result.view.renderSize;
        result.simpleElements.Clear();
        // 장면 안 수집은 jitter 행렬로 TAA가 함께 거르고, PostChain 뒤 합성 수집은 jitter를 뺀
        // 행렬로 그린다(39.5b절 — 아니면 멈춘 카메라에서도 편집 선이 프레임마다 흔들린다).
        uint32 dropped =
            BuildSimpleElementVertices(result.view, packet.simpleElements, result.view.renderSize,
                                       normalMask, SimpleElementProjection::Jittered,
                                       maxSimpleElementVertices_, result.simpleElements) +
            BuildSimpleElementVertices(result.view, packet.simpleElements, outputSize,
                                       compositeMask, SimpleElementProjection::NoJitter,
                                       maxSimpleElementVertices_, result.simpleElements);
        // 편집 hit proxy 요소(49.8절 SP-RN2c — view가 그리는 수집 전부, hit proxy 대상 크기)다.
        if (result.editorHitProxy) {
            const SimpleElementHitProxyBuild built = BuildSimpleElementHitProxyVertices(
                result.view, packet.simpleElements, EditorPickOutputSize(result.view),
                normalMask | compositeMask, maxSimpleElementVertices_, result.hitProxyElements);
            result.hitProxyElementMax = built.maxElementId;
            dropped += built.dropped;
            outOfRange += built.outOfRange;
        }

        if (dropped != 0 && !simpleElementDroppedReported_) {
            simpleElementDroppedReported_ = true;
            Log::Warning(LogRenderer,
                         "Simple elements exceed the per-view vertex limit ({Limit}); {Count} "
                         "elements are not drawn (reported once)",
                         maxSimpleElementVertices_, dropped);
        }
    }

    // 범위 밖 요소 id는 picking 요청이 실린 packet마다 한 번이다(49.8절 SP-RN2c 1).
    if (outOfRange != 0) {
        Log::Warning(LogRenderer,
                     "{Count} simple elements have a hit proxy id above the limit {Limit}; they "
                     "cannot be picked this frame",
                     outOfRange, EditorPickMaxElementProxies);
    }
}

Result<Span<const ViewDesc>> Renderer::LowerPathTracedViews(Span<const ViewDesc> views) noexcept {
    using Out = Result<Span<const ViewDesc>>;
    bool any = false;
    for (const ViewDesc& view : views) {
        any = any || view.renderMode == RenderMode::PathTracing;
    }

    loweredViews_.Clear();
    if (!any) {
        return Out::Success(views);
    }

    if (auto reserved = loweredViews_.TryReserve(views.Size()); !reserved) {
        return Out::Failure(reserved.Error());
    }

    for (const ViewDesc& view : views) {
        const bool traced = view.renderMode == RenderMode::PathTracing;
        (void)loweredViews_.TryPushBack(traced ? PathTracingViewOf(view, pathTracing_) : view);
    }

    return Out::Success(loweredViews_.View());
}

bool Renderer::AcceptPathTracedView(const ViewDesc& desc) noexcept {
    const char* const reason = rayScenes_.PathTracingBlocker();
    if (reason == nullptr) {
        pathTracingUnsupportedReported_ = false;
        return true;
    }

    ++unsupportedViews_;
    if (!pathTracingUnsupportedReported_) {
        pathTracingUnsupportedReported_ = true;
        Log::Error(LogRenderer, "Path traced view {Index}:{Generation} is not rendered: {Reason}",
                   desc.id.slot.index, desc.id.slot.generation, StringView(reason));
    }

    return false;
}

Result<void> Renderer::BuildViews(const RendererFramePacket& packet, Span<const ViewDesc> views,
                                  const RenderScene& scene, const GpuScene& gpuScene,
                                  uint64 frame) noexcept {
    ROCKS_TRACE_CPU_SCOPE("Renderer.BuildViews");
    uint32 undrawn = 0;
    const uint64 sceneFrame = scene.ApplyCount();
    if (auto picks = PrepareEditorPicks(packet); !picks) {
        return picks;
    }

    for (usize index = 0; index < packet.views.Size(); ++index) {
        if (!CheckView(packet, index)) {
            continue;
        }

        const ViewDesc& desc = views[index];
        // 그릴 수 없는 PathTracing view는 뺀다(35.2절 RS11b — Raster로 몰래 바꾸지 않는다, 다른
        // view는 그대로).
        if (desc.renderMode == RenderMode::PathTracing && !AcceptPathTracedView(desc)) {
            continue;
        }

        // Wireframe은 장치 능력이다(42.5c절 RN6c — 없으면 Lit으로 그리고 Error 한 번, Strata
        // 메뉴는 능력으로 항목을 끈다).
        ViewDesc lowered;
        const ViewDesc* effective = &desc;
        if (desc.viewMode == RenderViewMode::Wireframe && !wireframeFill_) {
            lowered = desc;
            lowered.viewMode = RenderViewMode::Lit;
            effective = &lowered;
            if (!wireframeUnsupportedReported_) {
                wireframeUnsupportedReported_ = true;
                Log::Error(LogRenderer,
                           "Wireframe view mode needs DeviceFeatures::wireframeFill; the view "
                           "{Index}:{Generation} is drawn as Lit",
                           desc.id.slot.index, desc.id.slot.generation);
            }
        }

        // Lightmap Density와 Lightmap Texels는 개발 전용 셰이더로 그린다(Ignis 14.19.3절 — Shipping
        // 라이브러리에는 없다).
        if ((desc.viewMode == RenderViewMode::LightmapDensity ||
             desc.viewMode == RenderViewMode::LightmapTexels) &&
            !lightmapDensityShaders_) {
            lowered = desc;
            lowered.viewMode = RenderViewMode::Lit;
            effective = &lowered;
            if (!lightmapDensityUnsupportedReported_) {
                lightmapDensityUnsupportedReported_ = true;
                Log::Error(LogRenderer,
                           "Lightmap Density and Lightmap Texels view modes need the development "
                           "shaders of the engine shader library; the view {Index}:{Generation} "
                           "is drawn as Lit",
                           desc.id.slot.index, desc.id.slot.generation);
            }
        }

        // Stationary Light Overlap도 개발 전용 셰이더다(Ignis 14.19.4절).
        if (desc.viewMode == RenderViewMode::StationaryLightOverlap &&
            !stationaryLightOverlapShaders_) {
            lowered = desc;
            lowered.viewMode = RenderViewMode::Lit;
            effective = &lowered;
            if (!stationaryLightOverlapUnsupportedReported_) {
                stationaryLightOverlapUnsupportedReported_ = true;
                Log::Error(LogRenderer,
                           "Stationary Light Overlap view mode needs the development shaders of "
                           "the engine shader library; the view {Index}:{Generation} is drawn as "
                           "Lit",
                           desc.id.slot.index, desc.id.slot.generation);
            }
        }

        auto made = MakeRenderView(*effective);
        if (made) {
            captureSubsurfaceTransmittanceDistance_ = made.Value().subsurfaceTransmittanceDistance;
            // 낮춘 방식은 (축, 요청)마다 한 번 알린다(35.2절 RS11a — 조용한 대체 금지).
            const IndirectLightingResolution resolved = ResolveIndirectLightingMethods(
                made.Value().post, made.Value().renderPath, EffectiveIndirectLightingCaps());
            made.Value().indirectLighting = resolved;
            const uint32 giBit = 1u << static_cast<uint32>(resolved.requestedGi);
            if (resolved.giLowering != IndirectLightingLowering::None &&
                (indirectLoweringReported_ & giBit) == 0) {
                indirectLoweringReported_ |= giBit;
                Log::Warning(
                    LogRenderer,
                    "Dynamic global illumination method {Method} is not available ({Reason}); "
                    "views use method {Used} instead",
                    static_cast<uint32>(resolved.requestedGi),
                    IndirectLightingLoweringText(resolved.giLowering),
                    static_cast<uint32>(resolved.gi));
            }

            // Forward+ view는 요청한 설정을 두 경로가 함께 쓰는 것이 보통이라 Info로 알린다(37.5o절
            // RDD131).
            const bool forward =
                resolved.reflectionLowering == IndirectLightingLowering::NeedsDeferredPath;
            if (forward && (indirectLoweringReported_ & IndirectLoweringForwardBit) == 0) {
                indirectLoweringReported_ |= IndirectLoweringForwardBit;
                Log::Info(LogRenderer,
                          "Traced reflections need the Deferred render path; Forward+ views that "
                          "request them use screen space reflections");
            }

            const uint32 reflectionBit = 1u << (IndirectLoweringReflectionShift +
                                                static_cast<uint32>(resolved.requestedReflection));
            if (resolved.reflectionLowering != IndirectLightingLowering::None && !forward &&
                (indirectLoweringReported_ & reflectionBit) == 0) {
                indirectLoweringReported_ |= reflectionBit;
                Log::Warning(
                    LogRenderer,
                    "Reflection method {Method} is not available ({Reason}); views use method "
                    "{Used} instead",
                    static_cast<uint32>(resolved.requestedReflection),
                    IndirectLightingLoweringText(resolved.reflectionLowering),
                    static_cast<uint32>(resolved.reflection));
            }

            // Automatic 노출 전 배율은 View 상수를 채우기 전에 정한다(51.4.1절 PP1a — UE
            // UpdatePreExposure, 직전 노출은 앞 프레임 readback).
            RenderView& built = made.Value();
            const EyeAdaptationParameters exposure =
                ComputeEyeAdaptationParameters(built.post, built.eyeAdaptation);
            if (built.preExposureMode == PreExposureMode::Automatic) {
                PreExposureInputs inputs;
                inputs.mode = PreExposureMode::Automatic;
                inputs.relevant = built.postProcessing;
                inputs.overrideValue = built.preExposureOverride;
                inputs.manualExposure = exposure.manual;
                inputs.fixedExposure = static_cast<float>(FixedExposureScale(exposure));
                inputs.tintLuminance = SceneColorTintLuminance(built.post.lens);
                if (exposureFeedback_ != nullptr) {
                    inputs.feedback = exposureFeedback_->ExposureFeedbackOf(packet.scene, built.id);
                }

                const PreExposureDecision decided = DecidePreExposure(inputs);
                built.preExposure = decided.preExposure;
                built.exposureReadback = decided.readback;
            }

            // 빈 커브 LUT 범위(min_x == max_x)는 배율·치우침 0이라 LUT 첫 표본을 읽는다(51.4.6절
            // PP1f2 — 개정 552, LUT를 실제로 쓰는 view만 — debug 보기·고정 노출은 쓰지 않는다).
            if (exposure.curveLut && exposure.curveLutMaxX == exposure.curveLutMinX &&
                !curveLutRangeReported_) {
                curveLutRangeReported_ = true;
                Log::Warning(LogRenderer,
                             "The exposure compensation curve LUT range is empty (min_x {Min} == "
                             "max_x {Max}); the curve uses its value at min_x",
                             exposure.curveLutMinX, exposure.curveLutMaxX);
            }
        }

        if (!made) {
            // 검사를 통과한 극단 입력이다(22.4절 개정 24 — 그 view만 뺀다).
            ++viewContractViolations_;
            Log::Error(LogRenderer, "Render view {Index}:{Generation} ignored: {Reason}",
                       desc.id.slot.index, desc.id.slot.generation,
                       "projection, inverse or frustum is not finite (extreme field of view, near "
                       "plane or width)");
            continue;
        }

        // 이전 = 현재: 처음, cut, 그 장면의 직전 적용에 이 view가 없었음(22.4절 리뷰 M4), render
        // path 바뀜(계획 12.2절), 큰 카메라 이동(UE IsLargeCameraMovement — 29.9절). history는 모든
        // view가 성공한 뒤 반영한다(중간 실패면 바꾸지 않는다).
        RenderView view = made.Value();
        const ViewHistoryEntry* entry = FindHistory(scene.Id(), desc.id);
        const bool historyReset = desc.cut || entry == nullptr ||
                                  entry->sceneFrame + 1 != sceneFrame ||
                                  entry->previous.renderPath != view.renderPath ||
                                  entry->previous.pathTraced != view.pathTraced ||
                                  IsLargeCameraMovement(view, entry->previous);
        // TAA jitter(29.9절 RS6d1·RS6d2 — MainUpsampling은 균일, Main은 Gaussian, 표본 번호는 이전
        // view에서 잇는다)다.
        if (IsTemporalAntiAliasing(view.post.antiAliasing)) {
            // 외부 어댑터를 고르면 늘 upsampling jitter다(50.5절 UP1).
            const bool upsampling = UsesTemporalUpsampling(view.post);
            const double fraction =
                static_cast<double>(view.renderSize.x) / static_cast<double>(view.outputSize.x);
            // 엔진의 super resolution은 소수 개의 표본을 쓴다(54.1절 2).
            const uint32 count =
                WantedTemporalUpscaler(view.post) == TemporalUpscalerMethod::SuperResolution
                    ? SuperResolutionSampleCount(fraction)
                    : TemporalSampleCount(upsampling, fraction);
            const uint32 index = NextTemporalSampleIndex(
                historyReset ? 0u : entry->previous.temporalSampleIndex, count, historyReset);
            const Vec2d jitter = TemporalJitterPixels(
                index, upsampling, view.projection == ViewProjection::Perspective);
            if (auto jittered = ApplyTemporalJitter(view, jitter, index, count); !jittered) {
                ++viewContractViolations_;
                Log::Error(LogRenderer, "Render view {Index}:{Generation} ignored: {Reason}",
                           desc.id.slot.index, desc.id.slot.generation,
                           "the jittered projection has no inverse");
                continue;
            }

            view.temporalAA = true;
            view.temporalUpsampling = upsampling;
        }

        const RenderView& previous = historyReset ? view : entry->previous;
        if (auto added = AddViewResult(scene, gpuScene, frame, view, historyReset, previous,
                                       ViewCaptureKind::None, undrawn);
            !added) {
            return added;
        }

        if (auto gathered = GatherPostMaterials(desc, views_[viewCount_ - 1]); !gathered) {
            return gathered;
        }

        // motion blur 시간 배율은 cut에도 이어진다(51.6.3절 PP3 — UE ViewState).
        views_[viewCount_ - 1].motionBlurTime =
            NextMotionBlurTime(entry != nullptr ? entry->motionBlurTime : MotionBlurTimeState{},
                               view.post.motionBlur.targetFps, view.realDeltaTime, view.worldPaused,
                               view.offlineRender);
    }

    if (auto picks = FinishEditorPicks(scene, gpuScene); !picks) {
        return picks;
    }

    // 장면 capture sky face view(30.3절 RS7b5c2)와 반사 capture face view(30.3절 RS7b2)다(packet
    // view 뒤, 이력 없음 — sky가 먼저라 같은 프레임 반사 capture가 새 sky로 셰이딩된다).
    const usize packetViews = viewCount_;
    const RenderPath capturePath = ReflectionCaptureRenderPath(
        Views(), PolyteRowSource(scene, gpuScene, meshes_, polyte_).IsActive());
    if (auto sky = AddSkyLightCaptureViews(scene, gpuScene, frame, capturePath, undrawn); !sky) {
        return sky;
    }

    if (auto captures = AddReflectionCaptureViews(scene, gpuScene, frame, capturePath, undrawn);
        !captures) {
        return captures;
    }

    CountCaptureTriangles(packetViews);

    if (undrawn > 0) {
        undrawnInstances_ += undrawn;
        Log::Error(
            LogRenderer,
            "InstanceIndices exceed {Limit} entries: {Count} instances were not drawn this frame",
            maxInstanceIndices_, undrawn);
    }

    if (auto reserved = history_.TryEnsureCapacity(history_.Size() + packetViews); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < packetViews; ++index) {
        const RenderView& view = views_[index].view;
        if (ViewHistoryEntry* entry = FindHistory(scene.Id(), view.id)) {
            entry->previous = view;
            entry->sceneFrame = sceneFrame;
            entry->motionBlurTime = views_[index].motionBlurTime;
        } else {
            // 용량을 먼저 확보했으므로 실패하지 않는다.
            (void)history_.TryPushBack(ViewHistoryEntry{scene.Id(), view.id, view, sceneFrame,
                                                        views_[index].motionBlurTime});
        }
    }

    PruneHistory(scene);
    return Result<void>::Success();
}

Result<void> Renderer::AddViewResult(const RenderScene& scene, const GpuScene& gpuScene,
                                     uint64 frame, const RenderView& view, bool historyReset,
                                     const RenderView& previous, ViewCaptureKind capture,
                                     uint32& undrawn) noexcept {
    const bool reflectionCapture = capture != ViewCaptureKind::None;
    const bool skyMeshes = capture == ViewCaptureKind::SkyMeshes;
    auto next = NextViewResult();
    if (!next) {
        return Result<void>::Failure(next.Error());
    }

    RenderViewResult& result = *next.Value();
    result.view = view;
    result.view.viewDistanceScale = viewDistanceScale_;
    result.postMaterials.Clear();
    result.postMaterialConstants.Clear();
    result.historyReset = historyReset;
    result.motionBlurTime = MotionBlurTimeState{};
    result.previousViewHash =
        MotionBlurVisualized(view) ? VisualizedViewHash(historyReset ? view : previous) : 0u;
    result.editorHitProxy = false;
    if (!reflectionCapture) {
        ResolveEditorPicks(result, static_cast<uint32>(viewCount_ - 1));
    }

    result.reflectionCapture = false;
    result.skyLightCapture = false;
    result.clipToPrevClip =
        result.historyReset ? Mat4d::Identity() : ComputeClipToPrevClip(result.view, previous);
    result.rotationalClipToPrevClip = result.historyReset
                                          ? Mat4d::Identity()
                                          : ComputeRotationalClipToPrevClip(result.view, previous);
    // occlusion 허용의 CPU 몫(27.5절): 직전 HZB는 직전 renderSize의 것이라 크기가 같아야 한다.
    result.occlusionFromHistory =
        occlusion_ && !result.historyReset && previous.renderSize == result.view.renderSize;
    FillViewConstants(result.view, previous, frame, result.constants);
    // primitive alpha holdout(46.5절 HO2 — UE View.bPrimitiveAlphaHoldoutEnabled)이다. 반사·하늘빛
    // capture view는 끈다(UE capture 끔).
    if (PrimitiveAlphaHoldoutEnabled(supportPrimitiveAlphaHoldout_, result.view.post.propagateAlpha,
                                     result.view.allowPrimitiveAlphaHoldout, reflectionCapture)) {
        result.constants.viewFlags |= ViewFlagPrimitiveAlphaHoldout;
    }

    // 출력 알파 전파 표지와 환경 holdout(46.6절 HO3 — UE bPropagateAlphaNonReflection·
    // EnvironmentComponentsFlags)이다. capture view는 둘 다 0이다.
    if (result.view.post.propagateAlpha && !reflectionCapture) {
        result.constants.viewFlags |= ViewFlagPropagateAlpha;
    }

    // 구운 조명이 있는 view다(30.6.8절 RS7e3·30.6.10절 RS7e4c). capture view도 같은 GBuffer
    // 부호화를 쓴다.
    const bool bakedLighting = scene.HasLightmapInstances() || scene.VolumeLightmaps().IsEnabled();
    if (bakedLighting) {
        result.constants.viewFlags |= ViewFlagBakedLighting;
    }

    // 겉층의 거친 굴절(LayeredSurface 11.2절)은 조명을 그리는 Deferred view만 한다. 화면의 이웃
    // 픽셀을 흐리는 일이라 캡처의 면에서는 하지 않는다.
    result.layeredRoughRefraction = layeredRoughRefraction_;
    result.layeredRoughRefraction.enabled = layeredRoughRefraction_.Active() &&
                                            result.view.renderPath == RenderPath::Deferred &&
                                            result.view.lighting && !reflectionCapture;
    if (result.layeredRoughRefraction.enabled) {
        result.constants.viewFlags |= ViewFlagLayeredRoughRefraction;
    }

    if (roughDiffuse_) {
        result.constants.viewFlags |= ViewFlagRoughDiffuse;
    }

    const RenderLightTable& environment = scene.Lights();
    result.constants.viewFlags |= EnvironmentHoldoutViewFlags(
        environment.SkyAtmosphere().present && environment.SkyAtmosphere().holdout,
        environment.VolumetricCloud().present && environment.VolumetricCloud().holdout,
        environment.HeightFog().present && environment.HeightFog().holdout,
        result.view.allowPrimitiveAlphaHoldout, reflectionCapture);
    if (auto gathered = scene.Lights().GatherViewLights(result.view, result.lights, lightDistance_);
        !gathered) {
        return gathered;
    }

    // 반사 capture(30.3절 RS7b3 — 셰이딩 순서, capture view는 0개)다.
    const Span<const RenderReflectionCaptureDesc> captures =
        reflectionCapture ? Span<const RenderReflectionCaptureDesc>()
                          : reflectionCaptures_.shadingDescs.View();
    const Span<const ReflectionCaptureSlotUse> captureSlots =
        reflectionCapture ? Span<const ReflectionCaptureSlotUse>()
                          : reflectionCaptures_.shadingSlots.View();
    result.readsStaticShadows = ReadsStaticShadows(result.view.renderPath, staticShadowCaps_);
    LightGridSettings gridSettings = lightGrid_;
    gridSettings.readsStaticShadows = result.readsStaticShadows;
    gridSettings.reflectionMixing = MakeReflectionMixing(result.view.reflectionMixingSettings);
    gridSettings.reflectionCaptureSlots = bakedLighting ? reflectionCaptures_.slotCount : 0u;
    if (auto grid =
            BuildViewLightGrid(result.view, result.lights, scene.Lights(), captures, captureSlots,
                               gridSettings, maxLightGridEntries_, result.lightGrid);
        !grid) {
        return grid;
    }

    if (auto selected = SelectViewRayShadows(scene, reflectionCapture, result); !selected) {
        return selected;
    }

    // 반투명 조명 볼륨 주입 후보(52.6절 TLV2)다.
    if (auto gathered = GatherTranslucencyLightingVolumeLights(
            result.lights, result.lightGrid, scene.Lights(), result.translucencyLights);
        !gathered) {
        return gathered;
    }

    // rect source texture·IES·광원 함수의 자리와 화소별 대기 투과율 기록이다.
    ForwardLightRows lightRows;
    lightRows.directional = result.lights.directional.View();
    lightRows.local = result.lights.local.View().Left(result.lightGrid.localCount);
    lightRows.cameraLocation = result.view.cameraLocation;
    ForwardLightRecordDrops lightDrops;
    if (auto added = AppendForwardLightRecords(scene.Lights(), LightAtlasSlots(), lightRows,
                                               maxLightGridEntries_,
                                               result.lightGrid.forwardLightData, lightDrops);
        !added) {
        return added;
    }

    ReportForwardLightDrops(lightDrops);

    // height fog view 상수(28.2절 RS5a·28.8절 RS5g — 방향성 광원은 HeightFogSunOf)다.
    const RenderHeightFogDesc& fog = scene.Lights().HeightFog();
    // Unlit·Wireframe 보기 모드는 안개·대기를 그리지 않는다(42.5a절 RN6a — UE Fog·Atmosphere show
    // flag 끔).
    // 하늘 메시 capture는 실시간 capture 표시를 본다(53.2절 — 대기 capture CS와 같다).
    result.pathTracingVolumes =
        result.view.pathTraced
            ? MakePathTracingVolumes(scene.Lights(), result.view.cameraLocation,
                                     PathTracingSettingsOf(result.view.post, pathTracing_))
            : PathTracingVolumes{};
    if (result.view.pathTraced && heterogeneousVolume_.enabled &&
        result.view.heterogeneousVolumes) {
        if (auto built = SetupHeterogeneousVolumePathTracingGrid(
                heterogeneousVolume_, scene.HeterogeneousVolumes(), result.view,
                pathTracing_.heterogeneousVoxelSize, result.pathTracingGrid);
            !built) {
            return built;
        }

        SetPathTracingVoxelGrid(result.pathTracingGrid, result.view.cameraLocation,
                                result.pathTracingVolumes);
    } else {
        // 앞 프레임의 격자가 남으면 끈 볼륨이 경로 추적에 계속 보인다.
        result.pathTracingGrid.Clear();
    }

    const bool fogDrawn = fog.present && result.view.lighting && !result.pathTracingVolumes.fog &&
                          (!skyMeshes || fog.visibleInRealTimeSkyCaptures);
    result.fog = fogDrawn;
    result.heightFog = fogDrawn;
    result.fogConstants = NoHeightFogConstants();
    if (fogDrawn) {
        result.fogConstants = ComputeHeightFogConstants(fog, result.view.cameraLocation.z,
                                                        HeightFogSunOf(scene.Lights()),
                                                        HeightFogAtmosphereOf(scene.Lights()));
        // 주 pass 숨김(44.5f절 VC6c1)은 반사 capture view가 아닐 때만이다.
        if (!skyMeshes) {
            ApplyHeightFogVisibility(result.fogConstants, fog, reflectionCapture);
        }
    }

    // 볼륨 안개(40.5b절 VF2 — UE ShouldRenderVolumetricFog·SetupVolumetricFogGlobalData)다.
    result.volumetricFog = fogDrawn && !skyMeshes
                               ? ComputeVolumetricFogView(fog, volumetricFog_, result.view)
                               : VolumetricFogView{};
    // sky volumetric 배율은 sky light가 없으면 0이다(40.5b절 VF2r — UE
    // SceneRendering.cpp:2110–2118).
    const RenderSkyLightDesc& fogSkyLight = scene.Lights().SkyLight();
    ApplyVolumetricFogConstants(fog, volumetricFog_, result.volumetricFog,
                                fogSkyLight.present ? fogSkyLight.volumetricScatteringIntensity
                                                    : 0.0f,
                                result.fogConstants);

    // 지역 안개 볼륨(40.5e절 LFV1 — UE InitLocalFogVolumesForViews, Fog show flag와 같은 조건).
    // 보이는 볼륨이 있으면 height fog가 없어도 안개 pass를 돈다(해석 안개 = (0, 1)).
    LocalFogVolumeSettings fogVolumeSettings = localFogVolume_;
    fogVolumeSettings.enabled = fogVolumeSettings.enabled && result.view.lighting && !skyMeshes;
    if (auto built = BuildLocalFogVolumeView(scene.LocalFogVolumes(), fogVolumeSettings,
                                             result.view, result.localFogVolumes);
        !built) {
        return built;
    }

    result.fog = result.fog || !result.localFogVolumes.instances.IsEmpty();
    // 반사 capture view는 장면 height fog가 반사 capture에 보이지 않으면 fog pass를 돌지
    // 않는다(44.5f절 개정 451 — UE FogRendering.cpp:520–531, 그 pass가 합성하는 지역 안개 볼륨도
    // 빠진다).
    result.fogPass = result.fog && !(capture == ViewCaptureKind::Reflection && fogDrawn &&
                                     !fog.visibleInReflectionCaptures);
    // 볼륨 주입(40.5f절 LFV2 — UE ShouldRenderLocalFogVolumeInVolumetricFog)이다.
    result.localFogVolumes.intoVolumetricFog = localFogVolume_.renderIntoVolumetricFog &&
                                               result.volumetricFog.enabled &&
                                               !result.localFogVolumes.instances.IsEmpty();
    result.localFogVolumes.maxDensityIntoVolumetricFog =
        math::Max(0.0f, localFogVolume_.maxDensityIntoVolumetricFog);
    result.localFogVolumes.volumetricFogEmissive = volumetricFog_.emissive;
    result.localFogVolumeLighting = LocalFogVolumeLighting{};
    if (const RenderLightDesc* sun = HeightFogSunOf(scene.Lights())) {
        result.localFogVolumeLighting.directionalColor = sun->color;
        result.localFogVolumeLighting.directionalDirection = sun->direction;
    }

    const RenderSkyLightDesc& skyDesc = scene.Lights().SkyLight();
    result.localFogVolumeSkyColor =
        skyLight_.present && skyDesc.volumetricScatteringIntensity > 0.0f
            ? skyDesc.color * (static_cast<double>(skyLight_.colorScale) *
                               static_cast<double>(skyDesc.volumetricScatteringIntensity))
            : Vec3d();

    // 이종 볼륨(47.5b절 HV2 — UE ShouldRenderHeterogeneousVolumesForView·GatherLights)이다. 광원
    // 번호는 light grid 광원 데이터 순서(directional, 실린 local)다.
    if (auto built = BuildHeterogeneousVolumeView(
            scene.HeterogeneousVolumes(), scene.Lights(), result.lights,
            result.lightGrid.localCount, heterogeneousVolume_, result.view,
            HeterogeneousVolumesWanted(heterogeneousVolume_, result.view, reflectionCapture),
            result.heterogeneousVolumes);
        !built) {
        return built;
    }

    // Forward+ view는 그리지 않는다(UE는 Deferred만 — 47.5b절, 조용히 빠지지 않게 한 번 알린다).
    // 경로 추적 view는 렌더 경로와 상관없이 그린다(RayScene 13.8절).
    if (result.view.renderPath == RenderPath::ForwardPlus && heterogeneousVolume_.enabled &&
        result.view.heterogeneousVolumes && !reflectionCapture && !result.view.pathTraced &&
        scene.HeterogeneousVolumes().LiveCount() > 0 && !heterogeneousVolumeForwardReported_) {
        heterogeneousVolumeForwardReported_ = true;
        Log::Warning(LogRenderer, "Renderer heterogeneous volumes are drawn only in Deferred "
                                  "views; the Forward+ view draws none (reported once)");
    }

    // 광선 축(40.5g절 LS1b — UE ShouldRenderLightShafts·ShouldRenderLightShaftsForLight)이다.
    result.lightShaftOcclusion = LightShaftParameters{};
    result.lightShaftBlooms.Clear();
    result.lightShaftBlurPasses = math::Min(lightShaft_.blurPasses, LightShaftMaxBlurPasses);
    result.lightShaftFirstPassDistance = lightShaft_.firstPassDistance;
    result.lightShaftTemporal = lightShaft_.allowTemporalAntiAliasing &&
                                IsTemporalAntiAliasing(result.view.post.antiAliasing);
    result.roughRefraction = roughRefraction_;
    // 이 표시를 켠 view는 가시화를 가리지 않게 그리지 않는다(51.5.11절 PP2f, 51.6.8절 PP3d).
    const bool visualizing = result.view.visualizeDepthOfField || result.view.visualizeHdr ||
                             result.view.visualizeMotionBlur;
    if (lightShaft_.enabled && result.view.lighting && !visualizing) {
        const RenderLightTable& shaftLights = scene.Lights();
        for (uint32 row = 0; row < shaftLights.RowCount(); ++row) {
            if (!shaftLights.IsRowAlive(row)) {
                continue;
            }

            const RenderLightDesc& light = shaftLights.Desc(row);
            if (light.kind != RenderLightKind::Directional ||
                !(light.lightShaftOcclusion || light.lightShaftBloom)) {
                continue;
            }

            LightShaftParameters parameters = ComputeLightShaftParameters(
                result.view, light, lightShaft_.downsampleFactor, result.lightShaftTemporal);
            parameters.light = shaftLights.IdOf(row);
            if (!parameters.visible) {
                continue;
            }

            if (light.lightShaftOcclusion) {
                result.lightShaftOcclusion = parameters;
            }

            if (light.lightShaftBloom) {
                if (auto pushed = result.lightShaftBlooms.TryPushBack(parameters); !pushed) {
                    return pushed;
                }
            }
        }
    }

    // 볼륨 구름(44.5b절 VC2 — UE ShouldRenderVolumetricCloud)이다. 대기 광원 조도는 지면 투과율 뒤
    // 값 × 광원 구름 산란 배율이다(UE AtmosphereLightIlluminanceOnGroundPostTransmittance ×
    // AtmosphericLightCloudScatteredLuminanceScale, 대기 광원 표본을 끄면 0).
    {
        const RenderLightTable& cloudLights = scene.Lights();
        const RenderVolumetricCloudDesc& cloud = cloudLights.VolumetricCloud();
        // 반사·sky capture view는 구름의 주 pass 마커를 보지 않는다(44.5f절 VC6c2 — UE :2905).
        // 하늘 메시 capture는 실시간 capture 표시를 본다(53.2절).
        const bool cloudShown = skyMeshes ? cloud.visibleInRealTimeSkyCaptures
                                          : cloud.renderInMainPass || reflectionCapture;
        const bool cloudDrawn = cloud.present && cloudShown && volumetricCloud_.enabled &&
                                result.view.lighting && !cloud.material.IsNull();
        // 경로가 구름을 지나는 view는 구름도 그 그림자 맵도 그리지 않는다(Docs/Design/RayScene
        // 13.9절).
        const bool cloudWalked =
            cloudDrawn && result.pathTracingVolumes.atmosphere && pathTracing_.referenceClouds;
        result.volumetricCloud = cloudDrawn && !cloudWalked;
        result.volumetricCloudMaterial = cloud.material;
        // 볼륨 렌더 타깃 방식과 추적 크기다(44.5c절 VC3 — 오프셋·history는 GPU가 정한다).
        result.volumetricCloudMode =
            VolumetricCloudRenderTargetMode(volumetricCloud_.renderTargetMode);

        result.volumetricCloudSettings = volumetricCloud_;
        result.volumetricCloudWindVelocity = cloud.windVelocity;
        // capture view(44.5f절 VC6c2)와 직교 view(VC6e — UE는 직교에 볼륨 렌더 타깃을 쓰지
        // 않는다)는 직접 배치다(추적 크기 = view 크기).
        const bool orthographic = result.view.projection == ViewProjection::Orthographic;
        result.volumetricCloudTraceSize =
            reflectionCapture || orthographic
                ? VolumetricCloudDirectTargetOf(result.view.viewRectMin, result.view.renderSize)
                      .traceSize
                : VolumetricCloudRenderTargetOf(result.view.viewRectMin, result.view.renderSize,
                                                result.volumetricCloudMode, 0u,
                                                volumetricCloud_.renderTargetScale)
                      .traceSize;
        result.volumetricCloudConstants = VolumetricCloudConstants{};
        // 구름 그림자 맵(44.5d절 VC4)은 주 pass 그리기와 따로 본다.
        result.volumetricCloudShadow = false;
        result.volumetricCloudLayer = VolumetricCloudLayerOf(cloud, cloudLights.SkyAtmosphere());
        for (uint32 index = 0; index < VolumetricCloudShadowMaxLights; ++index) {
            const RenderLightDesc* light = cloudLights.AtmosphereLight(index);
            result.volumetricCloudShadowWanted[index] =
                cloud.present && volumetricCloud_.enabled && result.view.lighting &&
                !cloud.material.IsNull() && !cloudWalked &&
                VolumetricCloudShadowMapWanted(light, volumetricCloud_);
            result.volumetricCloudShadowLights[index] =
                light != nullptr ? *light : RenderLightDesc{};
            result.volumetricCloudShadowDirectional[index] = -1;
            result.skyOpaqueShadow[index] = shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 0.0f};
            for (uint32 position = 0;
                 light != nullptr && result.volumetricCloudShadowDirectional[index] < 0 &&
                 position < result.lights.directional.Size();
                 ++position) {
                if (&cloudLights.Desc(result.lights.directional[position]) == light) {
                    result.volumetricCloudShadowDirectional[index] = static_cast<int32>(position);
                }
            }

            result.volumetricCloudShadow =
                result.volumetricCloudShadow || result.volumetricCloudShadowWanted[index];
        }

        if (cloudWalked) {
            SetPathTracingClouds(
                cloudLights, result.volumetricCloudLayer, result.view.cameraLocation,
                result.volumetricCloudShadowDirectional,
                PathTracingSettingsOf(result.view.post, pathTracing_), result.pathTracingVolumes);
        }

        // 구름 sky AO 맵(44.5e절 VC5 — 대기 광원 조건 없음, 세기 0도 만든다).
        result.volumetricCloudSkyAoLight = cloudLights.SkyLight();
        result.volumetricCloudSkyAo =
            cloud.present && volumetricCloud_.enabled && result.view.lighting &&
            !cloud.material.IsNull() &&
            VolumetricCloudSkyAoWanted(result.volumetricCloudSkyAoLight, volumetricCloud_);

        if (result.volumetricCloud || cloudWalked) {
            VolumetricCloudViewInputs cloudView;
            cloudView.cameraLocationCm = result.view.cameraLocation;
            cloudView.traceSize = result.volumetricCloudTraceSize;
            // 반사 표본 수(44.5f절 VC6c2 — UE :2352–2362)다.
            cloudView.reflection = reflectionCapture;
            // 직교 광선 원점·먼 평면(44.5f절 VC6e)이다.
            cloudView.orthographic = orthographic;
            cloudView.orthoFarPlaneCm = result.view.orthoFarPlane;
            // 대기 광원·표본마다 대기 투과율(44.5f절 VC6f)이다.
            FillVolumetricCloudLights(cloudLights, cloud, volumetricCloud_, cloudView);

            result.volumetricCloudConstants = ComputeVolumetricCloudConstants(
                cloud, cloudLights.SkyAtmosphere(), volumetricCloud_, cloudView);
        }
    }

    // sky atmosphere view 값·상수(28.5절 RS5d2 — 대기 광원은 장면 광원 테이블이 고른다)다.
    const RenderSkyAtmosphereDesc& atmosphere = scene.Lights().SkyAtmosphere();
    result.skyAtmosphere = atmosphere.present;
    // capture view는 주 pass 표시를 보지 않는다(53.2절 RS-T29 — UE SkyAtmosphere.usf:1005).
    result.skyAtmosphereMainPass = atmosphere.present &&
                                   (atmosphere.renderInMainPass || reflectionCapture) &&
                                   result.view.lighting && !result.pathTracingVolumes.atmosphere;
    result.skyAtmosphereView = SkyAtmosphereViewData{};
    result.skyAtmosphereConstants = SkyAtmosphereConstants{};
    if (atmosphere.present) {
        const SkyAtmosphereLight atmosphereLights[RenderAtmosphereLightCount] = {
            MakeSkyAtmosphereLight(scene.Lights().AtmosphereLight(0)),
            MakeSkyAtmosphereLight(scene.Lights().AtmosphereLight(1))};
        // 직교 view는 거리를 근평면부터 재므로 근평면 거리를 주지 않는다(53.6절).
        const bool orthographicSky = result.view.projection == ViewProjection::Orthographic;
        result.skyAtmosphereView = ComputeSkyAtmosphereViewData(
            atmosphere, result.view.cameraLocation,
            SkyAtmosphereViewForward(result.view.viewToTranslatedWorld),
            orthographicSky ? 0.0 : result.view.nearPlane);
        if (orthographicSky) {
            SetSkyAtmosphereOrthographicView(result.view.clipToTranslatedWorld,
                                             result.skyAtmosphereView);
        }

        result.skyAtmosphereConstants =
            ComputeSkyAtmosphereConstants(atmosphere, result.skyAtmosphereView, atmosphereLights);
        // 반사 capture view는 대기를 주 pass에 그리지 않아도 표면 AP를 준다(UE
        // RenderingReflectionCaptureMask — SkyAtmosphereCommon.ush:54). AP CS의 Mie·Rayleigh 분리
        // 마커(44.5f절 VC6a2)는 UE처럼 장면 구름 값으로 정한다.
        uint32& flags = result.skyAtmosphereConstants.atmosphereFlags.x;
        flags |= reflectionCapture ? SkyAtmosphereFlagAerialPerspectiveOnSurfaces : 0u;
        flags |= VolumetricCloudWantsSeparatedAerialPerspective(scene.Lights().VolumetricCloud(),
                                                                volumetricCloud_)
                     ? SkyAtmosphereFlagSeparatedAerialPerspective
                     : 0u;
        // 경로가 대기를 지나면 합칠 때 공중 원근을 다시 더하지 않는다(Docs/Design/RayScene 13.1절).
        if (result.pathTracingVolumes.atmosphere) {
            flags &= ~SkyAtmosphereFlagAerialPerspectiveOnSurfaces;
        }
    }

    // Forward+ 광원 View 상수(24.5절 RS1d)다.
    const LightGridLayout& gridLayout = result.lightGrid.layout;
    result.constants.forwardLightCounts = {result.lightGrid.directionalCount,
                                           result.lightGrid.localCount, gridLayout.pixelSize, 0u};
    result.constants.lightGridSize = {gridLayout.sizeX, gridLayout.sizeY, gridLayout.sizeZ, 0u};
    // w는 FillViewConstants가 채운 거리 흐림 반경이라 그대로 둔다(51.5.9절 PP2d).
    result.constants.lightGridZParams = {
        static_cast<float>(gridLayout.zParams.b), static_cast<float>(gridLayout.zParams.o),
        static_cast<float>(gridLayout.zParams.s), result.constants.lightGridZParams.w};
    // 반사 capture 상수(30.3절 RS7b3): capture view 마커(AddReflectionCaptureViews가 1로), capture
    // 수, 데이터 시작, cube 최대 mip(log₂N)이다.
    result.constants.reflectionCaptureParameters = {
        reflectionCapture ? 1u : 0u, result.lightGrid.captureCount,
        result.lightGrid.captureDataStart, SkyLightCubeMipCount(reflectionCaptureResolution_) - 1u};
    if (result.lightGrid.pixelSizeRaised && !lightGridRaiseLogged_) {
        lightGridRaiseLogged_ = true;
        Log::Warning(LogRenderer,
                     "Render view {Index}:{Generation} light grid pixel size was raised to "
                     "{Pixels} to fit the device typed buffer limit of {Limit} elements",
                     view.id.slot.index, view.id.slot.generation, result.lightGrid.layout.pixelSize,
                     maxLightGridEntries_);
    }

    if (result.lightGrid.droppedLocal > 0 && !lightGridDropLogged_) {
        lightGridDropLogged_ = true;
        Log::Warning(LogRenderer,
                     "Render view {Index}:{Generation} drops {Count} visible local lights over "
                     "the light grid limit (device typed buffer of {Limit} elements)",
                     view.id.slot.index, view.id.slot.generation, result.lightGrid.droppedLocal,
                     maxLightGridEntries_);
    }

    if (result.lights.droppedDirectional > 0 && !directionalCapLogged_) {
        directionalCapLogged_ = true;
        Log::Warning(LogRenderer,
                     "Render view {Index}:{Generation} has {Count} directional lights over the "
                     "limit of {Limit}; the lowest priority ones are ignored",
                     view.id.slot.index, view.id.slot.generation, result.lights.droppedDirectional,
                     RendererMaxDirectionalLights);
    }

    if (auto visible =
            ComputeVisibleRows(scene, result.view, *scheduler_, *allocator_, result.visibleRows,
                               skyMeshes           ? RenderInstanceNoRealTimeSkyCapture
                               : reflectionCapture ? RenderInstanceNoReflectionCapture
                                                   : 0u);
        !visible) {
        return visible;
    }

    // 지형의 Polyte 메시는 Polyte를 그리는 view에만 있다(지형 16.6절).
    const bool terrainPolyte = result.view.renderPath == RenderPath::Deferred &&
                               !result.view.IsViewModePass() && !skyMeshes;
    terrainPolyte_.FilterInstances(scene, terrainPolyte, result.visibleRows);
    if (auto selected = SelectViewInstances(scene, result.view, result.visibleRows.View(),
                                            *scheduler_, *allocator_, result.visibleInstances);
        !selected) {
        return selected;
    }

    // 묶음의 LOD(55.6절)는 화면 밖의 것도 고른다. cascade가 같은 답을 쓴다.
    const InstanceLodCamera lodCamera = InstanceLodCamera::Of(
        result.view.cameraLocation, result.view.viewToClip, result.view.lodDistanceFactor);
    if (auto selected =
            result.instanceLods.Select(scene, Span<const InstanceLodCamera>(&lodCamera, 1),
                                       HashCombine(view.id.slot.index, view.id.slot.generation),
                                       scene.LastFrame(), *scheduler_, *allocator_);
        !selected) {
        return selected;
    }

    // 지형(45.2.9절 TNR1b3 — Wireframe view도 Wireframe 항목을 만든다)이다.
    // 하늘 메시 capture는 지형을 그리지 않는다(53.2절). 편집 표시(45.2.14절)는 editor view에만
    // 보인다. 그 view가 갱신하는 반사 capture에는 넣지 않는다.
    if (skyMeshes) {
        ClearViewTerrain(result);
    } else if (auto terrain = AddViewTerrain(
                   scene, result, result.view.editorView && !reflectionCapture, terrainPolyte);
               !terrain) {
        return terrain;
    }

    // depth prepass 묶음과 velocity 묶음(움직인 행만, historyReset view는 없음 — 22.9절)이다.
    result.polyte.Clear();
    result.polyteLists.Clear();
    result.batches.Clear();
    result.velocityBatches.Clear();
    result.materialVelocityBatches.Clear();
    result.motionVectorOffsetBatches.Clear();
    result.materialDepthBatches.Clear();
    result.baseBatches.Clear();
    result.skyBatches.Clear();
    result.hasSkyMaterial = false;
    result.translucentBatches.Clear();
    result.distortionBatches.Clear();
    result.translucentVelocityBatches.Clear();
    result.radiaFrontLayerBatches.Clear();
    result.waterBatches.Clear();
    result.wireframeBatches.Clear();
    result.lightmapDensityBatches.Clear();
    result.customDepthBatches.Clear();
    result.volumetricFogVoxelizeBatches.Clear();
    // 입자 색인은 view마다 정렬·컬링한다(53.13절). capture view는 불투명·masked만 그려 정렬하지
    // 않는다.
    particles_.BeginView(ParticleSortView{result.view.cameraLocation, ViewForwardOf(result.view),
                                          !reflectionCapture, result.view.lodDistanceFactor,
                                          result.view.viewToClip,
                                          reflectionCapture ? ViewId{} : result.view.id});
    // 편집 hit proxy·선택 묶음(49.4·49.5절 SP-RN2 — 간추리지 않는다, Wireframe view에도 있다)이다.
    if (auto editor = AppendEditorBatches(scene, gpuScene, result, reflectionCapture, undrawn);
        !editor) {
        return editor;
    }

    // Wireframe view(42.5c절 RN6c)는 Wireframe 묶음만 만든다(간추리지 않는다 — 투명과 같다). 다른
    // pass 목록이 비어 그 pass들은 그리지 않는다.
    if (result.view.wireframe) {
        auto wire = AppendInstanceBatches(
            scene, gpuScene, result.VisibleDrawRows(), MeshPass::Wireframe, maxInstanceIndices_,
            *allocator_, instanceIndices_, result.wireframeBatches, false, &instanceCandidates_,
            InstanceCandidateUnculledGroup, nullptr, RenderInstanceNoMainPass, &particles_);
        if (!wire) {
            return Result<void>::Failure(wire.Error());
        }

        undrawn += wire.Value();
        // Wireframe view의 섞는 항목은 지형 편집 덧그리기뿐이다(45.2.14절). 메시 행은 넣지 않는다.
        const TerrainBatchSource overlays{&scene.Terrains(), result.terrainBatchDraws.View(),
                                          static_cast<uint32>(&result - views_.Data())};
        auto drawn = AppendTranslucentBatches(
            scene, gpuScene, {}, MeshPass::Translucent, result.view.cameraLocation,
            maxInstanceIndices_, *allocator_, instanceIndices_, result.translucentBatches,
            &instanceCandidates_, 0, nullptr, false, overlays);
        if (!drawn) {
            return Result<void>::Failure(drawn.Error());
        }

        undrawn += drawn.Value();
        return Result<void>::Success();
    }

    // Lightmap Density view(Ignis 14.19.3절)도 묶음 하나만 만든다. 대상은 base pass 항목과 같다.
    if (result.view.lightmapDensity) {
        auto density = AppendInstanceBatches(scene, gpuScene, result.VisibleDrawRows(),
                                             MeshPass::BasePass, maxInstanceIndices_, *allocator_,
                                             instanceIndices_, result.lightmapDensityBatches, false,
                                             &instanceCandidates_, InstanceCandidateUnculledGroup,
                                             nullptr, RenderInstanceNoMainPass);
        if (!density) {
            return Result<void>::Failure(density.Error());
        }

        undrawn += density.Value();
        return Result<void>::Success();
    }

    // 화면에서 작은 물체는 카메라 움직임만 쓴다(51.6.7절 PP3c — UE도 motion blur를 끈 view에
    // 적용한다).
    const float perObjectSize = result.view.post.motionBlur.perObjectSize;
    InstanceScreenSizeLimit sizeLimit;
    sizeLimit.viewOrigin = result.view.cameraLocation;
    sizeLimit.viewToClip = result.view.viewToClip;
    sizeLimit.minScreenRadiusSquared = math::Square(perObjectSize * 0.5f / 100.0f);
    const InstanceScreenSizeLimit* const velocityLimit =
        perObjectSize > 0.0f ? &sizeLimit : nullptr;
    // 하늘 메시만 그린다: 하늘 메시 capture와, 나머지를 광선으로 구하는 경로 추적 view다.
    const bool skyOnly = skyMeshes || result.view.pathTraced;
    // Polyte로 그리는 행은 아래 depth·velocity·base pass 묶음에서 뺀다(Docs/Design/Polyte 5.1.1절).
    if (result.view.renderPath == RenderPath::Deferred && !skyOnly) {
        PolyteViewRowsInputs inputs;
        inputs.scene = &scene;
        inputs.gpuScene = &gpuScene;
        inputs.meshes = &meshes_;
        inputs.polyte = &polyte_;
        inputs.visibleRows = result.VisibleDrawRows();
        inputs.velocity = !result.historyReset;
        inputs.sizeLimit = velocityLimit;
        if (auto split = SplitPolyteRows(inputs, result.polyte); !split) {
            return split;
        }
    }

    // 위치 전용 depth·머티리얼 depth·base pass 묶음이다(23.5절 — prepass를 그릴지는 GPU 쪽이
    // 정한다).
    struct PassBatches {
        MeshPass pass;
        Array<InstanceBatch>* batches;
        // 간추리기 묶음(27.4절 — depth는 P1·P2, base는 F)이다.
        uint32 group;
    };

    const PassBatches passes[] = {
        {MeshPass::PositionDepth, &result.batches, InstanceCandidateDepthGroup},
        {MeshPass::MaterialDepth, &result.materialDepthBatches, InstanceCandidateDepthGroup},
        {MeshPass::BasePass, &result.baseBatches, InstanceCandidateFinalGroup},
        {MeshPass::Sky, &result.skyBatches, InstanceCandidateFinalGroup}};
    for (const PassBatches& entry : passes) {
        // 대기를 지나는 경로 추적은 하늘 메시도 광선이 보는 대기로 대신한다.
        const bool dropped =
            entry.pass == MeshPass::Sky ? result.pathTracingVolumes.atmosphere : skyOnly;
        if (dropped) {
            continue;
        }

        // Stationary Light Overlap view(Ignis 14.19.4절)는 depth만 그린다.
        if (result.view.stationaryLightOverlap && entry.group != InstanceCandidateDepthGroup) {
            continue;
        }

        auto appended = AppendInstanceBatches(
            scene, gpuScene, result.MeshRows(), entry.pass, maxInstanceIndices_, *allocator_,
            instanceIndices_, *entry.batches, false, &instanceCandidates_, entry.group, nullptr,
            RenderInstanceNoMainPass, &particles_);
        if (!appended) {
            return Result<void>::Failure(appended.Error());
        }

        undrawn += appended.Value();
    }

    result.hasSkyMaterial = !result.skyBatches.IsEmpty();
    if (result.hasSkyMaterial) {
        result.skyAtmosphereConstants.atmosphereFlags.x |= SkyAtmosphereFlagSkipSkyPixels;
    }

    if (skyMeshes || result.view.stationaryLightOverlap) {
        return Result<void>::Success();
    }

    // 투명·굴절·물·Volume 지형은 메시 묶음과 한 목록이다(45.2.12절 TNR1d2). LOD 블록 번호는 view
    // 결과 번호다(BuildTerrain이 같은 순서로 잇는다).
    const TerrainBatchSource terrainBatches{&scene.Terrains(), result.terrainBatchDraws.View(),
                                            static_cast<uint32>(&result - views_.Data())};
    if (result.view.pathTraced) {
        // 지형의 LOD 블록은 광선 장면이 읽으므로 그리기 목록만 비운다.
        result.terrainDraws.Clear();
        return AppendFogVoxelizeBatches(scene, gpuScene, terrainBatches, result, undrawn);
    }

    // velocity는 간추리기 목록의 마지막이다(RendererGpu가 view 항목 범위를 그 목록들이 잇닿는
    // 것으로 본다 — 투명·굴절 묶음보다 먼저 붙인다, 28.4.2절 RS5c3 구현에서 고침).
    if (!result.historyReset) {
        const auto append = [&](MeshPass pass, Array<InstanceBatch>& out) noexcept {
            return AppendInstanceBatches(scene, gpuScene, result.MeshRows(), pass,
                                         maxInstanceIndices_, *allocator_, instanceIndices_, out,
                                         true, &instanceCandidates_, InstanceCandidateFinalGroup,
                                         velocityLimit, RenderInstanceNoMainPass, &particles_);
        };
        auto velocity = append(MeshPass::Velocity, result.velocityBatches);
        if (!velocity) {
            return Result<void>::Failure(velocity.Error());
        }

        // 머티리얼 velocity(53.5절)는 위치 전용 묶음 바로 뒤, motion vector offset(54.7절)은 그
        // 뒤다.
        auto material = append(MeshPass::MaterialVelocity, result.materialVelocityBatches);
        if (!material) {
            return Result<void>::Failure(material.Error());
        }

        auto offset = append(MeshPass::MotionVectorOffset, result.motionVectorOffsetBatches);
        if (!offset) {
            return Result<void>::Failure(offset.Error());
        }

        undrawn += velocity.Value() + material.Value() + offset.Value();
    }

    // 지형 depth·base 항목이다(45.2.12절 TNR1d1 — 간추리기 항목의 마지막, 투명 묶음 앞).
    auto terrainEntries = AppendTerrainCullEntries(
        scene.Terrains(), materials_, result.visibleTerrain.View(),
        CountCandidates(scene, result.MeshRows()), maxInstanceIndices_, result.terrainDraws,
        instanceIndices_, instanceCandidates_, result.terrainCullRows);
    if (!terrainEntries) {
        return Result<void>::Failure(terrainEntries.Error());
    }

    undrawn += terrainEntries.Value();

    // 반투명 쪽 묶음도 HZB 가림 판정 결과를 읽는다(27.10절).
    const DrawRows cullRows = result.MeshRows();
    const TranslucentCullInputs cullInputs{&cullRows, &materials_};
    // 투명(28.3절)은 view마다 뒤 → 앞이다. 이 view가 Polyte로 그리는 행은 뺀다: 원래 머티리얼이
    // 반투명이어도 대체 머티리얼로 이미 그렸다(Docs/Design/Polyte 12.3.1절). 아래의 물과 볼륨
    // 안개도 같다.
    auto translucent = AppendTranslucentBatches(
        scene, gpuScene, cullRows, MeshPass::Translucent, result.view.cameraLocation,
        maxInstanceIndices_, *allocator_, instanceIndices_, result.translucentBatches,
        &instanceCandidates_, RenderInstanceNoMainPass, &particles_, false, terrainBatches,
        cullInputs);
    if (!translucent) {
        return Result<void>::Failure(translucent.Error());
    }

    undrawn += translucent.Value();
    // 굴절 누적(28.4절)도 같은 규칙이다.
    auto distortion = AppendTranslucentBatches(
        scene, gpuScene, cullRows, MeshPass::Distortion, result.view.cameraLocation,
        maxInstanceIndices_, *allocator_, instanceIndices_, result.distortionBatches,
        &instanceCandidates_, RenderInstanceNoMainPass, &particles_, false, terrainBatches,
        cullInputs);
    if (!distortion) {
        return Result<void>::Failure(distortion.Error());
    }

    undrawn += distortion.Value();
    // 반투명 velocity(54.6절 TS5a)는 깊이를 쓰므로 historyReset view에도 있고 화면 크기 한계도
    // 없다.
    auto translucentVelocity = AppendTranslucentBatches(
        scene, gpuScene, cullRows, MeshPass::TranslucentVelocity, result.view.cameraLocation,
        maxInstanceIndices_, *allocator_, instanceIndices_, result.translucentVelocityBatches,
        &instanceCandidates_, RenderInstanceNoMainPass, &particles_, false, {}, cullInputs);
    if (!translucentVelocity) {
        return Result<void>::Failure(translucentVelocity.Error());
    }

    undrawn += translucentVelocity.Value();
    // 앞층 반사의 표면(37.5r절 RD9c)이다.
    if (WantsRadiaFrontLayer(radia_.Settings(), result.view.post.radia,
                             result.view.indirectLighting)) {
        auto frontLayer = AppendTranslucentBatches(
            scene, gpuScene, cullRows, MeshPass::RadiaFrontLayer, result.view.cameraLocation,
            maxInstanceIndices_, *allocator_, instanceIndices_, result.radiaFrontLayerBatches,
            &instanceCandidates_, RenderInstanceNoMainPass, &particles_, false, {}, cullInputs);
        if (!frontLayer) {
            return Result<void>::Failure(frontLayer.Error());
        }

        undrawn += frontLayer.Value();
    }

    // 물(32.13절 RS9d3a)도 같은 규칙이다(깊이를 쓰지만 겹침이 드물어 정렬은 결과를 바꾸지 않는다).
    auto water = AppendTranslucentBatches(scene, gpuScene, cullRows, MeshPass::SingleLayerWater,
                                          result.view.cameraLocation, maxInstanceIndices_,
                                          *allocator_, instanceIndices_, result.waterBatches,
                                          &instanceCandidates_, RenderInstanceNoMainPass,
                                          &particles_, false, terrainBatches, cullInputs);
    if (!water) {
        return Result<void>::Failure(water.Error());
    }

    undrawn += water.Value();
    // custom depth(51.9.5절 PP6b)는 가려진 물체도 그린다(간추리지 않는다 — UE와 같다).
    if (result.view.customDepthSettings.mode != 0) {
        auto customRows = SplitListRows(scene, gpuScene, result.visibleRows.View(),
                                        PolyteListUse::CustomDepth, !skyMeshes, result);
        if (!customRows) {
            return Result<void>::Failure(customRows.Error());
        }

        auto customDepth = AppendInstanceBatches(
            scene, gpuScene, result.DrawRowsOf(customRows.Value()), MeshPass::CustomDepth,
            maxInstanceIndices_, *allocator_, instanceIndices_, result.customDepthBatches, false,
            &instanceCandidates_, InstanceCandidateUnculledGroup, nullptr, 0, &particles_);
        if (!customDepth) {
            return Result<void>::Failure(customDepth.Error());
        }

        undrawn += customDepth.Value();
        if (auto terrain = AppendTerrainCustomDepthBatches(
                scene.Terrains(), materials_, result.visibleTerrain.View(),
                result.terrainLods.View(), static_cast<uint32>(&result - views_.Data()),
                result.customDepthBatches);
            !terrain) {
            return terrain;
        }
    }

    return AppendFogVoxelizeBatches(scene, gpuScene, terrainBatches, result, undrawn);
}

// 간추리지 않는다.
Result<void> Renderer::AppendFogVoxelizeBatches(const RenderScene& scene, const GpuScene& gpuScene,
                                                const TerrainBatchSource& terrain,
                                                RenderViewResult& result,
                                                uint32& undrawn) noexcept {
    if (!result.volumetricFog.enabled) {
        return Result<void>::Success();
    }

    auto voxelize = AppendInstanceBatches(
        scene, gpuScene, result.MeshRows(), MeshPass::VolumetricFogVoxelize, maxInstanceIndices_,
        *allocator_, instanceIndices_, result.volumetricFogVoxelizeBatches, false,
        &instanceCandidates_, InstanceCandidateUnculledGroup, nullptr, 0, &particles_);
    if (!voxelize) {
        return Result<void>::Failure(voxelize.Error());
    }

    auto terrainVolumes =
        AppendTerrainVolumeBatches(terrain, maxInstanceIndices_, instanceIndices_,
                                   result.volumetricFogVoxelizeBatches, instanceCandidates_);
    if (!terrainVolumes) {
        return Result<void>::Failure(terrainVolumes.Error());
    }

    undrawn += voxelize.Value() + terrainVolumes.Value();
    return Result<void>::Success();
}

Result<void> Renderer::PrepareEditorPicks(const RendererFramePacket& packet) noexcept {
    if (auto reserved = editorPicks_.TryReserve(packet.editorPicks.Size()); !reserved) {
        return reserved;
    }

    for (const EditorPickRequest& request : packet.editorPicks) {
        EditorPickPlan plan;
        plan.request = request;
        (void)editorPicks_.TryPushBack(plan);
    }

    return Result<void>::Success();
}

void Renderer::RejectEditorPick(EditorPickPlan& plan, const char* reason) noexcept {
    plan.status = EditorPickStatus::Rejected;
    plan.resolved = true;
    ++editorPickRejections_;
    Log::Warning(LogRenderer,
                 "Editor pick request {Request} for view {Index}:{Generation} is rejected: "
                 "{Reason}",
                 plan.request.request, plan.request.view.slot.index,
                 plan.request.view.slot.generation, StringView(reason));
}

void Renderer::ResolveEditorPicks(RenderViewResult& result, uint32 viewResult) noexcept {
    for (EditorPickPlan& plan : editorPicks_) {
        if (plan.resolved || plan.request.view != result.view.id) {
            continue;
        }

        if (!result.view.editorView) {
            RejectEditorPick(plan, "the view is not an editor view");
            continue;
        }

        if (!ClipEditorPickRequest(plan.request, EditorPickOutputSize(result.view), plan.region)) {
            RejectEditorPick(plan, plan.request.kind == EditorPickKind::Point
                                       ? "the point is outside the view output rectangle"
                                       : "the rectangle is empty inside the view output "
                                         "rectangle");
            continue;
        }

        plan.status = EditorPickStatus::Ok;
        plan.resolved = true;
        plan.viewResult = viewResult;
        result.editorHitProxy = true;
    }
}

Result<void> Renderer::FinishEditorPicks(const RenderScene& scene,
                                         const GpuScene& gpuScene) noexcept {
    bool any = false;
    for (EditorPickPlan& plan : editorPicks_) {
        if (!plan.resolved) {
            RejectEditorPick(plan, "the view is not in the frame packet or is not drawn");
        }

        any = any || plan.status == EditorPickStatus::Ok;
    }

    if (!any) {
        return Result<void>::Success();
    }

    // GPU Scene 행 → (장면 행, generation, 묶음의 자리, 자리 세대)다(모음 CS가 hit proxy 값을
    // 인스턴스 id로 바꾼다).
    const uint32 gpuRows = gpuScene.InstanceCount();
    const usize values = static_cast<usize>(gpuRows) * EditorPickInstanceIdWords;
    if (auto resized = editorPickInstanceIds_.TryResize(values); !resized) {
        return resized;
    }

    const auto write = [this, gpuRows](uint32 gpuRow, uint32 index, uint32 generation, uint32 slot,
                                       uint32 slotGeneration) noexcept {
        if (gpuRow >= gpuRows) {
            return;
        }

        const usize at = static_cast<usize>(gpuRow) * EditorPickInstanceIdWords;
        editorPickInstanceIds_[at] = index;
        editorPickInstanceIds_[at + 1] = generation;
        editorPickInstanceIds_[at + 2] = slot;
        editorPickInstanceIds_[at + 3] = slotGeneration;
    };
    for (uint32 row = 0; row < scene.RowCount(); ++row) {
        if (!scene.IsRowAlive(row)) {
            continue;
        }

        const RenderInstanceGroup* const group = scene.InstanceGroup(row);
        if (group == nullptr) {
            write(gpuScene.GpuRowOf(row), row, scene.Generation(row), 0, 0);
            continue;
        }

        // 구간보다 뒤의 자리는 아직 그리지 않는다.
        const ElementRange rows = gpuScene.GroupRowsOf(row);
        for (uint32 chunk = 0; chunk < group->ChunkCount(); ++chunk) {
            for (uint64 left = group->OccupiedMask(chunk); left != 0; left &= left - 1) {
                const uint32 slot =
                    chunk * InstanceChunkSlots + platform::PlatformMath::CountTrailingZeros64(left);
                if (slot < rows.count) {
                    write(rows.first + slot, row, scene.Generation(row), slot,
                          group->Generation(slot));
                }
            }
        }
    }

    // 지형 행은 index에 지형 마커를 더한다(45.2.13절 TNR1e — 해석이 종류를 가른다).
    const RenderTerrainTable& terrains = scene.Terrains();
    for (uint32 row = 0; row < terrains.RowCount(); ++row) {
        const uint32 gpuRow = terrains.IsRowAlive(row) ? terrains.GpuRow(row) : NoTerrainGpuRow;
        if (gpuRow != NoTerrainGpuRow) {
            write(gpuRow, row | EditorPickTerrainMarker, terrains.Generation(row), 0, 0);
        }
    }

    return Result<void>::Success();
}

Result<Span<const uint32>>
Renderer::SplitListRows(const RenderScene& scene, const GpuScene& gpuScene, Span<const uint32> rows,
                        PolyteListUse use, bool allowed, RenderViewResult& result) noexcept {
    // 표면이 대체 메시인 view는 이 pass들도 대체 메시여야 한다.
    if (!allowed || result.view.renderPath != RenderPath::Deferred || result.view.wireframe ||
        result.view.lightmapDensity) {
        return Result<Span<const uint32>>::Success(rows);
    }

    const PolyteRowSource source(scene, gpuScene, meshes_, polyte_);
    if (!source.IsActive()) {
        return Result<Span<const uint32>>::Success(rows);
    }

    if (auto split = AppendPolyteListRows(source, scene, result.DrawRowsOf(rows), use,
                                          listMeshRows_, result.polyteLists);
        !split) {
        return Result<Span<const uint32>>::Failure(split.Error());
    }

    return Result<Span<const uint32>>::Success(listMeshRows_.View());
}

Result<void> Renderer::AppendEditorBatches(const RenderScene& scene, const GpuScene& gpuScene,
                                           RenderViewResult& result, bool reflectionCapture,
                                           uint32& undrawn) noexcept {
    result.hitProxyBatches.Clear();
    result.selectionBatches.Clear();
    result.editorSelection = false;
    if (reflectionCapture || !result.view.editorView) {
        result.editorHitProxy = false;
        return Result<void>::Success();
    }

    // 반투명 section은 view가 허용할 때만이다(UE bAllowTranslucentPrimitivesInHitProxy — 49.4절).
    const auto append = [&](Span<const uint32> rows, MeshPass pass, Array<InstanceBatch>& out,
                            uint32 hiddenFlags = 0,
                            uint32 skippedSectionStates = 0) noexcept -> Result<void> {
        auto appended = AppendInstanceBatches(
            scene, gpuScene, result.DrawRowsOf(rows), pass, maxInstanceIndices_, *allocator_,
            instanceIndices_, out, false, &instanceCandidates_, InstanceCandidateUnculledGroup,
            nullptr, hiddenFlags, &particles_, skippedSectionStates);
        if (!appended) {
            return Result<void>::Failure(appended.Error());
        }

        undrawn += appended.Value();
        return Result<void>::Success();
    };
    // 지형(45.2.13절 TNR1e)은 이 view의 LOD 블록으로 그린다(BuildTerrain이 view 결과 순으로
    // 잇는다).
    const auto appendTerrain = [&](TerrainEditorBatchKind kind,
                                   Array<InstanceBatch>& out) noexcept -> Result<void> {
        return AppendTerrainEditorBatches(scene.Terrains(), materials_, result.editorTerrain.View(),
                                          result.terrainLods.View(),
                                          static_cast<uint32>(&result - views_.Data()), kind,
                                          result.view.editorAllowSelectTranslucent, out);
    };
    if (result.editorHitProxy) {
        // 지형의 Polyte 메시 대신 editorTerrain의 component를 고른다. 고를 수 없는 행은 아래 두
        // 묶음이 빼서 뒤에 있는 것이 골라진다(UE HitProxy의 IsSelectable).
        editorPickRows_.Clear();
        for (const uint32 row : result.visibleRows) {
            if ((scene.Flags(row) & RenderInstancePolyteOnly) == 0) {
                if (auto pushed = editorPickRows_.TryPushBack(row); !pushed) {
                    return pushed;
                }
            }
        }

        auto rows = SplitListRows(scene, gpuScene, editorPickRows_.View(), PolyteListUse::HitProxy,
                                  true, result);
        if (!rows) {
            return Result<void>::Failure(rows.Error());
        }

        if (auto opaque = append(rows.Value(), MeshPass::HitProxy, result.hitProxyBatches,
                                 RenderInstanceEditorUnpickable);
            !opaque) {
            return opaque;
        }

        if (result.view.editorAllowSelectTranslucent) {
            if (auto translucent = append(rows.Value(), MeshPass::HitProxyTranslucent,
                                          result.hitProxyBatches, RenderInstanceEditorUnpickable);
                !translucent) {
                return translucent;
            }
        }

        if (auto terrain = appendTerrain(TerrainEditorBatchKind::HitProxy, result.hitProxyBatches);
            !terrain) {
            return terrain;
        }
    }

    // 선택 깊이(49.5절)는 보이는 선택·하위 선택 행의 hit proxy 항목 전부다(반투명 포함 — UE
    // bUseSelectionOutline 기본 참).
    editorSelectedRows_.Clear();
    // 색 보정 가시화(51.8.7절 PP5b)는 외곽선을 그리지 않는다.
    const Span<const uint32> outlined =
        result.view.visualizeColorGrading ? Span<const uint32>() : result.visibleRows.View();
    for (const uint32 row : outlined) {
        const uint32 flags = scene.Flags(row);
        if ((flags & (RenderInstanceEditorSelected | RenderInstanceEditorSubdued)) != 0 &&
            (flags & RenderInstancePolyteOnly) == 0) {
            if (auto pushed = editorSelectedRows_.TryPushBack(row); !pushed) {
                return pushed;
            }
        }
    }

    if (!editorSelectedRows_.IsEmpty()) {
        auto rows = SplitListRows(scene, gpuScene, editorSelectedRows_.View(),
                                  PolyteListUse::EditorSelection, true, result);
        if (!rows) {
            return Result<void>::Failure(rows.Error());
        }

        const MeshPass passes[] = {MeshPass::HitProxy, MeshPass::HitProxyTranslucent};
        for (const MeshPass pass : passes) {
            // 강조하지 않는 섹션(49.10절 SP-RN2d)은 외곽선만 빠진다(고르기는 그대로다).
            if (auto appended = append(rows.Value(), pass, result.selectionBatches, 0,
                                       RenderSectionNotOutlined);
                !appended) {
                return appended;
            }
        }

        // UE EditorSelectionDepth는 컬하지 않는다(CM_None).
        for (InstanceBatch& batch : result.selectionBatches) {
            batch.pass = MeshPass::EditorSelection;
            batch.cull = graphics::CullMode::None;
        }
    }

    if (auto terrain = appendTerrain(TerrainEditorBatchKind::Selection, result.selectionBatches);
        !terrain) {
        return terrain;
    }

    result.editorSelection = !result.selectionBatches.IsEmpty() ||
                             result.polyteLists.Has(PolyteListUse::EditorSelection);

    if (result.editorHitProxy || result.editorSelection) {
        MakeEditorViewConstants(result.view, result.constants, result.editorConstants);
    }

    return Result<void>::Success();
}

void Renderer::RetrySkyLightCapture(RenderSceneId scene, SkyLightCaptureRetry reason) noexcept {
    for (UniquePtr<RenderScene>& entry : scenes_) {
        if (entry->Id() == scene) {
            entry->SkySceneCapture().captured = false;
            if (reason == SkyLightCaptureRetry::SkippedMeshes) {
                Log::Info(LogRenderer, "The sky light scene capture is captured again: its views "
                                       "skipped meshes that were not uploaded yet");
            }

            return;
        }
    }
}

void Renderer::RetryReflectionCapture(RenderSceneId scene, uint32 row,
                                      ReflectionCaptureRetry reason) noexcept {
    for (UniquePtr<RenderScene>& entry : scenes_) {
        if (entry->Id() == scene) {
            entry->ReflectionCaptures().MarkNotCaptured(row);
            if (reason == ReflectionCaptureRetry::SkippedMeshes) {
                Log::Info(LogRenderer,
                          "Reflection capture {Row} is captured again: its view skipped meshes "
                          "that were not uploaded yet",
                          row);
            }

            return;
        }
    }
}

void Renderer::ReopenPolyte() noexcept {
    if (!polyte_.IsUnavailable()) {
        return;
    }

    polyte_.MarkAvailable();
    Log::Info(LogRenderer, "Polyte can draw again; the reflection captures and the sky light scene "
                           "captures are captured again");
    for (UniquePtr<RenderScene>& scene : scenes_) {
        scene->SkySceneCapture().captured = false;
        ReflectionCaptureTable& captures = scene->ReflectionCaptures();
        for (uint32 row = 0; row < captures.RowCount(); ++row) {
            captures.MarkNotCaptured(row);
        }
    }
}

Result<void> Renderer::BuildRectLightAtlas(const RenderScene& scene) noexcept {
    const RenderLightTable& lights = scene.Lights();
    rectLightAtlasSources_.Clear();
    rectLightAtlasSlotOfRow_.Clear();
    if (auto sized = rectLightAtlasSlotOfRow_.TryResize(lights.RowCount()); !sized) {
        return sized;
    }

    for (uint32 row = 0; row < lights.RowCount(); ++row) {
        rectLightAtlasSlotOfRow_[row] = RectLightAtlasNoSlot;
        if (!lights.IsRowAlive(row)) {
            continue;
        }

        const RenderLightDesc& desc = lights.Desc(row);
        if (desc.kind != RenderLightKind::Rect || desc.rectSourceTexture.IsNull()) {
            continue;
        }

        RectLightAtlasSource source;
        source.texture = desc.rectSourceTexture;
        source.width = desc.rectSourceTextureSize[0];
        source.height = desc.rectSourceTextureSize[1];
        source.mips = desc.rectSourceTextureMips;
        source.swizzle = desc.rectSourceTextureSwizzle;
        source.contentRevision = desc.rectSourceTextureRevision;
        for (uint32 channel = 0; channel < 4; ++channel) {
            source.scaleOffset[channel] = desc.rectSourceTextureScaleOffset[channel];
        }

        auto slot = AddRectLightAtlasSource(rectLightAtlasSources_, source);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        rectLightAtlasSlotOfRow_[row] = slot.Value();
    }

    if (!BuildRectLightAtlasLayout(rectLightAtlasSources_.View(),
                                   lightAtlases_.rectLightMaxResolution, rectLightAtlas_)) {
        // 배치하지 못하면 texture 없이 그린다(크게 알린다 — 메모리 또는 mip bias 상한).
        if (!rectLightAtlasFailureLogged_) {
            rectLightAtlasFailureLogged_ = true;
            Log::Error(LogRenderer,
                       "Renderer could not lay out {Count} rect light source textures in the "
                       "atlas; those rect lights are drawn without their texture",
                       static_cast<uint64>(rectLightAtlasSources_.Size()));
        }

        for (uint32& slot : rectLightAtlasSlotOfRow_) {
            slot = RectLightAtlasNoSlot;
        }
    }

    return Result<void>::Success();
}

Result<void> Renderer::BuildLightProfileAtlas(const RenderScene& scene) noexcept {
    const RenderLightTable& lights = scene.Lights();
    lightProfileAtlas_.sources.Clear();
    // 광원 함수 slot이 같은 배열의 slice를 나눠 쓰므로 slot보다 작을 수 없다.
    lightProfileAtlas_.resolution =
        math::Max(lightAtlases_.profileResolution, LightFunctionAtlasSlotResolution);
    lightProfileSliceOfRow_.Clear();
    if (auto sized = lightProfileSliceOfRow_.TryResize(lights.RowCount()); !sized) {
        return sized;
    }

    uint32 overflow = 0;
    for (uint32 row = 0; row < lights.RowCount(); ++row) {
        lightProfileSliceOfRow_[row] = LightProfileAtlasNoSlice;
        if (!lights.IsRowAlive(row)) {
            continue;
        }

        // IES는 local 광원만 쓴다(UE — directional은 칸이 없다).
        const RenderLightDesc& desc = lights.Desc(row);
        if (desc.kind == RenderLightKind::Directional || desc.iesTexture.IsNull()) {
            continue;
        }

        auto slice = AddLightProfileAtlasSource(
            lightProfileAtlas_, LightProfileAtlasSource{desc.iesTexture, desc.iesTextureMips},
            lightAtlases_.maxProfiles);
        if (!slice) {
            return Result<void>::Failure(slice.Error());
        }

        overflow += slice.Value() == LightProfileAtlasNoSlice ? 1u : 0u;
        lightProfileSliceOfRow_[row] = slice.Value();
    }

    // 넘친 광원은 IES 없이 그린다(UE도 slice가 모자라면 그 광원은 IES 없음 — 크게 알린다).
    if (overflow > 0 && !lightProfileOverflowReported_) {
        lightProfileOverflowReported_ = true;
        Log::Warning(LogRenderer,
                     "Renderer has more than {Max} IES light profiles; {Count} lights are drawn "
                     "without their profile",
                     lightAtlases_.maxProfiles, overflow);
    }

    return Result<void>::Success();
}

ForwardLightAtlasSlots Renderer::LightAtlasSlots() const noexcept {
    ForwardLightAtlasSlots slots;
    slots.rectAtlas = &rectLightAtlas_;
    slots.rectSlotOfRow = rectLightAtlasSlotOfRow_.View();
    slots.profileAtlas = &lightProfileAtlas_;
    slots.profileSliceOfRow = lightProfileSliceOfRow_.View();
    slots.functionSlotOfRow = lightFunctionSlotOfRow_.View();
    return slots;
}

void Renderer::ReportForwardLightDrops(const ForwardLightRecordDrops& drops) noexcept {
    if (drops.lightFunctions > 0 && !lightFunctionOverLimitReported_) {
        lightFunctionOverLimitReported_ = true;
        Log::Warning(LogRenderer,
                     "Render view light data exceeds the device typed buffer limit of {Limit} "
                     "elements; some lights are drawn without their light function",
                     maxLightGridEntries_);
    }

    if (drops.atmosphereTransmittance > 0 && !atmosphereTransmittanceOverLimitReported_) {
        atmosphereTransmittanceOverLimitReported_ = true;
        Log::Warning(LogRenderer,
                     "Render view light data exceeds the device typed buffer limit of {Limit} "
                     "elements; atmosphere lights use the transmittance at the ground instead of "
                     "the transmittance at each pixel",
                     maxLightGridEntries_);
    }
}

IndirectLightingCaps Renderer::EffectiveIndirectLightingCaps() const noexcept {
    IndirectLightingCaps caps = indirectLightingCaps_;
    caps.radiaEnabled = radia_.Settings().enabled;
    caps.radiaReflectionsEnabled = radia_.Settings().reflection.enabled;
    caps.rayTracedGiEnabled = rayTracedGi_.enabled;
    caps.rayScene = rayScenes_.CanTrace();
    caps.hitMaterials = rayScenes_.HasHitMaterials();
    return caps;
}

Result<void> Renderer::BuildRadiaLighting(const RenderScene& scene) noexcept {
    radiaLighting_.Clear();
    if (radia_.FindScene(scene.Id()) == nullptr) {
        return Result<void>::Success();
    }

    bool overLimit = false;
    const Span<const RenderViewResult> views = Views();
    for (uint32 index = 0; index < views.Size(); ++index) {
        const RenderViewResult& view = views[index];
        if (view.reflectionCapture || view.skyLightCapture || !ViewUsesRadia(view.view)) {
            continue;
        }

        if (radiaLighting_.views.Size() == RadiaLightingMaxViews) {
            overLimit = true;
            break;
        }

        if (auto pushed = radiaLighting_.views.TryPushBack(index); !pushed) {
            return pushed;
        }
    }

    if (overLimit && !radiaViewsOverLimitReported_) {
        radiaViewsOverLimitReported_ = true;
        Log::Warning(LogRenderer,
                     "More than {Limit} views of a scene use Radia; the surface cache is lit "
                     "around the first ones only (reported once)",
                     RadiaLightingMaxViews);
    }

    if (radiaLighting_.views.IsEmpty()) {
        return Result<void>::Success();
    }

    PostRadiaSettings settings[RadiaLightingMaxViews];
    uint32 settingsCount = 0;
    for (const uint32 index : radiaLighting_.views) {
        settings[settingsCount++] = views[index].view.post.radia;
    }

    radiaLighting_.quality = RadiaSceneQualityOf(
        radia_.Settings(), Span<const PostRadiaSettings>(settings, settingsCount));
    const GlobalDistanceFieldLayout layout = MakeGlobalDistanceFieldLayout(
        distanceFields_.Settings().global,
        static_cast<double>(math::Max(settings[0].sceneViewDistance, 1.0f)));
    radiaLighting_.firstClipmapExtent = layout.Extent(0);
    // 끄면 광원 없이 비춘다. 그래도 갱신은 돌아 옛 직접광이 사라진다.
    if (!radia_.Settings().lighting.direct) {
        return Result<void>::Success();
    }

    const RenderViewResult& first = views[radiaLighting_.views[0]];
    if (auto built = BuildRadiaLights(scene.Lights(), LightAtlasSlots(),
                                      first.lights.directional.View(), first.view.cameraLocation,
                                      maxLightGridEntries_, radiaLighting_.lights);
        !built) {
        return built;
    }

    const usize directionalCount = radiaLighting_.lights.count - radiaLighting_.lights.local.Size();
    BuildRadiaShadowGrids(scene.Lights(), first.lights.directional.View().Left(directionalCount),
                          radia_.Settings().lighting, layout.Extent(layout.clipmapCount - 1),
                          radiaLighting_.shadows);
    ReportForwardLightDrops(radiaLighting_.lights.records);
    if (radiaLighting_.lights.dropped > 0 && !radiaLightsOverLimitReported_) {
        radiaLightsOverLimitReported_ = true;
        Log::Warning(LogRenderer,
                     "The surface cache skips {Count} lights over the device typed buffer limit of "
                     "{Limit} elements (reported once)",
                     radiaLighting_.lights.dropped, maxLightGridEntries_);
    }

    return Result<void>::Success();
}

Result<void> Renderer::BuildRayHitLighting(const RenderScene& scene) noexcept {
    for (usize index = 0; index < viewCount_; ++index) {
        RenderViewResult& result = views_[index];
        result.rayHitLights.Clear();
        result.shadesRayHits =
            !result.reflectionCapture && !result.skyLightCapture &&
            (result.view.pathTraced ||
             rayScenes_.ShadesIndirectHits(result.view.indirectLighting, result.view.post.radia));
        if (!result.shadesRayHits) {
            continue;
        }

        RadiaLights& lights = result.rayHitLights;
        const RadiaLightUse use = !result.view.pathTraced ? RadiaLightUse::RayHits
                                  : result.pathTracingVolumes.atmosphere
                                      ? RadiaLightUse::PathTracingInAtmosphere
                                      : RadiaLightUse::PathTracing;
        if (auto built = BuildRadiaLights(
                scene.Lights(), LightAtlasSlots(), result.lights.directional.View(),
                result.view.cameraLocation, maxLightGridEntries_, lights, use);
            !built) {
            return built;
        }

        ReportForwardLightDrops(lights.records);
        if (lights.dropped > 0 && !rayHitLightsOverLimitReported_) {
            rayHitLightsOverLimitReported_ = true;
            Log::Warning(LogRenderer,
                         "Ray hits skip {Count} lights over the device typed buffer limit of "
                         "{Limit} elements (reported once)",
                         lights.dropped, maxLightGridEntries_);
        }
    }

    return Result<void>::Success();
}

Result<void> Renderer::GatherPostMaterials(const ViewDesc& desc,
                                           RenderViewResult& result) noexcept {
    const RenderView& view = result.view;
    if (!view.postProcessing || !view.postMaterialSettings.enabled) {
        return Result<void>::Success();
    }

    if (auto reserved = result.postMaterials.TryReserve(desc.postMaterials.Size()); !reserved) {
        return reserved;
    }

    // 머티리얼마다 처음 한 번만 알린다.
    const auto firstReport = [this](RenderMaterialId id) noexcept {
        for (const RenderMaterialId& earlier : postMaterialReported_) {
            if (earlier == id) {
                return false;
            }
        }

        // 기록하지 못하면 다시 알릴 수 있다(로그가 늘 뿐 값은 같다).
        (void)postMaterialReported_.TryPushBack(id);
        return true;
    };

    for (usize index = 0; index < desc.postMaterials.Size(); ++index) {
        const ViewPostMaterial& entry = desc.postMaterials[index];
        const RenderMaterialId id = entry.material;
        if (id.IsNull()) {
            continue;
        }

        // 아직 준비되지 않은 머티리얼은 이번 프레임에만 뺀다(알리지 않는다).
        const RenderMaterial* material = materials_.Find(id);
        const char* reason = nullptr;
        if (material == nullptr) {
            reason = "the material is not in the renderer";
        } else if (material->verdict == RenderMaterialVerdict::Wait) {
            continue;
        } else if (material->verdict != RenderMaterialVerdict::Draw) {
            reason = "the material cannot be drawn";
        } else if (material->traits.domain != MaterialDomain::PostProcess) {
            reason = "the material domain is not PostProcess";
        } else if (!material->hasPostProcess) {
            reason = "the host did not send its post process settings";
        }

        if (reason != nullptr) {
            if (firstReport(id)) {
                Log::Warning(LogRenderer,
                             "Post process material {Index}:{Generation} is not drawn: {Reason}",
                             id.slot.index, id.slot.generation, reason);
            }

            continue;
        }

        PostMaterialItem item;
        item.material = id;
        item.location = material->postProcess.location;
        item.priority = material->postProcess.priority;
        item.order = static_cast<uint32>(index);
        // 이 view만의 값이면 상수를 따로 평가한다(51.9.7절 PP6d).
        if (!entry.parameterValues.IsEmpty()) {
            const usize offset = result.postMaterialConstants.Size();
            if (auto evaluated = materials_.EvaluateConstants(id, entry.parameterValues,
                                                              result.postMaterialConstants);
                evaluated) {
                item.constantOffset = static_cast<uint32>(offset);
                item.constantCount =
                    static_cast<uint32>(result.postMaterialConstants.Size() - offset);
            } else if (evaluated.Error() == ErrorCode::OutOfMemory) {
                return evaluated;
            } else if (firstReport(id)) {
                Log::Warning(LogRenderer,
                             "Post process material {Index}:{Generation} got {Count} parameter "
                             "values for one view but they do not fit the material ({Error}); it "
                             "is drawn with its own values",
                             id.slot.index, id.slot.generation, entry.parameterValues.Size(),
                             ErrorCodeName(evaluated.Error()));
            }
        }

        if (auto pushed = result.postMaterials.TryPushBack(item); !pushed) {
            return pushed;
        }
    }

    SortPostMaterials(result.postMaterials.View());
    return Result<void>::Success();
}

bool Renderer::FirstLightFunctionReport(RenderMaterialId material) noexcept {
    for (const RenderMaterialId& reported : lightFunctionReported_) {
        if (reported == material) {
            return false;
        }
    }

    // 기록하지 못하면 다시 알릴 수 있다(로그가 늘 뿐 값은 같다).
    (void)lightFunctionReported_.TryPushBack(material);
    return true;
}

Result<void> Renderer::BuildLightFunctionAtlas(const RendererFramePacket& packet,
                                               const RenderScene& scene) noexcept {
    const RenderLightTable& lights = scene.Lights();
    lightFunctionSlots_.Clear();
    lightFunctionCandidates_.Clear();
    lightProfileAtlas_.lightFunctions = 0;
    if (auto sized = lightFunctionSlotOfRow_.TryResize(lights.RowCount()); !sized) {
        return sized;
    }

    for (uint32& slot : lightFunctionSlotOfRow_) {
        slot = LightFunctionNoSlot;
    }

    if (!lightAtlases_.lightFunctions) {
        return Result<void>::Success();
    }

    for (uint32 row = 0; row < lights.RowCount(); ++row) {
        if (!lights.IsRowAlive(row)) {
            continue;
        }

        const RenderLightDesc& desc = lights.Desc(row);
        if (desc.lightFunctionMaterial.IsNull()) {
            continue;
        }

        // 머티리얼을 그릴 수 있어야 한다(UE GetIncompleteMaterialWithFallback·
        // MaterialIsLightFunctionAtlasCompatible — 기다리는 머티리얼은 이번 프레임에 빼고 알리지
        // 않는다).
        const RenderMaterial* material = materials_.Find(desc.lightFunctionMaterial);
        const char* reason = nullptr;
        if (material == nullptr) {
            reason = "the material is not in the renderer";
        } else if (material->verdict == RenderMaterialVerdict::Wait) {
            continue;
        } else if (material->verdict != RenderMaterialVerdict::Draw) {
            reason = "the material cannot be drawn";
        } else if (material->traits.domain != MaterialDomain::LightFunction) {
            reason = "the material domain is not LightFunction";
        } else if (!material->traits.lightFunctionAtlasCompatible) {
            reason = "the material is not compatible with the light function atlas (it reads the "
                     "world position, scene depth or scene textures, or changes texture "
                     "coordinates)";
        }

        if (reason != nullptr) {
            if (FirstLightFunctionReport(desc.lightFunctionMaterial)) {
                Log::Warning(LogRenderer,
                             "Light function material {Index}:{Generation} is not used: {Reason}; "
                             "its lights are drawn without a light function",
                             desc.lightFunctionMaterial.slot.index,
                             desc.lightFunctionMaterial.slot.generation, reason);
            }

            continue;
        }

        // UE: directional은 거리 0, 나머지는 view 원점들과의 최소 거리 제곱이다.
        double distance = 0.0;
        if (desc.kind != RenderLightKind::Directional) {
            distance = NumericLimits<double>::Max();
            for (const ViewDesc& view : packet.views) {
                const Vec3d delta = view.cameraLocation - desc.position;
                const double squared = Dot(delta, delta);
                distance = squared < distance ? squared : distance;
            }
        }

        if (auto pushed = lightFunctionCandidates_.TryPushBack(
                LightFunctionCandidate{row, desc.lightFunctionMaterial, distance});
            !pushed) {
            return pushed;
        }
    }

    const uint32 maxLights = lightAtlases_.maxLightFunctionLights < 0
                                 ? NumericLimits<uint32>::Max()
                                 : static_cast<uint32>(lightAtlases_.maxLightFunctionLights);
    auto overflow =
        AssignLightFunctionSlots(lightFunctionCandidates_.View(), LightFunctionAtlasMaxSlots,
                                 lightFunctionSlots_, lightFunctionSlotOfRow_.View(), maxLights);
    if (!overflow) {
        return Result<void>::Failure(overflow.Error());
    }

    lightProfileAtlas_.lightFunctions = static_cast<uint32>(lightFunctionSlots_.Size());
    // UE도 slot이 모자라면 그 광원은 광원 함수 없음이다(크게 알린다).
    if (overflow.Value() > 0 && !lightFunctionOverflowReported_) {
        lightFunctionOverflowReported_ = true;
        Log::Warning(LogRenderer,
                     "Renderer has more than {Max} light function materials; {Count} lights are "
                     "drawn without their light function",
                     LightFunctionAtlasMaxSlots, overflow.Value());
    }

    return Result<void>::Success();
}

Result<void> Renderer::PlanReflectionCaptures(RenderScene& scene,
                                              Span<const ViewDesc> views) noexcept {
    const RenderSkyLightDesc& sky = scene.Lights().SkyLight();
    ReflectionCaptureTable& table = scene.ReflectionCaptures();
    // 머티리얼을 기다리는 section이 있으면 찍기를 미룬다(UE는 적재가 끝난 장면을 찍는다 — 30.3절
    // RS7b4).
    // 게임 lane이 아직 보내지 않은 인스턴스·지정 cube가 있어도(장면 적재 중) 미룬다.
    // 루트 page가 올라오지 않은 Polyte 메시도 기다린다. 그 전에 찍으면 줄이지 않은 대체 메시를
    // 그린다.
    const uint32 polyteWaiting = WaitingPolyteMeshes();
    const bool sceneReady =
        scene.WaitingSections() == 0 && scene.PendingLoads() == 0 && polyteWaiting == 0;
    ReflectionCapturePlanInputs inputs;
    inputs.skyLightPresent = ReflectionCaptureExcludesSky(sky);
    inputs.skyDistanceThreshold = sky.skyDistanceThreshold;
    inputs.limit = maxReflectionCaptures_;
    inputs.capturesPerFrame = reflectionCapturesPerFrame_;
    inputs.allowCapture = sceneReady;
    inputs.texturesSettling = scene.TexturesSettling();
    inputs.continuous = reflectionCaptureUpdate_.continuous;
    inputs.fadeInSeconds = reflectionCaptureUpdate_.fadeInTime;
    inputs.smoothBlendSeconds = reflectionCaptureUpdate_.smoothBlendTime;
    if (!views.IsEmpty()) {
        inputs.hasViewOrigin = true;
        inputs.viewOrigin = views[0].cameraLocation;
    }

    // 시간은 첫 실시간 view의 실제 프레임 간격이다(53.9절).
    for (const ViewDesc& view : views) {
        if (view.realtimeUpdate) {
            inputs.animate = true;
            inputs.deltaSeconds = view.realDeltaTime;
            break;
        }
    }

    if (auto planned = table.PlanCaptures(inputs, capturePlan_); !planned) {
        return planned;
    }

    // 찍을 것이 없으면 장면이 적재 중이어도 적지 않는다. 큰 월드에서는 메시가 계속 드나든다.
    const bool sceneWaits = capturePlan_.waitingForScene != 0;
    if (sceneWaits && !capturesDeferredReported_) {
        Log::Info(LogRenderer,
                  "{Count} reflection captures wait for the scene to load: {Sections} sections "
                  "wait for materials, {Loads} instances or cubemaps and {Polyte} Polyte meshes "
                  "are still loading",
                  capturePlan_.waitingForScene, scene.WaitingSections(), scene.PendingLoads(),
                  polyteWaiting);
    }

    // 텍스처를 기다리는 동안 장면이 다시 적재해도 같은 줄을 되풀이하지 않는다.
    capturesDeferredReported_ =
        sceneWaits || (capturesDeferredReported_ && capturePlan_.waitingForTextures != 0);
    if (capturePlan_.textureWaitStarted) {
        Log::Info(LogRenderer,
                  "{Count} reflection captures wait for their first picture until the textures "
                  "have sharpened",
                  capturePlan_.waitingForTextures);
    }

    ReflectionCaptureFrame& out = reflectionCaptures_;
    out.shadingDescs.Clear();
    out.shadingSlots.Clear();
    out.jobs.Clear();
    out.slotCount = capturePlan_.slotCount;
    out.resolution = reflectionCaptureResolution_;
    out.skyLightPresent = ReflectionCaptureExcludesSky(sky);
    out.skyDistanceThreshold = sky.skyDistanceThreshold;
    if (!out.shadingDescs.TryEnsureCapacity(capturePlan_.shadingRows.Size()) ||
        !out.shadingSlots.TryEnsureCapacity(capturePlan_.shadingRows.Size()) ||
        !out.jobs.TryEnsureCapacity(capturePlan_.captures.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const uint32 row : capturePlan_.shadingRows) {
        (void)out.shadingDescs.TryPushBack(table.Desc(row));
        (void)out.shadingSlots.TryPushBack(table.SlotUse(row));
    }

    for (const ReflectionCaptureJob& job : capturePlan_.captures) {
        const RenderReflectionCaptureDesc& desc = table.Desc(job.row);
        ReflectionCaptureFrameJob frameJob;
        frameJob.row = job.row;
        frameJob.slot = job.slot;
        frameJob.capturePosition = desc.position + desc.captureOffset;
        frameJob.specified = desc.source == RenderReflectionCaptureSource::SpecifiedCubemap;
        frameJob.cubemap = desc.cubemap;
        frameJob.cubemapMips = desc.cubemapMips;
        frameJob.sourceCubemapAngle = desc.sourceCubemapAngle;
        if (desc.runtimeCapture) {
            frameJob.skyLightScale = desc.runtimeSkyLightScale;
            frameJob.maxViewDistance = desc.maxViewDistance;
            frameJob.finiteFarPlane = desc.finiteFarPlane;
        }

        (void)out.jobs.TryPushBack(frameJob);
    }

    // 찍는 프레임은 드물다(장면에 들어오거나 바뀔 때) — 진단용 Info다.
    if (!out.jobs.IsEmpty()) {
        Log::Info(LogRenderer,
                  "Render scene captures {Count} reflection captures this frame ({Shaded} shaded, "
                  "cube {Resolution})",
                  static_cast<uint32>(out.jobs.Size()),
                  static_cast<uint32>(out.shadingDescs.Size()), out.resolution);
    }

    if (capturePlan_.dropped != lastCapturesDropped_) {
        lastCapturesDropped_ = capturePlan_.dropped;
        if (capturePlan_.dropped > 0) {
            Log::Warning(LogRenderer,
                         "Render scene has {Count} reflection captures over the limit of {Limit}; "
                         "the latest registered ones are not shaded",
                         capturePlan_.dropped, maxReflectionCaptures_);
        }
    }

    return Result<void>::Success();
}

Result<void> Renderer::AddSkyLightCaptureViews(const RenderScene& scene, const GpuScene& gpuScene,
                                               uint64 frame, RenderPath path,
                                               uint32& undrawn) noexcept {
    skyLight_.firstCaptureView = static_cast<uint32>(viewCount_);
    if (!skyLight_.captureViews) {
        return Result<void>::Success();
    }

    const double nearPlane = skyLight_.captureNearPlane;
    const int32 size = static_cast<int32>(skyLight_.resolution);
    for (uint32 face = 0; face < ReflectionCaptureFaceCount; ++face) {
        // UE CaptureSceneIntoScratchCubemap(bCapturingForSkyLight) view다: 반사 capture view와
        // 같고(fully-rough·노출 1) near가 문턱 거리다.
        ViewDesc desc;
        desc.id = ViewId{SlotHandle{RenderIdIndexLimit + face, 1}};
        desc.cameraLocation = skyLight_.desc.capturePosition;
        desc.horizontalFov = math::HalfPi<double>;
        desc.nearPlane = nearPlane;
        desc.renderSize = IntVec2(size, size);
        desc.bufferSize = IntVec2(size, size);
        desc.outputSize = IntVec2(size, size);
        // 장면 capture는 1, 하늘 메시 실시간 capture는 2⁻⁴다(53.2절 — 대기 capture와 같은 배율).
        desc.preExposure = skyLight_.exposure;
        // 하늘 메시에는 Polyte가 없다.
        desc.renderPath = skyLight_.skyMeshes ? RenderPath::ForwardPlus : path;
        desc.subsurfaceEnable = false;
        desc.post.antiAliasing = AntiAliasingMethod::None;
        desc.subsurfaceTransmittanceDistance = captureSubsurfaceTransmittanceDistance_;
        auto made = MakeRenderView(desc, ReflectionCaptureFaceRotation(face));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto added = AddViewResult(scene, gpuScene, frame, made.Value(), true, made.Value(),
                                       skyLight_.skyMeshes ? ViewCaptureKind::SkyMeshes
                                                           : ViewCaptureKind::Reflection,
                                       undrawn);
            !added) {
            return added;
        }

        RenderViewResult& result = views_[viewCount_ - 1];
        result.reflectionCapture = true;
        result.skyLightCapture = true;
        result.captureJob = 0;
        result.captureFace = face;
        result.occlusionFromHistory = false;
    }

    return Result<void>::Success();
}

Result<void> Renderer::AddReflectionCaptureViews(const RenderScene& scene, const GpuScene& gpuScene,
                                                 uint64 frame, RenderPath path,
                                                 uint32& undrawn) noexcept {
    const int32 size = static_cast<int32>(reflectionCaptureResolution_);
    for (uint32 jobIndex = 0; jobIndex < reflectionCaptures_.jobs.Size(); ++jobIndex) {
        ReflectionCaptureFrameJob& job = reflectionCaptures_.jobs[jobIndex];
        job.firstView = static_cast<uint32>(viewCount_);
        if (job.specified) {
            // 지정 cube는 장면을 찍지 않는다(30.3절 RS7b5c).
            continue;
        }

        for (uint32 face = 0; face < ReflectionCaptureFaceCount; ++face) {
            // UE CaptureSceneIntoScratchCubemap view(90° 정사각, near 5 cm, 후처리 없음, 노출 1)다.
            ViewDesc desc;
            desc.id = ViewId{SlotHandle{RenderIdIndexLimit + ReflectionCaptureFaceCount +
                                            jobIndex * ReflectionCaptureFaceCount + face,
                                        1}};
            desc.cameraLocation = job.capturePosition;
            desc.horizontalFov = math::HalfPi<double>;
            desc.nearPlane = ReflectionCaptureNearPlane;
            desc.maxViewDistance = job.maxViewDistance;
            desc.finiteFarPlane = job.finiteFarPlane;
            desc.renderSize = IntVec2(size, size);
            desc.bufferSize = IntVec2(size, size);
            desc.outputSize = IntVec2(size, size);
            desc.preExposure = 1.0f;
            desc.renderPath = path;
            // Forward+로 찍은 캡처와 같도록 화면 공간 산란을 하지 않는다.
            desc.subsurfaceEnable = false;
            desc.post.antiAliasing = AntiAliasingMethod::None;
            desc.subsurfaceTransmittanceDistance = captureSubsurfaceTransmittanceDistance_;
            auto made = MakeRenderView(desc, ReflectionCaptureFaceRotation(face));
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            if (auto added = AddViewResult(scene, gpuScene, frame, made.Value(), true, made.Value(),
                                           ViewCaptureKind::Reflection, undrawn);
                !added) {
                return added;
            }

            RenderViewResult& result = views_[viewCount_ - 1];
            result.reflectionCapture = true;
            result.skyLightCapture = false;
            result.captureJob = jobIndex;
            result.captureFace = face;
            result.occlusionFromHistory = false;
        }
    }

    return Result<void>::Success();
}

void Renderer::CountCaptureTriangles(usize firstView) noexcept {
    uint64 triangles = 0;
    for (usize index = firstView; index < viewCount_; ++index) {
        triangles += CountBatchTriangles(views_[index].baseBatches.View(), meshes_);
    }

    reflectionCaptures_.meshTriangles = triangles;
    if (viewCount_ == firstView) {
        return;
    }

    const bool tooMany = triangles > ReflectionCaptureTriangleLimit;
    if (tooMany && !captureTrianglesReported_) {
        constexpr uint64 Million = 1'000'000;
        Log::Warning(LogRenderer,
                     "Captures draw up to {Count} million triangles of ordinary meshes this frame "
                     "({Views} faces, "
                     "limit {Limit} million); the GPU may take seconds or be reset. Use Polyte, "
                     "simpler fallback "
                     "meshes or a shorter draw distance (reported once)",
                     triangles / Million, static_cast<uint32>(viewCount_ - firstView),
                     ReflectionCaptureTriangleLimit / Million);
    }

    captureTrianglesReported_ = tooMany;
}

void Renderer::PruneHistory(const RenderScene& scene) noexcept {
    // 마지막으로 온 뒤 장면 적용이 ViewHistoryIdleFrames번을 넘으면(IdleFrames + 1번째 적용에서)
    // 버린다 (순서 유지).
    const uint64 sceneFrame = scene.ApplyCount();
    usize kept = 0;
    for (usize index = 0; index < history_.Size(); ++index) {
        const ViewHistoryEntry& entry = history_[index];
        const bool expired =
            entry.scene == scene.Id() && sceneFrame - entry.sceneFrame > ViewHistoryIdleFrames();
        if (!expired) {
            history_[kept++] = history_[index];
        }
    }

    (void)history_.TryResize(kept);
}

} // namespace rocks::render
