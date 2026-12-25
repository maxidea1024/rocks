#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Time/GameClock.h>
#include <Engine/Engine.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LightComponentBase.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <AnimationRuntime/SkinningMatrix.h>
#include <Platform/Memory.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Rendering/RenderClothUpdateBuild.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneEngineSubsystem.h>

#include "RenderLightReader.h"
#include "ShadowSettings.h"

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::RenderSceneSubsystem)

namespace rocks {

namespace {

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

} // namespace

RenderSceneSubsystem::RenderSceneSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), postProcessAssets_(allocator), staticLighting_(allocator),
      primitives_(allocator), clothScratch_(allocator), freePrimitives_(allocator),
      instanceGenerations_(allocator), instancePrimitives_(allocator), freeInstances_(allocator),
      removes_(allocator), sparseVolumeTextureRequests_(allocator), streamingViews_(allocator),
      lights_(allocator), freeLights_(allocator), lightIdGenerations_(allocator),
      freeLightIds_(allocator), lightRemoves_(allocator), captureRemoves_(allocator),
      localFogVolumeRemoves_(allocator), heterogeneousVolumeRemoves_(allocator),
      visualizers_(allocator), freeVisualizers_(allocator), visualizerLines_(allocator),
      visualizerTriangles_(allocator), visualizerSprites_(allocator),
      visualizerShapeLines_(allocator), visualizerPickFrames_(allocator),
      visualizerBuiltComponents_(allocator), editorSelections_(allocator),
      stationaryLightOverlap_(allocator), lightmapTexels_(allocator), terrainTextures_(allocator),
      terrainTextureRetires_(allocator), terrains_(allocator), freeTerrains_(allocator),
      terrainRemoves_(allocator) {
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
        (void)world.SetRenderLightScene(nullptr);
        world_ = nullptr;
        return set;
    }

    // 지형의 접점이다(Renderer 45.2.1절 TNR1 — 연결이 없으면 추가가 null handle).
    if (auto set = world.SetRenderTerrainScene(this); !set) {
        (void)world.SetRenderLightScene(nullptr);
        (void)world.SetRenderVisualizerScene(nullptr);
        world_ = nullptr;
        return set;
    }

    // 엔진 연결은 Initialize에서만 찾을 수 있다(조회 창 — Deinitialize에서는 닫혀 있다).
    if (auto* engine = GetEngineSubsystem<RenderSceneEngineSubsystem>(world)) {
        if (auto attached = AttachConnection(engine->Connection()); !attached) {
            (void)world.SetRenderLightScene(nullptr);
            (void)world.SetRenderVisualizerScene(nullptr);
            (void)world.SetRenderTerrainScene(nullptr);
            world_ = nullptr;
            return attached;
        }
    }

    return Result<void>::Success();
}

void RenderSceneSubsystem::Deinitialize(World& world) noexcept {
    (void)AttachConnection(nullptr);
    (void)world.SetRenderLightScene(nullptr);
    (void)world.SetRenderVisualizerScene(nullptr);
    (void)world.SetRenderTerrainScene(nullptr);
    world_ = nullptr;
}

Result<void> RenderSceneSubsystem::AttachConnection(RenderSceneConnection* connection) noexcept {
    if (connection == connection_) {
        return Result<void>::Success();
    }

    if (connection_ != nullptr) {
        // 남은 프리미티브의 사용을 놓고 연결에서 뗀다(장면 제거는 연결이 다음 프레임에 알린다).
        for (Primitive& primitive : primitives_) {
            if (primitive.state != PrimitiveState::Free) {
                ReleaseUses(primitive);
                ReleaseUses(primitive.next);
                primitive.state = PrimitiveState::Free;
            }
        }

        removes_.Clear();
        removesInFlight_ = 0;
        ClearTerrain();
        ClearLights();
        ReleaseVisualizers();
        if (world_ != nullptr) {
            postProcessAssets_.Clear(*world_, *connection_);
        }

        staticLighting_.Clear(*connection_);

        connection_->RemoveWorld(*this);
        connection_ = nullptr;
    }

    if (connection == nullptr) {
        return Result<void>::Success();
    }

    auto added = connection->AddWorld(*this);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    connection_ = connection;
    scene_ = added.Value();
    defaultSent_ = false;
    defaultInFlight_ = false;
    // 월드가 연결보다 먼저 생겼으면(호스트가 lane을 엔진 초기화 뒤에 연다) 이미 등록된 컴포넌트는
    // 장면 없이 Render 상태를 가졌다(정적 메시·광원·안개·대기 — 모든 Render 상태 컴포넌트) — 다시
    // 만들게 표시한다(다음 PreRender, Render 상태가 없는 컴포넌트는 표시가 무동작이다).
    if (world_ != nullptr) {
        world_->ForEachActor([this](ObjectHandle actor) noexcept {
            ObjectHandle components[RenderSceneRescanComponents];
            auto count = world_->GetComponents(actor, Span<ObjectHandle>(components));
            const usize visible =
                count ? (count.Value() < RenderSceneRescanComponents ? count.Value()
                                                                     : RenderSceneRescanComponents)
                      : 0;
            if (count && count.Value() > RenderSceneRescanComponents) {
                Log::Warning(LogRenderScene,
                             "Actor has {Count} components; only the first {Limit} are added to "
                             "the render scene on a late connection",
                             static_cast<uint64>(count.Value()),
                             static_cast<uint64>(RenderSceneRescanComponents));
            }

            for (usize index = 0; index < visible; ++index) {
                (void)world_->With<Component>(components[index], [](Component& component) noexcept {
                    (void)component.MarkSystemStateDirty(SystemStateKind::Render);
                    (void)component.MarkSystemStateDirty(SystemStateKind::EditorSprite);
                });
            }
        });
    }

    return Result<void>::Success();
}

