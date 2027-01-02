#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Base/Compiler.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Time/GameClock.h>
#include <Engine/Engine.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Material/EngineMaterialIds.h>
#include <StaticLightingWorld/LightBakeInstanceQuery.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/ComponentValueChecks.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LightComponentBase.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <AnimationRuntime/SkinningMatrix.h>
#include <Platform/Memory.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/SplineMeshRenderDesc.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Meshes/SceneMesh.h>
#include <WorldIntegration/Rendering/RenderClothUpdateBuild.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneEngineSubsystem.h>
#include <WorldIntegration/Rendering/VirtualTextureReferences.h>

#include "IdleMovableCommands.h"
#include "RenderLightReader.h"
#include "RenderMaterialHoldList.h"
#include "ShadowSettings.h"

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::RenderSceneSubsystem)

namespace rocks {

namespace {

// component와 렌더 데이터의 가상 그림자 캐시 방식은 같은 순서다(VirtualShadows 13.3절).
static_assert(static_cast<uint32>(ShadowCacheBehavior::Static) ==
                  static_cast<uint32>(render::RenderShadowCacheBehavior::Static),
              "ShadowCacheBehavior must match RenderShadowCacheBehavior");

// component와 렌더 데이터의 스텐실 쓰기 방식은 같은 순서다(Renderer 51.9.5절 PP6b).
static_assert(static_cast<uint32>(RendererStencilMask::Default) ==
                      static_cast<uint32>(render::RenderStencilMask::Default) &&
                  static_cast<uint32>(RendererStencilMask::Mask255) ==
                      static_cast<uint32>(render::RenderStencilMask::Mask255) &&
                  static_cast<uint32>(RendererStencilMask::Mask1) ==
                      static_cast<uint32>(render::RenderStencilMask::Mask1) &&
                  static_cast<uint32>(RendererStencilMask::Mask128) ==
                      static_cast<uint32>(render::RenderStencilMask::Mask128),
              "RendererStencilMask and RenderStencilMask must have the same order");

// component와 렌더 데이터의 가상 텍스처 주 pass 종류도 같은 순서다(VirtualTexture 8.2절).
static_assert(
    static_cast<uint32>(VirtualTextureMainPass::Never) ==
            static_cast<uint32>(render::RenderVirtualTextureMainPass::Never) &&
        static_cast<uint32>(VirtualTextureMainPass::FromVirtualTexture) ==
            static_cast<uint32>(render::RenderVirtualTextureMainPass::FromVirtualTexture) &&
        static_cast<uint32>(VirtualTextureMainPass::Always) ==
            static_cast<uint32>(render::RenderVirtualTextureMainPass::Always),
    "VirtualTextureMainPass and RenderVirtualTextureMainPass must have the same order");
static_assert(PrimitiveComponent::MaxVirtualTextures ==
              render::RenderMaxVirtualTexturesPerInstance);

inline constexpr LogCategory LogRenderScene{"WorldIntegration.RenderScene"};

template <class T>
Result<Span<const T>> CopyToArena(FrameArena& arena, Span<const T> source) noexcept {
    if (source.IsEmpty()) {
        return Result<Span<const T>>::Success(Span<const T>{});
    }

    auto copied = arena.TryNewArray<T>(source.Size());
    if (!copied) {
        return Result<Span<const T>>::Failure(copied.Error());
    }

    for (usize index = 0; index < source.Size(); ++index) {
        copied.Value()[index] = source[index];
    }

    return Result<Span<const T>>::Success(Span<const T>(copied.Value().Data(), source.Size()));
}

// component의 가상 텍스처 값을 렌더 데이터로 옮긴다. 그릴 항목이 없으면 목록이 비어 있다. 손으로
// 고친 파일의 값은 setter를 지나지 않았을 수 있어 범위로 자른다. 자르지 않으면 렌더러가 물체를
// 통째로 거부한다.
Result<render::RenderPrimitiveVirtualTextureDesc>
BuildVirtualTextureDesc(FrameArena& arena, const PrimitiveComponent& component) noexcept {
    using Built = Result<render::RenderPrimitiveVirtualTextureDesc>;
    render::RenderPrimitiveVirtualTextureDesc desc;
    auto textures = CopyToArena(arena, CollectVirtualTextures(component.VirtualTextures()).View());
    if (!textures) {
        return Built::Failure(textures.Error());
    }

    desc.textures = textures.Value();
    if (desc.textures.IsEmpty()) {
        return Built::Success(desc);
    }

    desc.lodBias = static_cast<int8>(math::Clamp(component.VirtualTextureLodBias(),
                                                 PrimitiveComponent::MinVirtualTextureLodBias,
                                                 PrimitiveComponent::MaxVirtualTextureLodBias));
    desc.cullMips = static_cast<uint8>(math::Clamp(component.VirtualTextureCullMips(), 0,
                                                   PrimitiveComponent::MaxVirtualTextureCullMips));
    desc.minCoverage =
        static_cast<uint8>(math::Clamp(component.VirtualTextureMinCoverage(), 0,
                                       PrimitiveComponent::MaxVirtualTextureMinCoverage));
    desc.mainPass =
        static_cast<render::RenderVirtualTextureMainPass>(component.VirtualTextureMainPass());
    desc.castHiddenShadow = component.CastsHiddenShadow();
    return Built::Success(desc);
}

// 대기 중인 행에서 끄는 플래그다. 화면, 그림자, 광선, 간접 조명이 이것으로 그릴지를 정한다.
constexpr uint32 StandbyClearedFlags = render::RenderInstanceVisible |
                                       render::RenderInstanceCastShadow |
                                       render::RenderInstanceCastVolumetricTranslucentShadow |
                                       render::RenderInstanceIndirectWhileHidden;

// 메시와 입자 행이 함께 쓰는 PrimitiveComponent 행 값이다(Plume 10.18.3절). distances에는 그리기
// 거리·투명 정렬을 채운다. 정적 조명 플래그와 메시 몫(WPO·뒷면·거리장 bias)은 부르는 쪽이 더한다.
// 인스턴스 플래그(Renderer 26.3·26.7절)의 setter는 render state를 다시 만든다.
void ReadPrimitiveRowValues(const PrimitiveComponent& component, Mat4d& matrix, Vec3d& location,
                            Color& wireframeColor, render::RenderCustomDepthDesc& customDepth,
                            render::RenderInstanceDesc& distances, uint32& flags) noexcept {
    matrix = component.WorldMatrix();
    location = component.ActorLocationForSceneProxy();
    // 편집 Wireframe 색(Renderer 42.5c절 RN6c — UE 프록시 WireframeColor)이다.
    wireframeColor = component.WireframeColorForSceneProxy();
    distances.maxDrawDistance = component.EffectiveMaxDrawDistance();
    distances.minDrawDistance = component.MinDrawDistance();
    // 투명 정렬(UE TranslucencySortPriority·TranslucencySortDistanceOffset)이다. setter가 render
    // state를 다시 만들어 늘 추가로 실린다.
    distances.translucencySortPriority = component.TranslucencySortPriority();
    distances.translucencySortDistanceOffset = component.TranslucencySortDistanceOffset();
    // 가상 그림자의 캐시 방식(VirtualShadows 13.3절)이다. setter가 render state를 다시 만든다.
    distances.shadowCacheBehavior =
        static_cast<render::RenderShadowCacheBehavior>(component.ShadowCacheBehavior());
    // custom depth(Renderer 51.9.5절 PP6b)다.
    customDepth.enabled = component.RendersCustomDepth();
    customDepth.stencilValue = static_cast<uint8>(component.CustomDepthStencilValue());
    customDepth.stencilMask =
        static_cast<render::RenderStencilMask>(component.CustomDepthStencilWriteMask());
    // 동적 그림자 caster는 UE 프록시처럼 castShadow && castDynamicShadow이고 숨었으면
    // castHiddenShadow일 때만이다(숨은 caster는 Visible 없이 그림자만 그린다).
    const bool visible = component.IsVisible();
    if (visible) {
        flags |= render::RenderInstanceVisible;
    }

    if (component.CastsShadow() && component.CastsDynamicShadow() &&
        (visible || component.CastsHiddenShadow())) {
        flags |= render::RenderInstanceCastShadow;
    }

    if (component.Mobility() == ComponentMobility::Movable) {
        flags |= render::RenderInstanceMovable;
    }

    // decal 수신(Renderer 30.5절 RS7d0 — UE bReceivesDecals, 기본 받음)이다.
    if (!component.ReceivesDecals()) {
        flags |= render::RenderInstanceNoDecals;
    }

    // contact shadow 시전(Renderer 34.2절 RS10e1 — UE bCastContactShadow, 기본 참)이다.
    if (!component.CastsContactShadow()) {
        flags |= render::RenderInstanceNoContactShadow;
    }

    // holdout(Renderer 46.5절 HO2 — UE bHoldout, 기본 끔)이다.
    if (component.IsHoldout()) {
        flags |= render::RenderInstanceAlphaHoldout;
    }

    // 볼륨 반투명 그림자 시전(Renderer 52.12절 TLV6c — UE PrimitiveSceneProxy.cpp:363
    // bCastDynamicShadow ∧ CastShadow ∧ bCastVolumetricTranslucentShadow)이다.
    if (component.CastsShadow() && component.CastsDynamicShadow() &&
        component.CastsVolumetricTranslucentShadow()) {
        flags |= render::RenderInstanceCastVolumetricTranslucentShadow;
    }

    if (!component.IsSelectable()) {
        flags |= render::RenderInstanceEditorUnpickable;
    }

    // 주 pass·반사 capture·실시간 하늘 capture 표시(Renderer 53.2절 FU2 — 기본 참)다.
    if (!component.RendersInMainPass()) {
        flags |= render::RenderInstanceNoMainPass;
    }

    if (!component.IsVisibleInReflectionCaptures()) {
        flags |= render::RenderInstanceNoReflectionCapture;
    }

    if (!component.IsVisibleInRealTimeSkyCaptures()) {
        flags |= render::RenderInstanceNoRealTimeSkyCapture;
    }

    if (!component.IsVisibleInRayTracing()) {
        flags |= render::RenderInstanceNoRayTracing;
    }

    // 양면 시전·물체별 그림자·자기 전용 그림자(Renderer 53.3절 FU3 — 기본 끔)다.
    if (component.CastsShadowAsTwoSided()) {
        flags |= render::RenderInstanceCastShadowTwoSided;
    }

    if (component.CastsInsetShadow()) {
        flags |= render::RenderInstanceCastInsetShadow;
    }

    if (component.IsSelfShadowOnly()) {
        flags |= render::RenderInstanceSelfShadowOnly;
    }

    // 거리장 장면·동적 간접 조명(Renderer 37.5b절 RD2a — 앞 둘은 기본 참)이다.
    if (!component.AffectsDistanceFieldLighting()) {
        flags |= render::RenderInstanceNoDistanceField;
    }

    if (!component.AffectsDynamicIndirectLighting()) {
        flags |= render::RenderInstanceNoDynamicIndirect;
    }

    if (component.AffectsIndirectLightingWhileHidden()) {
        flags |= render::RenderInstanceIndirectWhileHidden;
    }

    if (component.IsEmissiveLightSource()) {
        flags |= render::RenderInstanceEmissiveLightSource;
    }
}

bool SameSections(Span<const uint32> left, Span<const uint32> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

RenderSceneSubsystem::RenderSceneSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), renderTargets_(allocator),
      runtimeMaterials_(allocator, &renderTargets_.Store()), postProcessAssets_(allocator),
      staticLighting_(allocator), parameterCollections_(allocator), primitives_(allocator),
      clothScratch_(allocator), freePrimitives_(allocator), heldInstances_(allocator),
      releasedMeshes_(allocator), releasedMaterials_(allocator), releasedTextures_(allocator),
      releasedParticleMaterials_(allocator), particleRows_(allocator),
      instanceGenerations_(allocator), instancePrimitives_(allocator), freeInstances_(allocator),
      removes_(allocator), sparseVolumeTextureRequests_(allocator), streamingViews_(allocator),
      lodViews_(allocator), lodViewIds_(allocator), lodViewsKept_(allocator),
      textureViewpoints_(allocator), measuredMeshes_(allocator), textureUses_(allocator),
      meshLods_(allocator), lodPreloads_(allocator), polyteBlockers_(allocator),
      lodMembers_(allocator), lights_(allocator), freeLights_(allocator),
      lightIdGenerations_(allocator), freeLightIds_(allocator), lightRemoves_(allocator),
      captureRemoves_(allocator), localFogVolumeRemoves_(allocator),
      heterogeneousVolumeRemoves_(allocator), visualizers_(allocator), freeVisualizers_(allocator),
      visualizerLines_(allocator), visualizerForegroundLines_(allocator),
      visualizerPoints_(allocator), visualizerTriangles_(allocator), visualizerSprites_(allocator),
      visualizerShapeLines_(allocator), visualizerPickFrames_(allocator),
      visualizerBuiltComponents_(allocator), editorSelections_(allocator),
      editorOutlines_(allocator), editorSections_(allocator), stationaryLightOverlap_(allocator),
      lightmapTexels_(allocator), terrainTextures_(allocator), terrainTextureRetires_(allocator),
      terrains_(allocator), freeTerrains_(allocator), terrainRemoves_(allocator),
      terrainEditorDisplays_(allocator), terrainPolyteLinks_(allocator),
      terrainGrassMaps_(allocator), surfaceMaterialTraces_(allocator),
      virtualTextureVolumes_(allocator), virtualTextureVolumeComponents_(allocator),
      instanceLods_(allocator), indirectMeshes_(allocator), decalRemoves_(allocator) {
}

RenderSceneSubsystem::~RenderSceneSubsystem() noexcept = default;

WorldSubsystemType RenderSceneSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<RenderSceneSubsystem>();
    type.name = "RenderScene";
    type.shouldCreate = &WorldSubsystemWithPreview;
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<RenderSceneSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> RenderSceneSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    // 광원 컴포넌트의 접점이다(24.3절 — 연결이 없으면 AddLight가 null handle).
    if (auto set = world.SetRenderLightScene(this); !set) {
        world_ = nullptr;
        return set;
    }

    // 시각화 컴포넌트의 접점이다(39.5e절 RS13d2c — 연결이 없으면 AddVisualizer가 null handle).
    if (auto set = world.SetRenderVisualizerScene(this); !set) {
        ClearWorldScenes(world);
        return set;
    }

    // 지형의 접점이다(Renderer 45.2.1절 TNR1 — 연결이 없으면 추가가 null handle).
    if (auto set = world.SetRenderTerrainScene(this); !set) {
        ClearWorldScenes(world);
        return set;
    }

    // 런타임 머티리얼의 접점이다(지형 14.4.2절 TNR1c2 — 연결이 없어도 값을 받는다).
    if (auto set = world.SetRenderMaterialScene(&runtimeMaterialScene_); !set) {
        ClearWorldScenes(world);
        return set;
    }

    // 엔진 연결은 Initialize에서만 찾을 수 있다(조회 창 — Deinitialize에서는 닫혀 있다).
    if (auto* engine = GetEngineSubsystem<RenderSceneEngineSubsystem>(world)) {
        if (auto attached = AttachConnection(engine->Connection()); !attached) {
            ClearWorldScenes(world);
            return attached;
        }
    }