Result<RenderPrimitiveId> RenderSceneSubsystem::AddPrimitive(ObjectHandle component) noexcept {
    if (connection_ == nullptr) {
        return Result<RenderPrimitiveId>::Success(RenderPrimitiveId{});
    }

    uint32 index = 0;
    if (!freePrimitives_.IsEmpty()) {
        index = freePrimitives_[freePrimitives_.Size() - 1];
        (void)freePrimitives_.TryPopBack();
    } else {
        auto added = primitives_.TryEmplaceBack(allocator_);
        if (!added) {
            return Result<RenderPrimitiveId>::Failure(added.Error());
        }

        index = static_cast<uint32>(primitives_.Size() - 1);
    }

    Primitive& primitive = primitives_[index];
    const uint32 generation = primitive.generation + 1;
    primitive = Primitive(allocator_);
    primitive.generation = generation;
    primitive.state = PrimitiveState::Pending;
    primitive.component = component;
    // skinned 컴포넌트면 skinned 프리미티브다(38.5d절 RS12d2 — 인스턴스 SkinnedMesh).
    primitive.kind = world_ != nullptr && world_->With<SkinnedMeshComponent>(
                                              component, [](SkinnedMeshComponent&) noexcept {})
                         ? RenderMeshKind::Skinned
                         : RenderMeshKind::Static;
    return Result<RenderPrimitiveId>::Success(RenderPrimitiveId{SlotHandle{index, generation}});
}

RenderSceneSubsystem::Primitive* RenderSceneSubsystem::Find(RenderPrimitiveId primitive) noexcept {
    if (primitive.IsNull() || primitive.slot.index >= primitives_.Size()) {
        return nullptr;
    }

    Primitive& entry = primitives_[primitive.slot.index];
    return entry.state != PrimitiveState::Free && entry.generation == primitive.slot.generation
               ? &entry
               : nullptr;
}

void RenderSceneSubsystem::RemovePrimitive(RenderPrimitiveId id) noexcept {
    Primitive* primitive = Find(id);
    if (primitive == nullptr) {
        return;
    }

    if (connection_ != nullptr && connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderScene, "A render primitive was removed between BuildFrame and Commit");
    }

    if (primitive->state == PrimitiveState::Live) {
        if (primitive->addSent) {
            if (!removes_.TryPushBack(primitive->instance)) {
                // 제거를 잃으면 렌더러에 인스턴스가 남는다 — 계약을 지킬 수 없다.
                Log::Fatal(LogRenderScene, "Render scene could not queue an instance removal");
            }
        }

        // 인스턴스 index는 바로 다시 쓴다(렌더러는 제거를 추가보다 먼저 적용한다 — 23.4절).
        (void)freeInstances_.TryPushBack(primitive->instance.slot.index);
    }

    ReleaseUses(*primitive);
    ReleaseUses(primitive->next);
    primitive->state = PrimitiveState::Free;
    (void)freePrimitives_.TryPushBack(id.slot.index);
}

void RenderSceneSubsystem::SetEditorSelection(ObjectHandle component,
                                              EditorSelectionMark mark) noexcept {
    if (component.IsNull()) {
        return;
    }

    const EditorSelectionMark* found = editorSelections_.Find(component);
    const EditorSelectionMark current = found != nullptr ? *found : EditorSelectionMark::None;
    if (current == mark) {
        return;
    }

    if (mark == EditorSelectionMark::None) {
        (void)editorSelections_.Erase(component);
    } else if (auto stored = editorSelections_.InsertOrAssign(component, mark); !stored) {
        if (!selectionAllocationReported_) {
            selectionAllocationReported_ = true;
            Log::Error(LogRenderScene,
                       "Render scene could not store an editor selection mark: {Error}; the "
                       "component is not outlined",
                       ErrorCodeName(stored.Error()));
        }

        return;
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

    const EditorSelectionMark* found = editorSelections_.Find(component);
    return found != nullptr ? *found : EditorSelectionMark::None;
}

Optional<ObjectHandle>
RenderSceneSubsystem::FindComponent(render::RenderInstanceId instance) const noexcept {
    const uint32 index = instance.slot.index;
    if (instance.slot.IsNull() || index >= instanceGenerations_.Size() ||
        instanceGenerations_[index] != instance.slot.generation ||
        instancePrimitives_[index] >= primitives_.Size()) {
        return NullOpt;
    }

    const Primitive& primitive = primitives_[instancePrimitives_[index]];
    if (primitive.state != PrimitiveState::Live || !primitive.addSent ||
        primitive.instance.slot.index != index ||
        primitive.instance.slot.generation != instance.slot.generation) {
        return NullOpt;
    }

    return Optional<ObjectHandle>(primitive.component);
}

void RenderSceneSubsystem::MarkTransformDirty(RenderPrimitiveId id) noexcept {
    if (Primitive* primitive = Find(id); primitive != nullptr) {
        primitive->transformDirty = true;
    }
}

void RenderSceneSubsystem::ResetSceneVelocity(RenderPrimitiveId id) noexcept {
    if (Primitive* primitive = Find(id); primitive != nullptr) {
        primitive->transformDirty = true;
        primitive->velocityReset = true;
    }
}

void RenderSceneSubsystem::MarkLodDirty(RenderPrimitiveId id) noexcept {
    if (Primitive* primitive = Find(id); primitive != nullptr) {
        primitive->lodDirty = true;
    }
}

void RenderSceneSubsystem::ReleaseUses(PrimitiveUses& uses) noexcept {
    if (connection_ == nullptr) {
        return;
    }

    if (uses.materialsUsed) {
        for (const AssetId material : uses.materials) {
            connection_->UnuseMaterial(material);
        }

        uses.materials.Clear();
        uses.materialIds.Clear();
        uses.materialsUsed = false;
    }

    if (uses.meshUsed) {
        connection_->UnuseMesh(uses.mesh);
        uses.meshUsed = false;
    }
}

void RenderSceneSubsystem::RestartPrimitive(Primitive& primitive) noexcept {
    if (primitive.addSent && !removes_.TryPushBack(primitive.instance)) {
        // 제거를 잃으면 렌더러에 인스턴스가 남는다 — 계약을 지킬 수 없다.
        Log::Fatal(LogRenderScene, "Render scene could not queue an instance removal");
    }

    // 기다리던 프리미티브는 아직 인스턴스가 없다.
    if (primitive.state == PrimitiveState::Live) {
        (void)freeInstances_.TryPushBack(primitive.instance.slot.index);
    }

    ReleaseUses(primitive);
    static_cast<PrimitiveUses&>(primitive) = Move(primitive.next);
    primitive.next = PrimitiveUses(allocator_);
    primitive.lodDirty = false;
    primitive.state = PrimitiveState::Pending;
    primitive.instance = render::RenderInstanceId{};
    primitive.lighting = RenderSceneInstanceLighting{};
    primitive.addSent = false;
    primitive.transformDirty = false;
    primitive.velocityReset = false;
    primitive.poseSent = false;
    primitive.clothSourceSeen = ObjectHandle{};
    primitive.clothRevisionSeen = 0;
    primitive.clothTeleportPending = false;
    primitive.waitFrames = 0;
    primitive.waitReported = false;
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

    // 사라진 컴포넌트의 선택 표시를 지운다(49.5절 SP-RN2b — handle generation이 달라 새 객체와
    // 섞이지 않지만 표가 자라지 않게).
    if (!editorSelections_.IsEmpty()) {
        World& world = *world_;
        (void)editorSelections_.EraseIf(
            [&world](const ObjectHandle& component, const EditorSelectionMark&) noexcept {
                return !world.With<Component>(component, [](Component&) noexcept {});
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

    for (Primitive& primitive : primitives_) {
        // 답이 달라졌거나 컴포넌트가 움직였으면(에디터에서 옮긴 물체는 라이트맵을 잃는다) 다시
        // 묻는다.
        if (primitive.state == PrimitiveState::Live &&
            (asksEveryPrimitive || primitive.transformDirty ||
             (lighting.cells && IsInReadyCell(primitive)))) {
            UpdateLighting(primitive);
        }

        // 정적 메시는 많고 LOD가 드물게 바뀌므로 알린 것만 본다. skinned는 Tick이 LOD를 고른다.
        if (primitive.meshUsed &&
            (primitive.lodDirty || primitive.kind == RenderMeshKind::Skinned ||
             primitive.state == PrimitiveState::Pending)) {
            UpdatePrimitiveLod(primitive);
        }

        if (primitive.state == PrimitiveState::Pending) {
            PreparePrimitive(primitive);
        }
    }

    // 지형 component 머티리얼(Renderer 45.2.1절 TNR1 — 정적 메시와 같은 Ready 대기)이다.
    for (TerrainEntry& entry : terrains_) {
        if (entry.live && entry.dirty) {
            (void)PrepareTerrain(entry);
        }
    }

    // 지정 cube 텍스처 사용자를 잡는다(BuildFrame 전 — Use·Unuse는 build 창 밖에서만, 30.3절
    // RS7b5a).
    ResolveLights();
    for (Light& light : lights_) {
        const bool isAsked =
            !light.bakedKnown || ((lighting.answers || light.transformDirty || light.valuesDirty) &&
                                  !IsInLeavingLevel(light.component));
        if (light.live && light.role == static_cast<uint8>(RenderLightRole::Light) && isAsked) {
            UpdateLightBaked(light);
        }
    }

    PrepareLightTextures();
    PrepareSparseVolumes();
    postProcessAssets_.Prepare(*world_, *connection_);
    return Result<void>::Success();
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

void RenderSceneSubsystem::UpdatePrimitiveLod(Primitive& primitive) noexcept {
    int32 lod = 0;
    const Result<void> read =
        primitive.kind == RenderMeshKind::Skinned
            ? world_->With<SkinnedMeshComponent>(
                  primitive.component,
                  [&](SkinnedMeshComponent& component) noexcept { lod = component.RenderLod(); })
            : world_->With<StaticMeshComponent>(
                  primitive.component,
                  [&](StaticMeshComponent& component) noexcept { lod = component.RenderLod(); });
    if (!read) {
        return;
    }

    const uint32 wanted = static_cast<uint32>(lod);
    if (primitive.next.meshUsed && primitive.next.mesh.lod != wanted) {
        ReleaseUses(primitive.next);
    }

    if (wanted == primitive.mesh.lod) {
        primitive.lodDirty = false;
        return;
    }

    // 그리던 메시는 새 LOD의 메시·머티리얼이 모두 준비될 때까지 남긴다. 메시가 실패하면 앞 LOD로
    // 가리지 않는다(캐시가 까닭을 남겼다).
    if (primitive.state == PrimitiveState::Live && !PrepareUses(primitive, primitive.next)) {
        MeshRenderInfo info;
        if (!primitive.next.meshUsed || !connection_->FindMesh(primitive.next.mesh, info) ||
            info.state != MeshRenderState::Failed) {
            return;
        }
    }

    RestartPrimitive(primitive);
}

bool RenderSceneSubsystem::PrepareUses(const Primitive& primitive, PrimitiveUses& uses) noexcept {
    bool ready = false;
    // 메시·section 머티리얼을 잡고 준비됐는지 본다(정적·skinned 공통 — 38.5d절 RS12d2). loaded는
    // 컴포넌트의 메시 사본(section 머티리얼 slot)이 왔는지다.
    const auto prepare = [&](auto& component, const RenderMeshKey& mesh, bool loaded) noexcept {
        if (mesh.IsNull()) {
            return;
        }

        if (!uses.meshUsed) {
            auto used = connection_->UseMesh(mesh);
            if (!used) {
                return;
            }

            uses.mesh = mesh;
            uses.meshId = used.Value();
            uses.meshUsed = true;
        }

        MeshRenderInfo info;
        if (!connection_->FindMesh(mesh, info) || info.desc == nullptr || !loaded) {
            return;
        }

        // section 머티리얼(override 또는 메시 슬롯 — UE GetMaterial 순서)을 정한다.
        if (!uses.materialsUsed) {
            const usize sections = info.sectionMaterialIndices.Size();
            if (!uses.materials.TryResize(sections) || !uses.materialIds.TryResize(sections)) {
                return;
            }

            for (usize section = 0; section < sections; ++section) {
                const AssetId material =
                    component.RenderMaterialAsset(info.sectionMaterialIndices[section]);
                auto used = connection_->UseMaterial(material);
                if (!used) {
                    Log::Warning(LogRenderScene,
                                 "Material {Asset} could not be requested for rendering "
                                 "({Error}); the section is drawn with the engine default "
                                 "material",
                                 material, ErrorCodeName(used.Error()));
                }

                uses.materials[section] = used ? material : AssetId{};
                uses.materialIds[section] = used ? used.Value() : render::RenderMaterialId{};
            }

            uses.materialsUsed = true;
        }

        for (usize section = 0; section < uses.materials.Size(); ++section) {
            const AssetId material = uses.materials[section];
            if (material.IsNull()) {
                continue;
            }

            MaterialRenderInfo materialInfo;
            if (!connection_->FindMaterial(material, materialInfo)) {
                return;
            }

            if (materialInfo.state == MaterialRenderState::Failed) {
                // 실패한 머티리얼은 null로 바꾼다(렌더러가 기본 머티리얼로 그린다).
                Log::Warning(LogRenderScene,
                             "Material {Asset} could not be used for rendering; the section "
                             "is drawn with the engine default material",
                             material);
                connection_->UnuseMaterial(material);
                uses.materials[section] = AssetId{};
                uses.materialIds[section] = render::RenderMaterialId{};
                continue;
            }

            if (materialInfo.state != MaterialRenderState::Ready) {
                return;
            }
        }

        ready = true;
    };
    if (primitive.kind == RenderMeshKind::Skinned) {
        (void)world_->With<SkinnedMeshComponent>(
            primitive.component, [&](SkinnedMeshComponent& component) noexcept {
                prepare(component,
                        RenderMeshKey{component.GetSkinnedAsset().asset,
                                      static_cast<uint32>(component.RenderLod()),
                                      RenderMeshKind::Skinned},
                        component.LoadedSkinnedMesh() != nullptr);
            });
    } else {
        (void)world_->With<StaticMeshComponent>(
            primitive.component, [&](StaticMeshComponent& component) noexcept {
                prepare(component,
                        RenderMeshKey{component.GetStaticMesh().asset,
                                      static_cast<uint32>(component.RenderLod()),
                                      RenderMeshKind::Static},
                        component.HasLoadedMeshInfo());
            });
    }

    return ready;
}

void RenderSceneSubsystem::PreparePrimitive(Primitive& primitive) noexcept {
    ++primitive.waitFrames;
    if (!PrepareUses(primitive, primitive)) {
        if (primitive.waitFrames > RenderSceneLongWaitFrames && !primitive.waitReported) {
            primitive.waitReported = true;
            Log::Info(LogRenderScene,
                      "A mesh primitive has waited {Frames} frames for its mesh or "
                      "materials (mesh {Asset} LOD {Lod})",
                      static_cast<uint64>(primitive.waitFrames), primitive.mesh.asset,
                      primitive.mesh.lod);
        }

        return;
    }

    (void)AssignInstance(primitive);
}

bool RenderSceneSubsystem::AssignInstance(Primitive& primitive) noexcept {
    auto instance = AllocateInstance();
    if (!instance) {
        return false;
    }

    primitive.instance = instance.Value();
    instancePrimitives_[instance.Value().slot.index] =
        static_cast<uint32>(&primitive - primitives_.Data());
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
    if (primitive.kind != RenderMeshKind::Static) {
        return false;
    }

    const auto level = world_->GetActorLevel(world_->GetOwningActor(primitive.component));
    return level && staticLighting_.IsReadyCell(level.Value());
}

RenderSceneInstanceLighting
RenderSceneSubsystem::FindLighting(const Primitive& primitive) const noexcept {
    if (primitive.kind != RenderMeshKind::Static) {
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
                                                info.lightmapTexCoordIndex);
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

void RenderSceneSubsystem::SetUnbuiltLightmapQuery(
    const RenderUnbuiltLightmapQuery& query) noexcept {
    unbuiltLightmapQuery_ = query;
    InvalidateUnbuiltLightmaps();
}

void RenderSceneSubsystem::UpdateLighting(Primitive& primitive) noexcept {
    // 파괴 대기 Level의 물체는 사라질 때까지 지금 라이트맵을 지킨다(RenderSceneStaticLighting이
    // atlas를 쥐고 있다). 다시 물으면 그 한 프레임 동안 굽지 않은 모습이 된다.
    if (IsInLeavingLevel(primitive.component) ||
        FindLighting(primitive).IsSame(primitive.lighting)) {
        return;
    }

    const render::RenderInstanceId old = primitive.instance;
    const bool sent = primitive.addSent;
    if (!AssignInstance(primitive)) {
        // 새 id가 없으면 옛 인스턴스를 거두고 처음부터 다시 기다린다(놓인 atlas를 가리킬 수 없다).
        RestartPrimitive(primitive);
        return;
    }

    // 새 id를 먼저 얻어 옛 index와 겹치지 않는다.
    if (sent && !removes_.TryPushBack(old)) {
        // 제거를 잃으면 렌더러에 인스턴스가 남는다 — 계약을 지킬 수 없다.
        Log::Fatal(LogRenderScene, "Render scene could not queue an instance removal");
    }

    (void)freeInstances_.TryPushBack(old.slot.index);
}

Result<void> RenderSceneSubsystem::BuildChanges(FrameArena& arena,
                                                render::SceneChangeList& out) noexcept {
    out = render::SceneChangeList{};
    if (world_ == nullptr) {
        return Result<void>::Success();
    }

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
    if (!adds || !moves) {
        return Result<void>::Failure(!adds ? adds.Error() : moves.Error());
    }

    // 선택 표시가 바뀌었으면(49.5절 SP-RN2b) 보낸 인스턴스마다 표시를 다시 보고 다른 것만 플래그
    // 갱신으로 싣는다(상한은 보낸 인스턴스 수).
    const bool selectionScan = selectionSerial_ != selectionSerialSent_;
    // 한 점 그림자 CVar(30.6.10절 RS7e4c)도 바뀌면 보낸 인스턴스의 플래그를 다시 싣는다.
    const bool forcesSingleSample = shadow_settings::ForceSingleSampleStationaryVar.GetOrDefault();
    const bool singleSampleScan = forcesSingleSample != forcesSingleSampleSent_;
    forcesSingleSampleInFlight_ = forcesSingleSample;
    usize flagCapacity = 0;
    if (selectionScan || singleSampleScan) {
        for (const Primitive& primitive : primitives_) {
            flagCapacity += primitive.state == PrimitiveState::Live && primitive.addSent ? 1u : 0u;
        }
    }

    auto flagUpdates = arena.TryNewArray<render::RenderInstanceFlagsUpdate>(flagCapacity);
    if (!flagUpdates) {
        return Result<void>::Failure(flagUpdates.Error());
    }

    usize flagCount = 0;
    selectionSerialInFlight_ = selectionSerial_;

    usize add = 0;
    usize move = 0;
    usize skinnedCount = 0;
    for (const Primitive& primitive : primitives_) {
        skinnedCount +=
            primitive.state == PrimitiveState::Live && primitive.kind == RenderMeshKind::Skinned
                ? 1u
                : 0u;
    }

    auto poses = arena.TryNewArray<render::RenderSkinPose>(skinnedCount);
    auto cloths = arena.TryNewArray<render::RenderClothUpdate>(skinnedCount);
    if (!poses || !cloths) {
        return Result<void>::Failure(!poses ? poses.Error() : cloths.Error());
    }

    usize pose = 0;
    usize cloth = 0;
    for (Primitive& primitive : primitives_) {
        if (primitive.state != PrimitiveState::Live) {
            continue;
        }

        // 메시·머티리얼 추가가 렌더러에 갔거나 이번 packet에 실린 인스턴스만 추가한다(방어 — 리뷰).
        bool sendable = connection_ == nullptr || connection_->IsMeshSendable(primitive.mesh);
        for (const AssetId material : primitive.materials) {
            sendable =
                sendable && (connection_ == nullptr || connection_->IsMaterialSendable(material));
        }

        const bool needsAdd = !primitive.addSent && sendable;
        const bool needsMove = primitive.addSent && primitive.transformDirty;
        const EditorSelectionMark mark = needsAdd || (selectionScan && primitive.addSent)
                                             ? EditorSelectionOf(primitive.component)
                                             : primitive.markSent;
        const bool needsFlags =
            primitive.addSent && (singleSampleScan || mark != primitive.markSent);
        // skinned pose(38.5d절 RS12d2): 추가가 갔거나 이번에 실리는 인스턴스에 새 skinning frame만
        // 싣는다(pose 목록은 PathTracing 누적을 지운다 — 38.5b절).
        if (primitive.kind == RenderMeshKind::Skinned && (primitive.addSent || needsAdd)) {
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

        if (!needsAdd && !needsMove && !needsFlags) {
            continue;
        }

        Mat4d matrix;
        Vec3d location;
        uint32 flags = 0;
        Color wireframeColor;
        render::RenderCustomDepthDesc customDepth;
        render::RenderInstanceDesc distances;
        (void)world_->With<MeshComponent>(
            primitive.component, [&](MeshComponent& component) noexcept {
                matrix = component.WorldMatrix();
                location = component.WorldLocation();
                // 편집 Wireframe 색(Renderer 42.5c절 RN6c — UE 프록시 WireframeColor)이다.
                wireframeColor = component.WireframeColorForSceneProxy();
                // 그리기 거리와 WPO 평가(Renderer 53.5절 FU5)다. setter가 render state를 다시
                // 만들어 늘 추가로 실린다.
                distances.maxDrawDistance = component.EffectiveMaxDrawDistance();
                distances.minDrawDistance = component.MinDrawDistance();
                distances.evaluateWorldPositionOffset = component.EvaluatesWorldPositionOffset();
                distances.worldPositionOffsetDisableDistance =
                    component.WorldPositionOffsetDisableDistance();
                distances.worldPositionOffsetWritesVelocity =
                    component.WorldPositionOffsetWritesVelocity();
                // custom depth(Renderer 51.9.5절 PP6b)다. setter가 render state를 다시 만들어
                // 늘 추가로 실린다.
                customDepth.enabled = component.RendersCustomDepth();
                customDepth.stencilValue = static_cast<uint8>(component.CustomDepthStencilValue());
                customDepth.stencilMask =
                    static_cast<render::RenderStencilMask>(component.CustomDepthStencilWriteMask());
                // 인스턴스 플래그(Renderer 26.3·26.7절): 동적 그림자 caster는 UE 프록시처럼
                // castShadow && castDynamicShadow이고 숨었으면 castHiddenShadow일 때만이다(숨은
                // caster는 Visible 없이 그림자만 그린다). 플래그 setter는 render state를 다시
                // 만든다.
                const bool visible = component.IsVisible();
                if (visible) {
                    flags |= render::RenderInstanceVisible;
                }

                if (component.CastsShadow() && component.CastsDynamicShadow() &&
                    (visible || component.CastsHiddenShadow())) {
                    flags |= render::RenderInstanceCastShadow;
                }

                const bool movable = component.Mobility() == ComponentMobility::Movable;
                if (movable) {
                    flags |= render::RenderInstanceMovable;
                }

                // 정적 그림자(Renderer 30.6.6절 RS7e2c)다. 구운 결과가 바뀌면 인스턴스를 다시
                // 만든다.
                if (primitive.kind == RenderMeshKind::Static && !movable &&
                    component.CastsShadow() && component.CastsStaticShadow()) {
                    flags |= render::RenderInstanceCastsStaticShadow;
                    if (primitive.lighting.isBaked) {
                        flags |= render::RenderInstanceBakedOccluder;
                    }
                }

                // 볼륨 라이트맵의 한 점 그림자(Renderer 30.6.10절 RS7e4c)다. 라이트맵이 없는 정적
                // 물체에는 CSM 밖의 정적 그림자를 받을 다른 길이 없어 늘 켠다(UE는 켜지 않는다).
                if (forcesSingleSample || component.UsesSingleSampleShadowFromStationaryLights() ||
                    component.LightmapType() == LightmapType::ForceVolumetric ||
                    (!movable && primitive.lighting.desc.atlas.IsNull())) {
                    flags |= render::RenderInstanceSingleSampleStationaryShadow;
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
            });
        // 편집 선택(Renderer 49.5절 SP-RN2b): 하위 선택은 선택과 함께 켠다.
        if (mark != EditorSelectionMark::None) {
            flags |= render::RenderInstanceEditorSelected;
        }

        if (mark == EditorSelectionMark::Subdued) {
            flags |= render::RenderInstanceEditorSubdued;
        }

        primitive.markInFlight = mark;
        if (needsAdd) {
            auto materials =
                CopyToArena<render::RenderMaterialId>(arena, primitive.materialIds.View());
            if (!materials) {
                return Result<void>::Failure(materials.Error());
            }

            render::RenderInstanceAdd& entry = adds.Value()[add++];
            entry.id = primitive.instance;
            entry.desc.kind = primitive.kind == RenderMeshKind::Skinned
                                  ? render::RenderInstanceKind::SkinnedMesh
                                  : render::RenderInstanceKind::StaticMesh;
            entry.desc.mesh = primitive.meshId;
            entry.desc.localToWorld = matrix;
            entry.desc.actorWorldPosition = location;
            entry.desc.flags = flags;
            entry.desc.wireframeColor = wireframeColor;
            entry.desc.customDepth = customDepth;
            entry.desc.maxDrawDistance = distances.maxDrawDistance;
            entry.desc.minDrawDistance = distances.minDrawDistance;
            entry.desc.evaluateWorldPositionOffset = distances.evaluateWorldPositionOffset;
            entry.desc.worldPositionOffsetDisableDistance =
                distances.worldPositionOffsetDisableDistance;
            entry.desc.worldPositionOffsetWritesVelocity =
                distances.worldPositionOffsetWritesVelocity;
            entry.desc.sectionMaterials = materials.Value();
            entry.desc.staticLighting = primitive.lighting.desc;
            entry.desc.unbuiltLightmap = primitive.lighting.unbuilt;
            primitive.addInFlight = true;
        } else {
            if (needsMove) {
                render::RenderInstanceTransform& entry = moves.Value()[move++];
                entry.id = primitive.instance;
                entry.localToWorld = matrix;
                entry.actorWorldPosition = location;
                entry.teleport = primitive.velocityReset;
                primitive.transformInFlight = true;
                primitive.velocityResetInFlight = primitive.velocityReset;
            }

            if (needsFlags) {
                render::RenderInstanceFlagsUpdate& entry = flagUpdates.Value()[flagCount++];
                entry.id = primitive.instance;
                entry.flags = flags;
                primitive.markUpdateInFlight = true;
            }
        }
    }

    auto removes = CopyToArena<render::RenderInstanceId>(arena, removes_.View());
    if (!removes) {
        return Result<void>::Failure(removes.Error());
    }

    removesInFlight_ = removes_.Size();
    out.adds = Span<const render::RenderInstanceAdd>(adds.Value().Data(), add);
    out.transforms = Span<const render::RenderInstanceTransform>(moves.Value().Data(), moveCount);
    out.flagUpdates =
        Span<const render::RenderInstanceFlagsUpdate>(flagUpdates.Value().Data(), flagCount);
    out.removes = removes.Value();
    out.skinPoses = Span<const render::RenderSkinPose>(poses.Value().Data(), pose);
    out.clothUpdates = Span<const render::RenderClothUpdate>(cloths.Value().Data(), cloth);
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
    // 올라오는 구운 조명 자료와 라이트맵 atlas도 센다(30.6.11절 RS7e1).
    out.pendingLoads = PendingPrimitives() + staticLighting_.PendingLoads();
    if (auto built = staticLighting_.BuildChanges(arena, out); !built) {
        return built;
    }

    // 지형 component(Renderer 45.2.1절 TNR1 — 머티리얼을 기다리는 것은 pendingLoads에 더한다)다.
    if (auto built = BuildTerrainChanges(arena, out); !built) {
        return built;
    }

    return BuildLightChanges(arena, out);
}

Result<bool> RenderSceneSubsystem::BuildSkinPose(FrameArena& arena, Primitive& primitive,
                                                 render::RenderSkinPose& out) noexcept {
    MeshRenderInfo info;
    if (connection_ == nullptr || !connection_->FindMesh(primitive.mesh, info) ||
        info.desc == nullptr) {
        return Result<bool>::Success(false);
    }

    Result<bool> built = Result<bool>::Success(false);
    (void)world_->With<SkinnedMeshComponent>(
        primitive.component, [&](SkinnedMeshComponent& component) noexcept {
            // 새 skinning frame이고 이 LOD 배치일 때만이다(skinning이 아직 옛 LOD면 싣지 않는다 —
            // 본·가중치 수가 메시와 달라 렌더러가 거부한다).
            const Span<const SkinningMatrix> bones = component.SkinningHistory().Current();
            const Span<const float> weights = component.MorphWeights();
            if (!component.HasSkinningFrame() ||
                (primitive.poseSent && component.SkinningFrame() == primitive.poseFrameSent) ||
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

            platform::MemoryCopy(copiedBones.Value().Data(), bones.Data(),
                                 bones.Size() * sizeof(render::RenderSkinBone));
            out.id = primitive.instance;
            out.bones =
                Span<const render::RenderSkinBone>(copiedBones.Value().Data(), bones.Size());
            out.teleport = false;
            out.morphWeights = copiedWeights.Value();
            primitive.poseInFlight = true;
            primitive.poseFrameInFlight = component.SkinningFrame();
            built = Result<bool>::Success(true);
        });
    return built;
}

Result<bool> RenderSceneSubsystem::BuildClothUpdate(FrameArena& arena, Primitive& primitive,
                                                    render::RenderClothUpdate& out) noexcept {
    MeshRenderInfo info;
    if (connection_ == nullptr || !connection_->FindMesh(primitive.mesh, info) ||
        info.desc == nullptr || info.desc->clothSections.IsEmpty()) {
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

            out.id = primitive.instance;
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

    for (Primitive& primitive : primitives_) {
        if (accepted && primitive.addInFlight) {
            primitive.addSent = true;
            primitive.transformDirty = false;
            // 새 인스턴스는 이전 변환이 없다.
            primitive.velocityReset = false;
        }

        if (accepted && primitive.transformInFlight) {
            primitive.transformDirty = false;
            primitive.velocityReset = primitive.velocityReset && !primitive.velocityResetInFlight;
        }

        if (accepted && primitive.poseInFlight) {
            primitive.poseSent = true;
            primitive.poseFrameSent = primitive.poseFrameInFlight;
        }

        if (accepted && primitive.clothInFlight && primitive.clothTeleportInFlight) {
            primitive.clothTeleportPending = false;
        }

        if (accepted && (primitive.addInFlight || primitive.markUpdateInFlight)) {
            primitive.markSent = primitive.markInFlight;
        }

        primitive.markUpdateInFlight = false;
        primitive.addInFlight = false;
        primitive.transformInFlight = false;
        primitive.velocityResetInFlight = false;
        primitive.poseInFlight = false;
        primitive.clothInFlight = false;
    }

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
    // 요청은 프레임마다 새로 받는다(거부된 packet의 요청도 다시 싣지 않는다 — 48.9절 2).
    sparseVolumeTextureRequests_.Clear();
    CommitTerrain(accepted);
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
        count += primitive.state == PrimitiveState::Live ? 1u : 0u;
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

void RenderSceneSubsystem::PrepareLightTextures() noexcept {
    for (Light& light : lights_) {
        const bool sky = light.role == static_cast<uint8>(RenderLightRole::Sky);
        const bool capture = light.role == static_cast<uint8>(RenderLightRole::ReflectionCapture);
        // rect light의 source texture(32.14.5절 RS9e2c)와 local 광원의 IES profile(32.14.6절
        // RS9e3)도 같은 길로 잡는다.
        const bool local = light.role == static_cast<uint8>(RenderLightRole::Light);
        // 볼륨 구름(44.5a절 VC1)과 이종 볼륨(47.5a절 HV1)은 머티리얼만 잡는다.
        const bool cloud = light.role == static_cast<uint8>(RenderLightRole::VolumetricCloud);
        const bool volume = light.role == static_cast<uint8>(RenderLightRole::HeterogeneousVolume);
        if (!light.live || (!sky && !capture && !local && !cloud && !volume) ||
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
        const AssetId wantedMaterial = local || cloud || volume ? read.material : AssetId{};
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
        info.mips <= info.baseMip) {
        if (!use.reported) {
            use.reported = true;
            Log::Warning(
                LogRenderScene,
                "Light texture {Asset} of a {Kind} cannot be used (state {State}, error {Error}, "
                "texture dimension {Dimension}, {Mips} mips from {BaseMip}; a ready texture of "
                "dimension {Required} with GPU mips is required); it is not used",
                use.texture, want.kind, TextureRenderStateName(info.state),
                ErrorCodeName(info.error), static_cast<uint32>(info.dimension), info.mips,
                info.baseMip, static_cast<uint32>(want.dimension));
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
            if (!light.readReported) {
                light.readReported = true;
                Log::Warning(LogRenderScene, "A heterogeneous volume component could not be read; "
                                             "the volume is not sent");
            }

            continue;
        }

        // 머티리얼이 올라오는 중이면 값을 아직 보내지 않는다(광원 함수 머티리얼과 같다 — 표지를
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
        // 없으면 끈다. 머티리얼이 아직 올라오지 않았으면 머티리얼 없이(그리지 않음) 값을 먼저
        // 보내고 다시 보낼 마커를 남긴다 — 앞 구름의 머티리얼 사용자를 이미 놓았을 수 있어 렌더러가
        // 옛 id를 쥐고 있으면 안 된다(개정 419).
        Light* active = nullptr;
        for (Light& light : lights_) {
            if (light.live && light.role == static_cast<uint8>(RenderLightRole::VolumetricCloud) &&
                (active == nullptr || light.order > active->order)) {
                active = &light;
            }
        }

        render::RenderVolumetricCloudDesc cloud;
        bool loading = false;
        if (active != nullptr) {
            const RenderLightRead read = ReadRenderLight(*world_, active->component);
            if (read.role == RenderLightRole::VolumetricCloud) {
                cloud = read.cloud;
                const LightTextureState material =
                    ResolveLightMaterial(*active, read, cloud.material);
                loading = material == LightTextureState::Loading;
                out.pendingLoads += loading ? 1u : 0u;
                active->material.inFlight =
                    material == LightTextureState::Ready ? active->material.material : AssetId{};
                active->material.hasInFlight = true;
            }
        }

        out.volumetricCloudChanged = true;
        out.volumetricCloud = cloud;
        cloudInFlight_ = true;
        cloudDirty_ = loading;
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

    lightRemovesInFlight_ = 0;
    captureRemovesInFlight_ = 0;
    localFogVolumeRemovesInFlight_ = 0;
    heterogeneousVolumeRemovesInFlight_ = 0;
    skyInFlight_ = false;
    fogInFlight_ = false;
    atmosphereInFlight_ = false;
    cloudInFlight_ = false;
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

uint32 RenderSceneSubsystem::PendingPrimitives() const noexcept {
    uint32 count = 0;
    for (const Primitive& primitive : primitives_) {
        // 앞 LOD를 그리며 새 LOD를 기다리는 것도 센다(반사 capture가 옛 모습을 담지 않게).
        const bool waiting = primitive.state == PrimitiveState::Pending || primitive.next.meshUsed;
        count += waiting ? 1u : 0u;
    }

    return count;
}

} // namespace rocks