    detail::BindIdleMovableCommands(world, commandTarget_);
    return Result<void>::Success();
}

void RenderSceneSubsystem::Deinitialize(World& world) noexcept {
    detail::UnbindIdleMovableCommands(commandTarget_);
    // World를 닫는 중이라 남은 그리기의 done을 부르지 않는다.
    renderTargets_.Drawing().Detach(false);
    (void)AttachConnection(nullptr);
    if (materialHolds_) {
        // 남은 핸들은 이제 빈다.
        materialHolds_->Close();
        materialHolds_.Reset();
    }

    ClearWorldScenes(world);
}

void RenderSceneSubsystem::ClearWorldScenes(World& world) noexcept {
    // 다른 쪽이 꽂은 접점은 떼지 않는다(꽂기에 실패한 Initialize가 부를 수 있다).
    if (world.GetRenderLightScene() == static_cast<RenderLightScene*>(this)) {
        (void)world.SetRenderLightScene(nullptr);
    }

    if (world.GetRenderVisualizerScene() == static_cast<RenderVisualizerScene*>(this)) {
        (void)world.SetRenderVisualizerScene(nullptr);
    }

    if (world.GetRenderTerrainScene() == static_cast<RenderTerrainScene*>(this)) {
        (void)world.SetRenderTerrainScene(nullptr);
    }

    if (world.GetRenderMaterialScene() == &runtimeMaterialScene_) {
        (void)world.SetRenderMaterialScene(nullptr);
    }

    world_ = nullptr;
}

AssetId RenderSceneSubsystem::LoggedMaterialAsset(const SceneMaterialRef& material) const noexcept {
    return material.IsRuntime() ? runtimeMaterialScene_.RuntimeMaterialParent(material.runtime)
                                : material.asset;
}

Result<void> RenderSceneSubsystem::AttachConnection(RenderSceneConnection* connection) noexcept {
    if (connection == connection_) {
        return Result<void>::Success();
    }

    if (connection_ != nullptr) {
        // 남은 프리미티브의 사용을 놓고 연결에서 뗀다(장면 제거는 연결이 다음 프레임에 알린다).
        for (uint32 index = 0; index < static_cast<uint32>(primitives_.Size()); ++index) {
            Primitive& primitive = primitives_[index];
            if (primitive.state != PrimitiveState::Free) {
                ReleaseUses(primitive);
                ReleaseInstanceLods(primitive);
                ReleaseParticleRow(index);
                ReleaseIndirectMesh(primitive);
                primitive.state = PrimitiveState::Free;
            }
        }

        particleRows_.Clear();

        ClearMeshLods();
        // 다음 연결은 자기 view로 고른다.
        ClearLodViews();
        streamingViews_.Clear();
        // 다음 연결의 텍스처는 처음부터 다시 기다린다.
        textureSettleFrames_ = 0;
        texturesSettling_ = false;
        textureWaitEnded_ = false;
        FlushReleasedUses();
        heldInstances_.Clear();
        removes_.Clear();
        removesInFlight_ = 0;
        ClearTerrain();
        surfaceMaterialTraces_.FinishAll(ErrorCode::NotReady);
        virtualTextureVolumes_.Clear();
        ClearLights();
        ReleaseVisualizers();
        if (world_ != nullptr) {
            postProcessAssets_.Clear(*world_, *connection_);
        }

        staticLighting_.Clear(world_, *connection_);
        renderTargets_.Drawing().Detach(true);
        if (materialHolds_) {
            materialHolds_->Detach(*connection_);
        }

        connection_->RemoveWorld(*this);
        connection_ = nullptr;
        changedRuntimeMaterials_ = nullptr;
        // 번호는 연결과 기록자마다 따로 센다. 모두 처음부터 다시 적는다.
        pageSettingsSeen_ = 0;
        pageSharperSeen_ = 0;
        renderTargets_.Detach();
        // 삽입 텍스처가 모두 사라졌다 — 그것을 가리키던 값도 지운다(지형 14.4.2절).
        runtimeMaterials_.DropLaneTextures();
    }

    if (connection == nullptr) {
        return Result<void>::Success();
    }

    // 다시 표시할 컴포넌트는 붙이기 전에 모은다(할당에 실패하면 붙지 않은 채로 끝난다).
    Array<ObjectHandle> components(allocator_);
    if (auto collected = CollectWorldComponents(components); !collected) {
        Log::Error(LogRenderScene,
                   "The render connection was not attached: the registered components could not be "
                   "listed ({Error})",
                   ErrorCodeName(collected.Error()));
        return collected;
    }

    if (TextureRenderCache* textures = connection->RenderTargetCache()) {
        if (auto attached = renderTargets_.Attach(*textures); !attached) {
            Log::Error(LogRenderScene,
                       "The render connection was not attached: its render targets could not be "
                       "used ({Error})",
                       ErrorCodeName(attached.Error()));
            return attached;
        }
    }

    auto added = connection->AddWorld(*this);
    if (!added) {
        renderTargets_.Detach();
        return Result<void>::Failure(added.Error());
    }

    connection_ = connection;
    if (materialHolds_) {
        materialHolds_->Attach();
    }

    renderTargets_.Drawing().Attach(*connection, runtimeMaterials_, world_);
    ++connectionSerial_;
    scene_ = added.Value();
    defaultSent_ = false;
    defaultInFlight_ = false;
    // 새 장면에는 컬렉션 값이 없다.
    parameterCollections_.Clear();
    // 월드가 연결보다 먼저 생겼으면(호스트가 lane을 엔진 초기화 뒤에 연다) 이미 등록된 컴포넌트는
    // 장면 없이 Render 상태를 가졌다(정적 메시·광원·안개·대기 — 모든 Render 상태 컴포넌트) — 다시
    // 만들게 표시한다(다음 PreRender, Render 상태가 없는 컴포넌트는 표시가 무동작이다).
    for (const ObjectHandle handle : components) {
        auto marked = world_->With<Component>(handle, [](Component& component) noexcept {
            Result<void> render = component.MarkSystemStateDirty(SystemStateKind::Render);
            Result<void> sprite = component.MarkSystemStateDirty(SystemStateKind::EditorSprite);
            return render ? Move(sprite) : Move(render);
        });
        // 이미 사라진 컴포넌트는 다시 만들 것이 없다. 표시 목록 할당 실패만 알린다.
        if (!marked && marked.Error() == ErrorCode::OutOfMemory) {
            Log::Error(LogRenderScene,
                       "Component (slot {Slot}) could not be marked for the new render connection "
                       "({Error})",
                       handle.slot, ErrorCodeName(marked.Error()));
        }
    }

    return Result<void>::Success();
}

Result<void> RenderSceneSubsystem::CollectWorldComponents(Array<ObjectHandle>& out) noexcept {
    out.Clear();
    if (world_ == nullptr) {
        return Result<void>::Success();
    }

    // 끌어 놓기의 미리보기도 그리는 대상이다(RocksStrata 42.10절 6).
    Result<void> collected = Result<void>::Success();
    world_->ForEachActorWithPreviews([&](ObjectHandle actor) noexcept {
        if (!collected) {
            return;
        }

        // 파괴된 Actor는 컴포넌트가 없다(순회 중 레코드만 남을 수 있다).
        const auto count = world_->GetComponents(actor, Span<ObjectHandle>());
        if (!count || count.Value() == 0) {
            return;
        }

        const usize first = out.Size();
        const usize total = first + count.Value();
        if (auto reserved = out.TryEnsureCapacity(total); !reserved) {
            collected = Move(reserved);
            return;
        }

        (void)out.TryResize(total);
        (void)world_->GetComponents(actor, Span<ObjectHandle>(out.Data() + first, count.Value()));
    });
    return collected;
}

Result<RenderPrimitiveId> RenderSceneSubsystem::AddPrimitive(ObjectHandle component) noexcept {
    if (connection_ == nullptr) {
        return Result<RenderPrimitiveId>::Success(RenderPrimitiveId{});
    }

    auto allocated = AllocatePrimitive(component, InstanceKindOf(component));
    if (!allocated) {
        return Result<RenderPrimitiveId>::Failure(allocated.Error());
    }

    const uint32 index = allocated.Value();
    // 같은 메시로 다시 들어왔으면 놓았던 인스턴스를 새 것이 준비될 때까지 그린다. 다른 메시면 옛
    // 메시를 남기지 않는다(다음 Prepare가 뺀다).
    if (const uint32* held = heldInstances_.Find(component);
        held != nullptr && primitives_[*held].mesh.asset == MeshAssetOf(component)) {
        primitives_[index].predecessor = *held;
        (void)heldInstances_.Erase(component);
    }

    return Result<RenderPrimitiveId>::Success(
        RenderPrimitiveId{SlotHandle{index, primitives_[index].generation}});
}

render::RenderInstanceKind
RenderSceneSubsystem::InstanceKindOf(ObjectHandle component) const noexcept {
    if (world_ == nullptr) {
        return render::RenderInstanceKind::StaticMesh;
    }

    if (world_->With<SkinnedMeshComponent>(component, [](SkinnedMeshComponent&) noexcept {})) {
        return render::RenderInstanceKind::SkinnedMesh;
    }

    if (world_->With<InstancedStaticMeshComponent>(component,
                                                   [](InstancedStaticMeshComponent&) noexcept {})) {
        return render::RenderInstanceKind::InstancedStaticMesh;
    }

    if (world_->With<SplineMeshComponent>(component, [](SplineMeshComponent&) noexcept {})) {
        return render::RenderInstanceKind::SplineMesh;
    }

    return render::RenderInstanceKind::StaticMesh;
}

Result<uint32> RenderSceneSubsystem::AllocatePrimitive(ObjectHandle component,
                                                       render::RenderInstanceKind kind) noexcept {
    uint32 index = 0;
    if (!freePrimitives_.IsEmpty()) {
        index = freePrimitives_[freePrimitives_.Size() - 1];
        (void)freePrimitives_.TryPopBack();
    } else {
        auto added = primitives_.TryEmplaceBack(allocator_);
        if (!added) {
            return Result<uint32>::Failure(added.Error());
        }

        index = static_cast<uint32>(primitives_.Size() - 1);
    }

    Primitive& primitive = primitives_[index];
    const uint32 generation = primitive.generation + 1;
    primitive = Primitive(allocator_);
    primitive.generation = generation;
    primitive.state = PrimitiveState::Pending;
    primitive.component = component;
    primitive.kind = kind;
    return Result<uint32>::Success(index);
}

void RenderSceneSubsystem::FreePrimitive(uint32 index) noexcept {
    ReleaseUses(primitives_[index]);
    ReleaseInstanceLods(primitives_[index]);
    ReleaseParticleRow(index);
    ReleaseIndirectMesh(primitives_[index]);
    primitives_[index].state = PrimitiveState::Free;
    primitives_[index].superseded = false;
    (void)freePrimitives_.TryPushBack(index);
}

void RenderSceneSubsystem::FreeInstance(Primitive& primitive) noexcept {
    // 아직 받지 않았거나 다른 프리미티브에 물려주었다.
    if (primitive.instance.slot.IsNull()) {
        return;
    }

    // 인스턴스 index는 바로 다시 쓴다(렌더러는 제거를 추가보다 먼저 적용한다 — 23.4절).
    (void)freeInstances_.TryPushBack(primitive.instance.slot.index);
    primitive.instance = render::RenderInstanceId{};
}

void RenderSceneSubsystem::DropInstance(uint32 index) noexcept {
    // 구운 조명이 바뀌어 새 id를 받고 아직 보내지 않았으면 렌더러에 없다.
    if (primitives_[index].addSent && !removes_.TryPushBack(primitives_[index].instance)) {
        // 제거를 잃으면 렌더러에 인스턴스가 남는다 — 계약을 지킬 수 없다.
        Log::Fatal(LogRenderScene, "Render scene could not queue an instance removal");
    }

    FreeInstance(primitives_[index]);
    FreePrimitive(index);
}

void RenderSceneSubsystem::HoldInstance(uint32 index) noexcept {
    const ObjectHandle component = primitives_[index].component;
    // 앞서 맡은 것은 이미 다른 메시로 바뀌어 대신할 것이 없다.
    if (const uint32* older = heldInstances_.Find(component)) {
        DropInstance(*older);
    }

    // 표에 넣지 못하면 바로 뺀다(잠깐 비어 보일 뿐이다).
    if (!heldInstances_.InsertOrAssign(component, index)) {
        (void)heldInstances_.Erase(component);
        DropInstance(index);
    }
}

const AssetLease* RenderSceneSubsystem::MeshLeaseOf(ObjectHandle component) const noexcept {
    const auto* loader = world_ != nullptr ? world_->GetSubsystem<ComponentAssetLoader>() : nullptr;
    AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    if (manager == nullptr || connection_ == nullptr || !connection_->UsesAssetManager(*manager)) {
        return nullptr;
    }

    return loader->FindLease(component, ComponentMeshAssetSlot);
}

AssetId RenderSceneSubsystem::MeshAssetOf(ObjectHandle component) const noexcept {
    AssetId asset;
    if (world_ == nullptr) {
        return asset;
    }

    if (!world_->With<SkinnedMeshComponent>(component,
                                            [&asset](SkinnedMeshComponent& mesh) noexcept {
                                                asset = mesh.GetSkinnedAsset().asset;
                                            })) {
        (void)world_->With<StaticMeshComponent>(
            component,
            [&asset](StaticMeshComponent& mesh) noexcept { asset = mesh.GetStaticMesh().asset; });
    }

    return asset;
}

RenderSceneSubsystem::Primitive* RenderSceneSubsystem::Find(RenderPrimitiveId primitive) noexcept {
    if (primitive.IsNull() || primitive.slot.index >= primitives_.Size()) {
        return nullptr;
    }

    Primitive& entry = primitives_[primitive.slot.index];
    return entry.IsOwned() && entry.generation == primitive.slot.generation ? &entry : nullptr;
}

void RenderSceneSubsystem::RemovePrimitive(RenderPrimitiveId id) noexcept {
    Primitive* primitive = Find(id);
    if (primitive == nullptr) {
        return;
    }

    // 공급자 안(BuildFrame이 아직 끝나지 않음)의 제거도 막는다 — 이번 packet에 실린 추가가
    // 렌더러에 남는다(Plume 10.18.3절).
    if (buildingParticles_ || (connection_ != nullptr && connection_->IsBuildOpen())) {
        Log::Fatal(LogRenderScene, "A render primitive was removed between BuildFrame and Commit");
    }

    // 입자 행은 대신할 것을 기다리지 않는다(다시 만든 행은 새 행이고, 묶음이 지운 행을 가리키지
    // 않게 바로 뺀다 — Plume 10.18.3절).
    if (primitive->kind == render::RenderInstanceKind::Particles) {
        if (primitive->state == PrimitiveState::Live) {
            DropInstance(id.slot.index);
        } else {
            FreePrimitive(id.slot.index);
        }

        return;
    }

    if (primitive->state == PrimitiveState::Live && primitive->IsDrawn()) {
        primitive->superseded = true;
        HoldInstance(id.slot.index);
        return;
    }

    // 아직 보내지 않았다. 대신하려던 옛 인스턴스가 있으면 그것이 다시 남는다.
    const uint32 predecessor = primitive->predecessor;
    if (primitive->state == PrimitiveState::Live) {
        FreeInstance(*primitive);
    }

    FreePrimitive(id.slot.index);
    if (predecessor != NoPrimitive) {
        HoldInstance(predecessor);
    }
}

bool RenderSceneSubsystem::UsesRuntimeMaterial(RuntimeMaterialId material) const noexcept {
    return connection_ != nullptr && !connection_->MaterialIdOf(material).IsNull();
}

void RenderSceneSubsystem::SetEditorSelection(ObjectHandle component,
                                              EditorSelectionMark mark) noexcept {
    if (component.IsNull()) {
        return;
    }

    const EditorSelection* found = editorSelections_.Find(component);
    const EditorSelection current = found != nullptr ? *found : EditorSelection{};
    if (current.mark == mark) {
        return;
    }

    if (mark == EditorSelectionMark::None) {
        editorOutlines_.RemoveUser(current.group);
        (void)editorSelections_.Erase(component);
        ++selectionSerial_;
        return;
    }

    // 외곽선 묶음은 소유 Actor이고, 직접 고른 컴포넌트만 자기 자신이다(UE GetStencilValue).
    // 프리미티브가 아니면(소리·광원 등) 외곽선이 없으므로 몇 개뿐인 번호를 쓰지 않는다: 묶음을 비워
    // 둔다.
    const bool outlined =
        world_ == nullptr ||
        world_->With<PrimitiveComponent>(component, [](PrimitiveComponent&) noexcept {}).IsOk();
    EditorSelection next;
    next.mark = mark;
    next.group = outlined ? component : ObjectHandle{};
    if (outlined && mark != EditorSelectionMark::SelectedComponent && world_ != nullptr) {
        if (const ObjectHandle actor = world_->GetOwningActor(component); !actor.IsNull()) {
            next.group = actor;
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    if (world_ != nullptr &&
        !world_->With<SceneComponent>(component, [](SceneComponent&) noexcept {})) {
        (void)world_->With<Component>(component, [&next](const Component& value) noexcept {
            next.drawsLines = value.HasEditorSelectionLines();
        });
    }
#endif

    // 번호는 여기서 정하지 않는다. 선택이 한꺼번에 바뀌는 도중에는 곧 빌 번호를
    // 모른다(BuildChanges).
    Result<void> stored = outlined ? editorOutlines_.AddUser(next.group) : Result<void>::Success();
    if (stored) {
        if (auto inserted = editorSelections_.InsertOrAssign(component, next); !inserted) {
            editorOutlines_.RemoveUser(next.group);
            stored = Result<void>::Failure(inserted.Error());
        }
    }

    if (!stored) {
        if (!selectionAllocationReported_) {
            selectionAllocationReported_ = true;
            Log::Error(LogRenderScene,
                       "Render scene could not store an editor selection mark: {Error}; the "
                       "component keeps its previous outline",
                       ErrorCodeName(stored.Error()));
        }

        return;
    }

    if (current.mark != EditorSelectionMark::None) {
        editorOutlines_.RemoveUser(current.group);
    }

    ++selectionSerial_;
}

EditorSelectionMark
RenderSceneSubsystem::GetEditorSelection(ObjectHandle component) const noexcept {
    return EditorSelectionOf(component);
}

EditorSelectionMark RenderSceneSubsystem::EditorSelectionOf(ObjectHandle component) const noexcept {
    if (editorSelections_.IsEmpty()) {
        return EditorSelectionMark::None;
    }

    const EditorSelection* found = editorSelections_.Find(component);
    return found != nullptr ? found->mark : EditorSelectionMark::None;
}

uint32 RenderSceneSubsystem::EditorSelectionFlagsOf(ObjectHandle component,
                                                    const EditorSections* sections) const noexcept {
    const EditorSelection* found =
        editorSelections_.IsEmpty() ? nullptr : editorSelections_.Find(component);
    if (found == nullptr) {
        // 강조할 섹션이 있으면 선택 표시가 없어도 외곽선을 켠다(49.10절 SP-RN2d). 외곽선 묶음은 그
        // 컴포넌트다.
        return sections != nullptr && sections->HasHighlight()
                   ? render::RenderInstanceEditorSelected |
                         (editorOutlines_.OutlineOf(component)
                          << render::RenderInstanceEditorOutlineShift)
                   : 0u;
    }

    // 하위 선택은 선택과 함께 켠다(49.5절 SP-RN2b).
    return render::RenderInstanceEditorSelected |
           (found->mark == EditorSelectionMark::Subdued ? render::RenderInstanceEditorSubdued
                                                        : 0u) |
           (editorOutlines_.OutlineOf(found->group) << render::RenderInstanceEditorOutlineShift);
}

uint32 RenderSceneSubsystem::MaxSceneInstances() const noexcept {
    return connection_ != nullptr ? connection_->MaxSceneInstances() : NumericLimits<uint32>::Max();
}

EditorSectionView RenderSceneSubsystem::EditorSections::View() const noexcept {
    EditorSectionView view;
    view.lod = lod;
    view.isolatedSection = isolatedSection;
    view.isolatedMaterial = isolatedMaterial;
    view.selectedSection = selectedSection;
    view.selectedMaterial = selectedMaterial;
    view.hiddenSections = hiddenSections.View();
    return view;
}

uint32 RenderSceneSubsystem::EditorSections::StateOf(uint32 meshLod, usize section,
                                                     usize slot) const noexcept {
    // 다른 LOD를 그리는 동안에는 섹션 번호를 쓰지 않는다(새 LOD를 기다리는 동안의 앞 메시).
    const bool numbered = lod < 0 || static_cast<uint32>(lod) == meshLod;
    // 음수는 쓰지 않는 값이라 무엇과도 다르지 않다.
    const auto differs = [](int32 wanted, usize actual) noexcept {
        return wanted >= 0 && static_cast<usize>(wanted) != actual;
    };
    uint32 state = 0;
    if ((numbered && differs(isolatedSection, section)) || differs(isolatedMaterial, slot)) {
        state |= render::RenderSectionHidden;
    }

    for (const uint32 hidden : hiddenSections) {
        if (numbered && hidden == section) {
            state |= render::RenderSectionHidden;
        }
    }

    // 다른 LOD의 섹션을 강조했으면 어느 섹션에도 외곽선이 없다(인스턴스 전체로 번지지 않게).
    const bool outlined =
        selectedMaterial >= 0
            ? !differs(selectedMaterial, slot)
            : selectedSection < 0 || (numbered && !differs(selectedSection, section));
    if (!outlined) {
        state |= render::RenderSectionNotOutlined;
    }

    return state;
}

uint64 RenderSceneSubsystem::EditorSections::HiddenRevisionFor(uint32 meshLod) const noexcept {
    const bool numbered = lod < 0 || static_cast<uint32>(lod) == meshLod;
    const bool hides =
        isolatedMaterial >= 0 || (numbered && (isolatedSection >= 0 || !hiddenSections.IsEmpty()));
    return hides ? hiddenRevision : 0;
}

bool RenderSceneSubsystem::EditorSections::HidesSameAs(const EditorSections& other) const noexcept {
    return lod == other.lod && isolatedSection == other.isolatedSection &&
           isolatedMaterial == other.isolatedMaterial &&
           SameSections(hiddenSections.View(), other.hiddenSections.View());
}

const RenderSceneSubsystem::EditorSections*
RenderSceneSubsystem::EditorSectionsOf(ObjectHandle component) const noexcept {
    return editorSections_.IsEmpty() ? nullptr : editorSections_.Find(component);
}

EditorSectionView RenderSceneSubsystem::GetEditorSections(ObjectHandle component) const noexcept {
    const EditorSections* found = EditorSectionsOf(component);
    return found != nullptr ? found->View() : EditorSectionView{};
}

void RenderSceneSubsystem::SetEditorSections(ObjectHandle component,
                                             const EditorSectionView& view) noexcept {
    if (component.IsNull()) {
        return;
    }

    const EditorSections* found = EditorSectionsOf(component);
    if (view.IsDefault()) {
        if (found != nullptr) {
            if (found->HasHighlight()) {
                editorOutlines_.RemoveUser(component);
            }

            (void)editorSections_.Erase(component);
            ++selectionSerial_;
        }

        return;
    }

    EditorSections next(allocator_);
    next.lod = math::Max(view.lod, -1);
    next.isolatedSection = math::Max(view.isolatedSection, -1);
    next.isolatedMaterial = math::Max(view.isolatedMaterial, -1);
    next.selectedSection = math::Max(view.selectedSection, -1);
    next.selectedMaterial = math::Max(view.selectedMaterial, -1);
    if (found != nullptr && found->lod == next.lod &&
        found->isolatedSection == next.isolatedSection &&
        found->isolatedMaterial == next.isolatedMaterial &&
        found->selectedSection == next.selectedSection &&
        found->selectedMaterial == next.selectedMaterial &&
        SameSections(found->hiddenSections.View(), view.hiddenSections)) {
        return;
    }

    // 강조하는 동안 그 컴포넌트가 외곽선 묶음 하나를 쓴다(아래 InsertOrAssign 뒤에는 found를 읽지
    // 않는다).
    const bool hadHighlight = found != nullptr && found->HasHighlight();
    const bool highlights = next.HasHighlight();
    next.revision = selectionSerial_ + 1;
    auto stored = next.hiddenSections.TryAppend(view.hiddenSections);
    next.hiddenRevision =
        found != nullptr && next.HidesSameAs(*found) ? found->hiddenRevision : next.revision;
    if (stored && highlights && !hadHighlight) {
        stored = editorOutlines_.AddUser(component);
    }

    if (stored) {
        if (auto inserted = editorSections_.InsertOrAssign(component, Move(next)); !inserted) {
            if (highlights && !hadHighlight) {
                editorOutlines_.RemoveUser(component);
            }

            stored = Result<void>::Failure(inserted.Error());
        }
    }

    if (!stored) {
        if (!selectionAllocationReported_) {
            selectionAllocationReported_ = true;
            Log::Error(LogRenderScene,
                       "Render scene could not store an editor section view: {Error}; the "
                       "component keeps its previous sections",
                       ErrorCodeName(stored.Error()));
        }

        return;
    }

    if (hadHighlight && !highlights) {
        editorOutlines_.RemoveUser(component);
    }

    ++selectionSerial_;
}

Result<Span<const uint8>> RenderSceneSubsystem::BuildSectionStates(FrameArena& arena,
                                                                   const SceneMesh* runtimeMesh,
                                                                   const RenderMeshKey& mesh,
                                                                   const EditorSections* sections,
                                                                   uint8 mask) const noexcept {
    using States = Result<Span<const uint8>>;
    MeshRenderInfo info;
    usize count = 0;
    if (runtimeMesh != nullptr) {
        const bool allVisible = runtimeMesh->VisibilityRevision() == 0;
        count = sections == nullptr && allVisible ? 0 : runtimeMesh->SectionCount();
    } else if (sections != nullptr && connection_ != nullptr && connection_->FindMesh(mesh, info)) {
        // 보내는 메시는 사용자를 잡고 있어 늘 찾는다(못 찾으면 상태 없이 보낸다).
        count = info.sectionMaterialIndices.Size();
    }

    if (count == 0) {
        return States::Success(Span<const uint8>());
    }

    auto states = arena.TryNewArray<uint8>(count);
    if (!states) {
        return States::Failure(states.Error());
    }

    uint8 used = 0;
    for (usize section = 0; section < count; ++section) {
        // 실행 중 메시는 섹션 번호가 곧 슬롯이다.
        const usize slot =
            runtimeMesh != nullptr ? section : usize{info.sectionMaterialIndices[section]};
        uint32 state = sections != nullptr ? sections->StateOf(mesh.lod, section, slot) : 0u;
        if (runtimeMesh != nullptr &&
            !runtimeMesh->IsSectionVisible(static_cast<uint32>(section))) {
            state |= render::RenderSectionHidden;
        }

        states.Value()[section] = static_cast<uint8>(state & mask);
        used |= states.Value()[section];
    }

    return States::Success(used == 0
                               ? Span<const uint8>()
                               : Span<const uint8>(states.Value().Data(), states.Value().Size()));
}

const RenderSceneSubsystem::Primitive*
RenderSceneSubsystem::FindInstance(render::RenderInstanceId instance) const noexcept {
    const uint32 index = instance.slot.index;
    if (instance.slot.IsNull() || index >= instanceGenerations_.Size() ||
        instanceGenerations_[index] != instance.slot.generation ||
        instancePrimitives_[index] >= primitives_.Size()) {
        return nullptr;
    }

    const Primitive& primitive = primitives_[instancePrimitives_[index]];
    if (primitive.state != PrimitiveState::Live || !primitive.addSent ||
        primitive.instance.slot.index != index ||
        primitive.instance.slot.generation != instance.slot.generation) {
        return nullptr;
    }

    // 놓은 컴포넌트가 아직 다시 들어오지 않았다(파괴됐을 수 있다).
    if (const uint32* held = heldInstances_.Find(primitive.component);
        held != nullptr && *held == instancePrimitives_[index]) {
        return nullptr;
    }

    return &primitive;
}

Optional<ObjectHandle>
RenderSceneSubsystem::FindComponent(render::RenderInstanceId instance) const noexcept {
    const Primitive* found = FindInstance(instance);
    return found != nullptr ? Optional<ObjectHandle>(found->component) : NullOpt;
}

Optional<uint32>
RenderSceneSubsystem::FindInstanceLod(render::RenderInstanceId instance) const noexcept {
    const Primitive* found = FindInstance(instance);
    return found != nullptr ? Optional<uint32>(found->mesh.lod) : NullOpt;
}

Optional<uint32>
RenderSceneSubsystem::FindPickedInstanceLod(uint64 frame,
                                            render::RenderInstanceId instance) const noexcept {
    const VisualizerPickFrame* noted = FindPickFrame(frame);
    const Primitive* found = noted != nullptr ? FindInstance(instance) : nullptr;
    return found != nullptr && found->meshBuild <= noted->build ? Optional<uint32>(found->mesh.lod)
                                                                : NullOpt;
}

Optional<ObjectHandle>
RenderSceneSubsystem::FindComponent(render::RenderInstanceId instance,
                                    render::EditorPickInstanceSlot slot) const noexcept {
    const Optional<ObjectHandle> component = FindComponent(instance);
    if (!component.HasValue() || slot.IsNull()) {
        return component;
    }

    const auto isLive = world_->With<InstancedStaticMeshComponent>(
        component.Value(), [slot](InstancedStaticMeshComponent& value) noexcept {
            return value.FindInstance(PrimitiveInstanceId{slot.slot, slot.generation}).IsOk();
        });
    return isLive && isLive.Value() ? component : NullOpt;
}

void RenderSceneSubsystem::MarkTransformDirty(RenderPrimitiveId id) noexcept {
    if (Primitive* primitive = Find(id); primitive != nullptr) {
        primitive->transformDirty = true;
        primitive->NoteMoved();
        if (primitive->predecessor != NoPrimitive) {
            Primitive& drawn = primitives_[primitive->predecessor];
            drawn.transformDirty = true;
            drawn.NoteMoved();
        }
    }
}

void RenderSceneSubsystem::MarkSplineMeshDirty(RenderPrimitiveId id) noexcept {
    if (Primitive* primitive = Find(id); primitive != nullptr) {
        primitive->splineDirty = true;
        primitive->NoteMoved();
        if (primitive->predecessor != NoPrimitive) {
            Primitive& drawn = primitives_[primitive->predecessor];
            drawn.splineDirty = true;
            drawn.NoteMoved();
        }
    }
}

void RenderSceneSubsystem::ResetSceneVelocity(RenderPrimitiveId id) noexcept {
    if (Primitive* primitive = Find(id); primitive != nullptr) {
        primitive->transformDirty = true;
        primitive->NoteMoved();
        primitive->velocityReset = true;
        if (primitive->predecessor != NoPrimitive) {
            Primitive& drawn = primitives_[primitive->predecessor];
            drawn.transformDirty = true;
            drawn.NoteMoved();
            drawn.velocityReset = true;
        }
    }
}

void RenderSceneSubsystem::MarkLodDirty(RenderPrimitiveId id) noexcept {
    if (Primitive* primitive = Find(id); primitive != nullptr) {
        primitive->lodDirty = true;
    }
}

void RenderSceneSubsystem::ReleaseUses(Primitive& primitive) noexcept {
    // 렌더러는 기다리는 요청의 메시와 머티리얼을 쥐고 있다. 놓기 전에 거둔다.
    primitive.meshPrepare.Cancel();
    if (connection_ == nullptr) {
        return;
    }

    ReleaseTextureUser(primitive.textures);
    ReleaseTextureUser(primitive.pageTextures);
    if (primitive.materialsUsed) {
        for (const SceneMaterialRef& material : primitive.materials) {
            if (!releasedMaterials_.TryPushBack(material)) {
                connection_->UnuseMaterial(material, MaterialUserKind::Measured);
            }
        }

        primitive.materials.Clear();
        primitive.materialIds.Clear();
        primitive.materialsUsed = false;
    }

    ReleasePolyteOverrides(primitive);

    if (primitive.meshUsed) {
        if (!releasedMeshes_.TryPushBack(primitive.mesh)) {
            connection_->UnuseMesh(primitive.mesh);
        }

        primitive.meshUsed = false;
    }

    if (primitive.sceneMesh) {
        connection_->UnuseSceneMesh(*primitive.sceneMesh);
        primitive.sceneMesh.Reset();
    }
}

void RenderSceneSubsystem::FlushReleasedUses() noexcept {
    for (const SceneMaterialRef& material : releasedMaterials_) {
        connection_->UnuseMaterial(material, MaterialUserKind::Measured);
    }

    for (const SceneMaterialRef& material : releasedParticleMaterials_) {
        connection_->UnuseMaterial(material, MaterialUserKind::Unmeasured);
    }

    for (const RenderMeshKey& mesh : releasedMeshes_) {
        connection_->UnuseMesh(mesh);
    }

    for (const AssetId texture : releasedTextures_) {
        connection_->UnuseTexture(texture);
    }

    releasedMaterials_.Clear();
    releasedParticleMaterials_.Clear();
    releasedMeshes_.Clear();
    releasedTextures_.Clear();
    instanceLods_.Flush(*connection_);
    indirectMeshes_.Flush(*connection_);
}

bool RenderSceneSubsystem::AwaitsMeshLoad(ObjectHandle component) const noexcept {
    const auto* loader = world_ != nullptr ? world_->GetSubsystem<ComponentAssetLoader>() : nullptr;
    return loader == nullptr || loader->IsPending(component, ComponentMeshAssetSlot);
}

void RenderSceneSubsystem::RestartPrimitive(uint32 index, RestartReason reason) noexcept {
    uint32 predecessor = primitives_[index].predecessor;
    // 아직 보내지 않은 것을 다시 시작하면 옛 인스턴스가 앞 모습이라는 사실은 앞 판정을 따른다.
    const bool lodOnly = reason == RestartReason::LodChanged &&
                         (primitives_[index].IsDrawn() || primitives_[index].canRestorePredecessor);
    const bool clothReported = primitives_[index].clothInvalidReported;
    // LOD만 바뀐 물체는 가상 텍스처의 그림과 간접 메시가 같다. 새 인스턴스도 같은 것을 쓴다.
    const uint32 instanceLods = reason == RestartReason::LodChanged
                                    ? instanceLods_.AddUser(primitives_[index].instanceLods)
                                    : InstanceLodLists::None;
    const uint32 indirectMesh = reason == RestartReason::LodChanged
                                    ? indirectMeshes_.AddUser(primitives_[index].indirectMesh)
                                    : InstanceLodLists::None;
    const uint32 generation = primitives_[index].generation;
    const ObjectHandle component = primitives_[index].component;
    const render::RenderInstanceKind kind = primitives_[index].kind;
    if (primitives_[index].IsDrawn()) {
        // 화면에 있는 인스턴스를 다른 칸으로 옮긴다(컴포넌트가 쥔 id는 이 칸이다).
        if (auto moved = AllocatePrimitive(component, kind)) {
            predecessor = moved.Value();
            Primitive& drawn = primitives_[predecessor];
            const uint32 drawnGeneration = drawn.generation;
            drawn = Move(primitives_[index]);
            drawn.generation = drawnGeneration;
            drawn.superseded = true;
            instancePrimitives_[drawn.instance.slot.index] = predecessor;
        } else {
            // 칸이 없으면 먼저 뺀다(잠깐 비어 보일 뿐이다).
            if (primitives_[index].addSent && !removes_.TryPushBack(primitives_[index].instance)) {
                // 제거를 잃으면 렌더러에 인스턴스가 남는다 — 계약을 지킬 수 없다.
                Log::Fatal(LogRenderScene, "Render scene could not queue an instance removal");
            }

            FreeInstance(primitives_[index]);
            ReleaseUses(primitives_[index]);
            ReleaseInstanceLods(primitives_[index]);
            ReleaseIndirectMesh(primitives_[index]);
        }
    } else {
        FreeInstance(primitives_[index]);
        ReleaseUses(primitives_[index]);
        ReleaseInstanceLods(primitives_[index]);
        ReleaseIndirectMesh(primitives_[index]);
    }

    Primitive& primitive = primitives_[index];
    primitive = Primitive(allocator_);
    primitive.generation = generation;
    primitive.state = PrimitiveState::Pending;
    primitive.component = component;
    primitive.kind = kind;
    primitive.predecessor = predecessor;
    primitive.canRestorePredecessor = lodOnly;
    primitive.clothInvalidReported = clothReported;
    primitive.instanceLods = instanceLods;
    primitive.indirectMesh = indirectMesh;
}

void RenderSceneSubsystem::RestartIfLodChanged(uint32 index) noexcept {
    Primitive& live = primitives_[index];
    // 정적 메시는 많고 LOD가 드물게 바뀌므로 알린 것만 본다. skinned는 Tick이 LOD를 고른다.
    const bool isSkinned = live.kind == render::RenderInstanceKind::SkinnedMesh;
    if (!isSkinned && !live.lodDirty) {
        return;
    }

    int32 lod = 0;
    const auto readLod = [&lod](const auto& component) noexcept { lod = component.RenderLod(); };
    const Result<void> read = isSkinned
                                  ? world_->With<SkinnedMeshComponent>(live.component, readLod)
                                  : world_->With<StaticMeshComponent>(live.component, readLod);
    if (!read) {
        return;
    }

    live.lodDirty = false;
    if (static_cast<uint32>(lod) != live.mesh.lod) {
        RestartPrimitive(index, RestartReason::LodChanged);
    }
}

bool RenderSceneSubsystem::CanRestorePredecessor(const Primitive& primitive,
                                                 const RenderMeshKey& mesh) const noexcept {
    if (!primitive.canRestorePredecessor || primitive.predecessor == NoPrimitive) {
        return false;
    }

    const Primitive& drawn = primitives_[primitive.predecessor];
    if (drawn.mesh != mesh) {
        return false;
    }

    // 실패로 비운 section이 있으면 새로 보낸다(그사이 머티리얼이 살아났을 수 있다).
    for (const render::RenderMaterialId material : drawn.materialIds) {
        if (material.IsNull()) {
            return false;
        }
    }

    return true;
}

void RenderSceneSubsystem::RestorePredecessor(Primitive& primitive) noexcept {
    const uint32 index = static_cast<uint32>(&primitive - primitives_.Data());
    const uint32 generation = primitive.generation;
    const uint32 drawnIndex = primitive.predecessor;
    Primitive& drawn = primitives_[drawnIndex];
    const uint32 drawnGeneration = drawn.generation;
    ReleaseUses(primitive);
    ReleaseInstanceLods(primitive);
    ReleaseIndirectMesh(primitive);
    primitive = Move(drawn);
    primitive.generation = generation;
    primitive.superseded = false;
    primitive.textureWaitFrames = 0;
    // 기다리는 동안 고정 LOD나 최소 LOD가 바뀌었을 수 있다. 앞 인스턴스의 LOD 목록은 그때 고치지
    // 않았으므로 다시 본다.
    primitive.lodDirty = true;
    instancePrimitives_[primitive.instance.slot.index] = index;

    drawn = Primitive(allocator_);
    drawn.generation = drawnGeneration;
    FreePrimitive(drawnIndex);
}

bool RenderSceneSubsystem::IsSendable(const Primitive& primitive) const noexcept {
    // 입자 행은 메시·머티리얼을 기다리지 않는다(묶음 머티리얼은 프레임마다 공급자가 본다).
    if (connection_ == nullptr || primitive.kind == render::RenderInstanceKind::Particles) {
        return true;
    }

    bool sendable = primitive.sceneMesh ? connection_->IsSceneMeshSendable(*primitive.sceneMesh)
                                        : connection_->IsMeshSendable(primitive.mesh);
    for (usize section = 0; sendable && section < primitive.materials.Size(); ++section) {
        sendable = primitive.materialIds[section].IsNull() ||
                   connection_->IsMaterialSendable(primitive.materials[section]);
    }

    // 대체 머티리얼은 옛 모습을 대신할 때만 기다린다. 아니면 추가한 뒤에 따로 보낸다.
    const PolyteOverrideSections* const overrides = primitive.polyteOverrides.Get();
    if (overrides != nullptr && ShownPredecessorOf(primitive) != nullptr) {
        for (usize section = 0; sendable && section < overrides->ids.Size(); ++section) {
            sendable = overrides->ids[section].IsNull() ||
                       connection_->IsMaterialSendable(overrides->shown[section]);
        }
    }

    return sendable;
}

bool RenderSceneSubsystem::HasRecoveredSection(const Primitive& primitive,
                                               const RenderResourceSwap& swap) const noexcept {
    for (usize section = 0; section < primitive.materials.Size(); ++section) {
        if (!primitive.materialIds[section].IsNull()) {
            continue;
        }

        // 런타임 머티리얼은 부모가 살아나면 함께 살아난다.
        const AssetId asset = LoggedMaterialAsset(primitive.materials[section]);
        for (const AssetId changed : swap.materials) {
            if (changed == asset) {
                return true;
            }
        }
    }

    return false;
}

Result<render::RenderInstanceId> RenderSceneSubsystem::AllocateInstance() noexcept {
    uint32 index = 0;
    if (!freeInstances_.IsEmpty()) {
        index = freeInstances_[freeInstances_.Size() - 1];
        (void)freeInstances_.TryPopBack();
    } else {
        if (instanceGenerations_.Size() >= render::RenderIdIndexLimit) {
            return Result<render::RenderInstanceId>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto pushed = instanceGenerations_.TryPushBack(0); !pushed) {
            return Result<render::RenderInstanceId>::Failure(pushed.Error());
        }

        if (auto pushed = instancePrimitives_.TryPushBack(0); !pushed) {
            (void)instanceGenerations_.TryPopBack();
            return Result<render::RenderInstanceId>::Failure(pushed.Error());
        }

        index = static_cast<uint32>(instanceGenerations_.Size() - 1);
    }

    const uint32 generation = ++instanceGenerations_[index];
    return Result<render::RenderInstanceId>::Success(
        render::RenderInstanceId{SlotHandle{index, generation}});
}

Result<void> RenderSceneSubsystem::Prepare() noexcept {
    if (connection_ == nullptr || world_ == nullptr) {
        return Result<void>::Success();
    }

    if (materialHolds_) {
        materialHolds_->Acquire(*connection_);
    }

    // 사라진 컴포넌트의 선택 표시를 지운다(49.5절 SP-RN2b — handle generation이 달라 새 객체와
    // 섞이지 않지만 테이블이 자라지 않게).
    if (!editorSelections_.IsEmpty()) {
        World& world = *world_;
        (void)editorSelections_.EraseIf([this, &world](const ObjectHandle& component,
                                                       const EditorSelection& selection) noexcept {
            const bool gone = !world.With<Component>(component, [](Component&) noexcept {});
            if (gone) {
                editorOutlines_.RemoveUser(selection.group);
                ++selectionSerial_;
            }

            return gone;
        });
    }

    if (!editorSections_.IsEmpty()) {
        World& world = *world_;
        (void)editorSections_.EraseIf(
            [this, &world](const ObjectHandle& component, const EditorSections& sections) noexcept {
                const bool gone = !world.With<Component>(component, [](Component&) noexcept {});
                if (gone && sections.HasHighlight()) {
                    editorOutlines_.RemoveUser(component);
                    ++selectionSerial_;
                }

                return gone;
            });
    }

    // 구운 조명(Renderer 30.6.11절 RS7e1)이다. 프리미티브와 광원이 그 답을 쓰므로 먼저 본다.
    const RenderSceneLightingChange lighting = staticLighting_.Prepare(*world_, *connection_);
    if (lighting.usedLevels) {
        // sky light도 답이 바뀌고, 장면을 찍는 것은 다시 찍는다.
        RefreshReflectionCaptures();
        ++skyCaptureRevision_;
    }

    skyDirty_ = skyDirty_ || lighting.usedLevels || lighting.sky;
    const bool asksEveryPrimitive = lighting.answers || unbuiltLightmapsDirty_;
    unbuiltLightmapsDirty_ = false;

    // 놓은 뒤 다시 들어오지 않은 인스턴스를 뺀다.
    heldInstances_.ForEach(
        [this](const ObjectHandle&, const uint32& index) noexcept { DropInstance(index); });
    heldInstances_.Clear();
    NotePolyteUse();
    PrepareMeshLods();
    // 다시 시작하면 칸이 늘 수 있다 — 늘어난 칸은 볼 것이 없는 옛 인스턴스다.
    const uint32 count = static_cast<uint32>(primitives_.Size());
    for (uint32 index = 0; index < count; ++index) {
        if (primitives_[index].state == PrimitiveState::Replaced) {
            FreeInstance(primitives_[index]);
            FreePrimitive(index);
            continue;
        }

        if (Primitive& primitive = primitives_[index]; changedRuntimeMaterials_ != nullptr) {
            primitive.textures.usesDirty =
                primitive.textures.usesDirty || HasChangedRuntimeTextures(primitive);
            // 부모의 Polyte 대체도 이때 물려받는다.
            primitive.polyteOverridesDirty =
                primitive.polyteOverridesDirty ||
                (primitive.usesRuntimeMaterial &&
                 HasChangedRuntimeTextures(primitive.materials.View()));
        }

        if (Primitive& primitive = primitives_[index]; changedRuntimeMaterials_ != nullptr) {
            ForEachIndirectMesh(primitive, [&](const RenderMeshKey&,
                                               Span<const SceneMaterialRef> materials) noexcept {
                primitive.textures.usesDirty =
                    primitive.textures.usesDirty || HasChangedRuntimeTextures(materials);
            });
        }

        // LOD가 바뀌면 새 LOD 메시로 다시 기다린다(38.5d절 RS12d2 — 새 인스턴스의 첫 pose는
        // teleport). 그동안 옛 LOD를 그린다.
        if (primitives_[index].IsOwned() && primitives_[index].state != PrimitiveState::Pending) {
            RestartIfLodChanged(index);
        }

        if (primitives_[index].state == PrimitiveState::Pending) {
            // 입자 행은 id만 기다린다(AddParticlePrimitive가 받지 못했다).
            if (primitives_[index].kind == render::RenderInstanceKind::Particles) {
                (void)AssignInstance(primitives_[index]);
                continue;
            }

            PreparePrimitive(primitives_[index]);
        }
    }

    // 입자 행의 묶음 머티리얼 상태다(실패는 칸마다 Warning 한 번).
    particleRows_.ForEach([this](const uint32& index, ParticleRow& row) noexcept {
        PrepareParticleMaterials(row, primitives_[index].component);
    });

    // 구운 조명의 답이 달라졌거나 컴포넌트가 움직였으면(에디터에서 옮긴 물체는 라이트맵을 잃는다)
    // 다시 묻는다. LOD를 먼저 봐야 옛 LOD로 남은 인스턴스도 이번에 함께 바뀐다. 텍스처를 쓰는
    // 크기는 그 뒤의 모습으로 적는다. 대신할 것을 기다리며 아직 그리는 옛 모습도 놓을 때까지
    // 적는다.
    TextureUseRecorder* const recorder = connection_->TextureUses();
    ErrorCode textureFailure = ErrorCode::None;
    const uint64 sharper = recorder != nullptr ? recorder->SharperRevision() : pageSharperSeen_;
    const bool redrawsPages = sharper != pageSharperSeen_;
    pageSharperSeen_ = sharper;
    NotePageChanges();
    for (uint32 index = 0; index < static_cast<uint32>(primitives_.Size()); ++index) {
        const Primitive& primitive = primitives_[index];
        // 행을 물려받을 것은 SettleMeshSwaps가 늘 묻는다.
        const bool placementChanged = NotePlacement(primitives_[index]);
        if (primitive.state == PrimitiveState::Live &&
            (asksEveryPrimitive || primitive.transformDirty || placementChanged ||
             (lighting.cells && IsInReadyCell(primitive)))) {
            UpdateLighting(index);
        }

        // 늦게 준비된 대체 머티리얼을 받고, 바뀐 것을 다시 고른다.
        if (primitives_[index].IsOwned() && primitive.state != PrimitiveState::Pending) {
            (void)PreparePolyteOverrides(primitives_[index]);
        }

        // 행을 물려받을 것도 텍스처를 다 기다렸다. 바꿀 때까지 내려가지 않게 적는다.
        if (recorder != nullptr && primitive.state == PrimitiveState::Swapping) {
            RecordTextureUse(*recorder, primitives_[index], textureFailure);
        }

        if (recorder != nullptr && primitive.state == PrimitiveState::Live) {
            Primitive& used = primitives_[index];
            RecordTextureUse(*recorder, used, textureFailure);
            RecordPageTextures(*recorder, used, textureFailure);
            if (redrawsPages && recorder->TakeSharperTextures(used.pageTextures.user)) {
                RedrawPages(used);
            }
        }
    }

    SettleMeshSwaps();
    FlushReleasedUses();

    // 지형 component 머티리얼(Renderer 45.2.1절 TNR1 — 정적 메시와 같은 Ready 대기)이다.
    for (TerrainEntry& entry : terrains_) {
        if (!entry.live) {
            continue;
        }

        if (HasChangedRuntimeTextures(entry.materials.View())) {
            entry.textures.usesDirty = true;
            entry.nextTextures.usesDirty = true;
            entry.pageTextures.usesDirty = true;
        }

        // 다시 그리기는 값 교체라 PrepareTerrain보다 앞서야 한다.
        if (redrawsPages && recorder->TakeSharperTextures(entry.pageTextures.user)) {
            RedrawTerrainPages(entry);
        }

        const bool isReady = !entry.dirty || PrepareTerrain(entry);
        if (recorder != nullptr && isReady) {
            RecordTerrainTextureUse(*recorder, entry, textureFailure);
        }
    }

    ReportTextureUseFailure(textureFailure);
    changedRuntimeMaterials_ = nullptr;
    terrainEditorDisplays_.Prepare(*connection_, runtimeMaterialScene_);

    // 지정 cube 텍스처 사용자를 잡는다(BuildFrame 전 — Use·Unuse는 build 창 밖에서만, 30.3절
    // RS7b5a).
    ResolveLights();
    for (Light& light : lights_) {
        const bool isAsked =
            !light.bakedKnown || lighting.answers || light.transformDirty || light.valuesDirty;
        if (light.live && light.role == static_cast<uint8>(RenderLightRole::Light) && isAsked) {
            UpdateLightBaked(light);
        }
    }

    PrepareLightTextures();
    PrepareSparseVolumes();
    postProcessAssets_.Prepare(*world_, *connection_);
    // 이번 프레임의 새 사용자가 모두 잡은 뒤에 놓는다(Docs/Design/MaterialHold 4.1절).
    if (materialHolds_) {
        materialHolds_->FinishPrepare(*connection_, polyteUse_.usesOverrides);
    }

    return Result<void>::Success();
}

void RenderSceneSubsystem::NoteResourcesRefreshed(const RenderResourceSwap& swap) noexcept {
    const auto listed = [](const Array<AssetId>& assets, AssetId asset) noexcept {
        for (const AssetId changed : assets) {
            if (!asset.IsNull() && changed == asset) {
                return true;
            }
        }

        return false;
    };
    // 실패해 기본 머티리얼로 그리던 section의 머티리얼이 살아났으면 인스턴스를 다시 만든다.
    const uint32 count = static_cast<uint32>(primitives_.Size());
    for (uint32 index = 0; index < count; ++index) {
        const Primitive& primitive = primitives_[index];
        if (primitive.state == PrimitiveState::Live && !primitive.superseded &&
            HasRecoveredSection(primitive, swap)) {
            RestartPrimitive(index, RestartReason::MaterialRecovered);
        } else if (primitive.state == PrimitiveState::Swapping &&
                   HasRecoveredSection(primitive, swap)) {
            // 아직 보내지 않았다. 머티리얼을 다시 잡고 이어서 행을 물려받는다.
            RestartPrimitive(index, RestartReason::LodChanged);
        }

        NoteInstanceLodsRefreshed(primitives_[index], swap);
        NoteIndirectMeshRefreshed(primitives_[index], swap);
    }

    NotePolyteOverridesRefreshed(swap);
    // 머티리얼의 새 판은 다른 텍스처를 쓸 수 있다. 다시 시작한 것도 옛 모습이 남아 있는 동안 센다.
    // 텍스처를 기다리는 것도 적어 둔 것이 있다.
    const auto drawsListed = [&](Span<const SceneMaterialRef> materials,
                                 Span<const render::RenderMaterialId> ids) noexcept {
        for (usize section = 0; section < materials.Size(); ++section) {
            const AssetId drawn =
                ids[section].IsNull() ? EngineDefaultSurfaceMaterialId : materials[section].asset;
            if (listed(swap.materials, drawn) || listed(swap.refilledMaterials, drawn)) {
                return true;
            }
        }

        return false;
    };
    for (Primitive& primitive : primitives_) {
        // 페이지의 기록은 가리지 않고 다시 적는다.
        primitive.pageTextures.usesDirty = primitive.pageTextures.usesDirty || primitive.drawsPages;
        primitive.textures.usesDirty =
            primitive.textures.usesDirty ||
            drawsListed(primitive.materials.View(), primitive.materialIds.View()) ||
            drawsListed(instanceLods_.MaterialsOf(primitive.instanceLods),
                        instanceLods_.MaterialIdsOf(primitive.instanceLods)) ||
            drawsListed(instanceLods_.MaterialsOf(primitive.instanceLodsSent),
                        instanceLods_.MaterialIdsOf(primitive.instanceLodsSent));

        ForEachIndirectMesh(
            primitive, [&](const RenderMeshKey&, Span<const SceneMaterialRef> materials) noexcept {
                for (const SceneMaterialRef& material : materials) {
                    const AssetId drawn =
                        material.IsNull() ? EngineDefaultSurfaceMaterialId : material.asset;
                    primitive.textures.usesDirty = primitive.textures.usesDirty ||
                                                   listed(swap.materials, drawn) ||
                                                   listed(swap.refilledMaterials, drawn);
                }
            });
    }

    // 미리 올려 둔 LOD는 적으므로 가리지 않고 다시 적는다.
    lodPreloads_.ForEach([&](const ObjectHandle&, SkinnedLodPreload& preload) noexcept {
        preload.textures.usesDirty = true;
        for (const SceneMaterialRef& material : preload.materials) {
            // 살아났거나 고친 머티리얼로 새로 준비한다.
            if (!material.IsNull() && listed(swap.materials, LoggedMaterialAsset(material))) {
                preload.meshPrepare.Cancel();
                break;
            }
        }
    });
    RefreshFailedTerrain(swap);
    for (Light& light : lights_) {
        if (!light.live) {
            continue;
        }

        bool changed = listed(swap.materials, light.material.material) ||
                       listed(swap.refilledMaterials, light.material.material);
        if (changed) {
            light.material.reported = false;
        }

        for (LightTextureUse& use : light.textures) {
            if (listed(swap.textures, use.texture) || listed(swap.textures, use.sent)) {
                use.reported = false;
                changed = true;
            }
        }

        if (!changed) {
            continue;
        }

        light.valuesDirty = true;
        skyDirty_ = skyDirty_ || light.role == static_cast<uint8>(RenderLightRole::Sky);
        cloudDirty_ =
            cloudDirty_ || light.role == static_cast<uint8>(RenderLightRole::VolumetricCloud);
    }
}

void RenderSceneSubsystem::ApplyPostProcessAssets(
    Span<const PostProcessLayer> layers, render::PostSettings& post,
    Span<const render::ViewPostMaterial>* materials) noexcept {
    if (connection_ != nullptr && world_ != nullptr) {
        postProcessAssets_.Apply(*world_, *connection_, layers, post, materials);
    }
}

void RenderSceneSubsystem::PostProcessCurveReady(const ComponentAssetReady& ready) noexcept {
    postProcessAssets_.CurveReady(ready);
}

void RenderSceneSubsystem::DropPredecessor(Primitive& primitive) noexcept {
    if (primitive.predecessor != NoPrimitive) {
        DropInstance(primitive.predecessor);
        primitive.predecessor = NoPrimitive;
    }
}

bool RenderSceneSubsystem::PrepareRuntimeMesh(MeshComponent& component,
                                              const SharedPtr<SceneMesh>& mesh,
                                              Primitive& primitive) noexcept {
    if (!primitive.sceneMesh) {
        auto used = connection_->UseSceneMesh(mesh);
        if (!used) {
            primitive.prepareError = used.Error();
            if (!primitive.sceneMeshFailureReported) {
                primitive.sceneMeshFailureReported = true;
                Log::Warning(LogRenderScene,
                             "The runtime mesh of component #{Slot} ({Bytes} bytes) could not be "
                             "uploaded ({Error}); it is retried every frame",
                             primitive.component.slot,
                             static_cast<uint64>(mesh->BufferBytes().Size()),
                             ErrorCodeName(used.Error()));
            }

            return false;
        }

        primitive.sceneMesh = mesh;
        primitive.meshId = used.Value();
    }

    return PrepareSectionMaterials(component, primitive.sceneMesh->SectionCount(), {}, primitive);
}

bool RenderSceneSubsystem::PrepareSectionMaterials(MeshComponent& component, usize sections,
                                                   Span<const uint32> slots,
                                                   Primitive& primitive) noexcept {
    // section 머티리얼(override 또는 메시 슬롯 — UE GetMaterial 순서)을 정한다.
    if (!primitive.materialsUsed) {
        if (!primitive.materials.TryResize(sections) ||
            !primitive.materialIds.TryResize(sections)) {
            primitive.prepareError = ErrorCode::OutOfMemory;
            return false;
        }

        primitive.lacksMaterial = false;
        primitive.usesRuntimeMaterial = false;
        for (usize section = 0; section < sections; ++section) {
            // slots가 없으면 실행 중 만든 메시다. 슬롯은 컴포넌트가 안다.
            const SceneMaterialRef material =
                slots.IsEmpty() ? component.SectionMaterial(static_cast<uint32>(section))
                                : component.RenderMaterial(slots[section]);
            auto used = connection_->UseMaterial(material, MaterialUserKind::Measured);
            if (!used) {
                Log::Warning(LogRenderScene,
                             "Material {Asset} could not be requested for rendering "
                             "({Error}); the section is drawn with the engine default "
                             "material",
                             LoggedMaterialAsset(material), ErrorCodeName(used.Error()));
            }

            primitive.lacksMaterial = primitive.lacksMaterial || !used;
            primitive.materials[section] = used ? material : SceneMaterialRef{};
            primitive.usesRuntimeMaterial =
                primitive.usesRuntimeMaterial || primitive.materials[section].IsRuntime();
            primitive.materialIds[section] = used ? used.Value() : render::RenderMaterialId{};
        }

        primitive.materialsUsed = true;
    }

    for (usize section = 0; section < primitive.materials.Size(); ++section) {
        const SceneMaterialRef material = primitive.materials[section];
        if (material.IsNull()) {
            continue;
        }

        MaterialRenderInfo materialInfo;
        if (!connection_->FindMaterial(material, materialInfo)) {
            return false;
        }

        if (materialInfo.state == MaterialRenderState::Failed) {
            // 실패한 머티리얼은 id를 비운다(렌더러가 기본 머티리얼로 그린다). 사용자는 쥐고 있어
            // 고쳐 저장하면 NoteResourcesRefreshed가 다시 그린다.
            if (!primitive.materialIds[section].IsNull()) {
                Log::Warning(LogRenderScene,
                             "Material {Asset} could not be used for rendering; the section "
                             "is drawn with the engine default material",
                             LoggedMaterialAsset(material));
                primitive.materialIds[section] = render::RenderMaterialId{};
            }

            continue;
        }

        if (materialInfo.state != MaterialRenderState::Ready) {
            return false;
        }

        // 옛 그림이 있으면 새 머티리얼의 셰이더까지 기다린다. 먼저 바꾸면 컴파일하는 동안 기본
        // 머티리얼이 보인다(Docs/Design/RocksStrata 49.5절 3항). 만들지 못한 셰이더는 기다리지
        // 않는다.
        if (ShownPredecessorOf(primitive) != nullptr &&
            connection_->ShaderReadinessOf(material) == RenderSceneShaderReadiness::Waiting) {
            return false;
        }

        primitive.materialIds[section] = connection_->MaterialIdOf(material);
    }

    return true;
}

void RenderSceneSubsystem::PreparePrimitive(Primitive& primitive) noexcept {
    ++primitive.waitFrames;
    primitive.stalled = false;
    primitive.prepareError = ErrorCode::None;
    bool ready = false;
    bool restore = false;
    bool empty = false;
    // 메시·section 머티리얼을 잡고 준비됐는지 본다(정적·skinned 공통 — 38.5d절 RS12d2). loaded는
    // 컴포넌트의 메시 사본(section 머티리얼 slot)이 왔는지다.
    const AssetLease* held = MeshLeaseOf(primitive.component);
    const ObjectHandle version = held != nullptr ? held->Object() : ObjectHandle{};
    const auto prepare = [&](auto& component, const RenderMeshKey& mesh, bool loaded) noexcept {
        // 컴포넌트가 쥔 판을 올리므로 사본이 온 뒤에 잡는다. 사본이 오지 않으면(로드 실패·메시
        // 없음) 컴포넌트에 메시가 없는 것이므로 옛 그림도 남기지 않는다.
        if (mesh.IsNull() || !loaded) {
            primitive.stalled = mesh.IsNull() || !AwaitsMeshLoad(primitive.component);
            if (primitive.stalled) {
                primitive.prepareError =
                    mesh.IsNull() ? ErrorCode::None : ErrorCode::DependencyFailed;
                DropPredecessor(primitive);
            }

            return;
        }

        if (CanRestorePredecessor(primitive, mesh)) {
            restore = true;
            return;
        }

        // 기다리는 동안 LOD가 바뀌었으면 새 LOD로 다시 잡는다.
        if (primitive.meshUsed && primitive.mesh != mesh) {
            ReleaseUses(primitive);
        }

        if (!primitive.meshUsed) {
            auto used = connection_->UseMesh(mesh, held);
            if (!used) {
                // 다음 프레임에 다시 잡는다(할당 실패·id 한도는 풀릴 수 있다).
                primitive.prepareError = used.Error();
                if (!primitive.meshErrorReported) {
                    primitive.meshErrorReported = true;
                    Log::Error(LogRenderScene,
                               "A mesh primitive could not use its mesh {Asset} LOD {Lod}: {Error}",
                               mesh.asset, mesh.lod, ErrorCodeName(used.Error()));
                }

                return;
            }

            primitive.mesh = mesh;
            primitive.meshId = used.Value();
            primitive.meshUsed = true;
        }

        MeshRenderInfo info;
        const bool found = connection_->FindMesh(mesh, info);
        const bool failed = found && info.state == MeshRenderState::Failed;
        primitive.prepareError = failed ? info.error : ErrorCode::None;
        // 빈 메시는 그릴 것도 기다릴 것도 없다(MeshAnimationAssets 5.5.2절 5) — 옛 그림을 바로
        // 뺀다.
        empty = found && info.state == MeshRenderState::Empty;
        if (empty) {
            primitive.stalled = true;
            if (primitive.predecessor != NoPrimitive) {
                DropInstance(primitive.predecessor);
                primitive.predecessor = NoPrimitive;
            }

            return;
        }

        // 같은 판의 새 LOD가 실패하면 앞 LOD로 가리지 않는다(캐시가 까닭을 남겼다 — MeshEditor
        // 13.3절 MXR17).
        if (failed && primitive.predecessor != NoPrimitive) {
            const RenderMeshKey& drawn = primitives_[primitive.predecessor].mesh;
            if (drawn.asset == mesh.asset && drawn.version == mesh.version &&
                drawn.lod != mesh.lod) {
                DropPredecessor(primitive);
            }
        }

        if (!found || info.desc == nullptr) {
            primitive.stalled = failed;
            return;
        }

        // 다른 메시를 그리는 옛 인스턴스를 대신하면 장치 버퍼까지 기다린다(먼저 바꾸면 그동안
        // 빈다). 버퍼를 만들지 못했으면 고쳐 저장할 때까지 옛 그림을 둔다.
        const Primitive* const shown = ShownPredecessorOf(primitive);
        if (shown != nullptr && shown->mesh != mesh && info.state != MeshRenderState::Ready) {
            primitive.stalled = failed;
            return;
        }

        ready = PrepareSectionMaterials(component, info.sectionMaterialIndices.Size(),
                                        info.sectionMaterialIndices, primitive);
    };
    if (primitive.kind == render::RenderInstanceKind::SkinnedMesh) {
        (void)world_->With<SkinnedMeshComponent>(
            primitive.component, [&](SkinnedMeshComponent& component) noexcept {
                prepare(component,
                        RenderMeshKey{component.GetSkinnedAsset().asset,
                                      static_cast<uint32>(component.RenderLod()),
                                      RenderMeshKind::Skinned, version},
                        component.LoadedSkinnedMesh() != nullptr);
            });
    } else {
        // 실행 중 만든 메시가 먼저다(기다릴 자원이 없다).
        bool runtime = false;
        (void)world_->With<MeshComponent>(
            primitive.component, [&](MeshComponent& component) noexcept {
                const SharedPtr<SceneMesh> mesh = component.RuntimeMesh();
                runtime = static_cast<bool>(mesh);
                ready = runtime && PrepareRuntimeMesh(component, mesh, primitive);
            });
        const bool hasAsset =
            !runtime && world_->With<StaticMeshComponent>(
                            primitive.component, [&](StaticMeshComponent& component) noexcept {
                                prepare(component,
                                        RenderMeshKey{component.GetStaticMesh().asset,
                                                      static_cast<uint32>(component.RenderLod()),
                                                      RenderMeshKind::Static, version},
                                        component.HasLoadedMeshInfo());
                            });
        if (!runtime && !hasAsset) {
            // 그릴 메시가 없어진 컴포넌트다 — 옛 그림도 남기지 않는다.
            primitive.stalled = true;
            DropPredecessor(primitive);
        }
    }

    if (restore) {
        RestorePredecessor(primitive);
        return;
    }

    ready = ready && PreparePolyteOverrides(primitive) && !AwaitsTextures(primitive);
    if (!ready) {
        if (primitive.waitFrames > RenderSceneLongWaitFrames && !primitive.waitReported && !empty) {
            primitive.waitReported = true;
            Log::Info(
                LogRenderScene,
                "The mesh primitive of component #{Slot} has waited {Frames} frames for its "
                "mesh, materials or textures (mesh {Asset} LOD {Lod}; a runtime mesh has no asset)",
                primitive.component.slot, static_cast<uint64>(primitive.waitFrames),
                primitive.mesh.asset, primitive.mesh.lod);
        }

        return;
    }

    if (CanSwapMesh(primitive)) {
        StartMeshSwap(primitive);
        return;
    }

    (void)AssignInstance(primitive);
}

bool RenderSceneSubsystem::AssignInstance(Primitive& primitive) noexcept {
    auto instance = AllocateInstance();
    if (!instance) {
        primitive.prepareError = instance.Error();
        return false;
    }

    primitive.instance = instance.Value();
    instancePrimitives_[instance.Value().slot.index] =
        static_cast<uint32>(&primitive - primitives_.Data());
    if (primitive.placementSeen == 0) {
        (void)NotePlacement(primitive);
    }

    primitive.lighting = FindLighting(primitive);
    primitive.state = PrimitiveState::Live;
    primitive.addSent = false;
    primitive.transformDirty = false;
    primitive.velocityReset = false;
    return true;
}

bool RenderSceneSubsystem::IsInLeavingLevel(ObjectHandle component) const noexcept {
    const auto level = world_->GetActorLevel(world_->GetOwningActor(component));
    const auto leaving =
        level ? world_->IsLevelPendingDestroy(level.Value()) : Result<bool>::Failure(level.Error());
    return leaving && leaving.Value();
}

bool RenderSceneSubsystem::IsInReadyCell(const Primitive& primitive) const noexcept {
    if (!render::CanHaveLightmap(primitive.kind) &&
        primitive.kind != render::RenderInstanceKind::InstancedStaticMesh) {
        return false;
    }

    const auto level = world_->GetActorLevel(world_->GetOwningActor(primitive.component));
    return level && staticLighting_.IsReadyCell(level.Value());
}

RenderSceneInstanceLighting
RenderSceneSubsystem::FindLighting(const Primitive& primitive) const noexcept {
    if (primitive.kind == render::RenderInstanceKind::InstancedStaticMesh) {
        return FindInstancesLighting(primitive);
    }

    if (!render::CanHaveLightmap(primitive.kind)) {
        return RenderSceneInstanceLighting{};
    }

    bool movable = true;
    (void)world_->With<MeshComponent>(
        primitive.component, [&movable](MeshComponent& component) noexcept {
            movable = component.Mobility() == ComponentMobility::Movable;
        });
    // 움직이는 물체는 변환이 바뀔 때마다 여기로 온다. 물을 것이 없으면 메시도 찾지 않는다.
    if (movable && unbuiltLightmapQuery_.find == nullptr) {
        return RenderSceneInstanceLighting{};
    }

    MeshRenderInfo info;
    if (!connection_->FindMesh(primitive.mesh, info) || info.desc == nullptr) {
        return RenderSceneInstanceLighting{};
    }

    RenderSceneInstanceLighting lighting;
    if (!movable) {
        lighting = staticLighting_.FindInstance(*world_, primitive.component, info.lightmapLod,
                                                info.lightmapTexCoordIndex, primitive.mesh.asset);
    }

    // 라이트맵 UV 채널이 없는 메시는 렌더러가 라이트맵을 가진 인스턴스를 거부한다. 굽기에서 빛을
    // 가린 것은 그대로 남는다.
    if (info.lightmapTexCoordIndex >= info.desc->texCoordCount) {
        lighting.desc = render::RenderStaticLightingDesc{};
        return lighting;
    }

    if (lighting.desc.atlas.IsNull() && unbuiltLightmapQuery_.find != nullptr) {
        const RenderUnbuiltLightmap unbuilt =
            unbuiltLightmapQuery_.find(unbuiltLightmapQuery_.context, *world_, primitive.component);
        ROCKS_ASSERT(unbuilt.innerResolution <= render::RenderUnbuiltLightmapMaxResolution);
        if (unbuilt.innerResolution != 0) {
            lighting.unbuilt.innerResolution = unbuilt.innerResolution;
            lighting.unbuilt.texCoordIndex = info.lightmapTexCoordIndex;
            lighting.unbuilt.mark = unbuilt.mark;
        }
    }

    return lighting;
}

RenderSceneInstanceLighting
RenderSceneSubsystem::FindInstancesLighting(const Primitive& primitive) const noexcept {
    LightBakeInstanceQuery query;
    query.component = primitive.component;
    query.mesh = primitive.mesh.asset;
    bool isStatic = false;
    bool hasOrigin = false;
    (void)world_->With<InstancedStaticMeshComponent>(
        primitive.component, [&](InstancedStaticMeshComponent& component) noexcept {
            isStatic = component.Mobility() == ComponentMobility::Static &&
                       !component.HasUnbakedInstances();
            const BakedInstanceOrigin& origin = component.BakedOrigin();
            hasOrigin = !origin.component.IsNull();
            if (hasOrigin) {
                query.component = origin.component;
                query.group = origin.group;
            }

#if ROCKS_WITH_EDITOR_DATA
            // 견줄 쪽이 없으면 인스턴스를 훑지 않는다.
            if (isStatic && !primitive.placementSettling &&
                GetLightingValidityProvider() != nullptr) {
                query.placedHash = component.BakedPlacementHash();
            }
#endif
        });
    RenderSceneInstanceLighting lighting;
    if (isStatic && !primitive.placementSettling) {
        lighting = staticLighting_.FindInstances(*world_, query);
    }

    // 굽지 않은 묶음은 레벨의 지문에 드러나지 않아 다시 구우라는 알림이 없다. 그림자를 이동
    // 물체로 그려 사라지지 않게 한다(IGD163).
    lighting.isMovingCaster = !isStatic || (hasOrigin && !lighting.isBaked);
    return lighting;
}

bool RenderSceneSubsystem::NotePlacement(Primitive& primitive) const noexcept {
    if (primitive.kind != render::RenderInstanceKind::InstancedStaticMesh ||
        primitive.state == PrimitiveState::Free || primitive.state == PrimitiveState::Replaced) {
        return false;
    }

    uint64 revision = 0;
    bool ownsPlacement = false;
    (void)world_->With<InstancedStaticMeshComponent>(
        primitive.component, [&](InstancedStaticMeshComponent& component) noexcept {
            revision = component.BakedPlacementRevision();
            ownsPlacement = component.BakedOrigin().component.IsNull();
        });
    const bool isFirst = primitive.placementSeen == 0;
    if (revision == 0 || (revision == primitive.placementSeen && !primitive.placementSettling)) {
        return false;
    }

    // 자리를 쓰는 쪽이 따로 있으면 판이 멎기를 그쪽이 기다린다.
    primitive.placementSettling = revision != primitive.placementSeen && !isFirst &&
                                  ownsPlacement && world_->Kind() == WorldKind::Editor;
    primitive.placementSeen = revision;
    return true;
}

void RenderSceneSubsystem::SetUnbuiltLightmapQuery(
    const RenderUnbuiltLightmapQuery& query) noexcept {
    unbuiltLightmapQuery_ = query;
    InvalidateUnbuiltLightmaps();
}

void RenderSceneSubsystem::UpdateLighting(uint32 index) noexcept {
    Primitive& primitive = primitives_[index];
    // 파괴 대기 Level의 물체는 사라질 때까지 지금 라이트맵을 지킨다(RenderSceneStaticLighting이
    // atlas를 쥐고 있다). 다시 물으면 그 한 프레임 동안 굽지 않은 모습이 된다. 굽는 중의 미리보기를
    // 켜고 끄는 것은 World 전체가 함께 따른다(광원도 같다).
    const RenderSceneInstanceLighting lighting = FindLighting(primitive);
    const bool isKept = IsInLeavingLevel(primitive.component) &&
                        !RenderSceneStaticLighting::IsPreviewed(primitive.lighting) &&
                        !RenderSceneStaticLighting::IsPreviewed(lighting);
    if (isKept || lighting.IsSame(primitive.lighting)) {
        return;
    }

    // 인스턴스 묶음에는 라이트맵이 없어 플래그만 바뀐다. BuildChanges가 싣는다.
    if (primitive.kind == render::RenderInstanceKind::InstancedStaticMesh) {
        primitive.lighting = lighting;
        return;
    }

    const render::RenderInstanceId old = primitive.instance;
    const bool sent = primitive.addSent;
    // 새 id를 먼저 얻어 옛 index와 겹치지 않는다.
    const bool assigned = AssignInstance(primitive);
    if (sent && !removes_.TryPushBack(old)) {
        // 제거를 잃으면 렌더러에 인스턴스가 남는다 — 계약을 지킬 수 없다.
        Log::Fatal(LogRenderScene, "Render scene could not queue an instance removal");
    }

    (void)freeInstances_.TryPushBack(old.slot.index);
    if (assigned) {
        primitive.relit = primitive.relit || sent;
        return;
    }

    // 새 id가 없으면 옛 인스턴스를 거둔다(놓인 atlas를 가리킬 수 없다). 컴포넌트의 것이면 다음
    // Prepare가 다시 보내고, 대신할 것을 기다리던 옛것이면 끝낸다.
    primitive.instance = render::RenderInstanceId{};
    primitive.addSent = false;
    primitive.relit = false;
    if (!primitive.superseded) {
        primitive.state = PrimitiveState::Pending;
        return;
    }

    for (Primitive& owner : primitives_) {
        if (owner.predecessor == index) {
            owner.predecessor = NoPrimitive;
            owner.canRestorePredecessor = false;
        }
    }

    FreePrimitive(index);
}

Result<void> RenderSceneSubsystem::BuildChanges(FrameArena& arena,
                                                render::SceneChangeList& out) noexcept {
    out = render::SceneChangeList{};
    if (world_ == nullptr) {
        return Result<void>::Success();
    }

    ++changesBuilt_;
    // 새 인스턴스를 이번에 보내는 것마다 대신하던 옛 인스턴스의 제거를 함께 싣는다.
    for (Primitive& primitive : primitives_) {
        primitive.removeInFlight = false;
    }

    usize replaceCount = 0;
    for (const Primitive& primitive : primitives_) {
        if (primitive.state == PrimitiveState::Live && !primitive.addSent &&
            primitive.predecessor != NoPrimitive && IsSendable(primitive)) {
            primitives_[primitive.predecessor].removeInFlight = true;
            ++replaceCount;
        }
    }

    const usize swapCount = MarkMeshSwaps();
    usize addCount = 0;
    usize moveCount = 0;
    for (const Primitive& primitive : primitives_) {
        if (primitive.state != PrimitiveState::Live) {
            continue;
        }

        addCount += primitive.addSent ? 0u : 1u;
        moveCount += primitive.addSent && primitive.transformDirty ? 1u : 0u;
    }

    auto adds = arena.TryNewArray<render::RenderInstanceAdd>(addCount);
    auto moves = arena.TryNewArray<render::RenderInstanceTransform>(moveCount);
    auto swaps = arena.TryNewArray<render::RenderInstanceMeshUpdate>(swapCount);
    if (!adds || !moves || !swaps) {
        return Result<void>::Failure(!adds ? adds.Error() : !moves ? moves.Error() : swaps.Error());
    }

    // 선택 표시나 섹션 값이 바뀌었으면(49.5절 SP-RN2b·49.10절 SP-RN2d) 보낸 인스턴스마다 다시 보고
    // 다른 것만 플래그·섹션 상태 갱신으로 싣는다(상한은 각각 보낸 인스턴스 수).
    // 실행 중 메시가 구간을 끄고 켠 인스턴스(DynamicMesh 4.4절)도 섹션 상태를 싣는다.
    const bool selectionScan = selectionSerial_ != selectionSerialSent_;
    // 한 점 그림자 CVar(30.6.10절 RS7e4c)도 바뀌면 보낸 인스턴스의 플래그를 다시 싣는다.
    const bool forcesSingleSample = shadow_settings::ForceSingleSampleStationaryVar.GetOrDefault();
    const bool singleSampleScan = forcesSingleSample != forcesSingleSampleSent_;
    forcesSingleSampleInFlight_ = forcesSingleSample;
    if (selectionScan) {
        // 지형(BuildTerrainChanges)도 여기서 정한 외곽선 번호를 쓴다.
        editorOutlines_.Assign();
    }

    usize flagCapacity = 0;
    for (const Primitive& primitive : primitives_) {
        const bool rereads =
            primitive.addSent && (selectionScan || singleSampleScan ||
                                  primitive.HasNewVisibility() || primitive.HasNewCasterFlags());
        flagCapacity += primitive.state == PrimitiveState::Live && rereads ? 1u : 0u;
    }

    auto flagUpdates = arena.TryNewArray<render::RenderInstanceFlagsUpdate>(flagCapacity);
    auto sectionUpdates = arena.TryNewArray<render::RenderInstanceSectionStates>(flagCapacity);
    if (!flagUpdates || !sectionUpdates) {
        return Result<void>::Failure(!flagUpdates ? flagUpdates.Error() : sectionUpdates.Error());
    }

    usize flagCount = 0;
    usize sectionCount = 0;
    selectionSerialInFlight_ = selectionSerial_;

    usize add = 0;
    usize move = 0;
    usize meshSwap = 0;
    usize skinnedCount = 0;
    for (const Primitive& primitive : primitives_) {
        skinnedCount += (primitive.state == PrimitiveState::Live || primitive.swapInFlight) &&
                                primitive.kind == render::RenderInstanceKind::SkinnedMesh
                            ? 1u
                            : 0u;
    }

    auto poses = arena.TryNewArray<render::RenderSkinPose>(skinnedCount);
    auto cloths = arena.TryNewArray<render::RenderClothUpdate>(skinnedCount);
    if (!poses || !cloths) {
        return Result<void>::Failure(!poses ? poses.Error() : cloths.Error());
    }

    SceneMeshChanges meshChanges;
    if (auto counted = AllocateSceneMeshChanges(arena, meshChanges); !counted) {
        return counted;
    }

    usize pose = 0;
    usize cloth = 0;
    for (Primitive& primitive : primitives_) {
        const bool needsSwap = primitive.swapInFlight;
        if ((primitive.state != PrimitiveState::Live && !needsSwap) || primitive.removeInFlight) {
            continue;
        }

        // 메시·머티리얼 추가가 렌더러에 갔거나 이번 packet에 실린 인스턴스만 추가한다(방어 — 리뷰).
        const bool needsAdd = !needsSwap && !primitive.addSent && IsSendable(primitive);
        // 행을 물려주는 것은 이동과 곡선만 싣는다. 플래그와 섹션 상태는 교체가 새 값으로 싣는다.
        const bool sendsValues = primitive.addSent && !primitive.swapOutInFlight;
        Span<const uint8> sectionStates;
        const bool needsMove = primitive.addSent && primitive.transformDirty;
        const bool meshSectionsChanged = sendsValues && primitive.HasNewVisibility();
        const bool readsEditor =
            needsAdd || needsSwap || meshSectionsChanged || (selectionScan && sendsValues);
        // 입자 행은 섹션이 없다.
        const EditorSections* sections =
            readsEditor && primitive.kind != render::RenderInstanceKind::Particles
                ? EditorSectionsOf(primitive.component)
                : nullptr;
        const uint32 selection = readsEditor ? EditorSelectionFlagsOf(primitive.component, sections)
                                             : primitive.selectionSent;
        const bool needsFlags =
            sendsValues && (singleSampleScan || selection != primitive.selectionSent ||
                            primitive.HasNewCasterFlags());
        const uint64 sectionRevision = sections != nullptr ? sections->revision : 0;
        const bool needsSections =
            meshSectionsChanged ||
            (sendsValues && readsEditor && sectionRevision != primitive.sectionRevisionSent);
        if (needsAdd || needsSwap || needsSections) {
            auto states = BuildSectionStates(arena, primitive.sceneMesh.Get(), primitive.mesh,
                                             sections, render::RenderSectionStateMask);
            if (!states) {
                return Result<void>::Failure(states.Error());
            }

            sectionStates = states.Value();
            primitive.sectionRevisionInFlight = sectionRevision;
            primitive.visibilityRevisionInFlight = primitive.VisibilityRevision();
        }

        if (needsSections) {
            render::RenderInstanceSectionStates& entry = sectionUpdates.Value()[sectionCount++];
            entry.id = primitive.instance;
            entry.states = sectionStates;
            primitive.sectionUpdateInFlight = true;
        }

        // skinned pose(38.5d절 RS12d2): 추가가 갔거나 이번에 실리는 인스턴스에 새 skinning frame만
        // 싣는다(pose 목록은 PathTracing 누적을 지운다 — 38.5b절).
        // 메시를 바꾸는 행에는 새 메시의 것만 싣는다.
        if (primitive.kind == render::RenderInstanceKind::SkinnedMesh &&
            (sendsValues || needsAdd || needsSwap)) {
            if (auto built = BuildSkinPose(arena, primitive, poses.Value()[pose]); !built) {
                return Result<void>::Failure(built.Error());
            } else if (built.Value()) {
                ++pose;
            }

            // 천 결과(천 14.3절 CX8c): 매 packet 싣는다(값이 같으면 렌더러가 움직이지 않음으로
            // 본다).
            if (auto built = BuildClothUpdate(arena, primitive, cloths.Value()[cloth]); !built) {
                return Result<void>::Failure(built.Error());
            } else if (built.Value()) {
                ++cloth;
            }
        }

        if (primitive.sceneMesh && (primitive.addSent || needsAdd)) {
            AppendSceneMeshChanges(primitive, meshChanges);
        }

        // 입자 행의 bounds(Plume 10.18.3절)는 추가가 간 행에 갱신으로 싣는다. 추가는 지금 값을
        // 싣는다.
        if (primitive.kind == render::RenderInstanceKind::Particles && primitive.addSent) {
            ParticleRow* row =
                particleRows_.Find(static_cast<uint32>(&primitive - primitives_.Data()));
            if (row != nullptr && row->boundsDirty) {
                meshChanges.bounds[meshChanges.boundsCount++] = {primitive.instance, row->bounds};
                row->boundsDirty = false;
                row->boundsInFlight = true;
            }
        }

        if (!needsAdd && !needsSwap && !needsMove && !needsFlags) {
            continue;
        }

        Mat4d matrix;
        Vec3d location;
        uint32 flags = 0;
        Color wireframeColor;
        render::RenderCustomDepthDesc customDepth;
        render::RenderInstanceDesc distances;
        auto customData = Result<Span<const float>>::Success({});
        const bool isParticles = primitive.kind == render::RenderInstanceKind::Particles;
        // 모든 행이 같은 PrimitiveComponent 값을 읽는다(Plume 10.18.3절 — 메시와 입자 공용).
        (void)world_->With<PrimitiveComponent>(
            primitive.component, [&](PrimitiveComponent& component) noexcept {
                // 이동만 싣는 행은 렌더러에 있는 플래그 그대로다.
                if (needsAdd || needsSwap || needsFlags) {
                    primitive.isStandby = component.IsRenderStandby();
                }

                ReadPrimitiveRowValues(component, matrix, location, wireframeColor, customDepth,
                                       distances, flags);
                if (needsAdd) {
                    // packet은 컴포넌트가 값을 바꾼 뒤에도 읽힌다.
                    customData = CopyToArena(arena, component.CustomPrimitiveData());
                }
            });
        if (!customData) {
            return Result<void>::Failure(customData.Error());
        }

        // setter가 render state를 다시 만들어 늘 추가로 실린다.
        auto virtualTexture = Result<render::RenderPrimitiveVirtualTextureDesc>::Success({});
        // 메시 몫: WPO·뒷면·거리장 bias·가상 텍스처와 정적 조명 플래그다. 입자 행은
        // RenderInstanceDesc 기본값(WPO 평가 참·뒷면 거짓·bias 0)이고 정적 조명이 없다. 입자 행은
        // 컴포넌트가 메시 파생이라도 메시 몫을 읽지 않는다.
        if (!isParticles) {
            (void)world_->With<MeshComponent>(
                primitive.component, [&](MeshComponent& component) noexcept {
                    if (needsAdd) {
                        virtualTexture = BuildVirtualTextureDesc(arena, component);
                    }

                    // 그리기 거리와 WPO 평가(Renderer 53.5절 FU5)다. setter가 render state를 다시
                    // 만들어 늘 추가로 실린다.
                    distances.evaluateWorldPositionOffset =
                        component.EvaluatesWorldPositionOffset();
                    distances.worldPositionOffsetDisableDistance =
                        component.WorldPositionOffsetDisableDistance();
                    distances.worldPositionOffsetWritesVelocity =
                        component.WorldPositionOffsetWritesVelocity();
                    // 뒷면 그리기(Renderer 53.3절)다. 바꾸는 쪽이 render state를 다시 만들어 늘
                    // 추가로 실린다.
                    distances.drawBackFaces = component.DrawsBackFaces();
                    // 거리장 자기 그림자 거리(Renderer 37.5i절 RD4b)다. setter와 메시 로드가 render
                    // state를 다시 만들어 늘 추가로 실린다.
                    distances.distanceFieldSelfShadowBias =
                        component.EffectiveDistanceFieldSelfShadowBias();
                    const bool movable = component.Mobility() == ComponentMobility::Movable;
                    // 정적 그림자(Renderer 30.6.6절 RS7e2c)다. 구운 결과가 바뀌면 인스턴스를 다시
                    // 만든다(인스턴스 묶음은 플래그만 보낸다).
                    if (primitive.kind != render::RenderInstanceKind::SkinnedMesh && !movable &&
                        component.CastsShadow() && component.CastsStaticShadow()) {
                        flags |= primitive.lighting.CasterFlags();
                    }

                    // 볼륨 라이트맵의 한 점 그림자(Renderer 30.6.10절 RS7e4c)다. 라이트맵이 없는
                    // 정적 물체에는 CSM 밖의 정적 그림자를 받을 다른 길이 없어 늘 켠다(UE는 켜지
                    // 않는다).
                    if (forcesSingleSample ||
                        component.UsesSingleSampleShadowFromStationaryLights() ||
                        component.LightmapType() == LightmapType::ForceVolumetric ||
                        (!movable && primitive.lighting.desc.atlas.IsNull())) {
                        flags |= render::RenderInstanceSingleSampleStationaryShadow;
                    }
                });
            if (!virtualTexture) {
                return Result<void>::Failure(virtualTexture.Error());
            }

            // Polyte를 쓰지 않거나 Masked 머티리얼에도 쓴다(Docs/Design/Polyte 1.3절). Masked를
            // 강제하는 설정은 정적 메시에만 있다(UE와 같다).
            (void)world_->With<SkinnedMeshComponent>(
                primitive.component, [&](SkinnedMeshComponent& component) noexcept {
                    if (component.DisallowsNanite() || component.ForcesDisableNanite()) {
                        flags |= render::RenderInstanceNoPolyte;
                    }
                });
            (void)world_->With<StaticMeshComponent>(
                primitive.component, [&](StaticMeshComponent& component) noexcept {
                    if (component.DisallowsNanite() || component.ForcesDisableNanite()) {
                        flags |= render::RenderInstanceNoPolyte;
                    }

                    if (component.ForcesNaniteForMasked()) {
                        flags |= render::RenderInstancePolyteForceMasked;
                    }

                    if (component.DrawsOnlyAsPolyte()) {
                        flags |= render::RenderInstancePolyteOnly;
                    }
                });
        }

        // 대기 중인 것은 장면에 두고 아무 데도 그리지 않는다(Hlod 6.3절).
        if (primitive.isStandby) {
            flags &= ~StandbyClearedFlags;
        }

        flags |= selection;

#if ROCKS_WITH_EDITOR_DATA
        // 끌어 놓기의 미리보기는 picking에 걸리지 않는다(RocksStrata 42.10절 6 — 걸리면 자기 위로
        // 거듭 올라온다).
        if (world_->IsEditorPreviewActor(world_->GetOwningActor(primitive.component))) {
            flags |= render::RenderInstanceEditorUnpickable;
        }
#endif

        primitive.selectionInFlight = selection;
        primitive.casterFlagsInFlight = primitive.lighting.CasterFlags();
        Span<const render::RenderMaterialId> sectionMaterials;
        Span<const render::RenderMaterialId> polyteMaterials;
        if (needsAdd || needsSwap) {
            auto materials =
                CopyToArena<render::RenderMaterialId>(arena, primitive.materialIds.View());
            if (!materials) {
                return Result<void>::Failure(materials.Error());
            }

            sectionMaterials = materials.Value();
            auto overrides = CopyPolyteOverrides(arena, primitive);
            if (!overrides) {
                return Result<void>::Failure(overrides.Error());
            }

            polyteMaterials = overrides.Value();
        }

        if (needsSwap) {
            render::RenderInstanceMeshUpdate& entry = swaps.Value()[meshSwap++];
            entry.id = RowOf(primitive);
            entry.mesh = primitive.meshId;
            entry.sectionMaterials = sectionMaterials;
            entry.polyteSectionMaterials = polyteMaterials;
            entry.sectionStates = sectionStates;
            entry.flags = flags;
            entry.staticLighting = primitive.lighting.desc;
            entry.unbuiltLightmap = primitive.lighting.unbuilt;
        } else if (needsAdd) {
            render::RenderInstanceAdd& entry = adds.Value()[add++];
            entry.id = primitive.instance;
            entry.desc.kind = primitive.kind;
            entry.desc.mesh = primitive.meshId;
            entry.desc.localToWorld = matrix;
            entry.desc.actorWorldPosition = location;
            entry.desc.flags = flags;
            entry.desc.wireframeColor = wireframeColor;
            entry.desc.customDepth = customDepth;
            entry.desc.virtualTexture = virtualTexture.Value();
            entry.desc.maxDrawDistance = distances.maxDrawDistance;
            entry.desc.minDrawDistance = distances.minDrawDistance;
            entry.desc.evaluateWorldPositionOffset = distances.evaluateWorldPositionOffset;
            entry.desc.worldPositionOffsetDisableDistance =
                distances.worldPositionOffsetDisableDistance;
            entry.desc.worldPositionOffsetWritesVelocity =
                distances.worldPositionOffsetWritesVelocity;
            entry.desc.distanceFieldSelfShadowBias = distances.distanceFieldSelfShadowBias;
            entry.desc.drawBackFaces = distances.drawBackFaces;
            entry.desc.shadowCacheBehavior = distances.shadowCacheBehavior;
            entry.desc.sectionMaterials = sectionMaterials;
            entry.desc.polyteSectionMaterials = polyteMaterials;
            entry.desc.sectionStates = sectionStates;
            if (primitive.kind == render::RenderInstanceKind::SplineMesh) {
                (void)world_->With<SplineMeshComponent>(
                    primitive.component, [&entry](SplineMeshComponent& component) noexcept {
                        entry.desc.splineMesh = component.RenderDesc();
                        entry.desc.localBounds = SplineMeshRenderBounds(component.Curve());
                        // 저장된 값은 setter를 지나지 않았을 수 있다.
                        const float limit = component.VirtualTextureMainPassMaxDrawDistance();
                        entry.desc.virtualTexture.mainPassMaxDrawDistance =
                            component_checks::NonNegative(limit) ? limit : 0.0f;
                    });
                primitive.splineDirty = false;
            }

            entry.desc.translucencySortPriority = distances.translucencySortPriority;
            entry.desc.translucencySortDistanceOffset = distances.translucencySortDistanceOffset;
            if (isParticles) {
                // 메시·section 머티리얼·section 상태가 없다(Renderer 53.13절). bounds는 지금
                // 값이다.
                if (ParticleRow* row =
                        particleRows_.Find(static_cast<uint32>(&primitive - primitives_.Data()))) {
                    entry.desc.localBounds = row->bounds;
                    entry.desc.occlusionTest = row->occlusionTest;
                    row->boundsDirty = false;
                }
            }

            entry.desc.customPrimitiveData = customData.Value();
            primitive.customDataDirty = false;
            entry.desc.staticLighting = primitive.lighting.desc;
            entry.desc.unbuiltLightmap = primitive.lighting.unbuilt;
            primitive.addInFlight = true;
            primitive.transformDirty = false;
            // 새 인스턴스는 이전 변환이 없다.
            primitive.velocityReset = false;
        } else {
            if (needsMove) {
                render::RenderInstanceTransform& entry = moves.Value()[move++];
                entry.id = primitive.instance;
                entry.localToWorld = matrix;
                entry.actorWorldPosition = location;
                entry.teleport = primitive.velocityReset;
                primitive.transformInFlight = true;
                primitive.transformDirty = false;
                primitive.velocityResetInFlight = primitive.velocityReset;
                primitive.velocityReset = false;
            }

            if (needsFlags) {
                render::RenderInstanceFlagsUpdate& entry = flagUpdates.Value()[flagCount++];
                entry.id = primitive.instance;
                entry.flags = flags;
                primitive.selectionUpdateInFlight = true;
            }
        }
    }

    auto removes = arena.TryNewArray<render::RenderInstanceId>(removes_.Size() + replaceCount);
    if (!removes) {
        return Result<void>::Failure(removes.Error());
    }

    usize remove = 0;
    for (const render::RenderInstanceId instance : removes_) {
        removes.Value()[remove++] = instance;
    }

    for (const Primitive& primitive : primitives_) {
        // 구운 조명이 바뀌어 새 id를 받은 옛 인스턴스는 렌더러에 없다.
        if (primitive.removeInFlight && primitive.addSent) {
            removes.Value()[remove++] = primitive.instance;
        }
    }

    removesInFlight_ = removes_.Size();
    out.adds = Span<const render::RenderInstanceAdd>(adds.Value().Data(), add);
    out.meshUpdates = Span<const render::RenderInstanceMeshUpdate>(swaps.Value().Data(), meshSwap);
    out.transforms = Span<const render::RenderInstanceTransform>(moves.Value().Data(), move);
    out.flagUpdates =
        Span<const render::RenderInstanceFlagsUpdate>(flagUpdates.Value().Data(), flagCount);
    out.sectionStateUpdates = Span<const render::RenderInstanceSectionStates>(
        sectionUpdates.Value().Data(), sectionCount);
    out.removes = Span<const render::RenderInstanceId>(removes.Value().Data(), remove);
    out.boundsUpdates = meshChanges.bounds.Left(meshChanges.boundsCount);
    out.skinPoses = Span<const render::RenderSkinPose>(poses.Value().Data(), pose);
    out.clothUpdates = Span<const render::RenderClothUpdate>(cloths.Value().Data(), cloth);
    if (auto built = BuildPolyteOverrides(arena, out); !built) {
        return built;
    }

    if (auto built = BuildMeshPrepares(arena, out); !built) {
        return built;
    }

    if (auto built = BuildGroupUpdates(arena, out); !built) {
        return built;
    }

    if (auto built = BuildSplineMeshUpdates(arena, out); !built) {
        return built;
    }

    if (auto built = BuildCustomPrimitiveDataUpdates(arena, out); !built) {
        return built;
    }

    if (auto built = BuildParameterCollectionUpdates(arena, out); !built) {
        return built;
    }

    if (auto built = BuildInstanceLods(arena, out); !built) {
        return built;
    }

    if (auto built = BuildIndirectMeshes(arena, out); !built) {
        return built;
    }

    // SVT 요청(48.9절 2)은 추가가 렌더러에 갔거나 이번 packet에 실린 것만 싣는다.
    auto requests = arena.TryNewArray<render::RenderSparseVolumeTextureRequest>(
        sparseVolumeTextureRequests_.Size());
    if (!requests) {
        return Result<void>::Failure(requests.Error());
    }

    usize request = 0;
    for (const SparseVolumeTextureRequest& pending : sparseVolumeTextureRequests_) {
        render::RenderSparseVolumeTextureId id;
        if (connection_ != nullptr &&
            connection_->FindSendableSparseVolumeTexture(pending.svt, id)) {
            requests.Value()[request] = pending.request;
            requests.Value()[request].id = id;
            ++request;
        }
    }

    out.sparseVolumeTextureRequests =
        Span<const render::RenderSparseVolumeTextureRequest>(requests.Value().Data(), request);
    // 아직 보내지 않은 인스턴스 수(30.3절 RS7b4 — 렌더러가 적재 중 반사 capture를 미룬다)다.
    // 적재 중 지정 cube 수는 BuildLightChanges가 더한다(RS7b5a).
    // 올라오는 구운 조명 자료와 라이트맵 atlas도 센다(30.6.11절 RS7e1). 셀의 볼륨은 capture가
    // 기다리지 않는다.
    out.pendingLoads = PendingPrimitives() + staticLighting_.PendingLoads();
    if (auto built = staticLighting_.BuildChanges(arena, out); !built) {
        return built;
    }

    // 지형 component(Renderer 45.2.1절 TNR1 — 머티리얼을 기다리는 것은 pendingLoads에 더한다)다.
    if (auto built = BuildTerrainChanges(arena, out); !built) {
        return built;
    }

    if (auto built = virtualTextureVolumes_.Build(arena, out); !built) {
        return built;
    }

    if (auto built = BuildLightChanges(arena, out); !built) {
        return built;
    }

    out.texturesSettling = WaitsForTextures(out.pendingLoads);
    textureWaitEnded_ = textureWaitEnded_ || (texturesSettling_ && !out.texturesSettling);
    texturesSettling_ = out.texturesSettling;
    if (materialHolds_ && connection_ != nullptr) {
        materialHolds_->Judge(*connection_);
    }

    return Result<void>::Success();
}

bool RenderSceneSubsystem::WaitsForTextures(uint32 pendingLoads) noexcept {
    // 매 프레임 새 텍스처를 쓰기 시작하는 장면에서도 capture를 찍게 한다(초당 60프레임에서 2초).
    constexpr uint32 MaxFrames = 120;
    if (connection_ == nullptr || connection_->SettlingTextures(TextureWorld()) == 0) {
        textureSettleFrames_ = 0;
        return false;
    }

    // 로드가 남은 동안에는 어차피 찍지 않는다. 그 시간이 상한을 다 쓰지 않게 세지 않는다.
    if (pendingLoads != 0) {
        return false;
    }

    bool isSeen = false;
    for (const Optional<streaming::StreamingViewpoint>& viewpoint : textureViewpoints_) {
        isSeen = isSeen || viewpoint.HasValue();
    }

    // 아직 아무도 보지 않으면 텍스처가 얼마나 필요한지 모른다. 찍어도 볼 사람이 없으므로 세지 않고
    // 기다린다. 그러지 않으면 첫 view가 생긴 프레임에 흐린 텍스처로 찍는다.
    const bool waits = textureSettleFrames_ < MaxFrames;
    textureSettleFrames_ += isSeen && waits ? 1u : 0u;
    return waits;
}

render::RenderInstanceId
RenderSceneSubsystem::GroupTarget(const Primitive& primitive) const noexcept {
    if (!primitive.IsOwned() || primitive.kind != render::RenderInstanceKind::InstancedStaticMesh) {
        return render::RenderInstanceId{};
    }

    // 새 인스턴스를 기다리는 동안에는 앞 인스턴스가 지금 값을 받는다(ERD263).
    return PacketInstance(primitive);
}

render::RenderInstanceId
RenderSceneSubsystem::PacketInstance(const Primitive& primitive) const noexcept {
    const Primitive* drawn = PacketPrimitive(primitive);
    return drawn != nullptr ? drawn->instance : render::RenderInstanceId{};
}

const RenderSceneSubsystem::Primitive*
RenderSceneSubsystem::PacketPrimitive(const Primitive& primitive) const noexcept {
    if (primitive.addSent || primitive.addInFlight) {
        return &primitive;
    }

    if (primitive.predecessor == NoPrimitive) {
        return nullptr;
    }

    const Primitive& drawn = primitives_[primitive.predecessor];
    return drawn.kind == primitive.kind && drawn.addSent && !drawn.removeInFlight ? &drawn
                                                                                  : nullptr;
}

bool RenderSceneSubsystem::HasFailedMaterial(const Primitive& primitive) noexcept {
    if (primitive.lacksMaterial) {
        return true;
    }

    for (usize section = 0; section < primitive.materials.Size(); ++section) {
        if (!primitive.materials[section].IsNull() && primitive.materialIds[section].IsNull()) {
            return true;
        }
    }

    return false;
}

Result<void> RenderSceneSubsystem::BuildGroupUpdates(FrameArena& arena,
                                                     render::SceneChangeList& out) noexcept {
    usize capacity = 0;
    for (const Primitive& primitive : primitives_) {
        capacity += GroupTarget(primitive).slot.IsNull() ? 0u : 1u;
    }

    if (capacity == 0) {
        return Result<void>::Success();
    }

    auto updates = arena.TryNewArray<render::RenderInstanceGroupUpdate>(capacity);
    if (!updates) {
        return Result<void>::Failure(updates.Error());
    }

    usize count = 0;
    for (Primitive& primitive : primitives_) {
        const render::RenderInstanceId target = GroupTarget(primitive);
        if (target.slot.IsNull()) {
            continue;
        }

        render::RenderInstanceGroupUpdate& update = updates.Value()[count];
        Result<bool> built = Result<bool>::Success(false);
        (void)world_->With<InstancedStaticMeshComponent>(
            primitive.component, [&](InstancedStaticMeshComponent& component) noexcept {
                // 새 장면 인스턴스는 자리를 하나도 모른다. 앞 인스턴스에 보낸 것이 있거나 거부된
                // 추가를 다시 실을 때도 모든 자리다.
                if (primitive.addInFlight) {
                    component.StartRenderChanges();
                }

                built = component.BuildRenderChanges(arena, update);
            });
        if (!built) {
            return Result<void>::Failure(built.Error());
        }

        if (built.Value()) {
            update.id = target;
            primitive.groupInFlight = true;
            ++count;
        }
    }

    out.instanceGroupUpdates =
        Span<const render::RenderInstanceGroupUpdate>(updates.Value().Data(), count);
    return Result<void>::Success();
}

Result<void> RenderSceneSubsystem::BuildSplineMeshUpdates(FrameArena& arena,
                                                          render::SceneChangeList& out) noexcept {
    // 이번 packet에 추가하거나 빼는 인스턴스는 갱신이 필요 없다. 메시의 새 판을 기다리며 그리는 옛
    // 인스턴스도 받지 않는다: 컴포넌트의 곡선은 이미 새 판의 길이에 맞춘 것이다.
    const auto isUpdated = [this](const Primitive& primitive) noexcept {
        return primitive.state == PrimitiveState::Live && primitive.addSent &&
               primitive.splineDirty && !primitive.removeInFlight &&
               primitive.kind == render::RenderInstanceKind::SplineMesh &&
               DrawsComponentMesh(primitive);
    };
    usize capacity = 0;
    for (const Primitive& primitive : primitives_) {
        capacity += isUpdated(primitive) ? 1u : 0u;
    }

    if (capacity == 0) {
        return Result<void>::Success();
    }

    auto updates = arena.TryNewArray<render::RenderSplineMeshUpdate>(capacity);
    if (!updates) {
        return Result<void>::Failure(updates.Error());
    }

    usize count = 0;
    for (Primitive& primitive : primitives_) {
        if (!isUpdated(primitive)) {
            continue;
        }

        // 메시 사본이 없으면 곡선을 맞출 길이가 없다. 사본이 오면 상태를 다시 만든다.
        const Result<bool> read = world_->With<SplineMeshComponent>(
            primitive.component, [&](SplineMeshComponent& component) noexcept {
                if (!component.HasLoadedMeshInfo()) {
                    return false;
                }

                render::RenderSplineMeshUpdate& update = updates.Value()[count];
                update.id = primitive.instance;
                update.splineMesh = component.RenderDesc();
                update.localBounds = SplineMeshRenderBounds(component.Curve());
                return true;
            });
        if (read && read.Value()) {
            primitive.splineDirty = false;
            primitive.splineInFlight = true;
            ++count;
        }
    }

    out.splineMeshUpdates =
        Span<const render::RenderSplineMeshUpdate>(updates.Value().Data(), count);
    return Result<void>::Success();
}

bool RenderSceneSubsystem::DrawsComponentMesh(const Primitive& primitive) const noexcept {
    const AssetLease* held = MeshLeaseOf(primitive.component);
    return primitive.mesh.version == (held != nullptr ? held->Object() : ObjectHandle{});
}

Result<bool> RenderSceneSubsystem::BuildSkinPose(FrameArena& arena, Primitive& primitive,
                                                 render::RenderSkinPose& out) noexcept {
    MeshRenderInfo info;
    if (connection_ == nullptr || !connection_->FindMesh(primitive.mesh, info) ||
        info.desc == nullptr || !DrawsComponentMesh(primitive)) {
        return Result<bool>::Success(false);
    }

    // 메시를 바꾸면 렌더러가 자세를 비운다. 그 행에 마지막으로 보낸 것은 옛 프리미티브가 안다.
    const bool isSwap = primitive.swapInFlight;
    const Primitive& drawn = isSwap ? primitives_[primitive.predecessor] : primitive;
    Result<bool> built = Result<bool>::Success(false);
    (void)world_->With<SkinnedMeshComponent>(
        primitive.component, [&](SkinnedMeshComponent& component) noexcept {
            // 새 skinning frame이고 이 LOD 배치일 때만이다(skinning이 아직 옛 LOD면 싣지 않는다 —
            // 본·가중치 수가 메시와 달라 렌더러가 거부한다).
            const Span<const SkinningMatrix> bones = component.SkinningHistory().Current();
            const Span<const float> weights = component.MorphWeights();
            if (!component.HasSkinningFrame() ||
                (!isSwap && primitive.poseSent &&
                 component.SkinningFrame() == primitive.poseFrameSent) ||
                static_cast<uint32>(component.SkinningLod()) != primitive.mesh.lod ||
                bones.Size() != info.desc->boneCount ||
                weights.Size() != info.desc->morphTargetCount) {
                return;
            }

            static_assert(sizeof(SkinningMatrix) == sizeof(render::RenderSkinBone),
                          "SkinningMatrix and RenderSkinBone share the column layout");
            auto copiedBones = arena.TryNewArray<render::RenderSkinBone>(bones.Size());
            auto copiedWeights = CopyToArena<float>(arena, weights);
            if (!copiedBones || !copiedWeights) {
                built = Result<bool>::Failure(!copiedBones ? copiedBones.Error()
                                                           : copiedWeights.Error());
                return;
            }

            primitive.poseWeightsInFlight.Clear();
            if (auto kept = primitive.poseWeightsInFlight.TryAppend(weights); !kept) {
                built = Result<bool>::Failure(kept.Error());
                return;
            }

            platform::MemoryCopy(copiedBones.Value().Data(), bones.Data(),
                                 bones.Size() * sizeof(render::RenderSkinBone));
            out.id = RowOf(primitive);
            out.bones =
                Span<const render::RenderSkinBone>(copiedBones.Value().Data(), bones.Size());
            out.teleport = drawn.poseSent && component.DiscardsMotionAfter(drawn.poseFrameSent);
            out.morphWeights = copiedWeights.Value();
            if (isSwap) {
                if (auto former = BuildFormerPose(arena, drawn, primitive.mesh.lod, component, out);
                    !former) {
                    built = Result<bool>::Failure(former.Error());
                    return;
                }
            }

            primitive.poseInFlight = true;
            primitive.poseFrameInFlight = component.SkinningFrame();
            built = Result<bool>::Success(true);
        });
    return built;
}

Result<void> RenderSceneSubsystem::BuildFormerPose(FrameArena& arena, const Primitive& drawn,
                                                   uint32 lod,
                                                   const SkinnedMeshComponent& component,
                                                   render::RenderSkinPose& out) noexcept {
    // 마지막으로 보낸 자세의 바로 다음 frame이고, 물체의 이전 변환도 지우지 않을 때만 이어진다.
    const Span<const SkinningMatrix> bones = component.SkinningHistory().Previous();
    if (!drawn.poseSent || component.SkinningFrame() != drawn.poseFrameSent + 1 || out.teleport ||
        drawn.velocityReset || drawn.velocityResetInFlight || bones.Size() != out.bones.Size()) {
        return Result<void>::Success();
    }

    auto copiedBones = arena.TryNewArray<render::RenderSkinBone>(bones.Size());
    auto weights = arena.TryNewArray<float>(out.morphWeights.Size());
    if (!copiedBones || !weights) {
        return Result<void>::Failure(!copiedBones ? copiedBones.Error() : weights.Error());
    }

    for (usize index = 0; index < out.morphWeights.Size(); ++index) {
        weights.Value()[index] = out.morphWeights[index];
    }

    platform::MemoryCopy(copiedBones.Value().Data(), bones.Data(),
                         bones.Size() * sizeof(render::RenderSkinBone));
    // 같은 이름의 가중치를 옮긴다. 앞 LOD에 없던 target은 이전 = 지금이다.
    const SkinnedMeshShared* mesh = component.LoadedSkinnedMesh();
    if (mesh != nullptr && drawn.mesh.lod < mesh->lods.Size() && lod < mesh->lods.Size()) {
        const auto& from = mesh->lods[drawn.mesh.lod].morphTargets;
        const auto& to = mesh->lods[lod].morphTargets;
        const bool isKnown = from.Size() == drawn.poseWeightsSent.Size();
        for (usize index = 0; isKnown && index < math::Min(to.Size(), weights.Value().Size());
             ++index) {
            for (usize source = 0; source < from.Size() && !to[index].name.IsNone(); ++source) {
                if (from[source].name == to[index].name) {
                    weights.Value()[index] = drawn.poseWeightsSent[source];
                    break;
                }
            }
        }
    }

    out.previousBones = copiedBones.Value();
    out.previousMorphWeights = weights.Value();
    return Result<void>::Success();
}

Result<bool> RenderSceneSubsystem::BuildClothUpdate(FrameArena& arena, Primitive& primitive,
                                                    render::RenderClothUpdate& out) noexcept {
    MeshRenderInfo info;
    if (connection_ == nullptr || !connection_->FindMesh(primitive.mesh, info) ||
        info.desc == nullptr || info.desc->clothSections.IsEmpty() ||
        !DrawsComponentMesh(primitive)) {
        return Result<bool>::Success(false);
    }

    Result<bool> built = Result<bool>::Success(false);
    (void)world_->With<SkeletalMeshComponent>(
        primitive.component, [&](SkeletalMeshComponent& component) noexcept {
            if (auto filled = component.GetUpdateClothSimulationData(clothScratch_); !filled) {
                built = Result<bool>::Failure(filled.Error());
                return;
            }

            auto made = BuildRenderClothUpdate(arena, clothScratch_, info.desc->clothSections,
                                               primitive.mesh.lod, out);
            if (!made) {
                built = Result<bool>::Failure(made.Error());
                return;
            }

            // 잘못된 결과(쿠킹·solver 불일치·비유한 값)는 그 섹션을 skin으로 그리고 프리미티브마다
            // 한 번 알린다(매 packet Error가 쌓이지 않게).
            if (made.Value() != 0 && !primitive.clothInvalidReported) {
                primitive.clothInvalidReported = true;
                Log::Warning(LogRenderScene,
                             "Render scene dropped {Count} invalid cloth result(s) of skeletal "
                             "mesh component #{Slot}; those sections render skinned",
                             made.Value(), primitive.component.slot);
            }

            // 새 결과가 이어지지 않거나(teleport·reset·새 천) 출처가 바뀌면(leader 묶기·풀기·교체)
            // 받아들여질 때까지 teleport로 싣는다(이전 = 현재 — 5.2절).
            if (clothScratch_.revision != primitive.clothRevisionSeen ||
                clothScratch_.source != primitive.clothSourceSeen) {
                const bool switched = !primitive.clothSourceSeen.IsNull() &&
                                      !clothScratch_.source.IsNull() &&
                                      clothScratch_.source != primitive.clothSourceSeen;
                primitive.clothTeleportPending =
                    primitive.clothTeleportPending || clothScratch_.teleported || switched;
                primitive.clothRevisionSeen = clothScratch_.revision;
                primitive.clothSourceSeen = clothScratch_.source;
            }

            out.id = RowOf(primitive);
            out.teleport = primitive.clothTeleportPending;
            primitive.clothInFlight = true;
            primitive.clothTeleportInFlight = out.teleport;
            built = Result<bool>::Success(true);
        });
    return built;
}

void RenderSceneSubsystem::Commit(bool accepted) noexcept {
    if (connection_ != nullptr) {
        staticLighting_.Commit(accepted, *connection_);
    }

    renderTargets_.Drawing().Commit(accepted);
    for (Primitive& primitive : primitives_) {
        if (accepted && primitive.addInFlight) {
            primitive.addSent = true;
            primitive.relit = false;
            primitive.predecessor = NoPrimitive;
        }

        // 옛 인스턴스의 자원은 다음 Prepare가 놓는다(연결이 이 packet의 추가를 아직 세지 않았다).
        if (accepted && primitive.removeInFlight) {
            primitive.state = PrimitiveState::Replaced;
        }

        primitive.removeInFlight = false;

        // 거부되면 실은 이동과 velocity 지우기를 되돌린다(추가는 addSent가 거짓이라 다음 packet이
        // 지금 자리로 싣는다). 받아들여져도 BuildChanges 뒤에 생긴 이동은 남아 다음 packet에
        // 실린다.
        if (!accepted && primitive.transformInFlight) {
            primitive.transformDirty = true;
            primitive.velocityReset = primitive.velocityReset || primitive.velocityResetInFlight;
        }

        // 거부된 곡선도 다음 packet에 다시 싣는다.
        primitive.splineDirty = primitive.splineDirty || (!accepted && primitive.splineInFlight);
        primitive.customDataDirty =
            primitive.customDataDirty || (!accepted && primitive.customDataInFlight);

        if (accepted && primitive.poseInFlight) {
            primitive.poseSent = true;
            primitive.poseFrameSent = primitive.poseFrameInFlight;
            // 두 배열의 용량을 번갈아 쓴다.
            Array<float> spare = Move(primitive.poseWeightsSent);
            primitive.poseWeightsSent = Move(primitive.poseWeightsInFlight);
            primitive.poseWeightsInFlight = Move(spare);
        }

        if (accepted && primitive.clothInFlight && primitive.clothTeleportInFlight) {
            primitive.clothTeleportPending = false;
        }

        if (accepted && (primitive.addInFlight || primitive.selectionUpdateInFlight)) {
            primitive.selectionSent = primitive.selectionInFlight;
            primitive.casterFlagsSent = primitive.casterFlagsInFlight;
        }

        if (accepted && primitive.sceneMeshInFlight) {
            primitive.vertexRevisionSent = primitive.vertexRevisionInFlight;
        }

        primitive.sceneMeshInFlight = false;

        if (accepted && (primitive.addInFlight || primitive.sectionUpdateInFlight)) {
            primitive.sectionRevisionSent = primitive.sectionRevisionInFlight;
            primitive.visibilityRevisionSent = primitive.visibilityRevisionInFlight;
        }

        if (primitive.groupInFlight) {
            (void)world_->With<InstancedStaticMeshComponent>(
                primitive.component, [accepted](InstancedStaticMeshComponent& component) noexcept {
                    component.CommitRenderChanges(accepted);
                });
        }

        if (primitive.polyteOverrides != nullptr) {
            primitive.polyteOverrides->Commit(accepted);
        }

        CommitInstanceLods(primitive, accepted);
        CommitIndirectMesh(primitive, accepted);
        primitive.groupInFlight = false;
        primitive.selectionUpdateInFlight = false;
        primitive.sectionUpdateInFlight = false;
        primitive.addInFlight = false;
        primitive.transformInFlight = false;
        primitive.splineInFlight = false;
        primitive.customDataInFlight = false;
        primitive.velocityResetInFlight = false;
        primitive.poseInFlight = false;
        primitive.clothInFlight = false;
    }

    CommitMeshSwaps(accepted);
    CommitParameterCollections(accepted);
    if (accepted) {
        // 실은 앞부분만 지운다(BuildChanges 뒤에 쌓인 제거는 남는다).
        Array<render::RenderInstanceId> kept(allocator_);
        for (usize index = removesInFlight_; index < removes_.Size(); ++index) {
            (void)kept.TryPushBack(removes_[index]);
        }

        removes_ = Move(kept);
        defaultSent_ = defaultSent_ || defaultInFlight_;
        selectionSerialSent_ = selectionSerialInFlight_;
        forcesSingleSampleSent_ = forcesSingleSampleInFlight_;
    }

    removesInFlight_ = 0;
    defaultInFlight_ = false;
    CommitParticleRows(accepted);
    // 요청은 프레임마다 새로 받는다(거부된 packet의 요청도 다시 싣지 않는다 — 48.9절 2).
    sparseVolumeTextureRequests_.Clear();
    CommitTerrain(accepted);
    surfaceMaterialTraces_.Commit(accepted);
    virtualTextureVolumes_.Commit(accepted);
    CommitLights(accepted);
}

Result<void> RenderSceneSubsystem::RequestSparseVolumeTexture(AssetId svt, uint32 instanceKey,
                                                              float frameRate, float frame,
                                                              float mip, uint8 flags) noexcept {
    if (svt.IsNull() || !math::IsFinite(frameRate) || !math::IsFinite(frame) ||
        !math::IsFinite(mip)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (connection_ == nullptr || world_ == nullptr || !connection_->UsesSparseVolumeTexture(svt)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    SparseVolumeTextureRequest pending;
    pending.svt = svt;
    pending.request.instanceKey = instanceKey;
    pending.request.frameRate = frameRate;
    pending.request.frame = frame;
    pending.request.mip = mip;
    pending.request.time = world_->Clock().GameTimeSeconds();
    pending.request.flags = flags;
    return sparseVolumeTextureRequests_.TryPushBack(pending);
}

uint32 RenderSceneSubsystem::LivePrimitives() const noexcept {
    uint32 count = 0;
    for (const Primitive& primitive : primitives_) {
        count += primitive.IsOwned() && primitive.state != PrimitiveState::Pending ? 1u : 0u;
    }

    return count;
}

uint32 RenderSceneSubsystem::LiveLights() const noexcept {
    uint32 count = 0;
    for (const Light& light : lights_) {
        count += light.live ? 1u : 0u;
    }

    return count;
}

Result<SlotHandle> RenderSceneSubsystem::AddLight(ObjectHandle component) noexcept {
    if (connection_ == nullptr) {
        return Result<SlotHandle>::Success(SlotHandle{});
    }

    auto id = AllocateLightId();
    if (!id) {
        return Result<SlotHandle>::Failure(id.Error());
    }

    uint32 index = 0;
    if (!freeLights_.IsEmpty()) {
        index = freeLights_[freeLights_.Size() - 1];
        (void)freeLights_.TryPopBack();
    } else {
        if (auto added = lights_.TryPushBack(Light{}); !added) {
            (void)freeLightIds_.TryPushBack(id.Value().slot.index);
            return Result<SlotHandle>::Failure(added.Error());
        }

        index = static_cast<uint32>(lights_.Size() - 1);
    }

    Light& light = lights_[index];
    const uint32 generation = light.generation + 1;
    light = Light{};
    light.live = true;
    light.generation = generation;
    light.component = component;
    light.role = static_cast<uint8>(RenderLightRole::Unresolved);
    light.order = ++nextLightOrder_;
    light.id = id.Value();
    return Result<SlotHandle>::Success(SlotHandle{index, generation});
}

RenderSceneSubsystem::Light* RenderSceneSubsystem::FindLight(SlotHandle light) noexcept {
    if (light.IsNull() || light.index >= lights_.Size()) {
        return nullptr;
    }

    Light& entry = lights_[light.index];
    return entry.live && entry.generation == light.generation ? &entry : nullptr;
}

void RenderSceneSubsystem::RemoveLight(SlotHandle handle) noexcept {
    Light* light = FindLight(handle);
    if (light == nullptr) {
        return;
    }

    if (connection_ != nullptr && connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderScene, "A render light was removed between BuildFrame and Commit");
    }

    if (light->addSent && light->role == static_cast<uint8>(RenderLightRole::ReflectionCapture)) {
        if (!captureRemoves_.TryPushBack(render::RenderReflectionCaptureId{light->id.slot})) {
            // 제거를 잃으면 렌더러에 capture가 남는다 — 계약을 지킬 수 없다.
            Log::Fatal(LogRenderScene, "Render scene could not queue a reflection capture removal");
        }
    } else if (light->addSent &&
               light->role == static_cast<uint8>(RenderLightRole::LocalFogVolume)) {
        if (!localFogVolumeRemoves_.TryPushBack(render::RenderLocalFogVolumeId{light->id.slot})) {
            // 제거를 잃으면 렌더러에 볼륨이 남는다 — 계약을 지킬 수 없다.
            Log::Fatal(LogRenderScene, "Render scene could not queue a local fog volume removal");
        }
    } else if (light->addSent &&
               light->role == static_cast<uint8>(RenderLightRole::HeterogeneousVolume)) {
        if (!heterogeneousVolumeRemoves_.TryPushBack(
                render::RenderHeterogeneousVolumeId{light->id.slot})) {
            // 제거를 잃으면 렌더러에 볼륨이 남는다 — 계약을 지킬 수 없다.
            Log::Fatal(LogRenderScene,
                       "Render scene could not queue a heterogeneous volume removal");
        }
    } else if (light->addSent && light->role == static_cast<uint8>(RenderLightRole::Decal)) {
        QueueDecalRemove(render::RenderDecalId{light->id.slot});
    } else if (light->addSent && !lightRemoves_.TryPushBack(light->id)) {
        // 제거를 잃으면 렌더러에 광원이 남는다 — 계약을 지킬 수 없다.
        Log::Fatal(LogRenderScene, "Render scene could not queue a light removal");
    }

    if (light->role == static_cast<uint8>(RenderLightRole::Sky)) {
        skyDirty_ = true;
    }

    if (light->role == static_cast<uint8>(RenderLightRole::Fog)) {
        fogDirty_ = true;
    }

    if (light->role == static_cast<uint8>(RenderLightRole::SkyAtmosphere)) {
        atmosphereDirty_ = true;
    }

    if (light->role == static_cast<uint8>(RenderLightRole::VolumetricCloud)) {
        cloudDirty_ = true;
        // 아래에서 머티리얼 사용자를 놓으므로 렌더러가 그 머티리얼로 더 그리면 안 된다.
        if (cloudMaterialOwner_ == light->component) {
            cloudMaterialOwner_ = ObjectHandle{};
        }
    }

    // 지정 cube 사용자를 놓는다(보낸 capture cube는 제거를 실은 packet 뒤 연결이 놓는다).
    ReleaseLightTextures(*light);

    // 광원 id index는 바로 다시 쓴다(렌더러는 제거를 추가보다 먼저 적용한다 — 24.2절).
    (void)freeLightIds_.TryPushBack(light->id.slot.index);
    light->live = false;
    (void)freeLights_.TryPushBack(handle.index);
}

void RenderSceneSubsystem::MarkLightTransformDirty(SlotHandle handle) noexcept {
    if (Light* light = FindLight(handle); light != nullptr) {
        light->transformDirty = true;
    }
}

void RenderSceneSubsystem::MarkLightValuesDirty(SlotHandle handle) noexcept {
    if (Light* light = FindLight(handle); light != nullptr) {
        light->valuesDirty = true;
        if (light->role == static_cast<uint8>(RenderLightRole::Sky)) {
            skyDirty_ = true;
        }

        if (light->role == static_cast<uint8>(RenderLightRole::Fog)) {
            fogDirty_ = true;
        }

        if (light->role == static_cast<uint8>(RenderLightRole::SkyAtmosphere)) {
            atmosphereDirty_ = true;
        }

        if (light->role == static_cast<uint8>(RenderLightRole::VolumetricCloud)) {
            cloudDirty_ = true;
        }
    }
}

void RenderSceneSubsystem::RefreshReflectionCapture(SlotHandle handle, bool immediate,
                                                    bool smoothBlend) noexcept {
    // 역할은 송신 때 정하므로 여기서는 기록만 한다. capture가 아니면 싣지 않는다.
    if (Light* light = FindLight(handle); light != nullptr) {
        light->refresh.Merge(CaptureRefresh{true, immediate, smoothBlend});
    }
}

void RenderSceneSubsystem::RefreshReflectionCaptures(bool immediate, bool smoothBlend) noexcept {
    for (Light& light : lights_) {
        if (light.live && light.role == static_cast<uint8>(RenderLightRole::ReflectionCapture)) {
            light.refresh.Merge(CaptureRefresh{true, immediate, smoothBlend});
        }
    }
}

Result<render::RenderLightId> RenderSceneSubsystem::AllocateLightId() noexcept {
    uint32 index = 0;
    if (!freeLightIds_.IsEmpty()) {
        index = freeLightIds_[freeLightIds_.Size() - 1];
        (void)freeLightIds_.TryPopBack();
    } else {
        if (lightIdGenerations_.Size() >= render::RenderIdIndexLimit) {
            return Result<render::RenderLightId>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto pushed = lightIdGenerations_.TryPushBack(0); !pushed) {
            return Result<render::RenderLightId>::Failure(pushed.Error());
        }

        index = static_cast<uint32>(lightIdGenerations_.Size() - 1);
    }

    const uint32 generation = ++lightIdGenerations_[index];
    return Result<render::RenderLightId>::Success(
        render::RenderLightId{SlotHandle{index, generation}});
}

void RenderSceneSubsystem::ResolveLights() noexcept {
    uint32 skies = 0;
    uint32 clouds = 0;
    for (Light& light : lights_) {
        if (!light.live) {
            continue;
        }

        if (light.role == static_cast<uint8>(RenderLightRole::Unresolved)) {
            const RenderLightRead read = ReadRenderLight(*world_, light.component);
            light.role = static_cast<uint8>(read.role);
            if (read.role == RenderLightRole::Sky) {
                skyDirty_ = true;
            } else if (read.role == RenderLightRole::Fog) {
                fogDirty_ = true;
            } else if (read.role == RenderLightRole::SkyAtmosphere) {
                atmosphereDirty_ = true;
            } else if (read.role == RenderLightRole::VolumetricCloud) {
                cloudDirty_ = true;
            } else if (read.role == RenderLightRole::Unsupported) {
                ReportUnsupported(read);
            }
        }

        skies += light.role == static_cast<uint8>(RenderLightRole::Sky) ? 1u : 0u;
        clouds += light.role == static_cast<uint8>(RenderLightRole::VolumetricCloud) ? 1u : 0u;
    }

    if (skies > 1 && !multipleSkyReported_) {
        multipleSkyReported_ = true;
        Log::Warning(LogRenderScene,
                     "World has {Count} sky lights; the most recently added one is used",
                     static_cast<uint64>(skies));
    }

    // UE와 같이 장면 구름은 하나다(가장 최근 것).
    if (clouds > 1 && !multipleCloudReported_) {
        multipleCloudReported_ = true;
        Log::Warning(LogRenderScene,
                     "World has {Count} volumetric clouds; the most recently added one is used",
                     static_cast<uint64>(clouds));
    }
}

void RenderSceneSubsystem::UpdateLightBaked(Light& light) noexcept {
    ComponentMobility mobility = ComponentMobility::Movable;
    (void)world_->With<SceneComponent>(
        light.component,
        [&mobility](SceneComponent& value) noexcept { mobility = value.Mobility(); });
    RenderSceneLightLighting lighting;
    if (mobility != ComponentMobility::Movable) {
        lighting = staticLighting_.FindLight(*world_, light.component);
    }

    // 파괴 대기 Level의 광원은 그 물체와 함께 사라질 때까지 지금 답을 지킨다(UpdateLighting).
    if (light.bakedKnown && !light.lighting.isPreviewed && !lighting.isPreviewed &&
        IsInLeavingLevel(light.component)) {
        return;
    }

    const bool isBaked =
        mobility == ComponentMobility::Static && lighting.isValid && lighting.hasStaticLighting;
    const bool isDirectional = world_
                                   ->With<DirectionalLightComponent>(
                                       light.component, [](DirectionalLightComponent&) noexcept {})
                                   .IsOk();
    // directional은 하늘이 읽으므로 거두지 않고 값만 다시 보낸다.
    if (lighting != light.lighting) {
        light.lighting = lighting;
        light.valuesDirty = true;
    }

    const bool baked = isBaked && !isDirectional;
    if (baked && light.addSent) {
        // 새 id를 먼저 얻는다. 얻지 못하면 이번에는 그대로 그리고 다음 프레임에 다시 본다.
        auto id = AllocateLightId();
        if (!id) {
            light.bakedKnown = false;
            return;
        }

        if (!lightRemoves_.TryPushBack(light.id)) {
            // 제거를 잃으면 렌더러에 광원이 남는다 — 계약을 지킬 수 없다.
            Log::Fatal(LogRenderScene, "Render scene could not queue a light removal");
        }

        ReleaseLightTextures(light);
        (void)freeLightIds_.TryPushBack(light.id.slot.index);
        light.id = id.Value();
        light.addSent = false;
    }

    light.baked = baked;
    light.bakedKnown = true;
    if (baked) {
        // 다시 보낼 때 전체 값을 싣는다.
        light.valuesDirty = false;
        light.transformDirty = false;
    }
}

void RenderSceneSubsystem::FillLightBaked(const Light& light,
                                          render::RenderLightDesc& desc) const noexcept {
    // 정적 조명을 쓰지 않는 프로젝트의 Stationary 광원은 Movable과 같다(UE
    // LightSceneProxy.cpp:112).
    if (desc.mobility == render::RenderLightMobility::Stationary && connection_ != nullptr &&
        !connection_->UsesStaticLighting()) {
        desc.mobility = render::RenderLightMobility::Movable;
    }

    desc.precomputedValid = light.lighting.isValid;
    desc.shadowMapChannel = light.lighting.shadowMapChannel;
    desc.directLightingBaked = desc.mobility == render::RenderLightMobility::Static &&
                               light.lighting.isValid && light.lighting.hasStaticLighting;
    desc.inGameScene = world_->Kind() == WorldKind::Game || world_->Kind() == WorldKind::Tryout;
}

render::RenderSkyLightDiffuse
RenderSceneSubsystem::FindSkyDiffuse(ObjectHandle component) const noexcept {
    ComponentMobility mobility = ComponentMobility::Movable;
    (void)world_->With<SceneComponent>(
        component, [&mobility](SceneComponent& value) noexcept { mobility = value.Mobility(); });
    if (mobility == ComponentMobility::Movable || connection_ == nullptr ||
        !staticLighting_.HasUsedLevels()) {
        return render::RenderSkyLightDiffuse::Dynamic;
    }

    if (mobility == ComponentMobility::Static) {
        return render::RenderSkyLightDiffuse::Baked;
    }

    // 저품질 라이트맵만 Stationary sky light를 담는다. 고품질은 하늘 가림만 담는다.
    return staticLighting_.UsesLowQualityLightmaps()
               ? render::RenderSkyLightDiffuse::BakedInLightmap
               : render::RenderSkyLightDiffuse::OccludedInLightmap;
}

void RenderSceneSubsystem::ReportUnsupported(const RenderLightRead& read) noexcept {
    // 받지 않는 것은 plane 반사 capture뿐이다(Renderer 53.9절 FUD17).
    if (read.planeReflectionCapture && !planeCaptureReported_) {
        planeCaptureReported_ = true;
        Log::Warning(LogRenderScene, "Plane reflection captures are not rendered; use a box or "
                                     "sphere reflection capture instead");
    }
}

namespace {

// 광원 텍스처 자리의 에셋·차원·이름이다(장면 연결 — 30.3절·32.14.5절·32.14.6절).
struct RenderSceneLightTextureWant {
    bool specified = false;
    AssetId asset{};
    graphics::TextureDimension dimension = graphics::TextureDimension::Texture2D;
    const char* kind = "";
};

RenderSceneLightTextureWant RenderSceneLightTextureOf(const RenderLightRead& read,
                                                      bool profile) noexcept {
    RenderSceneLightTextureWant want;
    if (profile) {
        want.specified = !read.profileTexture.IsNull();
        want.asset = read.profileTexture;
        want.dimension = graphics::TextureDimension::Texture2D;
        want.kind = "light IES profile";
        return want;
    }

    want.specified = read.specifiedTexture;
    want.asset = read.texture;
    want.dimension = read.textureDimension;
    want.kind = read.role == RenderLightRole::Sky                 ? "sky light"
                : read.role == RenderLightRole::ReflectionCapture ? "reflection capture"
                                                                  : "rect light";
    return want;
}

} // namespace

void RenderSceneSubsystem::NoteLightTextureContent() noexcept {
    const uint64 epoch = connection_->TextureContentEpoch();
    if (epoch == lightContentEpoch_) {
        return;
    }

    lightContentEpoch_ = epoch;
    // Profile 자리는 TextureLightProfile만 받으므로 render target이 없다.
    for (Light& light : lights_) {
        const LightTextureUse& use = light.textures[static_cast<usize>(LightTextureSlot::Primary)];
        TextureRenderInfo info;
        if (!light.live || !use.used || !connection_->FindTexture(use.texture, info) ||
            info.contentRevision == use.contentRevision) {
            continue;
        }

        if (light.role == static_cast<uint8>(RenderLightRole::Sky)) {
            skyDirty_ = true;
        } else {
            light.valuesDirty = true;
        }
    }
}

void RenderSceneSubsystem::PrepareLightTextures() noexcept {
    NoteLightTextureContent();
    for (Light& light : lights_) {
        const bool sky = light.role == static_cast<uint8>(RenderLightRole::Sky);
        const bool capture = light.role == static_cast<uint8>(RenderLightRole::ReflectionCapture);
        // rect light의 source texture(32.14.5절 RS9e2c)와 local 광원의 IES profile(32.14.6절
        // RS9e3)도 같은 길로 잡는다.
        const bool local = light.role == static_cast<uint8>(RenderLightRole::Light);
        // 볼륨 구름(44.5a절 VC1)·이종 볼륨(47.5a절 HV1)·decal(30.5절 RS7d)은 머티리얼만 잡는다.
        const bool cloud = light.role == static_cast<uint8>(RenderLightRole::VolumetricCloud);
        const bool volume = light.role == static_cast<uint8>(RenderLightRole::HeterogeneousVolume);
        const bool decal = light.role == static_cast<uint8>(RenderLightRole::Decal);
        if (!light.live || (!sky && !capture && !local && !cloud && !volume && !decal) ||
            (light.texturePrepared && !light.valuesDirty)) {
            continue;
        }

        // 값이 바뀌었을 때만 다시 읽는다(sky의 valuesDirty는 이 마커로만 쓴다 — 장면 sky는
        // skyDirty_로 다시 보낸다).
        const RenderLightRead read = ReadRenderLight(*world_, light.component);
        if (read.role != static_cast<RenderLightRole>(light.role)) {
            // 읽지 못했다 — 다음 Prepare에 다시 본다(보내기 쪽이 Warning을 남긴다).
            continue;
        }

        light.texturePrepared = true;
        if (sky || cloud) {
            light.valuesDirty = false;
        }

        for (usize slot = 0; slot < LightTextureSlotCount; ++slot) {
            const RenderSceneLightTextureWant want = RenderSceneLightTextureOf(
                read, slot == static_cast<usize>(LightTextureSlot::Profile));
            LightTextureUse& use = light.textures[slot];
            const AssetId wanted = want.specified ? want.asset : AssetId{};
            if (wanted == use.texture) {
                continue;
            }

            if (use.used) {
                connection_->UnuseTexture(use.texture);
            }

            use.texture = wanted;
            use.used = false;
            use.reported = false;
            if (wanted.IsNull()) {
                continue;
            }

            if (auto used = connection_->UseTexture(wanted); !used) {
                use.reported = true;
                Log::Warning(
                    LogRenderScene,
                    "Light texture {Asset} could not be requested ({Error}); the {Kind} is "
                    "sent without it",
                    wanted, ErrorCodeName(used.Error()), want.kind);
                continue;
            }

            use.used = true;
        }

        // 광원 함수 머티리얼(32.14.7절 RS9e4)과 구름 머티리얼(44.5a절 VC1)도 같은 규칙으로 잡는다.
        LightMaterialUse& function = light.material;
        const AssetId wantedMaterial =
            local || cloud || volume || decal ? read.material : AssetId{};
        if (wantedMaterial == function.material) {
            continue;
        }

        if (function.used) {
            connection_->UnuseMaterial(function.material);
        }

        function.material = wantedMaterial;
        function.id = render::RenderMaterialId{};
        function.used = false;
        function.reported = false;
        if (wantedMaterial.IsNull()) {
            continue;
        }

        auto used = connection_->UseMaterial(wantedMaterial);
        if (!used) {
            function.reported = true;
            Log::Warning(LogRenderScene,
                         "{Kind} material {Asset} could not be requested ({Error}); it is sent "
                         "without that material",
                         cloud    ? "Volumetric cloud"
                         : volume ? "Heterogeneous volume"
                         : decal  ? "Decal"
                                  : "Light function",
                         wantedMaterial, ErrorCodeName(used.Error()));
            continue;
        }

        function.id = used.Value();
        function.used = true;
    }
}

RenderSceneSubsystem::LightTextureState
RenderSceneSubsystem::ResolveLightMaterial(Light& light, const RenderLightRead& read,
                                           render::RenderMaterialId& out) noexcept {
    out = render::RenderMaterialId{};
    if (read.material.IsNull()) {
        return LightTextureState::NotUsed;
    }

    LightMaterialUse& use = light.material;
    // Prepare가 이번 프레임 값을 잡았다(아니면 다음 프레임에 본다).
    if (read.material != use.material) {
        return LightTextureState::Loading;
    }

    MaterialRenderInfo info;
    if (!use.used || !connection_->FindMaterial(use.material, info)) {
        // 요청 실패는 Prepare가 알렸다.
        return LightTextureState::Missing;
    }

    if (info.state == MaterialRenderState::Failed) {
        if (!use.reported) {
            use.reported = true;
            Log::Warning(LogRenderScene,
                         "{Kind} material {Asset} could not be used ({Error}); it is drawn "
                         "without that material",
                         read.role == RenderLightRole::VolumetricCloud ? "Volumetric cloud"
                         : read.role == RenderLightRole::HeterogeneousVolume
                             ? "Heterogeneous volume"
                         : read.role == RenderLightRole::Decal ? "Decal"
                                                               : "Light function",
                         use.material, ErrorCodeName(info.error));
        }

        return LightTextureState::Missing;
    }

    // 렌더러에 머티리얼 추가가 간 뒤에만 싣는다(메시 인스턴스와 같다).
    if (info.state != MaterialRenderState::Ready ||
        !connection_->IsMaterialSendable(use.material)) {
        return LightTextureState::Loading;
    }

    out = use.id;
    return LightTextureState::Ready;
}

RenderSceneSubsystem::LightTextureState RenderSceneSubsystem::ResolveLightTexture(
    Light& light, LightTextureSlot slot, const RenderLightRead& read, render::RenderTextureRef& out,
    uint32& outMips, TextureRenderInfo* outInfo) noexcept {
    out = render::RenderTextureRef{};
    outMips = 0;
    const bool profile = slot == LightTextureSlot::Profile;
    const RenderSceneLightTextureWant want = RenderSceneLightTextureOf(read, profile);
    if (!want.specified) {
        return LightTextureState::NotUsed;
    }

    LightTextureUse& use = light.textures[static_cast<usize>(slot)];
    if (want.asset.IsNull()) {
        if (!use.reported) {
            use.reported = true;
            Log::Warning(LogRenderScene,
                         "A {Kind} uses a specified cubemap but has none; it does not contribute",
                         want.kind);
        }

        return LightTextureState::Missing;
    }

    // Prepare가 이번 프레임 값을 잡았다(아니면 다음 프레임에 본다).
    if (want.asset != use.texture) {
        return LightTextureState::Loading;
    }

    TextureRenderInfo info;
    if (!use.used || !connection_->FindTexture(use.texture, info)) {
        // 요청 실패는 Prepare가 알렸다.
        return LightTextureState::Missing;
    }

    // Ready만 보낸다(Uploading handle은 렌더 lane에서 아직 만들어지는 중이다).
    if (info.state == TextureRenderState::Loading || info.state == TextureRenderState::Uploading) {
        return LightTextureState::Loading;
    }

    if (info.state != TextureRenderState::Ready || info.dimension != want.dimension ||
        info.mips <= info.baseMip || !ReadsAsFloat(info)) {
        if (!use.reported) {
            use.reported = true;
            Log::Warning(
                LogRenderScene,
                "Light texture {Asset} of a {Kind} cannot be used (state {State}, error {Error}, "
                "texture dimension {Dimension}, {Mips} mips from {BaseMip}, format {Format}; a "
                "ready "
                "texture of dimension {Required} with GPU mips and a float format is required); it "
                "is not used",
                use.texture, want.kind, TextureRenderStateName(info.state),
                ErrorCodeName(info.error), static_cast<uint32>(info.dimension), info.mips,
                info.baseMip, graphics::PixelFormatName(info.format),
                static_cast<uint32>(want.dimension));
        }

        return LightTextureState::Missing;
    }

    // IES는 TextureLightProfile 에셋만 쓴다(밝기·배율이 그 에셋 값이다 — 32.14.6절).
    if (profile && !info.lightProfile) {
        if (!use.reported) {
            use.reported = true;
            Log::Warning(LogRenderScene,
                         "IES texture {Asset} is not a TextureLightProfile; the light is drawn "
                         "without its profile",
                         use.texture);
        }

        return LightTextureState::Missing;
    }

    out = render::RenderTextureRef{info.handle.slot};
    // GPU mip i는 논리 mip baseMip + i다(렌더러 import 선언 — 30.3절 RS7b5b, 위에서 mips >
    // baseMip).
    outMips = info.mips - info.baseMip;
    use.contentRevision = info.contentRevision;
    if (outInfo != nullptr) {
        *outInfo = info;
    }

    return LightTextureState::Ready;
}

void RenderSceneSubsystem::ReleaseLightTextures(Light& light) noexcept {
    if (connection_ == nullptr) {
        return;
    }

    for (LightTextureUse& use : light.textures) {
        if (use.used) {
            connection_->UnuseTexture(use.texture);
        }

        if (!use.sent.IsNull()) {
            connection_->UnuseTexture(use.sent);
        }

        use = LightTextureUse{};
    }

    LightMaterialUse& function = light.material;
    if (function.used) {
        connection_->UnuseMaterial(function.material);
    }

    if (!function.sent.IsNull()) {
        connection_->UnuseMaterial(function.sent);
    }

    function = LightMaterialUse{};
    UseVolumeTexture(light, AssetId{});
    light.texturePrepared = false;
}

void RenderSceneSubsystem::ReplaceSentTexture(AssetId& sent, AssetId next) noexcept {
    if (sent == next) {
        return;
    }

    // next는 Prepare가 잡은 사용자가 있어 사용자 수만 오른다.
    if (!next.IsNull()) {
        if (auto used = connection_->UseTexture(next); !used) {
            Log::Error(LogRenderScene,
                       "Render scene could not retain sent cubemap {Asset} ({Error}); it may be "
                       "released while the renderer uses it",
                       next, ErrorCodeName(used.Error()));
            next = AssetId{};
        }
    }

    if (!sent.IsNull()) {
        connection_->UnuseTexture(sent);
    }

    sent = next;
}

void RenderSceneSubsystem::ReplaceSentMaterial(AssetId& sent, AssetId next) noexcept {
    if (sent == next) {
        return;
    }

    // next는 Prepare가 잡은 사용자가 있어 사용자 수만 오른다.
    if (!next.IsNull()) {
        if (auto used = connection_->UseMaterial(next); !used) {
            Log::Error(LogRenderScene,
                       "Render scene could not retain sent light function material {Asset} "
                       "({Error}); it may be released while the renderer uses it",
                       next, ErrorCodeName(used.Error()));
            next = AssetId{};
        }
    }

    if (!sent.IsNull()) {
        connection_->UnuseMaterial(sent);
    }

    sent = next;
}

Result<void> RenderSceneSubsystem::BuildCaptureChanges(FrameArena& arena,
                                                       render::SceneChangeList& out) noexcept {
    constexpr uint8 CaptureRole = static_cast<uint8>(RenderLightRole::ReflectionCapture);
    usize addCount = 0;
    usize updateCount = 0;
    for (const Light& light : lights_) {
        if (!light.live || light.role != CaptureRole) {
            continue;
        }

        addCount += light.addSent ? 0u : 1u;
        updateCount += light.addSent && (light.valuesDirty || light.transformDirty) ? 1u : 0u;
    }

    auto adds = arena.TryNewArray<render::RenderReflectionCaptureAdd>(addCount);
    auto updates = arena.TryNewArray<render::RenderReflectionCaptureUpdate>(updateCount);
    auto removes = CopyToArena<render::RenderReflectionCaptureId>(arena, captureRemoves_.View());
    if (!adds || !updates || !removes) {
        return Result<void>::Failure(!adds      ? adds.Error()
                                     : !updates ? updates.Error()
                                                : removes.Error());
    }

    usize add = 0;
    usize update = 0;
    for (Light& light : lights_) {
        if (!light.live || light.role != CaptureRole) {
            continue;
        }

        const bool needsAdd = !light.addSent;
        const bool needsUpdate = light.addSent && (light.valuesDirty || light.transformDirty);
        if (!needsAdd && !needsUpdate) {
            continue;
        }

        const RenderLightRead read = ReadRenderLight(*world_, light.component);
        if (read.role != RenderLightRole::ReflectionCapture) {
            unreadLights_ += light.addSent ? 1u : 0u;
            if (!light.readReported) {
                light.readReported = true;
                Log::Warning(LogRenderScene, "A reflection capture component could not be read; "
                                             "the capture is not sent");
            }

            continue;
        }

        // 지정 cube가 올라오는 중이면 아직 보내지 않는다(30.3절 RS7b5a — 마커를 그대로 둔다).
        render::RenderReflectionCaptureDesc desc = read.capture;
        const LightTextureState cubemap = ResolveLightTexture(light, LightTextureSlot::Primary,
                                                              read, desc.cubemap, desc.cubemapMips);
        if (cubemap == LightTextureState::Loading) {
            ++pendingTextures_;
            continue;
        }

        LightTextureUse& primary = light.textures[static_cast<usize>(LightTextureSlot::Primary)];
        primary.inFlight = cubemap == LightTextureState::Ready ? primary.texture : AssetId{};
        desc.cubemapContentRevision =
            cubemap == LightTextureState::Ready ? primary.contentRevision : 0;
        primary.hasInFlight = true;
        const render::RenderReflectionCaptureId id{light.id.slot};
        if (needsAdd) {
            // 새 capture는 어차피 찍는다 — 밀린 요청은 버린다.
            adds.Value()[add++] = render::RenderReflectionCaptureAdd{id, desc};
            light.addInFlight = true;
            light.refresh = CaptureRefresh{};
        } else {
            updates.Value()[update++] = render::RenderReflectionCaptureUpdate{id, desc};
            light.valuesInFlight = light.valuesDirty;
            light.transformInFlight = light.transformDirty;
        }

        light.valuesDirty = false;
        light.transformDirty = false;
    }

    captureRemovesInFlight_ = captureRemoves_.Size();
    out.reflectionCaptureAdds =
        Span<const render::RenderReflectionCaptureAdd>(adds.Value().Data(), add);
    out.reflectionCaptureUpdates =
        Span<const render::RenderReflectionCaptureUpdate>(updates.Value().Data(), update);
    out.reflectionCaptureRemoves = removes.Value();
    return BuildCaptureRefreshes(arena, out);
}

Result<void> RenderSceneSubsystem::BuildCaptureRefreshes(FrameArena& arena,
                                                         render::SceneChangeList& out) noexcept {
    const auto sends = [](const Light& light) noexcept {
        return light.live && light.addSent && light.refresh.requested &&
               light.role == static_cast<uint8>(RenderLightRole::ReflectionCapture);
    };
    usize count = 0;
    for (const Light& light : lights_) {
        count += sends(light) ? 1u : 0u;
    }

    auto refreshes = arena.TryNewArray<render::RenderReflectionCaptureRefresh>(count);
    if (!refreshes) {
        return Result<void>::Failure(refreshes.Error());
    }

    usize written = 0;
    for (Light& light : lights_) {
        if (!sends(light)) {
            continue;
        }

        refreshes.Value()[written++] = render::RenderReflectionCaptureRefresh{
            render::RenderReflectionCaptureId{light.id.slot}, light.refresh.immediate,
            light.refresh.smoothBlend};
        light.refreshInFlight = light.refresh;
        light.refresh = CaptureRefresh{};
    }

    out.reflectionCaptureRefreshes =
        Span<const render::RenderReflectionCaptureRefresh>(refreshes.Value().Data(), written);
    return Result<void>::Success();
}

Result<void>
RenderSceneSubsystem::BuildLocalFogVolumeChanges(FrameArena& arena,
                                                 render::SceneChangeList& out) noexcept {
    constexpr uint8 FogVolumeRole = static_cast<uint8>(RenderLightRole::LocalFogVolume);
    usize addCount = 0;
    usize updateCount = 0;
    for (const Light& light : lights_) {
        if (!light.live || light.role != FogVolumeRole) {
            continue;
        }

        addCount += light.addSent ? 0u : 1u;
        updateCount += light.addSent && (light.valuesDirty || light.transformDirty) ? 1u : 0u;
    }

    auto adds = arena.TryNewArray<render::RenderLocalFogVolumeAdd>(addCount);
    auto updates = arena.TryNewArray<render::RenderLocalFogVolumeUpdate>(updateCount);
    auto removes =
        CopyToArena<render::RenderLocalFogVolumeId>(arena, localFogVolumeRemoves_.View());
    if (!adds || !updates || !removes) {
        return Result<void>::Failure(!adds      ? adds.Error()
                                     : !updates ? updates.Error()
                                                : removes.Error());
    }

    usize add = 0;
    usize update = 0;
    for (Light& light : lights_) {
        if (!light.live || light.role != FogVolumeRole) {
            continue;
        }

        const bool needsAdd = !light.addSent;
        const bool needsUpdate = light.addSent && (light.valuesDirty || light.transformDirty);
        if (!needsAdd && !needsUpdate) {
            continue;
        }

        const RenderLightRead read = ReadRenderLight(*world_, light.component);
        if (read.role != RenderLightRole::LocalFogVolume) {
            unreadLights_ += light.addSent ? 1u : 0u;
            if (!light.readReported) {
                light.readReported = true;
                Log::Warning(LogRenderScene, "A local fog volume component could not be read; "
                                             "the volume is not sent");
            }

            continue;
        }

        const render::RenderLocalFogVolumeId id{light.id.slot};
        if (needsAdd) {
            adds.Value()[add++] = render::RenderLocalFogVolumeAdd{id, read.localFogVolume};
            light.addInFlight = true;
        } else {
            updates.Value()[update++] = render::RenderLocalFogVolumeUpdate{id, read.localFogVolume};
            light.valuesInFlight = light.valuesDirty;
            light.transformInFlight = light.transformDirty;
        }

        light.valuesDirty = false;
        light.transformDirty = false;
    }

    localFogVolumeRemovesInFlight_ = localFogVolumeRemoves_.Size();
    out.localFogVolumeAdds = Span<const render::RenderLocalFogVolumeAdd>(adds.Value().Data(), add);
    out.localFogVolumeUpdates =
        Span<const render::RenderLocalFogVolumeUpdate>(updates.Value().Data(), update);
    out.localFogVolumeRemoves = removes.Value();
    return Result<void>::Success();
}

Result<void>
RenderSceneSubsystem::BuildHeterogeneousVolumeChanges(FrameArena& arena,
                                                      render::SceneChangeList& out) noexcept {
    constexpr uint8 VolumeRole = static_cast<uint8>(RenderLightRole::HeterogeneousVolume);
    usize addCount = 0;
    usize updateCount = 0;
    for (const Light& light : lights_) {
        if (!light.live || light.role != VolumeRole) {
            continue;
        }

        addCount += light.addSent ? 0u : 1u;
        updateCount += light.addSent && (light.valuesDirty || light.transformDirty) ? 1u : 0u;
    }

    auto adds = arena.TryNewArray<render::RenderHeterogeneousVolumeAdd>(addCount);
    auto updates = arena.TryNewArray<render::RenderHeterogeneousVolumeUpdate>(updateCount);
    auto removes =
        CopyToArena<render::RenderHeterogeneousVolumeId>(arena, heterogeneousVolumeRemoves_.View());
    if (!adds || !updates || !removes) {
        return Result<void>::Failure(!adds      ? adds.Error()
                                     : !updates ? updates.Error()
                                                : removes.Error());
    }

    usize add = 0;
    usize update = 0;
    for (Light& light : lights_) {
        if (!light.live || light.role != VolumeRole) {
            continue;
        }

        const bool needsAdd = !light.addSent;
        const bool needsUpdate = light.addSent && (light.valuesDirty || light.transformDirty);
        if (!needsAdd && !needsUpdate) {
            continue;
        }

        const RenderLightRead read = ReadRenderLight(*world_, light.component);
        if (read.role != RenderLightRole::HeterogeneousVolume) {
            unreadLights_ += light.addSent ? 1u : 0u;
            if (!light.readReported) {
                light.readReported = true;
                Log::Warning(LogRenderScene, "A heterogeneous volume component could not be read; "
                                             "the volume is not sent");
            }

            continue;
        }

        // 머티리얼이 올라오는 중이면 값을 아직 보내지 않는다(광원 함수 머티리얼과 같다 — 마커를
        // 그대로 둔다).
        render::RenderHeterogeneousVolumeDesc desc = read.heterogeneousVolume;
        const LightTextureState material = ResolveLightMaterial(light, read, desc.material);
        if (material == LightTextureState::Loading) {
            ++pendingTextures_;
            continue;
        }

        light.material.inFlight =
            material == LightTextureState::Ready ? light.material.material : AssetId{};
        light.material.hasInFlight = true;
        const render::RenderHeterogeneousVolumeId id{light.id.slot};
        if (needsAdd) {
            adds.Value()[add++] = render::RenderHeterogeneousVolumeAdd{id, desc};
            light.addInFlight = true;
        } else {
            updates.Value()[update++] = render::RenderHeterogeneousVolumeUpdate{id, desc};
            light.valuesInFlight = light.valuesDirty;
            light.transformInFlight = light.transformDirty;
        }

        light.valuesDirty = false;
        light.transformDirty = false;
    }

    heterogeneousVolumeRemovesInFlight_ = heterogeneousVolumeRemoves_.Size();
    out.heterogeneousVolumeAdds =
        Span<const render::RenderHeterogeneousVolumeAdd>(adds.Value().Data(), add);
    out.heterogeneousVolumeUpdates =
        Span<const render::RenderHeterogeneousVolumeUpdate>(updates.Value().Data(), update);
    out.heterogeneousVolumeRemoves = removes.Value();
    return Result<void>::Success();
}

Result<void> RenderSceneSubsystem::BuildLightChanges(FrameArena& arena,
                                                     render::SceneChangeList& out) noexcept {
    ResolveLights();
    pendingTextures_ = 0;
    unreadLights_ = 0;
    constexpr uint8 LightRole = static_cast<uint8>(RenderLightRole::Light);
    usize addCount = 0;
    usize updateCount = 0;
    usize transformCount = 0;
    for (const Light& light : lights_) {
        if (!light.live || light.role != LightRole || light.baked) {
            continue;
        }

        addCount += light.addSent ? 0u : 1u;
        updateCount += light.addSent && light.valuesDirty ? 1u : 0u;
        transformCount += light.addSent && !light.valuesDirty && light.transformDirty ? 1u : 0u;
    }

    auto adds = arena.TryNewArray<render::RenderLightAdd>(addCount);
    auto updates = arena.TryNewArray<render::RenderLightUpdate>(updateCount);
    auto transforms = arena.TryNewArray<render::RenderLightTransform>(transformCount);
    if (!adds || !updates || !transforms) {
        return Result<void>::Failure(!adds      ? adds.Error()
                                     : !updates ? updates.Error()
                                                : transforms.Error());
    }

    usize add = 0;
    usize update = 0;
    usize transform = 0;
    for (Light& light : lights_) {
        if (!light.live || light.role != LightRole || light.baked) {
            continue;
        }

        const bool needsAdd = !light.addSent;
        const bool needsUpdate = light.addSent && light.valuesDirty;
        const bool needsTransform = light.addSent && !light.valuesDirty && light.transformDirty;
        if (!needsAdd && !needsUpdate && !needsTransform) {
            continue;
        }

        // 최종 값을 한 번 읽는다(한 프레임 여러 변경은 항목 하나 — 23.7절과 같다).
        const RenderLightRead read = ReadRenderLight(*world_, light.component);
        if (read.role != RenderLightRole::Light) {
            unreadLights_ += light.addSent ? 1u : 0u;
            if (!light.readReported) {
                light.readReported = true;
                Log::Warning(LogRenderScene,
                             "A render light component could not be read; the light is not sent");
            }

            continue;
        }

        // rect source texture(32.14.5절 RS9e2c)가 올라오는 중이면 값을 아직 보내지 않는다(마커를
        // 그대로 둔다). IES profile(32.14.6절 RS9e3)도 같다. 변환만 보낼 때는 texture를 다시 풀지
        // 않는다.
        render::RenderLightDesc desc = read.light;
        FillLightBaked(light, desc);
        if (needsAdd || needsUpdate) {
            TextureRenderInfo info;
            const LightTextureState texture =
                ResolveLightTexture(light, LightTextureSlot::Primary, read, desc.rectSourceTexture,
                                    desc.rectSourceTextureMips, &info);
            TextureRenderInfo profileInfo;
            const LightTextureState profile =
                ResolveLightTexture(light, LightTextureSlot::Profile, read, desc.iesTexture,
                                    desc.iesTextureMips, &profileInfo);
            // 광원 함수 머티리얼(32.14.7절 RS9e4)도 적재 중이면 미룬다.
            const LightTextureState function =
                ResolveLightMaterial(light, read, desc.lightFunctionMaterial);
            if (texture == LightTextureState::Loading || profile == LightTextureState::Loading ||
                function == LightTextureState::Loading) {
                ++pendingTextures_;
                continue;
            }

            if (texture == LightTextureState::Ready) {
                desc.rectSourceTextureRevision = info.contentRevision;
            }

            // 쓸 수 있는 profile이면 그 밝기로 색을 다시 읽는다(UE ComputeLightBrightness).
            if (profile == LightTextureState::Ready) {
                const RenderLightRead profiled = ReadRenderLight(
                    *world_, light.component,
                    LightProfileBrightness{true, profileInfo.lightProfileBrightness,
                                           profileInfo.lightProfileTextureMultiplier});
                desc.color = profiled.light.color;
            }

            if (texture == LightTextureState::Ready) {
                desc.rectSourceTextureSize[0] = info.width;
                desc.rectSourceTextureSize[1] = info.height;
                desc.rectSourceTextureSwizzle = info.swizzle;
            }

            const LightTextureState states[LightTextureSlotCount] = {texture, profile};
            for (usize slot = 0; slot < LightTextureSlotCount; ++slot) {
                LightTextureUse& use = light.textures[slot];
                use.inFlight = states[slot] == LightTextureState::Ready ? use.texture : AssetId{};
                use.hasInFlight = true;
            }

            light.material.inFlight =
                function == LightTextureState::Ready ? light.material.material : AssetId{};
            light.material.hasInFlight = true;
        }

        // dirty 마커는 실을 때 지우고 거부되면 되돌린다(BuildFrame~Commit 사이의 변경을 잃지
        // 않는다).
        if (needsAdd) {
            adds.Value()[add++] = render::RenderLightAdd{light.id, desc};
            light.addInFlight = true;
            light.valuesDirty = false;
            light.transformDirty = false;
        } else if (needsUpdate) {
            // 값 교체는 전체 desc라 같은 프레임 변환도 담는다.
            updates.Value()[update++] = render::RenderLightUpdate{light.id, desc};
            light.valuesInFlight = true;
            light.transformInFlight = light.transformDirty;
            light.valuesDirty = false;
            light.transformDirty = false;
        } else {
            transforms.Value()[transform++] = render::RenderLightTransform{
                light.id, read.light.position, read.light.direction, read.light.tangent};
            light.transformInFlight = true;
            light.transformDirty = false;
        }
    }

    auto removes = CopyToArena<render::RenderLightId>(arena, lightRemoves_.View());
    if (!removes) {
        return Result<void>::Failure(removes.Error());
    }

    if (auto captures = BuildCaptureChanges(arena, out); !captures) {
        return captures;
    }

    if (auto fogVolumes = BuildLocalFogVolumeChanges(arena, out); !fogVolumes) {
        return fogVolumes;
    }

    if (auto volumes = BuildHeterogeneousVolumeChanges(arena, out); !volumes) {
        return volumes;
    }

    if (auto decals = BuildDecalChanges(arena, out); !decals) {
        return decals;
    }

    lightRemovesInFlight_ = lightRemoves_.Size();
    out.lightAdds = Span<const render::RenderLightAdd>(adds.Value().Data(), add);
    out.lightUpdates = Span<const render::RenderLightUpdate>(updates.Value().Data(), update);
    out.lightTransforms =
        Span<const render::RenderLightTransform>(transforms.Value().Data(), transform);
    out.lightRemoves = removes.Value();
    if (skyDirty_) {
        // 가장 최근에 추가된 sky light다(UE FScene::SetSkyLight 쌓기). 없으면 끈다.
        Light* active = nullptr;
        for (Light& light : lights_) {
            if (light.live && light.role == static_cast<uint8>(RenderLightRole::Sky) &&
                (active == nullptr || light.order > active->order)) {
                active = &light;
            }
        }

        render::RenderSkyLightDesc sky;
        LightTextureState cubemap = LightTextureState::NotUsed;
        if (active != nullptr) {
            const RenderLightRead read = ReadRenderLight(*world_, active->component);
            if (read.role == RenderLightRole::Sky) {
                sky = read.sky;
                sky.diffuse = FindSkyDiffuse(active->component);
                sky.captureRevision = skyCaptureRevision_;
                cubemap = ResolveLightTexture(*active, LightTextureSlot::Primary, read, sky.cubemap,
                                              sky.cubemapMips);
                sky.cubemapContentRevision =
                    cubemap == LightTextureState::Ready
                        ? active->textures[static_cast<usize>(LightTextureSlot::Primary)]
                              .contentRevision
                        : 0;
            }
        }

        // 지정 cube가 올라오는 중이면 지금 sky를 두고 다음 프레임에 다시 본다(30.3절 RS7b5a).
        if (cubemap == LightTextureState::Loading) {
            ++pendingTextures_;
        } else {
            out.skyLightChanged = true;
            out.skyLight = sky;
            skyCubemapInFlight_ =
                cubemap == LightTextureState::Ready
                    ? active->textures[static_cast<usize>(LightTextureSlot::Primary)].texture
                    : AssetId{};
            skyInFlight_ = true;
            skyDirty_ = false;
        }
    }

    out.pendingLoads += pendingTextures_;

    if (fogDirty_) {
        // 첫 안개다(UE Scene->ExponentialFogs[0] — Renderer 28.2절). 없으면 끈다.
        const Light* active = nullptr;
        for (const Light& light : lights_) {
            if (light.live && light.role == static_cast<uint8>(RenderLightRole::Fog) &&
                (active == nullptr || light.order < active->order)) {
                active = &light;
            }
        }

        out.fogChanged = true;
        out.fog = render::RenderHeightFogDesc{};
        if (active != nullptr) {
            const RenderLightRead read = ReadRenderLight(*world_, active->component);
            if (read.role == RenderLightRole::Fog) {
                out.fog = read.fog;
            }
        }

        fogInFlight_ = true;
        fogDirty_ = false;
    }

    if (atmosphereDirty_) {
        // 가장 최근에 추가된 대기다(UE SkyAtmosphereStack.Last() — Renderer 28.5절). 없으면 끈다.
        const Light* active = nullptr;
        for (const Light& light : lights_) {
            if (light.live && light.role == static_cast<uint8>(RenderLightRole::SkyAtmosphere) &&
                (active == nullptr || light.order > active->order)) {
                active = &light;
            }
        }

        out.skyAtmosphereChanged = true;
        out.skyAtmosphere = render::RenderSkyAtmosphereDesc{};
        if (active != nullptr) {
            const RenderLightRead read = ReadRenderLight(*world_, active->component);
            if (read.role == RenderLightRole::SkyAtmosphere) {
                out.skyAtmosphere = read.atmosphere;
            }
        }

        atmosphereInFlight_ = true;
        atmosphereDirty_ = false;
    }

    if (cloudDirty_) {
        // 가장 최근에 들어온 볼륨 구름이다(UE VolumetricCloudStack.Last() — Renderer 44.5a절 VC1).
        // 없으면 끈다. 머티리얼이 아직 올라오지 않았으면 보내지 않고 렌더러가 쥔 앞 구름을 그대로
        // 그린다(광원 함수 머티리얼과 같다, 개정 922). 앞 구름의 머티리얼 사용자를 이미 놓았으면
        // 렌더러가 옛 id를 쥐고 있으면 안 되므로 머티리얼 없이(그리지 않음) 보낸다(개정 419). 두
        // 경우 모두 마커를 남겨 머티리얼이 올라오면 보낸다.
        Light* active = nullptr;
        for (Light& light : lights_) {
            if (light.live && light.role == static_cast<uint8>(RenderLightRole::VolumetricCloud) &&
                (active == nullptr || light.order > active->order)) {
                active = &light;
            }
        }

        render::RenderVolumetricCloudDesc cloud;
        bool loading = false;
        bool keepsPrevious = false;
        ObjectHandle materialOwner{};
        if (active != nullptr) {
            const RenderLightRead read = ReadRenderLight(*world_, active->component);
            if (read.role == RenderLightRole::VolumetricCloud) {
                cloud = read.cloud;
                const LightTextureState material =
                    ResolveLightMaterial(*active, read, cloud.material);
                loading = material == LightTextureState::Loading;
                out.pendingLoads += loading ? 1u : 0u;
                keepsPrevious = loading && !cloudMaterialOwner_.IsNull();
                if (!keepsPrevious) {
                    const bool ready = material == LightTextureState::Ready;
                    active->material.inFlight = ready ? active->material.material : AssetId{};
                    active->material.hasInFlight = true;
                    materialOwner = ready ? active->component : ObjectHandle{};
                }
            }
        }

        cloudDirty_ = loading;
        if (!keepsPrevious) {
            out.volumetricCloudChanged = true;
            out.volumetricCloud = cloud;
            cloudInFlight_ = true;
            cloudMaterialOwnerInFlight_ = materialOwner;
        }
    }

    if (stationaryLightOverlapDirty_) {
        auto lights =
            CopyToArena<render::RenderOverlapLight>(arena, stationaryLightOverlap_.View());
        if (!lights) {
            return Result<void>::Failure(lights.Error());
        }

        out.stationaryLightOverlapChanged = true;
        out.hasStationaryLightOverlap = hasStationaryLightOverlap_;
        out.stationaryLightOverlap = lights.Value();
        stationaryLightOverlapInFlight_ = true;
        stationaryLightOverlapDirty_ = false;
    }

    return connection_ != nullptr ? lightmapTexels_.Build(*connection_, arena, out)
                                  : Result<void>::Success();
}

void RenderSceneSubsystem::CommitLights(bool accepted) noexcept {
    for (Light& light : lights_) {
        if (accepted && light.addInFlight) {
            light.addSent = true;
        }

        // 렌더러가 쥔 capture cube·rect source·IES를 바꾼다(옛 것은 이 packet 뒤 마커에서 놓인다 —
        // 30.3절 RS7b5a).
        for (LightTextureUse& use : light.textures) {
            if (accepted && light.live && use.hasInFlight) {
                ReplaceSentTexture(use.sent, use.inFlight);
            }

            use.hasInFlight = false;
        }

        if (accepted && light.live && light.material.hasInFlight) {
            ReplaceSentMaterial(light.material.sent, light.material.inFlight);
        }

        light.material.hasInFlight = false;

        // 거부되면 실은 변경을 되돌린다(추가는 addSent가 거짓이라 다음 packet에 전체 desc로 다시).
        if (!accepted) {
            light.valuesDirty = light.valuesDirty || light.valuesInFlight;
            light.transformDirty = light.transformDirty || light.transformInFlight;
            light.refresh.Merge(light.refreshInFlight);
        }

        light.refreshInFlight = CaptureRefresh{};

        light.addInFlight = false;
        light.valuesInFlight = false;
        light.transformInFlight = false;
    }

    if (accepted) {
        // 실은 앞부분만 지운다(BuildChanges 뒤에 쌓인 제거는 남는다).
        Array<render::RenderLightId> kept(allocator_);
        for (usize index = lightRemovesInFlight_; index < lightRemoves_.Size(); ++index) {
            (void)kept.TryPushBack(lightRemoves_[index]);
        }

        lightRemoves_ = Move(kept);
        if (skyInFlight_) {
            ReplaceSentTexture(skyCubemapSent_, skyCubemapInFlight_);
        }

        if (cloudInFlight_) {
            cloudMaterialOwner_ = cloudMaterialOwnerInFlight_;
        }
    } else {
        skyDirty_ = skyDirty_ || skyInFlight_;
        fogDirty_ = fogDirty_ || fogInFlight_;
        atmosphereDirty_ = atmosphereDirty_ || atmosphereInFlight_;
        cloudDirty_ = cloudDirty_ || cloudInFlight_;
        stationaryLightOverlapDirty_ =
            stationaryLightOverlapDirty_ || stationaryLightOverlapInFlight_;
    }

    if (accepted) {
        Array<render::RenderReflectionCaptureId> keptCaptures(allocator_);
        for (usize index = captureRemovesInFlight_; index < captureRemoves_.Size(); ++index) {
            (void)keptCaptures.TryPushBack(captureRemoves_[index]);
        }

        captureRemoves_ = Move(keptCaptures);
        Array<render::RenderLocalFogVolumeId> keptFogVolumes(allocator_);
        for (usize index = localFogVolumeRemovesInFlight_; index < localFogVolumeRemoves_.Size();
             ++index) {
            (void)keptFogVolumes.TryPushBack(localFogVolumeRemoves_[index]);
        }

        localFogVolumeRemoves_ = Move(keptFogVolumes);
        Array<render::RenderHeterogeneousVolumeId> keptVolumes(allocator_);
        for (usize index = heterogeneousVolumeRemovesInFlight_;
             index < heterogeneousVolumeRemoves_.Size(); ++index) {
            (void)keptVolumes.TryPushBack(heterogeneousVolumeRemoves_[index]);
        }

        heterogeneousVolumeRemoves_ = Move(keptVolumes);
    }

    CommitDecals(accepted);
    lightRemovesInFlight_ = 0;
    captureRemovesInFlight_ = 0;
    localFogVolumeRemovesInFlight_ = 0;
    heterogeneousVolumeRemovesInFlight_ = 0;
    skyInFlight_ = false;
    fogInFlight_ = false;
    atmosphereInFlight_ = false;
    cloudInFlight_ = false;
    cloudMaterialOwnerInFlight_ = ObjectHandle{};
    stationaryLightOverlapInFlight_ = false;
    lightmapTexels_.Commit(accepted);
}

void RenderSceneSubsystem::ClearLights() noexcept {
    // 연결을 떼면 장면이 사라진다 — 광원은 새 연결에서 다시 만들어진다(generation은 유지).
    // 지정 cube 사용자는 놓는다(장면 제거를 실은 packet 뒤 연결이 텍스처를 놓는다).
    if (!skyCubemapSent_.IsNull() && connection_ != nullptr) {
        connection_->UnuseTexture(skyCubemapSent_);
    }

    skyCubemapSent_ = AssetId{};
    skyCubemapInFlight_ = AssetId{};
    for (usize index = 0; index < lights_.Size(); ++index) {
        if (lights_[index].live) {
            ReleaseLightTextures(lights_[index]);
            lights_[index].live = false;
            (void)freeLights_.TryPushBack(static_cast<uint32>(index));
        }
    }

    lightIdGenerations_.Clear();
    freeLightIds_.Clear();
    lightRemoves_.Clear();
    lightRemovesInFlight_ = 0;
    captureRemoves_.Clear();
    captureRemovesInFlight_ = 0;
    localFogVolumeRemoves_.Clear();
    localFogVolumeRemovesInFlight_ = 0;
    decalRemoves_.Clear();
    decalRemovesInFlight_ = 0;
    heterogeneousVolumeRemoves_.Clear();
    heterogeneousVolumeRemovesInFlight_ = 0;
    skyDirty_ = false;
    skyInFlight_ = false;
    fogDirty_ = false;
    fogInFlight_ = false;
    atmosphereDirty_ = false;
    atmosphereInFlight_ = false;
    cloudDirty_ = false;
    cloudInFlight_ = false;
    cloudMaterialOwner_ = ObjectHandle{};
    cloudMaterialOwnerInFlight_ = ObjectHandle{};
    // 목록은 World의 것이 아니라 편집기가 준 것이라 남긴다. 새 연결의 장면에 다시 보낸다.
    stationaryLightOverlapDirty_ = hasStationaryLightOverlap_;
    stationaryLightOverlapInFlight_ = false;
    lightmapTexels_.Detach();
}

Result<void> RenderSceneSubsystem::SetStationaryLightOverlap(
    Span<const render::RenderOverlapLight> lights) noexcept {
    bool same = hasStationaryLightOverlap_ && lights.Size() == stationaryLightOverlap_.Size();
    for (usize index = 0; same && index < lights.Size(); ++index) {
        same = lights[index] == stationaryLightOverlap_[index];
    }

    if (same) {
        return Result<void>::Success();
    }

    Array<render::RenderOverlapLight> copied(allocator_);
    if (auto appended = copied.TryAppend(lights); !appended) {
        return appended;
    }

    stationaryLightOverlap_ = Move(copied);
    hasStationaryLightOverlap_ = true;
    stationaryLightOverlapDirty_ = true;
    return Result<void>::Success();
}

void RenderSceneSubsystem::ClearStationaryLightOverlap() noexcept {
    if (hasStationaryLightOverlap_) {
        stationaryLightOverlap_.Clear();
        hasStationaryLightOverlap_ = false;
        stationaryLightOverlapDirty_ = true;
    }
}

uint32 RenderSceneSubsystem::PendingLoads() const noexcept {
    return PendingPrimitives() + staticLighting_.PendingLoads() +
           staticLighting_.PendingCellVolumes();
}

uint32 RenderSceneSubsystem::PendingPrimitives() const noexcept {
    uint32 count = 0;
    for (const Primitive& primitive : primitives_) {
        count += primitive.state == PrimitiveState::Pending && !primitive.stalled ? 1u : 0u;
    }

    return count;
}

} // namespace rocks
