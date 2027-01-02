#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <RenderData/EditorPickInstanceSlot.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderData/RenderParticles.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderSimpleElements.h>
#include <RenderData/RenderSurfaceMaterialTrace.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/ViewDesc.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/SceneChangeList.h>
#include <World/Lights/RenderLightScene.h>
#include <World/Primitives/RenderVisualizerScene.h>
#include <World/Primitives/ShapeLineList.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <WorldIntegration/Rendering/EditorSelectionOutlineIds.h>
#include <WorldIntegration/Rendering/InstanceLodLists.h>
#include <WorldIntegration/Rendering/MeshLodTable.h>
#include <WorldIntegration/Rendering/MeshPrepareRequest.h>
#include <WorldIntegration/Rendering/ParticleGroupState.h>
#include <WorldIntegration/Rendering/ParticleMaterialState.h>
#include <WorldIntegration/Rendering/ParticleMeshView.h>
#include <WorldIntegration/Rendering/ParticleResourceGroup.h>
#include <WorldIntegration/Rendering/RenderParticleSource.h>
#include <WorldIntegration/Rendering/RenderComponentReadiness.h>
#include <WorldIntegration/Rendering/RenderPrimitiveReadiness.h>
#include <WorldIntegration/Rendering/TerrainEditorDisplaySender.h>
#include <WorldIntegration/Rendering/ReadbackRequestQueue.h>
#include <WorldIntegration/Rendering/SceneSurfaceMaterialTrace.h>
#include <WorldIntegration/Rendering/SceneSurfaceMaterialTraceResult.h>
#include <WorldIntegration/Rendering/SurfaceMaterialTraceEntry.h>
#include <WorldIntegration/Rendering/TerrainGrassMapEntry.h>
#include <WorldIntegration/Rendering/TerrainPolyteLinks.h>
#include <WorldIntegration/Rendering/VirtualTextureReferences.h>
#include <WorldIntegration/Rendering/VirtualTextureVolumeSender.h>
#include <World/World.h>
#include <WorldIntegration/Components/ClothSimulationUpdate.h>
#include <WorldIntegration/Materials/RuntimeMaterialScene.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>
#include <WorldIntegration/Meshes/MeshRenderInfo.h>
#include <WorldIntegration/Rendering/PolyteOverrideSections.h>
#include <WorldIntegration/Rendering/PostProcessAssetCache.h>
#include <WorldIntegration/Rendering/RenderMaterialHold.h>
#include <WorldIntegration/Rendering/RenderSceneInstanceLighting.h>
#include <WorldIntegration/Rendering/RenderSceneLightmapTexels.h>
#include <WorldIntegration/Rendering/RenderSceneResources.h>
#include <WorldIntegration/Rendering/RenderSceneStaticLighting.h>
#include <WorldIntegration/Rendering/RenderTargetScene.h>
#include <WorldIntegration/Rendering/RenderUnbuiltLightmapQuery.h>
#include <WorldIntegration/Rendering/SparseVolumeStreamingMip.h>
#include <WorldIntegration/Textures/SparseVolumeTextureRenderInfo.h>
#include <WorldIntegration/Textures/TextureStreamerTypes.h>

namespace rocks {

namespace config {

class ConfigContext;

} // namespace config

struct MaterialRenderInfo;
struct RenderLightRead;
struct TerrainTextureEdit;
struct TextureRenderInfo;

class RenderSceneConnection;
class RuntimeMaterialRenderCache;
class TextureUseRecorder;
class MeshComponent;
class SceneMesh;
class SkinnedMeshComponent;
class StaticMeshComponent;

// 렌더 프리미티브 id다(월드 안 — 컴포넌트가 Render 상태로 갖는다).
struct RenderPrimitiveId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }
};

// 편집 요소 picking 고리 칸 수다(49.8절 SP-RN2c — 결과는 보통 2–3 프레임 뒤에 온다).
inline constexpr uint32 VisualizerPickFrameCount = 8;

// 편집 선택 표시다(Docs/Design/Renderer 49.5·45.2.13절 — UE FEditorSelectionMeshProcessor). 표시는
// 외곽선의 색과 묶음을 정한다. 같은 묶음의 컴포넌트 사이에는 외곽선이 없다.
enum class EditorSelectionMark : uint8 {
    None,
    // 소유 Actor가 골라졌다(UE IsParentSelected). 선택색이고 소유 Actor마다 한 묶음이다.
    Selected,
    // 소유 Actor의 다른 컴포넌트가 골라졌다. 하위 선택색(ViewDesc::editorSubduedSelectionColor)이고
    // 소유 Actor마다 한 묶음이다.
    Subdued,
    // 컴포넌트를 직접 골랐다(UE IsIndividuallySelected). 선택색이고 컴포넌트마다 한 묶음이다.
    SelectedComponent
};

// 편집 화면이 메시 컴포넌트 하나의 섹션을 보여 주는 방식이다(Docs/Design/Renderer 49.10절 SP-RN2d —
// UE SectionIndexPreview·MaterialIndexPreview·SelectedEditorSection·SelectedEditorMaterial). 섹션
// 번호는 lod의 것이고, 음수는 그 값을 쓰지 않는다는 뜻이다.
struct EditorSectionView {
    // 섹션 번호(isolatedSection·selectedSection·hiddenSections)가 속한 메시 LOD다. 다른 LOD를
    // 그리는 동안에는 그 번호를 쓰지 않는다(격리·숨김 없음, 강조 외곽선 없음). 음수면 그리는 LOD를
    // 가리지 않는다. 머티리얼 슬롯 값은 LOD와 상관없다.
    int32 lod = -1;
    // 이 섹션만 그린다.
    int32 isolatedSection = -1;
    // 이 머티리얼 슬롯을 쓰는 섹션만 그린다(isolatedSection과 함께 주면 둘 다 맞아야 한다).
    int32 isolatedMaterial = -1;
    // 이 섹션만 선택 외곽선을 그린다.
    int32 selectedSection = -1;
    // 이 머티리얼 슬롯을 쓰는 섹션만 선택 외곽선을 그린다. 주면 selectedSection은 보지 않는다.
    int32 selectedMaterial = -1;
    // 위 값과 따로 더 숨길 섹션이다(메시에 없는 번호는 무시한다). SetEditorSections가 복사한다.
    Span<const uint32> hiddenSections;

    // 정한 것이 없는가다(모든 섹션을 보통대로 그린다).
    bool IsDefault() const noexcept {
        return isolatedSection < 0 && isolatedMaterial < 0 && selectedSection < 0 &&
               selectedMaterial < 0 && hiddenSections.IsEmpty();
    }
};

namespace detail {

// 장면을 다루는 콘솔 명령의 대상이다. 시작한 차례로
// 잇는다(Private/Rendering/IdleMovableCommands.h).
struct RenderSceneCommandTarget {
    RenderSceneSubsystem* scene = nullptr;
    // 묶지 않았으면 null이다.
    config::ConfigContext* settings = nullptr;
    // 바로 앞에 시작한 것이다. 다른 설정 문맥의 것일 수 있다.
    RenderSceneCommandTarget* previous = nullptr;
};

} // namespace detail

// 월드의 렌더 장면이다(Docs/Design/Renderer 23.7절 RS0b4b — UE FScene의 게임 쪽 짝). Render 상태를
// 가진 정적 메시 컴포넌트가 프리미티브로 들어오고, 연결(RenderSceneConnection)이 프레임마다 쌓인
// 변경을 packet으로 만든다.
//
// - 프리미티브는 메시 기술이 있고 모든 section 머티리얼이 정해지면(Ready 또는 null — 실패는 null로
//   바꾸고 Warning) 인스턴스로 추가한다. 그 전에는 대기다(UE와 달리 머티리얼 로딩 중에는 그리지
//   않는다 — 23.7절 결정). 대기가 RenderSceneLongWaitFrames를 넘으면 한 번 Info다.
// - 변환은 마커만 세우고 packet을 만들 때 컴포넌트의 최종 월드 행렬을 읽는다(한 프레임 여러 이동은
//   항목 하나).
// - 연결이 없으면(엔진에 RenderSceneEngineSubsystem 연결이 없음) 모든 호출이 무동작이다.
//
// 광원(24.3절 RS1b)은 World 광원 접점(RenderLightScene)으로 들어온다: 종류는 송신 때 정하고(rect는
// RS9까지 보내지 않음), 추가·값 교체·변환·제거를 프리미티브와 같은 받아들임 규칙으로 쌓는다. sky
// light는 UE처럼 가장 최근에 추가된 것을 장면 sky로 보낸다.
//
// 지정 cube(Renderer 30.3절 RS7b5a — SpecifiedCubemap sky light·반사 capture)는 Prepare에서 연결의
// 텍스처 사용자로 잡고, 텍스처가 Ready가 될 때까지 그 sky·capture를 보내지 않는다(적재 중으로
// 센다 — pendingLoads). TextureCube가 아니거나 비었거나 실패하면 Warning 한 번 뒤 null cubemap으로
// 보낸다(렌더러는 기여 없음으로 본다). 렌더러가 쥔 옛 handle은 그 desc를 바꾼 packet이 받아들여진
// 뒤 놓는다.
//
// 사용 예(컴포넌트 Render 상태):
//   auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>();
//   auto added = scene->AddPrimitive(Handle());          // CreateSystemState(Render)
//   scene->MarkTransformDirty(primitive);                 // OnTransformUpdated
//   scene->RemovePrimitive(primitive);                    // DestroySystemState(Render)
//
// 스레드: 게임 lane 전용이다.
class ROCKS_WORLDINTEGRATION_API RenderSceneSubsystem final : public WorldSubsystem,
                                                              public RenderLightScene,
                                                              public RenderVisualizerScene,
                                                              public RenderTerrainScene {
public:
    explicit RenderSceneSubsystem(Allocator& allocator) noexcept;
    ~RenderSceneSubsystem() noexcept override;

    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    // 연결을 직접 붙인다(엔진 서브시스템 없이 — 시험·도구). 붙어 있으면 옛 연결에서 뗀다. null이면
    // 뗀다. 이미 등록된 모든 컴포넌트의 Render 상태를 다시 만들게 표시한다. 오류(연결은 붙지
    // 않는다): 할당 실패, 연결의 AddWorld 오류.
    Result<void> AttachConnection(RenderSceneConnection* connection) noexcept;

    // 붙어 있는 연결이다(없으면 null).
    const RenderSceneConnection* Connection() const noexcept {
        return connection_;
    }

    // 이 World의 런타임 머티리얼 값이다(지형 14.4.1절 TNR1c1 — 연결이 없어도 쓴다).
    RuntimeMaterialStore& RuntimeMaterials() noexcept {
        return runtimeMaterials_;
    }

    const RuntimeMaterialStore& RuntimeMaterials() const noexcept {
        return runtimeMaterials_;
    }

    // 이 World의 render target 창구다(Docs/Design/RenderTargetTexture 6장 — 연결이 없어도
    // 만들고 모양을 바꾼다).
    RenderTargetScene& RenderTargets() noexcept {
        return renderTargets_;
    }

    const RenderTargetScene& RenderTargets() const noexcept {
        return renderTargets_;
    }

    // 곧 쓸 머티리얼을 미리 올려 쥔다(Docs/Design/MaterialHold). 에셋과 이 World의 런타임
    // 머티리얼을 받는다. 준비는 다음 프레임부터 시작하고, 핸들의 State가 어디까지 갔는지를 준다.
    // 읽기 실패도 여기가 아니라 State가 알린다. 같은 머티리얼을 여러 번 쥐면 핸들마다 따로 센다.
    //
    // 쥔 동안 그 머티리얼의 텍스처는 모든 mip이 메모리에 남고, 놓은 뒤에도 최대 120프레임 남는다.
    // 큰 텍스처를 쓰는 머티리얼을 오래 쥐면 다른 텍스처의 스트리밍 예산이 준다. 런타임 머티리얼은
    // 값을 모두 정한 뒤에 쥐는 것이 좋다.
    //
    // 오류: null이면 InvalidArgument, 이 World의 것이 아닌 런타임 머티리얼이면 NotFound, World가
    // 끝났으면 ShuttingDown, 할당 실패. 게임 스레드에서만 부른다.
    //
    // 사용 예(컷 3초 전):
    //   auto held = scene->HoldMaterial(valleyClouds);
    //   if (!held) { return held.Error(); }
    //   valleyCloudsHold_ = Move(held.Value());     // 사라지거나 Reset하면 놓는다
    Result<RenderMaterialHold> HoldMaterial(const SceneMaterialRef& material) noexcept;

    // 이 World의 가상 텍스처 볼륨을 렌더러로 보내는 곳이다(Docs/Design/VirtualTexture 5.3절).
    const VirtualTextureVolumeSender& VirtualTextureVolumes() const noexcept {
        return virtualTextureVolumes_;
    }

    // 이 World에 등록된 VirtualTextureVolumeComponent 모두다(등록 순). 렌더 연결이 없거나 장면에
    // 넣지 않은 볼륨도 있다. 어느 볼륨이 에셋을 쓰는지를 Actor 전체를 돌지 않고 찾을 때 쓴다.
    // 볼륨의 등록과 해제가 무효로 한다.
    //
    // 사용 예:
    //   for (const ObjectHandle volume : scene->VirtualTextureVolumeComponents()) {
    //       (void)world.With<VirtualTextureVolumeComponent>(volume, ...);
    //   }
    Span<const ObjectHandle> VirtualTextureVolumeComponents() const noexcept {
        return virtualTextureVolumeComponents_.View();
    }

    // VirtualTextureVolumeComponent의 등록과 해제가 부른다. 오류: 할당 실패. 없는 것을 빼면
    // 무동작이다.
    Result<void> RegisterVirtualTextureVolume(ObjectHandle volume) noexcept;
    void UnregisterVirtualTextureVolume(ObjectHandle volume) noexcept;

    // 볼륨의 새 등록 순서 번호다. 넣기 전에 받아 desc.order로 쓴다.
    uint64 NextVirtualTextureVolumeOrder() noexcept {
        return virtualTextureVolumes_.NextOrder();
    }

    // 볼륨을 넣고, 바꾸고, 빼고, 다시 그리거나 미리 만들게 한다(VirtualTextureVolumeSender의 함수).
    // VirtualTextureVolumeComponent가 부른다. 넣기는 연결이 있어야 하고 없으면 NotReady다.
    // BuildFrame과 Commit 사이에 부르면 Fatal이다.
    Result<render::RenderVirtualTextureVolumeId>
    AddVirtualTextureVolume(const render::RenderVirtualTextureVolumeDesc& desc) noexcept;
    void UpdateVirtualTextureVolume(render::RenderVirtualTextureVolumeId id,
                                    const render::RenderVirtualTextureVolumeDesc& desc) noexcept;
    void RemoveVirtualTextureVolume(render::RenderVirtualTextureVolumeId id) noexcept;
    void InvalidateVirtualTexture(render::RenderVirtualTextureVolumeId id, const Box<double>& world,
                                  render::VirtualTextureInvalidatePriority priority) noexcept;
    void InvalidateAllVirtualTexture(render::RenderVirtualTextureVolumeId id,
                                     render::VirtualTextureInvalidatePriority priority) noexcept;
    Result<SharedPtr<render::VirtualTexturePreload>>
    RequestVirtualTexturePreload(render::RenderVirtualTextureVolumeId id, const Box<double>& world,
                                 uint32 level) noexcept;

    // --- 후처리 에셋(51.9.3절 PP6a2·51.9.7절 PP6d) ---
    // 층의 LUT·마스크·커브 같은 에셋을 post에 싣고, materials가 null이 아니면 후처리 머티리얼을 그
    // 목록 뒤에 섞어 더한다. BuildFrame의 view 함수 안에서 부른다(보통은 ApplyWorldPostProcess가
    // 부른다). 연결이 없으면 무동작이다.
    void ApplyPostProcessAssets(Span<const PostProcessLayer> layers, render::PostSettings& post,
                                Span<const render::ViewPostMaterial>* materials) noexcept;
    // 커브 읽기 통지다(PostProcessAssetCache가 건 요청).
    void PostProcessCurveReady(const ComponentAssetReady& ready) noexcept;

    // --- 컴포넌트 ---
    // component(StaticMeshComponent)를 대기 프리미티브로 넣는다. 연결이 없으면 null id다. 오류:
    // 할당 실패.
    Result<RenderPrimitiveId> AddPrimitive(ObjectHandle component) noexcept;
    // 프리미티브를 뺀다. 렌더러에 간 인스턴스는 다음 Prepare가 제거를 쌓는다 — 그 전에 같은
    // 컴포넌트가 같은 메시로 다시 들어오면(렌더 상태 다시 만들기) 새 인스턴스를 보낼 수 있을 때까지
    // 그대로 그리고, 새 인스턴스의 추가와 같은 packet에서 뺀다(Docs/Design/RocksStrata 49.5절).
    // 모르는 id는 무동작이다.
    void RemovePrimitive(RenderPrimitiveId primitive) noexcept;
    // 런타임 머티리얼을 쓰는 프리미티브·지형이 있는가다. RemovePrimitive 뒤 새것을 기다리며 옛
    // 모습을 그리는 동안에도 참이다. 머티리얼에 자기 lane 텍스처를 넣은 쪽은 거짓이 될 때까지 살아
    // 있는 텍스처를 넣어 둔다. 연결이 없으면 거짓이다.
    bool UsesRuntimeMaterial(RuntimeMaterialId material) const noexcept;
    // 변환 마커를 세운다(아직 추가 전이면 무동작 — 추가 때 최종 변환을 읽는다).
    void MarkTransformDirty(RenderPrimitiveId primitive) noexcept;
    // 스플라인 메시의 곡선이 바뀌었다. 다음 BuildChanges가 컴포넌트의 곡선을 읽어 인스턴스를 그대로
    // 두고 보낸다. 다시 만드는 동안 그리던 옛 인스턴스도 새 곡선을 받는다(아직 추가 전이면 추가가
    // 최종 곡선을 읽는다).
    void MarkSplineMeshDirty(RenderPrimitiveId primitive) noexcept;
    // 컴포넌트의 custom primitive data가 바뀌었다(Docs/Design/Renderer 58.7절). 다음 BuildChanges가
    // 컴포넌트의 지금 값을 읽어 인스턴스를 그대로 두고 보낸다. 한 프레임에 여러 번 불러도 한 번
    // 보낸다. 다시 만드는 동안 그리던 옛 인스턴스도 새 값을 받는다(아직 추가 전이면 추가가 지금
    // 값을 읽는다). 모르는 id는 무동작이다.
    void MarkCustomPrimitiveDataDirty(RenderPrimitiveId primitive) noexcept;
    // 다음 변환 갱신에서 이전 변환을 현재 변환으로 둔다(velocity 0 — Docs/Design/Renderer 53.4절).
    // 변환 마커도 함께 세운다. 렌더러가 받아들일 때까지 남는다.
    void ResetSceneVelocity(RenderPrimitiveId primitive) noexcept;
    // 정적 메시의 RenderLod가 바뀌었을 수 있다고 알린다. 다음 Prepare가 새 LOD를 준비하고, 준비될
    // 때까지 앞 LOD를 그린다. skinned는 프레임마다 보므로 부르지 않아도 된다. 모르는 id는
    // 무동작이다.
    void MarkLodDirty(RenderPrimitiveId primitive) noexcept;
    // 프리미티브를 지금 그릴 수 있는가다. 마지막으로 만들고 Commit한 프레임까지의 답이므로 막 넣은
    // 것은 Waiting이다. 화면에 들어오는지(컬링)와 렌더러의 인스턴스 한도는 보지 않는다. 메시와
    // 머티리얼을 모두 찾아보므로 프레임마다 모든 물체에 부르지 않는다.
    // 실행 중 만든 메시(MeshComponent::RuntimeMesh)는 받아들여지면 Drawn이다. 장치가 그 버퍼를
    // 만들지 못한 것은 여기서 알 수 없고 업로드 작업이 오류를 남긴다. 입자 행도 받아들여지면
    // Drawn이고, 묶음의 머티리얼은 ParticleMaterialOf로 묻는다.
    RenderPrimitiveReadiness PrimitiveReadiness(RenderPrimitiveId primitive) const noexcept;
    // 컴포넌트를 지금 그릴 수 있는가다(Docs/Design/Hlod 6.3절). 지형도 답하고, 장면에 아직 없는
    // 것과 들 일이 없는 것을 가른다. 나머지는 PrimitiveReadiness와 같다. 이 World의 컴포넌트여야
    // 한다.
    RenderComponentReadiness ComponentReadiness(const PrimitiveComponent& component) const noexcept;
    // 지형 component의 답이다. component는 RenderTerrainScene::AddComponent가 준 것이다. 모르는
    // handle은 Waiting이다.
    RenderComponentReadiness TerrainReadiness(SlotHandle component) const noexcept;

    // --- 입자 행(Docs/Design/Renderer 23.7절, Docs/Design/Plume 10.18.3절) ---
    // 입자 물체 하나(RenderInstanceKind::Particles)를 장면에 넣는다. 메시·머티리얼을 기다리지 않아
    // 바로 보낼 수 있고, 그릴 것은 프레임마다 입자 공급자(SetParticleSource)의 묶음이 정한다. 행
    // 값(변환·플래그·그리기 거리·custom depth·투명 정렬·선택)은 메시와 같은 PrimitiveComponent
    // 값으로 읽고, 정적 조명 플래그와 런타임 가상 텍스처는 싣지 않는다(입자에는 구운 조명이 없고,
    // 입자 묶음은 가상 텍스처 pass에 그리지 않는다 — virtualTextures가 있으면 Warning 한 번).
    // 변환·제거는 MarkTransformDirty·ResetSceneVelocity·RemovePrimitive를 쓴다. 제거는 대신할 것을
    // 기다리지 않고 바로 뺀다. 연결이 없으면 null id다. occlusionTest는 물체가 가려졌을 때 입자를
    // 그리지 않을지 정한다(Docs/Design/Renderer 27.10절). 바꾸려면 행을 빼고 다시 넣는다. 오류:
    // component가 PrimitiveComponent가 아님·bounds가 유효하지 않음(비유한·음수 크기)
    // InvalidArgument, 할당 실패.
    //
    // 사용 예(효과 컴포넌트의 Render 상태):
    //   auto added = scene->AddParticlePrimitive(component, bounds);  // CreateSystemState(Render)
    //   scene->SetParticleBounds(added.Value(), next);                // 경계가 바뀐 tick
    //   scene->RemovePrimitive(added.Value());                        // DestroySystemState(Render)
    Result<RenderPrimitiveId>
    AddParticlePrimitive(ObjectHandle component, const render::RenderLocalBounds& bounds,
                         render::RenderOcclusionTest occlusionTest =
                             render::RenderOcclusionTest::Automatic) noexcept;
    // 입자 행의 local bounds(cm)를 바꾼다. 추가 전이면 추가 값을, 추가 뒤면 다음 packet의
    // boundsUpdates를 바꾼다(한 프레임 여러 번은 마지막 값). packet이 거부되면 다음 packet에 다시
    // 싣는다. null id(연결 없음)는 아무것도 하지 않는 성공이다. 오류: bounds가 유효하지 않음
    // InvalidArgument(앞 값이 남는다), 입자 행이 아닌 id·지운 id NotFound.
    Result<void> SetParticleBounds(RenderPrimitiveId primitive,
                                   const render::RenderLocalBounds& bounds) noexcept;
    // 입자 행의 장면 인스턴스다. 추가가 렌더러에 갔거나 이번 BuildFrame packet에 실렸을 때만이고,
    // 그 전이나 모르는 id면 null이다. 입자 공급자는 null이면 그 물체의 묶음을 내지 않는다.
    render::RenderInstanceId ParticleInstanceOf(RenderPrimitiveId primitive) const noexcept;
    // 입자 행이 묶음에 쓸 자원을 렌더러별 묶음으로 통째로 바꾼다(Docs/Design/Plume/10-Renderers/
    // 10.21-Pu7eRenderConnection.ko.md 10.21.3절, Renderer 23.7절 PUR25 — 묶음 번호는 groups 차례,
    // 칸 번호는 묶음 안 목록 순). 내용이 같은 묶음은 그대로 두고, 바뀐 묶음은 새 사용을 먼저
    // 잡는다. 옛 묶음이 다 정해졌으면(칸마다 Ready나 Failed) 새 묶음의 칸이 다 정해질 때까지 칸
    // 묻기가 옛 묶음을 답하고(ParticleGroupOf의 showsPrevious), 그 뒤 옛 묶음을 놓을 목록으로
    // 넘긴다(받아들여진 packet 뒤에 놓는다 — 그동안 그리던 묶음이 놓인 자원을 가리키지 않는다).
    // 처음 넣은 묶음과 다 정해지지 않은 채 바뀐 묶음은 앞 것이 없어 칸마다 답한다. 사용은 행이
    // 가진다: 행 제거와 연결 바꿈이 함께 놓는다. null 머티리얼은 "머티리얼 없음"(엔진 기본), null
    // 텍스처는 덮어쓰지 않는 칸, null 메시는 빈 칸(Ready)이다. 요청에 실패한 칸은 Failed다(Warning
    // 한 번). 메시 칸은 정적 메시 LOD이고(ParticleMeshKey — lease가 있으면 메시 행과 같은 캐시
    // 항목), 캐시 항목이 Empty면 Failed와 Warning 한 번(캐시 항목마다)이다. BuildFrame과 Commit
    // 사이와 입자 공급자 안에서 부르면 Fatal이다. 오류: 입자 행이 아닌 id·지운 id NotFound, 할당
    // 실패(앞 묶음이 남는다). null id는 아무것도 하지 않는 성공이다.
    //
    // 사용 예(Plume 장면 표현 — 렌더러 상태마다 묶음 하나):
    //   const ParticleResourceGroup groups[] = {{materials, textures, {}}, {{}, {}, meshes}};
    //   if (auto set = scene->SetParticleResources(primitive, groups); !set) { /* 앞 묶음 */ }
    Result<void> SetParticleResources(RenderPrimitiveId primitive,
                                      Span<const ParticleResourceGroup> groups) noexcept;
    // 묶음 group의 상태다(칸 묻기가 답하는 묶음 — ParticleGroupState). 모르는 id·묶음은
    // Pending이다.
    ParticleGroupState ParticleGroupOf(RenderPrimitiveId primitive, uint32 group) const noexcept;
    // 묶음 group의 머티리얼 칸 index의 상태와 렌더 id다. Ready는 이번 packet까지 보내면 렌더러가 그
    // 머티리얼을 가진다는 뜻이다(입자 공급자 안에서 묻는다). 모르는 id·묶음·칸은 Pending이다(묶음을
    // 내지 않는다).
    ParticleMaterialState ParticleMaterialOf(RenderPrimitiveId primitive, uint32 group,
                                             uint32 index) const noexcept;
    // 묶음 group의 머티리얼 칸 index의 렌더 정보다(매개변수 순 번호·blend·판 번호를 읽는다). 칸이
    // 비었거나 사용자가 없으면 거짓이다.
    bool FindParticleMaterial(RenderPrimitiveId primitive, uint32 group, uint32 index,
                              MaterialRenderInfo& out) const noexcept;
    // 묶음 group이 지금 답하는 칸(옛 묶음을 보여 주는 동안은 옛 칸) 가운데 텍스처 texture가 있고
    // Ready면 정보를 채우고 참이다(아니면 그 덮어쓰기를 싣지 않는다). 칸 번호가 아니라 에셋으로
    // 찾으므로 바꾸는 동안 텍스처 수가 달라도 다른 텍스처를 답하지 않는다(Plume 10.21.3절).
    bool FindParticleTexture(RenderPrimitiveId primitive, uint32 group, AssetId texture,
                             TextureRenderInfo& out) const noexcept;
    // 묶음 group의 메시 칸 index의 상태다. Ready면 out에 렌더 id와 캐시 표시 값(섹션·섹션 머티리얼
    // slot)을 채운다(메시 추가가 렌더러에 갔거나 이번 packet에 실렸을 때만 Ready — 아니면 Pending).
    // 빈 칸(null 메시)은 Ready이고 out.id가 null이다. 모르는 id·묶음·칸은 Pending이다.
    ParticleResourceState ParticleMeshOf(RenderPrimitiveId primitive, uint32 group, uint32 index,
                                         ParticleMeshView& out) const noexcept;
    // 이 World의 입자 프레임 공급자를 건다(null이면 뗀다). BuildFrame과 Commit 사이나 공급자 안에서
    // 바꾸면 Fatal이다. 공급자는 떼기 전까지 살아 있어야 한다.
    void SetParticleSource(RenderParticleSource* source) noexcept;

    RenderParticleSource* ParticleSource() const noexcept {
        return particleSource_;
    }

    // --- 편집 선택(Docs/Design/Renderer 49장 SP-RN2 — 에디터가 부른다) ---
    // component의 선택 표시를 정한다(선택 깊이·외곽선). 표시는 컴포넌트 handle 테이블에 남아
    // 프리미티브 재시작·빼고 다시 넣기에도 이어진다: 인스턴스 추가 때 플래그에 넣고, 이미 보낸
    // 인스턴스는 다음 packet의 플래그 갱신으로 보낸다. 프리미티브가 아닌 컴포넌트(광원 등)는
    // 테이블에만 남고 그리기는 없다. None은 테이블에서 뺀다. 사라진 컴포넌트의 항목은 Prepare가
    // 지운다. 연결이 없어도 테이블은 남는다(붙으면 쓴다). 테이블 할당 실패는 Error 한 번이고 전의
    // 표시가 그대로 남는다.
    //
    // 사용 예(Strata 선택 변경):
    //   scene->SetEditorSelection(component, EditorSelectionMark::Selected);
    //   scene->SetEditorSelection(previous, EditorSelectionMark::None);
    void SetEditorSelection(ObjectHandle component, EditorSelectionMark mark) noexcept;
    // component의 선택 표시다(테이블에 없으면 None).
    EditorSelectionMark GetEditorSelection(ObjectHandle component) const noexcept;
    // 선택 표시가 있는 컴포넌트마다 visitor(ObjectHandle, EditorSelectionMark)를 부른다. 순서는
    // 정해지지 않고, 이미 사라진 컴포넌트도 나올 수 있다. visitor는 noexcept이고 선택을 바꾸지
    // 않는다. 고른 것만 그리는 시스템이 World를 다 훑지 않으려고 쓴다.
    //
    // 사용 예:
    //   scene->ForEachEditorSelection([&](ObjectHandle component, EditorSelectionMark) noexcept {
    //       (void)world.With<NavLinkSourceComponent>(component, draw);
    //   });
    template <class Visitor>
    void ForEachEditorSelection(Visitor&& visitor) const noexcept {
        editorSelections_.ForEach(
            [&](const ObjectHandle& component, const EditorSelection& selection) noexcept {
                visitor(component, selection.mark);
            });
    }
    // component의 섹션 격리·숨김·강조를 정한다(49.10절 SP-RN2d). 숨은 섹션은 그림자와 picking을
    // 포함해 어떤 pass에도 없다. selectedSection·selectedMaterial이 있으면 SetEditorSelection
    // 표시가 없어도 그 섹션에 외곽선을 그리고, 메시에 없는 번호면 외곽선이 없다. 값은 컴포넌트
    // handle 표에 남아 LOD·메시가 바뀌어 인스턴스를 다시 만들어도 새 섹션 목록으로 다시 푼다.
    // 기본값(IsDefault)은 표에서 뺀다. 사라진 컴포넌트의 항목은 Prepare가 지운다. 표 할당 실패는
    // Error 한 번과 함께 앞 값을 그대로 둔다.
    //
    // 사용 예(머티리얼 슬롯 2만 보기, 다시 모두 보기):
    //   EditorSectionView view;
    //   view.isolatedMaterial = 2;
    //   scene->SetEditorSections(component, view);
    //   scene->SetEditorSections(component, {});
    void SetEditorSections(ObjectHandle component, const EditorSectionView& view) noexcept;
    // component의 섹션 값이다(표에 없으면 기본값). hiddenSections는 다음 SetEditorSections·Prepare
    // 전까지만 유효하다.
    EditorSectionView GetEditorSections(ObjectHandle component) const noexcept;
    // 이 장치의 장면에 들어가는 인스턴스 수다(RenderData SceneInstanceLimit). 인스턴스를 스스로
    // 만드는 시스템이 컴포넌트 하나의 크기를 정할 때 쓴다. 연결이 없으면 uint32의 가장 큰 값이다.
    uint32 MaxSceneInstances() const noexcept;
    // 선택 표시가 바뀔 때마다 오르는 번호다. 선택에 맞춰 다시 셈하는 시스템이 앞의 값과 견준다.
    uint64 EditorSelectionSerial() const noexcept {
        return selectionSerial_;
    }
    // 렌더 인스턴스 id(편집 picking 결과 — 49.4절 SP-RN2a)의 컴포넌트다. index·generation이 맞는
    // 살아 있는 인스턴스이고 추가가 렌더러에 받아들여진 것만이다(아니면 비어 있다 — 결과를 받기 전
    // 그 인스턴스가 빠졌거나 다시 만들어졌다). 지형은 FindTerrainComponent다.
    //
    // 사용 예(picking 결과 처리):
    //   for (usize at = 0; at < result.instances.Size(); ++at) {
    //       if (auto component = scene->FindComponent(result.instances[at],
    //                                                 result.instanceSlots[at])) { ... }
    //   }
    Optional<ObjectHandle> FindComponent(render::RenderInstanceId instance) const noexcept;
    // 인스턴스 묶음의 자리까지 맞는 컴포넌트다(Renderer 55.5절 RSI3a). 판정 뒤에 그 인스턴스가
    // 지워졌으면 비어 있다. slot이 null이면 위와 같다. 게임 스레드에서 부른다.
    Optional<ObjectHandle> FindComponent(render::RenderInstanceId instance,
                                         render::EditorPickInstanceSlot slot) const noexcept;
    // 그 인스턴스가 그리는 메시 LOD다(FindComponent와 같은 조건 — 아니면 비어 있다). 새 LOD를
    // 기다리는 동안에는 컴포넌트의 RenderLod와 다르다. picking 결과의 섹션 번호가 어느 LOD의 것인지
    // 가린다. 카메라가 인스턴스마다 LOD를 고르는 묶음에서는 묶음의 메시(첫 LOD)이고, 칸을 그린
    // LOD는 EditorPickResult::lods가 준다.
    //
    // 사용 예(섹션 클릭 — 앞 LOD의 답은 버린다):
    //   if (scene->FindInstanceLod(instance) == shownLod) { ... }
    Optional<uint32> FindInstanceLod(render::RenderInstanceId instance) const noexcept;
    // frame의 picking이 본 그 인스턴스의 메시 LOD다. LOD가 바뀌어도 인스턴스 id는 그대로일 수
    // 있어(EngineRuntime 30.9.7절), 늦게 온 결과의 섹션 번호는 FindInstanceLod로 가릴 수 없다. 그
    // 프레임 뒤에 메시가 바뀌었거나, 그 프레임을 모르거나(NoteEditorPickFrame), 인스턴스가
    // 지워졌으면 비어 있다. 그런 결과의 섹션 번호는 버린다.
    //
    // 사용 예(섹션 클릭):
    //   if (scene->FindPickedInstanceLod(result.frame, instance) == shownLod) { select(section); }
    Optional<uint32> FindPickedInstanceLod(uint64 frame,
                                           render::RenderInstanceId instance) const noexcept;
    // 지형 id(EditorPickResult::terrains — 45.2.13절 TNR1e)의 지형 component다. 규칙은
    // FindComponent와 같다. AddComponent가 null handle로 넣은 지형은 비어 있다.
    Optional<ObjectHandle> FindTerrainComponent(render::RenderTerrainId terrain) const noexcept;
    // 편집 요소 picking(Docs/Design/Renderer 49.8절 SP-RN2c — UE PDI SetHitProxy(HActor)): 시각화
    // 컴포넌트(화살표·frustum·shape·billboard)의 단순 요소는 hitProxy = 시각화 칸 + 1이다
    // (BuildSimpleElements — 칸 + 1이 EditorPickMaxElementProxies를 넘는 칸은 0, Warning 한 번).
    // 호스트가 picking 요청을 실은 packet의 프레임 번호(FrameTicket::FrameNumber)로 이 함수를
    // 부르면 마지막 BuildFrame이 id를 매긴 때의 칸 → 컴포넌트 테이블(요소를 낸 칸만)을
    // 고리(VisualizerPickFrameCount칸 — 차면 가장 오래된 것을 버린다)에 남긴다. 어느 packet의
    // 메시를 보았는지도 남긴다(FindPickedInstanceLod). 그 packet의 BuildFrame 뒤, 다음 BuildFrame
    // 전에 부른다(사이에 World가 바뀌어도 테이블은 빌드 때 것이다).
    // 오류: 프레임 0 InvalidArgument, 테이블 할당 실패(그 프레임 결과의 요소와 LOD는 찾지 못한다 —
    // 호출자가 Warning).
    //
    // 사용 예(Strata 클릭 — BuildFrame 뒤 packet.editorPicks를 실은 프레임):
    //   scene->NoteEditorPickFrame(frame.FrameNumber());
    //   ... 결과(DecodeEditorPickResult)를 받으면
    //   for (const uint32 element : result.elements) {
    //       if (auto component = scene->FindVisualizerComponent(result.frame, element)) { ... }
    //   }
    Result<void> NoteEditorPickFrame(uint64 frame) noexcept;
    // frame 결과의 요소 id(1부터 — EditorPickResult::elements) 컴포넌트다. 고리에 그 프레임이
    // 없거나(늦은 결과·NoteEditorPickFrame 없음) 칸이 비었으면(요소 0 포함) 비어 있다. 그 뒤 지워진
    // 컴포넌트는 호출자의 World 조회가 handle generation으로 거른다.
    Optional<ObjectHandle> FindVisualizerComponent(uint64 frame, uint32 element) const noexcept;

    // --- sparse volume texture 스트리밍 요청(Renderer 48.9절 2·10 — UE Request_GameThread) ---
    // 이번 프레임 packet에 svt 요청 하나를 더한다(소비자 — HV8·SVT6 컨트롤러가 프레임마다 부른다).
    // frame·mip은 실수(내림이 프레임 index, mip 소수부는 그 mip page의 일부), frameRate는
    // flags에 RenderSparseVolumeTextureRequestHasFrameRate가 있을 때 쓰인다. 시각은 이 World의
    // 게임 시계다. svt의 추가가 아직 렌더러에 가지 않았으면(자원 준비 전) 그 프레임 요청은
    // 버려진다(UE와 같다 — 다음 프레임 요청이 대신한다). 요청은 받아들여졌든 아니든 Commit에서
    // 지운다. 오류: null id·유한하지 않은 값 InvalidArgument, 연결 없음·연결에 사용자 없는 svt
    // NotFound, 할당 실패.
    //
    // 사용 예(소비자 — 연결의 UseSparseVolumeTexture로 사용자를 잡은 뒤):
    //   scene->RequestSparseVolumeTexture(svt, componentKey, 30.0f, frame, 0.0f,
    //                                     render::RenderSparseVolumeTextureRequestHasFrameRate);
    Result<void> RequestSparseVolumeTexture(AssetId svt, uint32 instanceKey, float frameRate,
                                            float frame, float mip, uint8 flags) noexcept;

    // 이번 프레임 view들을 다음 Prepare가 쓸 view로 둔다. SVT 스트리밍(47.5g절 6 — UE 스트리밍
    // 관리자가 앞 프레임 view를 쓴다)과 메시 LOD 고르기(EngineRuntime 30.9절)가 쓴다. 연결이
    // BuildFrame에서 view를 채운 뒤 부른다. view가 없는 프레임은 빈 목록이다(가장 거친 mip을
    // 요청하고 메시 LOD는 그대로 둔다). 오류: 할당 실패(SVT의 목록은 비고, LOD의 목록은 앞
    // 그대로다).
    Result<void> SetStreamingViews(Span<const render::ViewDesc> views) noexcept;

    // 이번 프레임에는 다시 그리지 않지만 앞 그림이 화면에 남아 있는 view다. 다음
    // SetStreamingViews가 이 view를 메시 LOD 고르기와 텍스처의 관찰 지점에 계속 쓴다. 알리지 않으면
    // 그 view가 빠진 채로 LOD를 골라, 필요할 때만 그리는 viewport와 늘 그리는 viewport가 함께 있을
    // 때 LOD가 오간다. 텍스처도 한 번 그린 뒤 흐려진다.
    // 연결의 view 함수 안에서 부른다. 모르는 id는 무동작이다.
    void KeepLodView(render::ViewId view) noexcept;

    // 다음 Prepare가 메시 LOD를 고를 view들이다(진단·시험).
    Span<const MeshLodView> LodViews() const noexcept {
        return lodViews_.View();
    }

    // LodViews와 같은 view들의 텍스처 관찰 지점이다(순서가 같다). 그릴 것이 없는 view는 비어
    // 있다(TextureViewpointOf).
    Span<const Optional<streaming::StreamingViewpoint>> TextureViewpoints() const noexcept {
        return textureViewpoints_.View();
    }

    // 텍스처 스트리밍이 이 World를 가리키는 번호다(streaming::StreamingViewpoint::world). 한
    // 연결에 붙은 World끼리 겹치지 않는다.
    uint32 TextureWorld() const noexcept {
        return scene_.index;
    }

    // --- 광원(RenderLightScene — 광원 컴포넌트가 부른다) ---
    Result<SlotHandle> AddLight(ObjectHandle component) noexcept override;
    void RemoveLight(SlotHandle light) noexcept override;
    void MarkLightTransformDirty(SlotHandle light) noexcept override;
    void MarkLightValuesDirty(SlotHandle light) noexcept override;
    void RefreshReflectionCapture(SlotHandle capture, bool immediate,
                                  bool smoothBlend) noexcept override;

    // 장면의 반사 capture를 모두 다시 찍게 한다(Renderer 53.9절 — UE Build Reflection Captures).
    // 메시나 조명을 바꾼 뒤 에디터 명령이 부른다. 인자는 ReflectionCaptureComponent::
    // RefreshCapture와 같다.
    //
    // 사용 예(에디터 명령):
    //   scene->RefreshReflectionCaptures();
    void RefreshReflectionCaptures(bool immediate = false, bool smoothBlend = false) noexcept;

    // --- 지형(RenderTerrainScene — 지형 component가 부른다, Renderer 45.2.1절 TNR1) ---
    // 머티리얼은 에셋이나 런타임 머티리얼이다(지형 14.4.2절 TNR1c2). 머티리얼이 모두 정해진
    // 프레임(Ready, 실패는 null로 바꾸고 Warning)에 추가·교체를 싣는다. 값 교체 전에 렌더러가 가진
    // 옛 머티리얼은 교체 packet이 받아들여진 뒤 놓고, 놓은 텍스처는 다음에 받아들여진 packet 뒤
    // lane에서 회수한다(그 텍스처를 가리키던 값의 제거·교체가 먼저 렌더러에 간다).
    uint64 ConnectionSerial() const noexcept override {
        return connection_ != nullptr ? connectionSerial_ : 0;
    }

    Result<SlotHandle> AddTexture(const render::TerrainTextureDesc& desc,
                                  Span<const uint8> pixels) noexcept override;
    void RemoveTexture(SlotHandle texture) noexcept override;
    Result<void> UpdateTextureRegion(SlotHandle texture, uint32 mipLevel, uint32 x, uint32 y,
                                     uint32 width, uint32 height,
                                     Span<const uint8> pixels) noexcept override;
    Result<SlotHandle> AddComponent(ObjectHandle owner, const render::TerrainRenderDesc& desc,
                                    Span<const SceneMaterialRef> materials) noexcept override;
    Result<void> UpdateComponent(SlotHandle component, const render::TerrainRenderDesc& desc,
                                 Span<const SceneMaterialRef> materials) noexcept override;
    Result<void> SetEditorDisplay(SlotHandle component, Span<const SceneMaterialRef> baseMaterials,
                                  Span<const SceneTerrainOverlay> overlays) noexcept override;
    Result<void> SetCustomPrimitiveData(SlotHandle component,
                                        Span<const float> values) noexcept override;
    Result<void> SetPolyteMesh(SlotHandle component, ObjectHandle mesh) noexcept override;
    void RemoveComponent(SlotHandle component) noexcept override;
    Result<uint32> RequestGrassMap(SlotHandle component,
                                   const SceneTerrainGrassMapRequest& wanted) noexcept override;
    void CancelGrassMap(uint32 request) noexcept override;
    bool TakeGrassMap(SceneTerrainGrassMap& out) noexcept override;
    Result<void> DrawToTarget(const SceneTerrainTarget& wanted) noexcept override;
    // 장면에 들어온 지형 component 수(보내기 전 포함)와 살아 있는 삽입 텍스처 수다.
    uint32 LiveTerrainComponents() const noexcept;
    uint32 LiveTerrainTextures() const noexcept {
        return static_cast<uint32>(terrainTextures_.Count());
    }

    // --- 표면의 물리 재질(Docs/Design/MaterialSystem 21.7절 — UE RenderTrace) ---
    // 광선이 처음 맞는 메시 표면에서 머티리얼의 물리 재질 출력을 읽어 달라고 한다. 0이 아닌 번호를
    // 주고, 취소하지 않으면 TakeSurfaceMaterialTrace에 결과가 꼭 하나 나온다(보통 몇 프레임 뒤).
    // 물리 재질 출력이 없는 표면은 가리지 않는다. 화면에 그리는 LOD의 표면이 대상이다.
    //
    // 오류: 렌더 연결이 없으면(전용 서버 포함) NotFound, 컴포넌트가 없거나 방향의 길이가 0이거나
    // 거리가 0보다 크지 않거나 유한하지 않은 값이면 InvalidArgument, 할당 실패. 표면에서 답을
    // 얻지 못한 까닭은 결과의 error로 나온다.
    //
    // 사용 예(게임 코드는 RenderTrace 플러그인을 쓴다):
    //   auto request = scene->RequestSurfaceMaterialTrace(
    //       {.components = Span<const ObjectHandle>(&hit.component, 1),
    //        .start = hit.traceStart, .direction = hit.traceEnd - hit.traceStart});
    //   ... 프레임마다 ...
    //   SceneSurfaceMaterialTraceResult result;
    //   while (scene->TakeSurfaceMaterialTrace(result)) {
    //       if (result.error == ErrorCode::None && result.hit) { ... result.physicalMaterial ... }
    //   }
    Result<uint32> RequestSurfaceMaterialTrace(const SceneSurfaceMaterialTrace& wanted) noexcept;
    // 요청을 버린다(결과가 나오지 않는다). 모르는 번호면 무동작이다.
    void CancelSurfaceMaterialTrace(uint32 request) noexcept;
    // 끝난 결과 하나를 옮기고 참을 준다. 없으면 거짓이다.
    bool TakeSurfaceMaterialTrace(SceneSurfaceMaterialTraceResult& out) noexcept;

    // 라이트맵이 없는 정적 메시가 구우면 받을 라이트맵의 크기를 답하는 함수를
    // 건다(Docs/Design/Ignis 14.19.3절 — 편집 보기 모드 Lightmap Density가 보인다). 기본값이면 묻지
    // 않고 모두 0이다(게임). 다음 Prepare가 모든 정적 메시를 다시 묻는다.
    void SetUnbuiltLightmapQuery(const RenderUnbuiltLightmapQuery& query) noexcept;
    // 다음 Prepare가 그 크기를 다시 묻게 한다. 답이 달라진 인스턴스만 다시 만든다. 메시 에셋이나
    // WorldSettings처럼 컴포넌트를 다시 만들지 않고 답이 바뀌는 것이 있으면 부른다.
    void InvalidateUnbuiltLightmaps() noexcept {
        unbuiltLightmapsDirty_ = true;
    }

    // 질의가 걸려 있는지와, 다음 Prepare가 다시 물을지다(시험·진단).
    bool HasUnbuiltLightmapQuery() const noexcept {
        return unbuiltLightmapQuery_.find != nullptr;
    }

    bool WillAskUnbuiltLightmaps() const noexcept {
        return unbuiltLightmapsDirty_;
    }

    // 보기 모드 Stationary Light Overlap이 셀 광원 목록을 통째로 바꾼다(Docs/Design/Ignis
    // 14.19.4절 — 편집기가 굽기와 같은 배정으로 만든다). 같은 목록이면 아무것도 하지 않는다. 빈
    // 목록은 "광원 0개"이고 "없음"(ClearStationaryLightOverlap, 처음 상태)과 다르다. 다음
    // packet에 실리며, 연결을 다시 붙이면 다시 보낸다. 오류: 할당 실패(앞 목록이 남는다).
    Result<void> SetStationaryLightOverlap(Span<const render::RenderOverlapLight> lights) noexcept;
    void ClearStationaryLightOverlap() noexcept;
    // 지금 목록이다. 없으면 HasStationaryLightOverlap이 거짓이고 비어 있다.
    bool HasStationaryLightOverlap() const noexcept {
        return hasStationaryLightOverlap_;
    }

    Span<const render::RenderOverlapLight> StationaryLightOverlap() const noexcept {
        return stationaryLightOverlap_.View();
    }

    // 보기 모드 LightmapTexels가 보일 texel 상태를 통째로 바꾼다(Docs/Design/Ignis 14.19.6절).
    // 상태를 복사하므로 sources는 부르는 동안만 살면 된다. 목록에 없는 atlas는 "모름"으로 보인다.
    // 다음 packet에 실리며, 연결을 다시 붙이면 다시 보낸다. 모드를 끄면 ClearLightmapTexelMarks로
    // 놓는다. 오류: InvalidArgument(RenderSceneLightmapTexels::Set), 할당 실패. 실패하면 앞 목록이
    // 남는다.
    Result<void> SetLightmapTexelMarks(Span<const RenderLightmapTexelSource> sources) noexcept {
        return lightmapTexels_.Set(sources);
    }

    void ClearLightmapTexelMarks() noexcept {
        (void)lightmapTexels_.Set({});
    }

    // 가진 atlas 수다(시험·진단).
    usize LightmapTexelAtlasCount() const noexcept {
        return lightmapTexels_.AtlasCount();
    }

    // AddTexture가 돌려준 handle의 lane 텍스처다(놓았거나 모르는 handle이면 비어 있다).
    Optional<render::RenderHandle> FindTerrainTexture(SlotHandle texture) const noexcept;
    // 같은 텍스처의 크기다(놓았거나 모르는 handle이면 (0, 0, 0)).
    render::RenderTextureExtent TerrainTextureExtent(SlotHandle texture) const noexcept;

    // --- 연결(RenderSceneConnection이 부른다) ---
    // 기다리는 grass map 요청(Renderer 55.7절 TNR10)을 packet에 싣거나 끝낸다. packet.changes를
    // 만든 뒤에 부른다. 오류: arena 할당 실패.
    Result<void> BuildTerrainGrassMaps(FrameArena& arena,
                                       render::RendererFramePacket& packet) noexcept;
    // grass map 결과 하나를 받는다. 이 월드가 기다리는 요청이 아니면 거짓이다.
    bool DeliverTerrainGrassMap(uint32 request, ErrorCode error, Span<const uint8> pixels) noexcept;
    // 기다리는 표면 물리 재질 요청을 packet에 싣거나 끝낸다. packet.changes를 만든 뒤에 부른다.
    // 오류: arena 할당 실패.
    Result<void> BuildSurfaceMaterialTraces(FrameArena& arena,
                                            render::RendererFramePacket& packet) noexcept;
    // 그 결과 하나를 받는다. 이 월드가 기다리는 요청이 아니면 거짓이다.
    bool DeliverSurfaceMaterialTrace(uint32 request, ErrorCode error,
                                     Span<const uint8> pixel) noexcept;
    // 장치를 잃었다. 끝나지 않은 grass map 요청을 NotReady로, 표면 물리 재질과 render target 그리기
    // 요청을 Destroyed로 끝낸다. 미리 쥔 머티리얼은 다른 연결이 붙을 때까지 Failed다.
    void LoseDevice() noexcept;
    // lane이 통지를 잃었다. 보낸 grass map, 표면 물리 재질, render target 그리기 요청을 끝낸다.
    void NoteNoticesLost() noexcept;
    // 대기 프리미티브를 다시 본다(메시·머티리얼 준비). 오류: 할당 실패.
    Result<void> Prepare() noexcept;
    // 새 판으로 바뀐 텍스처·머티리얼을 쓰는 광원·sky·구름·볼륨을 다시 보내게 한다(Docs/Design/
    // RocksStrata 49.4절 5항 — 연결이 BuildFrame 시작에서 부른다).
    void NoteResourcesRefreshed(const RenderResourceSwap& swap) noexcept;
    // 쓰는 텍스처가 바뀐 런타임 머티리얼의 사용 기록을 다음 Prepare가 다시 적게 한다(연결이
    // Prepare 앞에서 부른다). materials의 바뀐 기록은 그 Prepare가 끝날 때까지 남아 있어야 한다.
    void NoteRuntimeTexturesChanged(const RuntimeMaterialRenderCache& materials) noexcept;
    // 마지막 BuildChanges에서 텍스처·머티리얼을 기다리거나 컴포넌트를 읽지 못해 싣지 못한 광원
    // 수다(렌더러가 아직 옛 값을 쓴다).
    uint32 PendingLightResources() const noexcept {
        return pendingTextures_ + unreadLights_;
    }

    // 쌓인 인스턴스 변경(추가·변환·제거)을 arena에 담아 out에 쓴다(전역 메시·머티리얼은 연결 몫).
    Result<void> BuildChanges(FrameArena& arena, render::SceneChangeList& out) noexcept;
    // 입자 공급자에게 이번 프레임 입자를 만들게 한다(공급자가 없으면 빈 값 — 10.18.3절). view를
    // 채우고 SetStreamingViews를 부른 뒤, 단순 요소 앞에서 부른다. 오류: 공급자의 오류.
    Result<void> BuildParticles(FrameArena& arena, Span<const render::ViewDesc> views,
                                render::RenderParticleFrame& out) noexcept;
    // 이번 프레임 단순 요소 집합을 arena에 만든다. 프레임마다 다시 만든다(변경이 아니다).
    // - World line batcher(LineBatchSubsystem — 없으면 빈 값, Renderer 39.5d절 RS13d1): 깊이
    // 그룹마다
    //   집합 하나, 수집은 ROCKS_DEBUG_DRAWING이면 Debug, 아니면 Normal(UE line batch proxy 규칙).
    //   복사한 뒤 일시 batcher를 비운다(LineBatchSubsystem::FlushTransient). 디버그 그리기
    //   공급자(DebugDrawSource)는 읽기 직전에 view의 카메라 위치로 부른다(view가 null이면 부르지
    //   않는다).
    // - 보이는 시각화 컴포넌트(39.5e절 RS13d2): World 깊이 그룹 집합 하나, 수집은 게임·Tryout
    // World면
    //   Normal, 아니면 Editor. view(없으면 null — 화면 크기 배율 1)는 이 World의 view다.
    // 오류: arena·작업 목록 할당 실패.
    Result<void> BuildSimpleElements(FrameArena& arena, const render::ViewDesc* view,
                                     Span<const render::RenderSimpleElementSet>& out) noexcept;

    // --- 시각화 컴포넌트(RenderVisualizerScene — 39.5e절 RS13d2, RenderVisualizerSlot이 부른다)
    // --- 목록에 넣는다(연결이 없으면 null handle). 오류: 할당 실패.
    Result<SlotHandle> AddVisualizer(ObjectHandle component,
                                     RenderVisualizerKind kind) noexcept override;
    // 목록에서 뺀다(모르는 handle은 무동작).
    void RemoveVisualizer(SlotHandle visualizer) noexcept override;
    void NotifyVisualizersChanged() noexcept override {
        visualizersChanged_ = true;
    }

    uint32 LiveVisualizers() const noexcept;
    // 지난번에 부른 뒤로 항목이 들고 나거나 그림이 달라졌는지다. 부르면 지운다. 시각화 항목은
    // packet의 바뀜에 들지 않으므로, 필요할 때만 그리는 화면(에디터 셸)이 프레임마다 묻는다.
    // 기다리던 시각화 텍스처(아이콘과 Billboard)를 그릴 수 있게 됐거나 읽지 못한 것도 바뀜이다.
    bool TakeVisualizersChanged() noexcept;

    // 시각화 항목이 아직 올라오지 않은 텍스처를 기다리는지다. 다 올라오면 다시 그려야 하므로,
    // 필요할 때만 도는 화면은 그동안 쉬지 않는다.
    bool IsWaitingForVisualizerTextures() const noexcept {
        return visualizersWaiting_;
    }

    // 지난번에 부른 뒤로 packet의 texturesSettling이 참에서 거짓이 됐는지다. 부르면 지운다.
    // 렌더러는 그 뒤의 프레임에서 미룬 capture를 찍는데, 이 바뀜만으로는 view를 그릴 까닭이 되지
    // 않는다. 필요할 때만 그리는 화면(에디터 셸)이 프레임을 만든 뒤마다 묻고 그 장면을 다시 그린다.
    bool TakeTextureWaitEnded() noexcept {
        const bool ended = textureWaitEnded_;
        textureWaitEnded_ = false;
        return ended;
    }

    // 지난번에 부른 뒤로 화면에 있는 굽기 미리보기의 라이트맵을 고쳤는지다. 부르면 지운다.
    // 텍스처의 일부만 고치므로 packet에는 바뀜이 없다. 필요할 때만 그리는 화면(에디터 셸)이
    // 프레임을 만든 뒤마다 묻고 그 장면을 다시 그린다(Docs/Design/Ignis 14.20.8절).
    bool TakeLightmapPreviewUploaded() noexcept {
        return staticLighting_.TakePreviewUploaded();
    }

    // 마지막 BuildChanges가 받아들여졌는지다(참이면 실은 변경을 지운다).
    void Commit(bool accepted) noexcept;

    render::RenderSceneId SceneId() const noexcept {
        return scene_;
    }

    World* GetWorldOrNull() const noexcept {
        return world_;
    }

    // 엔진 기본 머티리얼을 이 장면 packet에 실었는가(받아들여짐)다.
    bool EngineDefaultSent() const noexcept {
        return defaultSent_;
    }

    void SetEngineDefaultInFlight(bool inFlight) noexcept {
        defaultInFlight_ = inFlight;
    }

    uint32 LivePrimitives() const noexcept;
    uint32 PendingPrimitives() const noexcept;
    // 장면이 아직 기다리는 것의 수다: 보내지 않은 인스턴스, 올라오는 구운 조명 자료와 라이트맵
    // atlas와 볼륨(스트리밍 셀의 것 포함). 마지막으로 장면을 만든 때의 값이다. 렌더 캐시의 로드는
    // SceneLoadsInFlight로 따로 본다.
    uint32 PendingLoads() const noexcept;
    // 장면에 들어온 광원 수다(sky·보내지 않는 rect 포함).
    uint32 LiveLights() const noexcept;

private:
    // 보이는 시각화 컴포넌트의 선·삼각형을 작업 목록에 만든다. 오류: 할당 실패.
    Result<void> BuildVisualizerElements(const render::ViewDesc* view) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 고른 컴포넌트 가운데 자리가 없어 시각화 칸도 없는 것의 선을 더한다
    // (Component::AppendEditorSelectionLines). 오류: 할당 실패.
    Result<void> AppendPlainSelectionLines() noexcept;
#endif
    render::RenderSimpleElementCollection VisualizerCollection() const noexcept;

    enum class PrimitiveState : uint8 {
        Free,
        Pending,
        // predecessor의 행을 물려받을 준비가 끝났다. 교체를 실은 packet이 받아들여질 때까지 id가
        // 없고(instance가 null), 화면에는 predecessor가 있다(EngineRuntime 30.9.7절).
        Swapping,
        Live,
        // 새 인스턴스의 추가와 함께 제거가 받아들여졌거나, 행을 물려주었다(다음 Prepare가 자원을
        // 놓고 비운다).
        Replaced
    };

    static constexpr uint32 NoPrimitive = NumericLimits<uint32>::Max();

    // 텍스처를 쓰는 크기의 기록 하나다(RenderSceneTextureUses.cpp).
    struct TextureUserRecord {
        TextureUserId user;
        // 마지막으로 적은 자리와 배율이다.
        TextureUserPlace place;
        double scale = 0.0;
        // 쓰는 머티리얼이 bounds 밖으로 밀 수 있는 길이다(MaterialRenderInfo의 같은 이름).
        float worldOffsetReach = 0.0f;
        float displacementReach = 0.0f;
        // 쓰는 텍스처나 배율을 다시 적어야 하는지, 자리를 다시 봐야 하는지다.
        bool usesDirty = true;
        bool moved = false;
    };

    struct Primitive {
        explicit Primitive(Allocator& allocator) noexcept
            : materials(allocator), materialIds(allocator), poseWeightsSent(allocator),
              poseWeightsInFlight(allocator) {
        }

        PrimitiveState state = PrimitiveState::Free;
        uint32 generation = 0;
        ObjectHandle component{};
        // 컴포넌트가 이미 놓은 옛 인스턴스다(Live — 대신할 것이 준비될 때까지만 그린다). id로는
        // 찾을 수 없다. 렌더러에 있지만, 구운 조명이 바뀌어 새 id를 받으면 다음 추가까지 보내지
        // 않은 상태다(UpdateLighting).
        bool superseded = false;
        // 이 프리미티브가 대신할 옛 인스턴스의 칸이다(superseded인 항목).
        uint32 predecessor = NoPrimitive;
        // predecessor가 LOD만 다른 이 프리미티브의 앞 모습이다. 기다리는 중에 그 LOD로 되돌아가면
        // 새로 보내지 않고 되살린다.
        bool canRestorePredecessor = false;
        // 렌더러에 보낸 행이 대기 중이라 아무 데도 그리지
        // 않는다(PrimitiveComponent::IsRenderStandby).
        bool isStandby = false;
        // 정적 메시의 LOD를 다시 볼 차례다(MarkLodDirty).
        bool lodDirty = false;
        // LOD 표에 항목을 넣지 못했다. 다음 프레임에 다시 넣는다.
        bool lodEntryMissing = false;
        // 이번 packet에 제거를 실었다(대신할 인스턴스의 추가와 함께).
        bool removeInFlight = false;
        // 이번 packet에 메시 교체를 실었다. 앞은 행을 물려받을 것이고 뒤는 물려줄 것이다.
        bool swapInFlight = false;
        bool swapOutInFlight = false;
        // 교체하기 전의 준비 요청이다. Swapping일 때만 있다. 스킨 메시의 것은 SkinnedLodPreload에
        // 있다.
        MeshPrepareRequest meshPrepare;
        // 이 행의 메시를 마지막으로 교체한 packet의 차례다(changesBuilt_, 0 = 교체한 적 없음).
        uint64 meshBuild = 0;
        // 장면 인스턴스의 종류다(AddPrimitive가 컴포넌트 형으로 정한다).
        render::RenderInstanceKind kind = render::RenderInstanceKind::StaticMesh;
        RenderMeshKey mesh{};
        bool meshUsed = false;
        // 실행 중 만든 메시다(있으면 mesh 대신 이것의 사용자를 잡는다 —
        // MeshComponent::RuntimeMesh).
        SharedPtr<SceneMesh> sceneMesh;
        // 실행 중 메시를 올리지 못한 까닭을 알렸다(매 프레임 다시 하므로 한 번만).
        bool sceneMeshFailureReported = false;
        // 렌더러가 받아들인 sceneMesh의 정점 판 번호와 이번 packet에 실은 것이다(DynamicMesh
        // 4.4절).
        uint64 vertexRevisionSent = 0;
        uint64 vertexRevisionInFlight = 0;
        bool sceneMeshInFlight = false;
        render::RenderMeshId meshId;
        // section 순 머티리얼과 렌더 id다(정해지면 채운다). 준비에 실패한 머티리얼은 사용자를
        // 쥔 채 id만 null이다(엔진 기본 머티리얼로 그린다) — 고쳐 저장하면 다시 그린다.
        bool materialsUsed = false;
        Array<SceneMaterialRef> materials;
        Array<render::RenderMaterialId> materialIds;
        // 요청하지 못한 머티리얼이 있다(그 section의 materials도 null이다).
        bool lacksMaterial = false;
        // section 순 Polyte 대체 머티리얼이다. 쓰지 않으면 null이다. 뒤는 다시 골라야 하는가다.
        UniquePtr<PolyteOverrideSections> polyteOverrides;
        bool polyteOverridesDirty = true;
        render::RenderInstanceId instance;
        // 인스턴스에 실은(실을) 구운 조명이다(Renderer 30.6.11절 RS7e1).
        RenderSceneInstanceLighting lighting;
        // 렌더러가 받아들인 lighting.CasterFlags()와 이번 packet에 실은 것이다.
        uint32 casterFlagsSent = 0;
        uint32 casterFlagsInFlight = 0;
        // 구운 조명을 물을 때 본 인스턴스의 판(BakedPlacementRevision)이다. 0이면 아직 묻지
        // 않았다. 편집 World에서 판이 방금 바뀌었으면 placementSettling이고, 다음 Prepare까지
        // 그대로여야 인스턴스를 훑어 답을 구한다.
        uint64 placementSeen = 0;
        bool placementSettling = false;
        bool addSent = false;
        bool addInFlight = false;
        // 렌더러에 있던 인스턴스가 구운 조명이 바뀌어 새 id를 받았고 그 추가가 아직 받아들여지지
        // 않았다(addSent는 거짓). 화면에는 옛 id의 모습이 남아 있다.
        bool relit = false;
        bool transformDirty = false;
        bool transformInFlight = false;
        // 스플라인 메시의 곡선이 바뀌었고(MarkSplineMeshDirty), 이번 packet에 실었다.
        bool splineDirty = false;
        bool splineInFlight = false;
        // custom primitive data가 바뀌었고(MarkCustomPrimitiveDataDirty), 이번 packet에 실었다.
        bool customDataDirty = false;
        bool customDataInFlight = false;
        // 메시를 잡지 못한 오류를 로그에 남겼다.
        bool meshErrorReported = false;
        // 이전 변환 지우기 요청(ResetSceneVelocity)과 이번 packet에 실은 것이다.
        bool velocityReset = false;
        bool velocityResetInFlight = false;
        uint32 waitFrames = 0;
        bool waitReported = false;
        // Pending이지만 올 것이 없다(메시가 없거나 로드·올리기가 실패했다). 적재 중으로 세지 않는다
        // — 고쳐 저장하거나 메시를 바꾸면 컴포넌트가 렌더 상태를 다시 만든다.
        bool stalled = false;
        // skinned pose 전송(38.5d절 RS12d2): 받아들여진 마지막 skinning frame과 이번 packet에 실은
        // frame이다.
        bool poseSent = false;
        uint64 poseFrameSent = 0;
        bool poseInFlight = false;
        uint64 poseFrameInFlight = 0;
        // 그 자세와 함께 실은 morph 가중치다. 메시를 바꾸는 프레임의 이전 값이 된다(EngineRuntime
        // 30.9.7절 ML5c).
        Array<float> poseWeightsSent;
        Array<float> poseWeightsInFlight;
        // 천 렌더 갱신(천 14.3절 CX8c): 마지막으로 본 결과 출처·revision, 받아들여질 때까지 남는
        // teleport, 이번 packet에 실은 teleport, 잘못된 결과 Warning을 냈는지다.
        ObjectHandle clothSourceSeen;
        uint64 clothRevisionSeen = 0;
        bool clothTeleportPending = false;
        bool clothTeleportInFlight = false;
        bool clothInFlight = false;
        bool clothInvalidReported = false;
        // 편집 선택 플래그(RenderInstanceEditorSelectionMask 비트 — 49.5절 SP-RN2b): 렌더러가
        // 받아들인 것, 이번 packet에 실은 것, 이번 packet에 플래그 갱신을 실었는가다.
        uint32 selectionSent = 0;
        uint32 selectionInFlight = 0;
        bool selectionUpdateInFlight = false;
        // 이번 packet에 인스턴스 묶음의 갱신을 실었다(컴포넌트에 결과를 알린다).
        bool groupInFlight = false;
        // 섹션 값(49.10절 SP-RN2d) 번호다(0 = 값 없음): 렌더러가 받아들인 것, 이번 packet에 실은
        // 것, 이번 packet에 섹션 상태 갱신을 실었는가다.
        uint64 sectionRevisionSent = 0;
        uint64 sectionRevisionInFlight = 0;
        bool sectionUpdateInFlight = false;
        // 마지막 준비가 실패한 까닭이다. Pending일 때만 본다. 다음 준비가 지우고 다시 적는다.
        ErrorCode prepareError = ErrorCode::None;
        // Live인 동안과, 옛 모습을 대신하려고 텍스처를 기다리는 동안 있다.
        TextureUserRecord textures;
        // textures를 적을 때의 간접 메시(RevisionOf)다. 뒤는 렌더러가 갖고 있는 것이 앞과 다를 때만
        // 있다.
        uint64 texturesIndirect = 0;
        uint64 texturesIndirectSent = 0;
        // 가상 텍스처의 페이지에 그리는 크기의 기록이다(RenderScenePageTextures.cpp). 볼륨이 장면에
        // 있는 동안만 사용자가 있다. pageLods와 pageLodsSent는 적을 때의 LOD 목록(RevisionOf)이다.
        TextureUserRecord pageTextures;
        uint64 pageLods = 0;
        uint64 pageLodsSent = 0;
        // 컴포넌트에 그려 넣을 가상 텍스처가 있다.
        bool drawsPages = false;
        // 이 모습을 대신할 것이 텍스처를 기다린 프레임 수다. 대신할 것이 매 프레임 새로 만들어져도
        // 이어서 센다.
        uint32 textureWaitFrames = 0;
        // materials에 런타임 머티리얼이 있다.
        bool usesRuntimeMaterial = false;
        // 렌더러가 고를 LOD의 목록(Renderer 55.6절, VirtualTexture 6.2.1절)이다: 쓰려는 것과
        // 렌더러가 이 인스턴스에 갖고 있는 것이다. 각각 사용자 하나를 잡는다.
        uint32 instanceLods = InstanceLodLists::None;
        uint32 instanceLodsSent = InstanceLodLists::None;
        // 보낸 목록에 들어 있던 LOD를 안다(InstanceLodLists::RevisionOf).
        uint64 instanceLodsRevisionSent = 0;
        uint64 instanceLodsRevisionInFlight = 0;
        // 텍스처를 적은 목록의 판이다(InstanceLodLists::TextureRevisionOf).
        uint64 instanceLodsTextureRevision = 0;
        bool instanceLodsInFlight = false;
        // 가상 텍스처에 그린다. 페이지를 여러 번 다시 그리지 않게 목록이 다 정해진 뒤에 보낸다.
        bool instanceLodsWhole = false;
        // 목록을 새로 만들 차례다(실패했던 머티리얼이 살아났거나 메모리가 모자랐다).
        bool instanceLodsStale = false;
        // 목록을 만들거나 준비하지 못한 까닭이다. 다음 프레임에 다시 해서 되면 없어진다.
        ErrorCode instanceLodsError = ErrorCode::None;
        // 간접 조명이 표면을 읽을 때 그릴 LOD(EngineRuntime 30.9.7절 ML5d)다. 위와 같이 쓰려는 것과
        // 렌더러가 갖고 있는 것이고 LOD는 하나다.
        uint32 indirectMesh = InstanceLodLists::None;
        uint32 indirectMeshSent = InstanceLodLists::None;
        bool indirectMeshInFlight = false;
        bool indirectMeshStale = false;
        // 함께 보낸 숨긴 섹션의 판(EditorSections::HiddenRevisionFor)이다.
        uint64 indirectSectionsSent = 0;
        uint64 indirectSectionsInFlight = 0;
        // sceneMesh의 구간 보이기 판 번호다. 섹션 값과 함께 섹션 상태에 싣는다.
        uint64 visibilityRevisionSent = 0;
        uint64 visibilityRevisionInFlight = 0;

        uint64 VisibilityRevision() const noexcept;
        // 렌더러가 모르는 구간 보이기가 있는가다.
        bool HasNewVisibility() const noexcept {
            return VisibilityRevision() != visibilityRevisionSent;
        }

        // 인스턴스 정적 메시의 구운 가림이 바뀌어 플래그만 다시 보낼 것인가다. 다른 종류는
        // 인스턴스를 다시 만든다.
        bool HasNewCasterFlags() const noexcept {
            return kind == render::RenderInstanceKind::InstancedStaticMesh &&
                   lighting.CasterFlags() != casterFlagsSent;
        }

        // 자리나 배율이 바뀌었다. 텍스처를 쓰는 크기를 다시 본다.
        void NoteMoved() noexcept {
            textures.moved = true;
            pageTextures.moved = true;
        }

        // 컴포넌트의 지금 프리미티브인가다(대신할 것을 기다리는 옛 인스턴스가 아니다).
        bool IsOwned() const noexcept {
            return state == PrimitiveState::Pending || state == PrimitiveState::Swapping ||
                   (state == PrimitiveState::Live && !superseded);
        }

        // 화면에 보이고 있는가다. 다시 시작하거나 놓을 때 대신할 것이 준비될 때까지 남겨야 한다.
        bool IsDrawn() const noexcept {
            return addSent || relit;
        }
    };

    // 편집 선택 표시 하나다. group은 외곽선 묶음(소유 Actor나 컴포넌트)이고 외곽선이 없는
    // 컴포넌트(프리미티브가 아님)면 null이다. 번호는 editorOutlines_가 준다.
    struct EditorSelection {
        EditorSelectionMark mark = EditorSelectionMark::None;
        ObjectHandle group;
        // 시각화 칸이 없는(SceneComponent가 아닌) 컴포넌트가 자기 선을 그리는지다
        // (Component::HasEditorSelectionLines).
        bool drawsLines = false;
    };

    // 컴포넌트 하나의 섹션 값이다(EditorSectionView의 소유본). revision은 정할 때의
    // selectionSerial_이라 테이블 전체에서 겹치지 않는다.
    struct EditorSections {
        explicit EditorSections(Allocator& allocator) noexcept : hiddenSections(allocator) {
        }

        EditorSectionView View() const noexcept;

        // 강조할 섹션이 있는가다(외곽선을 켠다).
        bool HasHighlight() const noexcept {
            return selectedSection >= 0 || selectedMaterial >= 0;
        }

        // LOD meshLod를 그리는 메시에서 머티리얼 슬롯이 slot인 섹션 하나의 상태
        // (RenderSectionStateFlag)다.
        uint32 StateOf(uint32 meshLod, usize section, usize slot) const noexcept;

        // LOD meshLod에서 숨길 섹션의 판이다. 숨길 것이 없으면 0이다. 강조만 바뀌면 그대로다.
        uint64 HiddenRevisionFor(uint32 meshLod) const noexcept;
        // 숨길 섹션이 other와 같은가다.
        bool HidesSameAs(const EditorSections& other) const noexcept;

        int32 lod = -1;
        int32 isolatedSection = -1;
        int32 isolatedMaterial = -1;
        int32 selectedSection = -1;
        int32 selectedMaterial = -1;
        Array<uint32> hiddenSections;
        uint64 revision = 0;
        // 숨길 섹션이 마지막으로 바뀐 때의 revision이다.
        uint64 hiddenRevision = 0;
    };

    // 광원이 잡는 텍스처 자리다: Primary = 지정 cube(sky·반사 capture — 30.3절 RS7b5a)·rect source
    // texture(32.14.5절 RS9e2c), Profile = IES profile(32.14.6절 RS9e3 — local 광원).
    enum class LightTextureSlot : uint8 {
        Primary,
        Profile
    };
    static constexpr usize LightTextureSlotCount = 2;

    // 광원 텍스처 자리 하나의 사용 상태다.
    struct LightTextureUse {
        // Prepare가 정한 에셋(used면 연결 사용자를 잡았다)과 문제를 알렸는지다.
        AssetId texture{};
        bool used = false;
        bool reported = false;
        // 렌더러에 보낸 것(사용자 하나를 따로 잡는다)과 이번 packet에 실은 것이다(sky는 장면 몫 —
        // skyCubemapSent_).
        AssetId sent{};
        AssetId inFlight{};
        bool hasInFlight = false;
        // 마지막으로 desc에 실은 내용의 번호다(TextureRenderInfo::contentRevision).
        uint64 contentRevision = 0;
    };

    // 광원 함수 머티리얼의 사용 상태다(Renderer 32.14.7절 RS9e4 — 텍스처 자리와 같은 수명 규칙).
    struct LightMaterialUse {
        // Prepare가 정한 에셋(used면 연결 사용자를 잡았다)·렌더러 id와 문제를 알렸는지다.
        AssetId material{};
        render::RenderMaterialId id;
        bool used = false;
        bool reported = false;
        // 렌더러에 보낸 것(사용자 하나를 따로 잡는다)과 이번 packet에 실은 것이다.
        AssetId sent{};
        AssetId inFlight{};
        bool hasInFlight = false;
    };

    // 이종 볼륨이 스트리밍하는 SVT의 사용 상태다(Renderer 47.5g절 6). used면 연결 사용자를 잡았다.
    struct SparseVolumeUse {
        AssetId texture{};
        bool used = false;
        bool reported = false;
    };

    // 반사 capture 다시 찍기 요청이다.
    struct CaptureRefresh {
        bool requested = false;
        bool immediate = false;
        bool smoothBlend = false;

        void Merge(const CaptureRefresh& other) noexcept {
            requested = requested || other.requested;
            immediate = immediate || other.immediate;
            smoothBlend = smoothBlend || other.smoothBlend;
        }
    };

    // 장면에 보낸 파라미터 컬렉션 하나다(ParameterCollectionConstants::version으로 견준다).
    struct SentParameterCollection {
        AssetId collection;
        uint64 version = 0;
        uint64 versionInFlight = 0;
        bool isSent = false;
        bool isInFlight = false;
    };

    // 광원 하나다(역할은 송신 때 정한다).
    struct Light {
        bool live = false;
        uint32 generation = 0;
        ObjectHandle component{};
        // RenderLightRole(Private/Rendering/RenderLightReader.h) 값이다.
        uint8 role = 0;
        // 추가 순서다(sky light는 가장 큰 것을 쓴다).
        uint64 order = 0;
        render::RenderLightId id;
        bool addSent = false;
        bool addInFlight = false;
        bool transformDirty = false;
        bool transformInFlight = false;
        bool valuesDirty = false;
        bool valuesInFlight = false;
        // 반사 capture 다시 찍기 요청과 이번 packet에 실은 것이다(Renderer 53.9절).
        CaptureRefresh refresh;
        CaptureRefresh refreshInFlight;
        // 컴포넌트를 읽지 못함을 알렸다(한 번).
        bool readReported = false;
        // 텍스처 자리(LightTextureSlot 순)와 Prepare가 이번 값을 읽었는지다.
        LightTextureUse textures[LightTextureSlotCount];
        // 광원 함수 머티리얼(32.14.7절 RS9e4) 또는 볼륨 구름 머티리얼(44.5a절 VC1)이다.
        LightMaterialUse material;
        // 이종 볼륨의 SVT다(머티리얼의 첫 SVT 파라미터).
        SparseVolumeUse sparseVolume;
        bool texturePrepared = false;
        // 구운 결과가 이 광원의 빛을 모두 대신한다(30.6.6절 RS7e1). local 광원은 보내지 않는다.
        bool baked = false;
        // 이 광원의 구운 결과다. 값과 함께 렌더러로 보낸다. 구운 directional은 대기·구름·안개의
        // 태양으로 남아야 하므로 거두지 않는다.
        RenderSceneLightLighting lighting;
        // baked를 한 번 정했다.
        bool bakedKnown = false;
    };

    // 지정 cube 해석 결과다(30.3절 RS7b5a).
    enum class LightTextureState : uint8 {
        // 지정 cube를 쓰지 않는다.
        NotUsed,
        // Ready인 TextureCube다(handle을 채웠다).
        Ready,
        // 텍스처가 아직 올라오지 않았다(보내지 않는다).
        Loading,
        // 비었거나 쓸 수 없다(null handle로 보낸다 — Warning 한 번).
        Missing
    };

    Primitive* Find(RenderPrimitiveId primitive) noexcept;
    const Primitive* Find(RenderPrimitiveId primitive) const noexcept;
    Light* FindLight(SlotHandle light) noexcept;
    Result<render::RenderLightId> AllocateLightId() noexcept;
    void ResolveLights() noexcept;
    Result<void> BuildLightChanges(FrameArena& arena, render::SceneChangeList& out) noexcept;
    // 처음 찍는 capture를 미룰 만큼 텍스처의 큰 mip이 덜 올라왔는가다(SceneChangeList::
    // texturesSettling). 로드가 끝나고 view가 생긴 뒤 정한 프레임이 지나면 거짓이다. 프레임마다 한
    // 번 부른다.
    bool WaitsForTextures(uint32 pendingLoads) noexcept;
    Result<void> BuildCaptureChanges(FrameArena& arena, render::SceneChangeList& out) noexcept;
    // 렌더러가 받은 capture의 다시 찍기 요청을 싣는다(Renderer 53.9절).
    Result<void> BuildCaptureRefreshes(FrameArena& arena, render::SceneChangeList& out) noexcept;
    // 지역 안개 볼륨 추가·교체·제거다(Renderer 40.5e절 LFV1 — capture와 같은 규칙, 텍스처 없음).
    Result<void> BuildLocalFogVolumeChanges(FrameArena& arena,
                                            render::SceneChangeList& out) noexcept;
    // 이종 볼륨 추가·교체·제거다(Renderer 47.5a절 HV1 — 지역 안개 볼륨과 같은 규칙, 머티리얼이
    // 적재 중이면 광원 함수처럼 미룬다).
    Result<void> BuildHeterogeneousVolumeChanges(FrameArena& arena,
                                                 render::SceneChangeList& out) noexcept;
    // decal 추가·교체·제거다(Renderer 30.5절 RS7d — 이종 볼륨과 같은 규칙, RenderSceneDecals.cpp).
    Result<void> BuildDecalChanges(FrameArena& arena, render::SceneChangeList& out) noexcept;
    void QueueDecalRemove(render::RenderDecalId decal) noexcept;
    void CommitDecals(bool accepted) noexcept;
    void ReportUnsupported(const RenderLightRead& read) noexcept;
    void PrepareLightTextures() noexcept;
    // 광원과 capture가 읽는 render target의 내용이 바뀌었으면 그 값을 다시 보내게 한다.
    void NoteLightTextureContent() noexcept;
    // 이종 볼륨마다 머티리얼의 첫 SVT를 잡고, 컴포넌트에 SVT·프레임 배치를 넣고, 스트리밍을
    // 요청한다(Renderer 47.5g절 6 — UE TickComponent).
    void PrepareSparseVolumes() noexcept;
    // 볼륨이 쓸 SVT 사용자를 wanted로 바꾼다(null이면 놓기만 한다).
    void UseVolumeTexture(Light& light, AssetId wanted) noexcept;
    // Ready인 SVT의 값을 컴포넌트에 넣고 요청 하나를 더한다.
    void StreamVolumeTexture(Light& light, const SparseVolumeTextureRenderInfo& texture,
                             float mipBias) noexcept;
    // 광원 texture 자리 하나를 푼다. Ready면 out·outMips(GPU mip 수)와 (outInfo가 있으면) 텍스처
    // 정보를 채운다.
    LightTextureState ResolveLightTexture(Light& light, LightTextureSlot slot,
                                          const RenderLightRead& read,
                                          render::RenderTextureRef& out, uint32& outMips,
                                          TextureRenderInfo* outInfo = nullptr) noexcept;
    // 광원 함수·볼륨 구름 머티리얼을 푼다. Ready면 out을 채운다(32.14.7절 RS9e4·44.5a절 VC1 —
    // 상태는 텍스처와 같은 뜻).
    LightTextureState ResolveLightMaterial(Light& light, const RenderLightRead& read,
                                           render::RenderMaterialId& out) noexcept;
    void ReleaseLightTextures(Light& light) noexcept;
    void ReplaceSentTexture(AssetId& sent, AssetId next) noexcept;
    void ReplaceSentMaterial(AssetId& sent, AssetId next) noexcept;
    void CommitLights(bool accepted) noexcept;
    void ClearLights() noexcept;
    void PreparePrimitive(Primitive& primitive) noexcept;
    // PrimitiveReadiness의 판정에서 앞 모습(predecessor)을 뺀 것이다.
    RenderPrimitiveReadiness JudgePrimitive(const Primitive& primitive) const noexcept;
    // 대기 중인 primitive에 필요한 텍스처 mip이 아직 오는 중인가다.
    bool AwaitsStandbyTextures(const Primitive& primitive) const noexcept;
    // 그리고 있는 프리미티브의 답에 Polyte 대체 머티리얼의 상태를 더한다.
    void JudgePolyteOverrides(const Primitive& primitive,
                              RenderPrimitiveReadiness& out) const noexcept;
    // 렌더러가 고를 LOD 가운데 아직 준비하거나 보낼 것이 있는가다.
    bool AwaitsInstanceLods(const Primitive& primitive) const noexcept;

    // 입자 행의 머티리얼 칸이다. used면 연결 사용자를 잡았다(요청이 실패한 칸은 잡지 않고 failed).
    struct ParticleMaterialSlot {
        SceneMaterialRef material;
        bool used = false;
        bool failed = false;
        // Prepare가 정한 상태와 실패를 알렸는지다.
        ParticleResourceState state = ParticleResourceState::Pending;
        bool reported = false;
    };

    // 입자 행의 텍스처 칸이다. used면 연결 사용자를 잡았다.
    struct ParticleTextureSlot {
        AssetId texture;
        bool used = false;
    };

    // 입자 행의 메시 칸이다(키 판은 lease의 객체 — null이면 캐시가 스스로 요청). used면 연결
    // 사용자를 잡았고 id가 그 렌더 메시 id다(요청이 실패한 칸은 잡지 않고 failed).
    struct ParticleMeshSlot {
        RenderMeshKey key;
        render::RenderMeshId id;
        bool used = false;
        bool failed = false;
        ParticleResourceState state = ParticleResourceState::Pending;
    };

    // 입자 행 자원 묶음 하나의 칸들이다(PUR25 — 10.21.3절).
    struct ParticleGroupSlots {
        explicit ParticleGroupSlots(Allocator& allocator) noexcept
            : materials(allocator), textures(allocator), meshes(allocator) {
        }

        Array<ParticleMaterialSlot> materials;
        Array<ParticleTextureSlot> textures;
        Array<ParticleMeshSlot> meshes;
    };

    // 입자 행 자원 묶음이다. 바꾼 묶음의 새 칸이 다 정해질 때까지 칸 묻기는 previous를 답한다
    // (hasPrevious — 다 정해지면 previous를 놓을 목록으로 넘긴다, PUD431 확장).
    struct ParticleGroup {
        explicit ParticleGroup(Allocator& allocator) noexcept
            : current(allocator), previous(allocator) {
        }

        ParticleGroupSlots current;
        ParticleGroupSlots previous;
        bool hasPrevious = false;
    };

    // 입자 행(RenderInstanceKind::Particles — 10.18.3절)의 장면 쪽 값이다. 키는 프리미티브 칸이다.
    struct ParticleRow {
        explicit ParticleRow(Allocator& allocator) noexcept
            : groups(allocator), staleMaterials(allocator), staleTextures(allocator),
              staleMeshes(allocator) {
        }

        render::RenderLocalBounds bounds;
        render::RenderOcclusionTest occlusionTest = render::RenderOcclusionTest::Automatic;
        // 다음 packet에 bounds를 실을지와 이번 packet에 실었는지다.
        bool boundsDirty = false;
        bool boundsInFlight = false;
        Array<ParticleGroup> groups;
        // 바뀐 뒤 아직 놓지 않은 옛 사용이다(다음 받아들여진 packet 뒤에 놓는다).
        Array<SceneMaterialRef> staleMaterials;
        Array<AssetId> staleTextures;
        Array<RenderMeshKey> staleMeshes;
        bool virtualTextureReported = false;
    };

    ParticleRow* FindParticleRow(RenderPrimitiveId primitive) noexcept;
    const ParticleRow* FindParticleRow(RenderPrimitiveId primitive) const noexcept;
    // 입자 행 묶음 칸의 상태를 정하고(실패는 Warning 한 번), 새 칸이 다 정해진 묶음의 옛 묶음을
    // 놓을 목록으로 넘긴다.
    void PrepareParticleMaterials(ParticleRow& row, ObjectHandle component) noexcept;
    // 묶음 칸들의 상태를 정한다(PrepareParticleMaterials 몫).
    void PrepareParticleSlots(ParticleGroupSlots& slots, ObjectHandle component) noexcept;
    // 묶음 칸들이 잡은 사용을 row의 놓을 목록으로 넘기고 칸의 used를 내린다. 용량은 부르는 쪽이
    // 먼저 잡는다(넣기에 실패한 것이 있으면 거짓 — 그 사용은 행이 놓지 못한다).
    bool StaleParticleSlots(ParticleRow& row, ParticleGroupSlots& slots) noexcept;
    // 묶음이 칸 묻기에 답할 칸들이다(새 칸이 다 정해지기 전이면 옛 묶음).
    static const ParticleGroupSlots& ShownParticleSlots(const ParticleGroup& group) noexcept;
    // 입자 행이 잡은 사용을 모두 놓을 목록에 넘기고 표에서 뺀다.
    void ReleaseParticleRow(uint32 index) noexcept;
    // 받아들여진 packet 뒤 옛 사용을 놓을 목록에 넘기고, 거부되면 bounds를 다시 싣게 한다.
    void CommitParticleRows(bool accepted) noexcept;
    // 이번 packet의 입자 행 bounds 갱신 수다(BuildChanges가 bounds 배열 크기에 더한다).
    usize ParticleBoundsCapacity() const noexcept;

    // 컴포넌트에서 읽은 텍스처 사용자의 값이다.
    struct TextureUserValues {
        Box<double> bounds;
        // 그려지는 배율이다(컴포넌트·인스턴스·스플라인 scale). 변위의 길이에 곱한다.
        double worldScale = 1.0;
        // UV 밀도에 곱할 배율이다(worldScale × 스트리밍 거리 배율).
        double scale = 1.0;
        // 크기를 정하는 데 넣지 않는다(StaticMeshComponent::IgnoresInstanceForTextureStreaming).
        bool ignored = false;
        // 카메라와 상관없이 정해진 크기로 그린다(TextureUseKind::FixedSize). scale은 배율을 그리는
        // texel의 길이로 나눈 것이고 ignored를 보지 않는다.
        bool fixedSize = false;
    };

    // 사용자 하나가 그리는 것이다. drawn은 section마다 렌더러에 보낼 id이고, 비어 있으면 아직
    // 정하지 않은 것이다.
    struct TextureUserSections {
        // 밀도를 잰 메시다.
        const RenderMeshKey* mesh = nullptr;
        // 있으면 mesh를 보지 않고 모든 section이 이 밀도를 쓴다(지형). 둘 다 null이면 밀도를 재지
        // 않은 것이다.
        const MeshUvDensity* sharedDensity = nullptr;
        Span<const SceneMaterialRef> materials;
        Span<const render::RenderMaterialId> drawn;
        // 그리지 않는 section을 엔진 기본 머티리얼로 세지 않고 건너뛴다(Polyte 대체 머티리얼).
        bool skipsUndrawn = false;
    };

    // 텍스처를 쓰는 크기를 TextureUseRecorder에 적는다(Docs/Design/TextureStreaming 5.7.4절).
    // Prepare가 프리미티브마다 부른다. 바뀐 것이 없으면 기록자를 부르지 않는다.
    void RecordTextureUse(TextureUseRecorder& recorder, Primitive& primitive,
                          ErrorCode& failure) noexcept;
    void ReportTextureUseFailure(ErrorCode failure) noexcept;
    Result<void> WriteTextureUse(TextureUseRecorder& recorder, ObjectHandle component,
                                 render::RenderInstanceKind kind,
                                 Span<const TextureUserSections> sections,
                                 TextureUserRecord& record) noexcept;
    // 렌더러가 LOD를 고르는 물체는 쓰려는 목록과 보낸 목록의 LOD도 적는다. LOD는 모두 물체의 가장
    // 가까운 거리로 센다(Docs/Design/Renderer 55.6절).
    Result<void> WriteTextureUse(TextureUseRecorder& recorder, Primitive& primitive) noexcept;
    Result<void> WriteTextureUse(TextureUseRecorder& recorder, const TextureUserValues& values,
                                 Span<const TextureUserSections> sections,
                                 TextureUserRecord& record) noexcept;
    // 컴포넌트가 없으면 거짓이다(놓은 뒤에도 그리는 옛 인스턴스).
    bool ReadTextureUser(ObjectHandle component, render::RenderInstanceKind kind,
                         TextureUserValues& out) noexcept;
    // section마다의 텍스처를 textureUses_에 모으고, 머티리얼이 밀 수 있는 길이를 record에 적는다.
    // 오류: 할당 실패.
    Result<void> CollectTextureUses(Span<const TextureUserSections> sections,
                                    const TextureUserValues& values,
                                    TextureUserRecord& record) noexcept;
    Result<void> AddTextureUses(const TextureUserSections& sections,
                                const TextureUserValues& values,
                                TextureUserRecord& record) noexcept;
    void ReleaseTextureUser(TextureUserRecord& record) noexcept;
    // 쓰는 런타임 머티리얼의 텍스처가 바뀌었는가다(NoteRuntimeTexturesChanged).
    bool HasChangedRuntimeTextures(Span<const SceneMaterialRef> materials) const noexcept;
    // 섹션이나 LOD 목록의 런타임 머티리얼이 텍스처를 바꿨는가다.
    bool HasChangedRuntimeTextures(const Primitive& primitive) const noexcept;
    // --- 가상 텍스처의 페이지(RenderScenePageTextures.cpp — TextureStreaming 5.10.6절) ---
    // 컴포넌트가 그려 넣을 가상 텍스처들이다. 컴포넌트가 없으면 비어 있다.
    VirtualTextureIds VirtualTexturesOf(ObjectHandle component) noexcept;
    // textures를 담는 볼륨들의 가장 짧은 texel 길이(cm)다. 장면에 그런 볼륨이 없으면 0이다. up이
    // 0이 아니면 그것에 수직인 면을 따라 잰 길이로 바꾼다(지형).
    double PageTexelLength(Span<const render::RenderVirtualTextureId> textures,
                           const Vec3d& up) const noexcept;
    // 볼륨, 타일 설정, 런타임 머티리얼의 텍스처가 바뀌었으면 페이지에 그리는 것을 다시 적게 한다.
    // Prepare가 기록 전에 한 번 부른다.
    void NotePageChanges() noexcept;
    void RecordPageTextures(TextureUseRecorder& recorder, Primitive& primitive,
                            ErrorCode& failure) noexcept;
    Result<void> WritePageTextures(TextureUseRecorder& recorder, Primitive& primitive) noexcept;
    // 텍스처가 선명해진 물체의 자리를 다시 그리게 한다.
    void RedrawPages(const Primitive& primitive) noexcept;

    // primitive가 준비될 때까지 화면에 둘 앞 모습이다. 없으면 null이고, 덜 준비됐어도 바로 바꾼다.
    // 대기 중이던 앞 모습은 화면에 없고, 대기를 켠 물체의 앞 모습은 더 보이면 안 된다(Docs/Design/
    // Hlod 6.3절). 행을 물려받거나 빼는 코드는 predecessor를 바로 본다.
    const Primitive* ShownPredecessorOf(const Primitive& primitive) const noexcept;
    // 옛 모습을 새 모습으로 바꾸기 전에 새 텍스처를 기다려야 하는가다. 먼저 바꾸면 가장 작은 mip이
    // 보였다가 선명해진다.
    bool AwaitsTextures(Primitive& primitive) noexcept;
    // component의 그려지고 있는 프리미티브다(없으면 null).
    Primitive* DrawnPrimitiveOf(ObjectHandle component) noexcept;

    // 스킨 메시가 다음에 그릴 LOD의 자원이다(EngineRuntime 30.9.4절).
    struct SkinnedLodPreload {
        explicit SkinnedLodPreload(Allocator& allocator) noexcept
            : materials(allocator), polyteOverrides(allocator) {
        }

        RenderMeshKey mesh{};
        bool meshUsed = false;
        render::RenderMeshId meshId;
        // 올리지 못하는 LOD다. 원하는 LOD나 메시가 바뀔 때까지 다시 하지 않는다.
        bool failed = false;
        // 마지막으로 필요했던 PrepareMeshLods다(lodSerial_).
        uint32 serial = 0;
        // section마다 잡은 머티리얼이다(잡지 않은 칸은 비어 있다).
        Array<SceneMaterialRef> materials;
        // section마다 잡은 Polyte 대체 머티리얼이다(없으면 비어 있다). 대체가 하나도 없으면 목록도
        // 비어 있다.
        Array<SceneMaterialRef> polyteOverrides;
        // 다음에 그릴 크기로 텍스처를 미리 올리게 하는 기록과, 그것을 기다린 프레임 수다.
        TextureUserRecord textures;
        uint32 textureWaitFrames = 0;
        // 다른 것이 모두 준비된 뒤 렌더러에 맡기는 준비와, 그것을 요청한 행이다. awaitsPrepare가
        // 거짓이면 새로 요청하지 않는다.
        MeshPrepareRequest meshPrepare;
        render::RenderInstanceId prepareRow;
        bool awaitsPrepare = false;
    };

    // LOD 0의 Polyte를 쓰지 못하게 하는 것이다(Docs/Design/Polyte 8.1.1절). 다른 LOD를 그리는
    // 동안에도 기억해, LOD 0을 올렸다가 내리기를 되풀이하지 않는다.
    struct SkinnedPolyteBlocker {
        // LOD 0의 메시다. 새 판이 오면 다시 본다.
        RenderMeshKey mesh{};
        // 컴포넌트가 그 슬롯에 쓰는 머티리얼이다. 사용자를 하나 잡는다. null이면 메시를 올리지
        // 못했거나 메시에 그릴 Polyte가 없다.
        SceneMaterialRef material;
        // material의 Polyte 대체 머티리얼이다. 없으면 null이다. 사용자를 하나 잡는다. 로드하지
        // 못한 것도 잡아야 그 사실이 남는다. 놓으면 다시 로드해 보려고 막은 것을 풀게 된다.
        SceneMaterialRef polyteOverride;
        uint32 slot = 0;
        // 마지막으로 필요했던 PrepareMeshLods다(lodSerial_).
        uint32 serial = 0;
    };

    // LOD를 함께 바꾸는 메시 하나다. leader와, 그 LOD를 따르는 follower들이 한 묶음이다.
    struct SkinnedLodMember {
        ObjectHandle component;
        // 그리고 있는 LOD, 앞서 알린 값으로 다음에 그릴 LOD, 이번에 고른 LOD다.
        int32 current = 0;
        int32 told = 0;
        int32 wanted = 0;
        // 이번에 고른 LOD를 Polyte로 그린다.
        bool polyte = false;
    };

    // LOD를 고를 view를 KeepLodView로 남긴 것과 views로 바꾼다. 오류: 할당 실패(앞 목록 그대로).
    Result<void> SetLodViews(Span<const render::ViewDesc> views) noexcept;
    void ClearLodViews() noexcept;
    // 화면 크기로 pose 계산의 간격을 정하는 메시에 이번 view에서의 크기를 알린다
    // (Docs/Design/AnimationBudget 6.1절).
    void MeasureMeshes() noexcept;
    // 화면 크기로 메시 LOD를 고른다(RenderSceneMeshLods.cpp — EngineRuntime 30.9절).
    void PrepareMeshLods() noexcept;
    // 정적 메시의 LOD 표 항목을 컴포넌트에서 다시 읽는다.
    void RefreshStaticLod(uint32 index) noexcept;
    // 스킨 메시의 원하는 LOD를 고르고, 자기와 follower의 새 LOD가 모두 준비되면 컴포넌트에 알린다.
    void PrepareSkinnedLod(const Primitive& primitive) noexcept;
    // leader가 앞서 알린 값으로 고를 평가 LOD(told)와 이번에 고른 평가 LOD(wanted)로 묶음의
    // follower들을 lodMembers_에 더한다. 오류: 할당 실패.
    Result<void> AppendLodFollowers(Span<const ObjectHandle> followers, int32 told,
                                    int32 wanted) noexcept;
    // component를 지금 Polyte로 그릴 수 있는지다. 아직 올라오지 않은 것은 그릴 수 있다고 본다.
    // 막는 것을 찾으면 polyteBlockers_에 적는다.
    bool DecideSkinnedPolyte(ObjectHandle component) noexcept;
    // 적어 둔 것이 아직 막고 있는지다. 막지 않으면 지운다.
    bool IsPolyteStillBlocked(ObjectHandle component, const RenderMeshKey& mesh,
                              bool allowsMasked) noexcept;
    // 막는 것을 적는다. material이 null이면 메시가 막는다. 메모리가 모자라면 알리고, 다음
    // 프레임에 다시 찾는다.
    void BlockSkinnedPolyte(ObjectHandle component, const RenderMeshKey& mesh,
                            const SceneMaterialRef& material, uint32 slot) noexcept;
    void ReleasePolyteBlocker(SkinnedPolyteBlocker& blocker) noexcept;
    RenderMeshKey SkinnedMeshKeyOf(ObjectHandle component, int32 lod) const noexcept;
    // 컴포넌트가 이미 lod로 바뀌었지만 아직 그리지 않으면 올린 자원을 계속 쥔다.
    void KeepPreload(const Primitive& primitive, int32 lod) noexcept;
    // 컴포넌트에 알렸지만 아직 쓰지 않은 lod를 올려 두었으면 계속 쥔다.
    void KeepToldPreload(ObjectHandle component, int32 lod) noexcept;
    // leader와 follower 모두에 KeepToldPreload를 한다. renderLod는 leader가 그릴 LOD, told는
    // leader가 평가할 LOD다. 할당하지 않는다.
    void KeepToldPreloads(ObjectHandle leader, int32 renderLod, int32 told) noexcept;
    // component의 lod를 잡고 메시·머티리얼·셰이더가 모두 준비됐는지 본다.
    bool PreloadSkinnedLod(ObjectHandle component, int32 lod) noexcept;
    // section 머티리얼을 컴포넌트의 지금 값으로 맞춘다. 요청하지 못한 것이 있으면 거짓이다.
    bool UsePreloadMaterials(ObjectHandle component, const MeshRenderInfo& info,
                             SkinnedLodPreload& preload) noexcept;
    // preload가 LOD 0이면 그 section들의 Polyte 대체 머티리얼을 잡는다. 요청하지 못한 것이 있으면
    // 거짓이다.
    bool UsePreloadOverrides(ObjectHandle component, const MeshRenderInfo& info,
                             SkinnedLodPreload& preload) noexcept;
    // 쓸 수 있는 머티리얼의 자원과 셰이더가 준비됐는지다. 실패한 것은 기다리지 않는다.
    bool IsPreloadMaterialReady(const SceneMaterialRef& material) const noexcept;
    void ReleasePreloadMaterial(SceneMaterialRef& material) noexcept;
    void ReleasePreload(SkinnedLodPreload& preload) noexcept;
    // preload의 텍스처를 적고, 아직 기다려야 하는지 본다(AwaitsTextures와 같은 규칙).
    bool AwaitsPreloadTextures(ObjectHandle component, SkinnedLodPreload& preload) noexcept;
    // 그려진 행이 preload의 메시로 바뀔 준비를 렌더러에 맡기고, 아직 기다려야 하는지 본다. 끝난
    // 뒤에는 바꿀 때까지 준비한 것을 붙잡는다. 나머지가 모두 준비된 Prepare마다 부른다.
    bool AwaitsPreloadPrepare(ObjectHandle component, SkinnedLodPreload& preload) noexcept;
    // 렌더러가 preload의 메시와 머티리얼을 아는가다.
    bool IsPreloadSendable(const SkinnedLodPreload& preload) const noexcept;
    // 준비에 실패한 머티리얼은 null이다(엔진 기본 머티리얼로 그린다).
    render::RenderMaterialId PreloadMaterialId(const SceneMaterialRef& material) const noexcept;
    // 메모리가 모자라 LOD를 바꾸지 못했다고 알린다. 모두 되는 프레임이 올 때까지 한 번만 적는다.
    void ReportLodFailure(ObjectHandle component, ErrorCode error) noexcept;
    void ClearMeshLods() noexcept;
    // 렌더러가 고를 LOD를 모두 올린다(RenderSceneInstanceLods.cpp — Renderer 55.6절,
    // VirtualTexture 6.2.1절). changed면 컴포넌트가 바뀌었을 수 있어 어느 LOD가 필요한지 다시 본다.
    void PrepareInstanceLods(uint32 index, bool changed) noexcept;
    // LOD 설정(render.force_lod, render.static_mesh.lod_distance_scale)이 바뀌어 묶음의 값을 다시
    // 보내게 한다.
    void NoteGroupLodSettings(const Primitive& primitive) noexcept;
    // source에 맞는 목록을 정한다. 대신할 앞 인스턴스의 것이 같으면 그것을 쓴다. 오류: 할당 실패.
    Result<void> ChooseInstanceLods(Primitive& primitive, const InstanceLodSource& source,
                                    const StaticMeshComponent& component) noexcept;
    // 목록에서 실패했던 머티리얼이 살아났으면 목록을 새로 만들게 한다.
    void NoteInstanceLodsRefreshed(Primitive& primitive, const RenderResourceSwap& swap) noexcept;
    // 이번 packet에 목록을 실어야 하는가다. 추가를 실은 뒤에 부른다.
    bool SendsInstanceLods(const Primitive& primitive) const noexcept;
    Result<void> BuildInstanceLods(FrameArena& arena, render::SceneChangeList& out) noexcept;
    void CommitInstanceLods(Primitive& primitive, bool accepted) noexcept;
    void ReleaseInstanceLods(Primitive& primitive) noexcept;
    // --- Polyte 대체 머티리얼(RenderScenePolyteOverrides.cpp — Docs/Design/Polyte 12.4절) ---
    // material을 Polyte로 그릴 때 대신 쓸 머티리얼이다. 로드하지 못한 것일 수도 있다. material이
    // 준비되지 않았거나, 대체가 없거나, 렌더러가 대체를 쓰지 않으면 null이다.
    SceneMaterialRef PolyteOverrideOf(const SceneMaterialRef& material) const noexcept;
    // material의 section을 Polyte로 그릴 때 실제로 쓰는 머티리얼이다. 로드하지 못한 대체는 쓰지
    // 않는다.
    SceneMaterialRef PolyteMaterialOf(const SceneMaterialRef& material) const noexcept;
    // component가 mesh를 그릴 때 대체 머티리얼을 쓰는지다. view의 렌더 경로는 보지 않는다.
    bool UsesPolyteOverrides(ObjectHandle component, render::RenderInstanceKind kind,
                             const MeshRenderInfo& mesh) const noexcept;
    // 렌더러의 답이 바뀌었으면 모든 프리미티브가 대체를 다시 고르게 한다.
    void NotePolyteUse() noexcept;
    // 대체를 고르고 잡는다. 렌더러에 보낼 것이 없는 옛 대체는 놓는다. 옛 모습을 대신하는
    // 프리미티브의 대체를 아직 기다려야 하면 거짓이다.
    bool PreparePolyteOverrides(Primitive& primitive) noexcept;
    // 대체를 원래 머티리얼에 맞춘다. 오류: 할당 실패(다음 Prepare가 다시 한다).
    Result<void> ChoosePolyteOverrides(Primitive& primitive) noexcept;
    // 셰이더까지 준비된 대체를 쓰게 하고, 모두 정해졌는지 본다.
    bool SettlePolyteOverrides(PolyteOverrideSections& overrides, bool& changed) const noexcept;
    void ReleasePolyteOverrides(Primitive& primitive) noexcept;
    // 새 판이 나왔거나 살아난 머티리얼을 쓰는 프리미티브가 대체를 다시 고르게 한다.
    void NotePolyteOverridesRefreshed(const RenderResourceSwap& swap) noexcept;
    // 추가나 메시 교체에 실을 대체 목록이다(없으면 비어 있다). 오류: 할당 실패.
    Result<Span<const render::RenderMaterialId>> CopyPolyteOverrides(FrameArena& arena,
                                                                     Primitive& primitive) noexcept;
    // 렌더러에 있는 행의 바뀐 대체를 싣는다. 오류: 할당 실패.
    Result<void> BuildPolyteOverrides(FrameArena& arena, render::SceneChangeList& out) noexcept;
    // --- 간접 메시(RenderSceneIndirectMeshes.cpp — EngineRuntime 30.9.7절 ML5d) ---
    // 간접 메시가 필요한지와 LOD를 고르는 값을 정한다. PrepareIndirectMesh보다 먼저 부른다.
    void UpdateIndirectMeshNeed() noexcept;
    // changed면 컴포넌트가 바뀌었을 수 있어 어느 LOD를 쓸지 다시 본다.
    void PrepareIndirectMesh(uint32 index, bool changed) noexcept;
    // source를 쥔다. 대신할 앞 인스턴스의 것이 같으면 그것을 쓴다. 오류: 할당 실패.
    Result<void> ChooseIndirectMesh(Primitive& primitive, const InstanceLodSource& source,
                                    const StaticMeshComponent& component) noexcept;
    // 실패했던 머티리얼이 살아났으면 새로 잡게 한다.
    void NoteIndirectMeshRefreshed(Primitive& primitive, const RenderResourceSwap& swap) noexcept;
    // 이번 packet에 실어야 하는가다. 추가를 실은 뒤에 부른다.
    bool SendsIndirectMesh(const Primitive& primitive) const noexcept;
    // 지금 숨긴 섹션의 판이다(EditorSections::HiddenRevisionFor). 보낼 LOD가 있어야 한다.
    uint64 IndirectSectionsOf(const Primitive& primitive) const noexcept;
    // 준비된 간접 메시와, 그것과 다른 것을 렌더러가 갖고 있으면 그것까지 visit(메시, 섹션
    // 머티리얼)을 부른다. 둘 다 카드에 찍힐 수 있다.
    template <class Visitor>
    void ForEachIndirectMesh(const Primitive& primitive, Visitor&& visit) const noexcept {
        indirectMeshes_.ForEachReadyLod(primitive.indirectMesh, visit);
        if (primitive.indirectMeshSent != primitive.indirectMesh) {
            indirectMeshes_.ForEachReadyLod(primitive.indirectMeshSent, visit);
        }
    }
    // 간접 메시가 textures를 적을 때와 다르면 다시 적게 한다.
    void NoteIndirectTextures(Primitive& primitive) noexcept;
    Result<void> BuildIndirectMeshes(FrameArena& arena, render::SceneChangeList& out) noexcept;
    void CommitIndirectMesh(Primitive& primitive, bool accepted) noexcept;
    void ReleaseIndirectMesh(Primitive& primitive) noexcept;
    // 실행 중 만든 메시(MeshComponent::RuntimeMesh)를 잡고 준비됐는지 본다.
    bool PrepareRuntimeMesh(MeshComponent& component, const SharedPtr<SceneMesh>& mesh,
                            Primitive& primitive) noexcept;
    // component의 section 머티리얼을 잡고 모두 준비됐는지 본다. slots는 section마다의 머티리얼
    // 슬롯이다. 비어 있으면 실행 중 만든 메시이고 MeshComponent::SectionMaterial을 쓴다.
    bool PrepareSectionMaterials(MeshComponent& component, usize sections, Span<const uint32> slots,
                                 Primitive& primitive) noexcept;
    // ---- 행을 둔 채 메시 바꾸기(RenderSceneMeshSwaps.cpp — EngineRuntime 30.9.7절) ----

    // 준비가 끝난 primitive가 predecessor의 행을 물려받을 수 있는가다. 아니면 빼고 넣는다.
    bool CanSwapMesh(const Primitive& primitive) const noexcept;
    void StartMeshSwap(Primitive& primitive) noexcept;
    // 구운 조명을 다시 본 뒤, 물려받을 행이 없어진 것을 추가로 돌린다. 나머지는 준비 요청이
    // 끝났는지 본다.
    void SettleMeshSwaps() noexcept;
    // 경로 추적 view가 있어, 끝난 교체를 기다리는 것과 함께 보내려고 쥐는가다.
    bool HoldsMeshSwaps() const noexcept;
    // 이번 packet에 실을 교체와 준비 요청을 정하고 교체의 수를 돌려준다.
    usize MarkMeshSwaps() noexcept;
    // MarkMeshSwaps가 정한 준비 요청을 싣는다. 오류: 할당 실패.
    Result<void> BuildMeshPrepares(FrameArena& arena, render::SceneChangeList& out) noexcept;
    // 컴포넌트의 자세가 아직 primitive의 LOD로 구한 것이 아닌가다.
    bool AwaitsSkinPose(const Primitive& primitive) const noexcept;
    // primitive의 값을 받을 렌더러의 행이다. 이번에 교체하면 물려받을 행이다.
    render::RenderInstanceId RowOf(const Primitive& primitive) const noexcept;
    void CommitMeshSwaps(bool accepted) noexcept;
    // id와 렌더러에 있는 상태를 predecessor에서 옮긴다.
    void CompleteMeshSwap(uint32 index) noexcept;
    // 대신하려던 옛 인스턴스를 뺀다(그릴 메시가 없다).
    void DropPredecessor(Primitive& primitive) noexcept;
    // World에 꽂은 접점을 모두 뗀다.
    void ClearWorldScenes(World& world) noexcept;
    // 로그에 적을 머티리얼 에셋이다(런타임 머티리얼이면 부모).
    AssetId LoggedMaterialAsset(const SceneMaterialRef& material) const noexcept;
    // 메시·머티리얼 사용자를 이번 Prepare 끝에 놓게 넘긴다(같은 자원을 바로 다시 잡으면 로드가
    // 이어진다).
    void ReleaseUses(Primitive& primitive) noexcept;
    void FlushReleasedUses() noexcept;
    // 컴포넌트가 메시 사본을 아직 받을 수 있는가다(로더가 없으면 도구가 직접 넣는다 — 참).
    bool AwaitsMeshLoad(ObjectHandle component) const noexcept;
    // 빈 프리미티브 칸을 잡는다(generation을 올린 Pending). primitives_가 옮겨질 수 있다.
    Result<uint32> AllocatePrimitive(ObjectHandle component,
                                     render::RenderInstanceKind kind) noexcept;
    // 컴포넌트의 형에 맞는 장면 인스턴스 종류다.
    render::RenderInstanceKind InstanceKindOf(ObjectHandle component) const noexcept;
    // 인스턴스 묶음마다 바뀐 자리를 out에 싣는다(EngineRuntime 43.12절). 추가를 실은 프리미티브는
    // 모든 자리를, 새 인스턴스를 기다리는 것은 아직 그려지는 앞 인스턴스에 보낸다. 오류: 할당
    // 실패.
    // 곡선이 바뀐 스플라인 메시의 갱신을 싣는다.
    Result<void> BuildSplineMeshUpdates(FrameArena& arena, render::SceneChangeList& out) noexcept;
    // 값이 바뀐 프리미티브의 custom primitive data를 싣는다. 오류: 할당 실패.
    Result<void> BuildCustomPrimitiveDataUpdates(FrameArena& arena,
                                                 render::SceneChangeList& out) noexcept;
    // 장면에 마지막으로 보낸 뒤 바뀐 파라미터 컬렉션 값을 싣는다(MaterialSystem 9.9절). 오류: 할당
    // 실패.
    Result<void> BuildParameterCollectionUpdates(FrameArena& arena,
                                                 render::SceneChangeList& out) noexcept;
    void CommitParameterCollections(bool accepted) noexcept;
    Result<void> BuildGroupUpdates(FrameArena& arena, render::SceneChangeList& out) noexcept;
    // 이번 packet에서 primitive의 묶음 갱신을 받을 장면 인스턴스다. 없으면 null이다.
    render::RenderInstanceId GroupTarget(const Primitive& primitive) const noexcept;
    // 이번 packet 뒤에 이 프리미티브를 그리는 인스턴스다. 새 것이 기다리는 동안에는 대신할 앞
    // 인스턴스다. 없으면 null이다.
    render::RenderInstanceId PacketInstance(const Primitive& primitive) const noexcept;
    // 그 인스턴스의 프리미티브다(primitive이거나 대신할 앞 것). 없으면 null이다.
    const Primitive* PacketPrimitive(const Primitive& primitive) const noexcept;
    // 준비하지 못해 엔진 기본 머티리얼로 그리는 section이 있는가다. 머티리얼이 원래 없는 section은
    // 세지 않는다.
    static bool HasFailedMaterial(const Primitive& primitive) noexcept;
    void FreePrimitive(uint32 index) noexcept;
    void FreeInstance(Primitive& primitive) noexcept;
    // 렌더러에 있는 인스턴스의 제거를 쌓고 칸을 비운다.
    void DropInstance(uint32 index) noexcept;
    // 컴포넌트가 놓은 옛 인스턴스를 다음 Prepare까지 맡아 둔다.
    void HoldInstance(uint32 index) noexcept;
    // 컴포넌트가 지금 쥔 메시 판이다(로더가 없으면 null — held도 null). 연결의 렌더 자원이 다른
    // AssetManager를 쓰면 null이다: 캐시가 자기 manager에 id로 요청한다.
    const AssetLease* MeshLeaseOf(ObjectHandle component) const noexcept;
    AssetId MeshAssetOf(ObjectHandle component) const noexcept;
    // 이 인스턴스가 컴포넌트가 지금 쥔 메시 판을 그리는가다. 아니면 새 메시의 pose·천을 보내지
    // 않는다(본 수와 순서가 다를 수 있다).
    bool DrawsComponentMesh(const Primitive& primitive) const noexcept;
    // 메시·머티리얼 추가가 렌더러에 갔거나 이번 packet에 실린다.
    bool IsSendable(const Primitive& primitive) const noexcept;
    // 새 판으로 바뀐 머티리얼 가운데 실패로 비워 둔 section의 것이 있는가다.
    bool HasRecoveredSection(const Primitive& primitive,
                             const RenderResourceSwap& swap) const noexcept;
    void RefreshFailedTerrain(const RenderResourceSwap& swap) noexcept;
    enum class RestartReason : uint8 {
        // 그릴 LOD가 바뀌었다(38.5d절 RS12d2, MeshEditor 13.3절 MXR17).
        LodChanged,
        // 실패했던 머티리얼이 살아났다.
        MaterialRecovered
    };
    // Live 프리미티브를 대기로 돌린다. 렌더러에 있는 인스턴스는 다른 칸으로 옮겨 새 인스턴스를 보낼
    // 때까지 그린다. primitives_가 옮겨질 수 있다.
    void RestartPrimitive(uint32 index, RestartReason reason) noexcept;
    // Live 프리미티브의 컴포넌트가 다른 LOD를 그리려 하면 대기로 돌린다. primitives_가 옮겨질 수
    // 있다.
    void RestartIfLodChanged(uint32 index) noexcept;
    // 기다리던 LOD에서 앞 LOD(mesh)로 되돌아와 옛 인스턴스를 그대로 쓸 수 있는가다.
    bool CanRestorePredecessor(const Primitive& primitive,
                               const RenderMeshKey& mesh) const noexcept;
    // 대기 프리미티브를 그리던 옛 인스턴스로 되돌린다(잡은 새 LOD의 자원은 놓는다).
    void RestorePredecessor(Primitive& primitive) noexcept;
    // 새 인스턴스 id와 구운 조명을 정하고 Live로 만든다. 거짓이면 id를 얻지 못했다.
    bool AssignInstance(Primitive& primitive) noexcept;
    // component가 파괴 대기 Level에 있는가다.
    bool IsInLeavingLevel(ObjectHandle component) const noexcept;
    // 이번 프레임에 조명을 쓰기 시작한 스트리밍 셀의 메시인가다.
    bool IsInReadyCell(const Primitive& primitive) const noexcept;
    // 컴포넌트가 지금 쓸 구운 조명이다(Movable·skinned면 없음).
    RenderSceneInstanceLighting FindLighting(const Primitive& primitive) const noexcept;
    // 인스턴스 정적 메시의 구운 가림이다(Ignis 14.8.12절).
    RenderSceneInstanceLighting FindInstancesLighting(const Primitive& primitive) const noexcept;
    // 인스턴스의 판을 primitive에 적는다. 구운 조명을 다시 물어야 하면 참이다.
    bool NotePlacement(Primitive& primitive) const noexcept;
    // Live 프리미티브의 구운 조명이 달라졌으면 메시·머티리얼은 둔 채 인스턴스만 바꾼다. 대신할 것을
    // 기다리는 옛 인스턴스도 화면에 있으므로 같다.
    void UpdateLighting(uint32 index) noexcept;
    // 구운 결과를 쓰는 Static 광원을 렌더러에서 거두거나 되돌린다. directional은 표시만
    // 바꾼다(30.6.6절).
    void UpdateLightBaked(Light& light) noexcept;
    // 구운 결과와 장면 종류를 light의 값에 채운다.
    void FillLightBaked(const Light& light, render::RenderLightDesc& desc) const noexcept;
    // sky light의 확산을 어떻게 더하는가다(30.6.9절).
    render::RenderSkyLightDiffuse FindSkyDiffuse(ObjectHandle component) const noexcept;
    // 이번 packet에 싣는 실행 중 메시의 bounds다(DynamicMesh 4.4절).
    struct SceneMeshChanges {
        Span<render::RenderInstanceBoundsUpdate> bounds;
        usize boundsCount = 0;
    };

    // 실을 수 있는 최대 수만큼 자리를 잡는다. 오류: arena 할당 실패.
    Result<void> AllocateSceneMeshChanges(FrameArena& arena, SceneMeshChanges& out) const noexcept;
    // 렌더러가 모르는 변경을 싣는다. primitive는 추가가 갔거나 이번에 실린다.
    void AppendSceneMeshChanges(Primitive& primitive, SceneMeshChanges& out) const noexcept;
    // skinned 프리미티브의 새 skinning frame을 out에 arena 복사로 채운다(실었으면 참 — 같은
    // frame·다른 LOD 배치·본·가중치 수 불일치면 거짓). 오류: arena 할당 실패.
    Result<bool> BuildSkinPose(FrameArena& arena, Primitive& primitive,
                               render::RenderSkinPose& out) noexcept;
    // drawn이 그리던 행의 메시를 바꾸는 자세에, 지난 프레임의 자세를 새 메시의 본 배치와 morph
    // 순서로 채운다. 움직임이 이어지지 않으면 비워 둔다. 오류: arena 할당 실패.
    static Result<void> BuildFormerPose(FrameArena& arena, const Primitive& drawn, uint32 lod,
                                        const SkinnedMeshComponent& component,
                                        render::RenderSkinPose& out) noexcept;
    // 천 섹션이 있는 skinned 프리미티브(SkeletalMeshComponent)의 천 갱신을 out에 채운다(실었으면
    // 참 — 천 14.3절 CX8c, 매 packet). 오류: 할당 실패.
    Result<bool> BuildClothUpdate(FrameArena& arena, Primitive& primitive,
                                  render::RenderClothUpdate& out) noexcept;
    Result<render::RenderInstanceId> AllocateInstance() noexcept;
    // component의 지금 선택 표시다(테이블이 비면 찾지 않는다).
    EditorSelectionMark EditorSelectionOf(ObjectHandle component) const noexcept;
    // component의 섹션 값이다(없으면 null).
    const EditorSections* EditorSectionsOf(ObjectHandle component) const noexcept;
    // 지금 표시의 렌더 플래그다(RenderInstanceEditorSelectionMask 비트, 없으면 0). sections는 그
    // 컴포넌트의 섹션 값이다(지형처럼 섹션이 없으면 null).
    uint32 EditorSelectionFlagsOf(ObjectHandle component,
                                  const EditorSections* sections = nullptr) const noexcept;
    // 렌더러가 받아들인 살아 있는 인스턴스의 프리미티브다(아니면 null).
    const Primitive* FindInstance(render::RenderInstanceId instance) const noexcept;
    // sections를 mesh의 섹션 목록으로 푼 섹션 상태(RenderSectionStateFlag)다. runtimeMesh가 있으면
    // mesh 대신 그것의 섹션이고, 끈 구간도 숨긴다(DynamicMesh 4.4절). mask에 없는 bit는 끈다. 켜진
    // bit가 없으면 비어 있다. 오류: arena 할당 실패.
    Result<Span<const uint8>> BuildSectionStates(FrameArena& arena, const SceneMesh* runtimeMesh,
                                                 const RenderMeshKey& mesh,
                                                 const EditorSections* sections,
                                                 uint8 mask) const noexcept;

    using TerrainGrassMapQueue = ReadbackRequestQueue<TerrainGrassMapEntry>;
    using SurfaceMaterialTraceQueue = ReadbackRequestQueue<SurfaceMaterialTraceEntry>;

    // component의 물리 재질 출력이 있는 섹션을 entry와 draws에 더한다. 장면에 없는 component와
    // 숨긴 섹션은 건너뛴다. 오류: 아직 읽는 메시나 머티리얼이 있으면 NotReady, 준비에 실패한
    // 머티리얼이 있으면 DependencyFailed, 그리기가 SurfaceMaterialTraceMaxDraws개를 넘으면
    // CapacityExceeded, 할당 실패.
    Result<void> AppendSurfaceTraceDraws(FrameArena& arena, ObjectHandle component,
                                         SurfaceMaterialTraceEntry& entry,
                                         Array<render::RenderSurfaceTraceDraw>& draws) noexcept;
    // entry가 이번 packet에서 그릴 목록이다(arena). 오류: 위의 오류, 그릴 것이 없으면 Unsupported.
    Result<Span<const render::RenderSurfaceTraceDraw>>
    BuildSurfaceTraceDraws(FrameArena& arena, SurfaceMaterialTraceEntry& entry) noexcept;

    // 지형 삽입 텍스처 하나다(키는 handle slot — RenderTextureRef 값과 같다).
    struct TerrainTexture {
        render::RenderHandle handle;
        uint32 width = 0;
        uint32 height = 0;
        uint32 mipCount = 0;
        // 내용 revision이다(사각형 갱신마다 오른다). component의 heightmapRevision은 자기 영역이
        // 바뀐 갱신의 값만 받는다(Renderer 45.2.12절).
        uint32 revision = 0;
    };

    // 지형 component 하나다(렌더러 id는 자리 번호 + generation — 추가마다 generation을 올린다).
    struct TerrainEntry {
        explicit TerrainEntry(Allocator& allocator) noexcept
            : lodToMaterial(allocator), mipToMipMaxDeltas(allocator), heightBlocks(allocator),
              weightmaps(allocator), virtualTextures(allocator), materials(allocator),
              materialIds(allocator), sentMaterials(allocator), staleMaterials(allocator) {
        }

        bool live = false;
        uint32 generation = 0;
        // 지형 component다(선택 표시와 picking — null이면 둘 다 없다).
        ObjectHandle owner;
        // 편집 선택 플래그(45.2.13절): 렌더러가 받아들인 것, 이번 packet에 실은 것과 실었는가다.
        uint32 selectionSent = 0;
        uint32 selectionInFlight = 0;
        bool selectionLoaded = false;
        // 머티리얼이 번호로 읽는 값이다(Renderer 58.7절). 렌더러가 가진 것과 다르면 dirty이고, 이번
        // packet에 실었으면 inFlight다. 추가를 보내기 전의 값은 추가에 실린다.
        float customPrimitiveData[render::RenderMaxCustomPrimitiveData] = {};
        uint32 customPrimitiveDataCount = 0;
        bool customPrimitiveDataDirty = false;
        bool customPrimitiveDataInFlight = false;
        // 이 component를 대신 그리는 Polyte 메시다(Terrain 16.7절).
        TerrainPolyteLink polyte;
        // 마지막으로 받은 값(Span은 비운다 — 이 자리의 배열들이 사본)이다.
        render::TerrainRenderDesc desc;
        Array<uint8> lodToMaterial;
        Array<float> mipToMipMaxDeltas;
        Array<Vec2> heightBlocks;
        // 머티리얼이 읽는 weightmap과 그려 넣을 가상 텍스처다(Docs/Design/VirtualTexture 8.3절).
        Array<render::RenderTextureRef> weightmaps;
        Array<render::RenderVirtualTextureId> virtualTextures;
        // 렌더러가 아직 받지 않은, 텍스처에서 고친 자리다. 가상 텍스처에 그릴 때만 모은다.
        render::RenderTerrainVirtualTextureEdit virtualTextureEdit;
        // 보낼 머티리얼과 렌더 id다. materialsUsed면 연결 사용자를 따로 잡았다.
        Array<SceneMaterialRef> materials;
        Array<render::RenderMaterialId> materialIds;
        bool materialsUsed = false;
        // 렌더러가 가진 값의 머티리얼(사용자를 잡았다 — 교체가 받아들여지면 놓는다)이다.
        Array<SceneMaterialRef> sentMaterials;
        bool sentUsed = false;
        // 렌더러가 가진 값의 heightmap과 구멍 weightmap이다(텍스처 회수가 본다).
        render::RenderTextureRef sentHeightmap;
        render::RenderTextureRef sentHoles;
        // 값 교체로 밀려난, 아직 보내지 않은 머티리얼이다(새 머티리얼을 잡은 뒤 놓는다).
        Array<SceneMaterialRef> staleMaterials;
        bool staleUsed = false;
        // 추가가 렌더러에 갔다·보낼 값이 있다(추가 또는 교체)·이번 packet에 실었다.
        bool addSent = false;
        bool dirty = false;
        // 보낼 것이 virtualTextureEdit뿐이다.
        bool onlyVirtualTextureEdit = false;
        bool inFlight = false;
        uint32 waitFrames = 0;
        bool waitReported = false;
        // 값을 받을 때마다 오른다(grass map 요청이 요청한 때의 값인지 본다).
        uint64 valueSerial = 0;
        // 텍스처를 쓰는 크기의 기록이다. 새 값의 머티리얼이 준비되기 전에는 앞 값의 것이 남는다.
        TextureUserRecord textures;
        // 그리던 것과 다른 머티리얼로 바꾸는 동안 새 머티리얼의 기록이다. 렌더러가 새 값을 받으면
        // textures를 대신한다.
        TextureUserRecord nextTextures;
        // 가상 텍스처의 페이지에 그리는 크기의 기록이다. 머티리얼을 바꾸는 동안에는 옛 머티리얼의
        // 것이 남는다. 렌더러가 새 값을 받을 때까지 페이지는 옛 값으로 그린다.
        TextureUserRecord pageTextures;
        // 새 머티리얼의 텍스처가 올라오기를 기다린다. 그동안 새 값을 보내지 않는다.
        bool awaitsTextures = false;
        uint32 textureWaitFrames = 0;
    };

    // 요청이 그릴 데이터가 요청한 때의 것이고 이번 packet까지 보내면 렌더러에 있는가다. 아니면
    // 요청을 끝낼 오류다.
    Result<void> CheckGrassMapRequest(const TerrainGrassMapEntry& request) noexcept;
    // component가 LOD 0에 그리는 머티리얼과, 그것이 런타임 머티리얼이면 값의 번호다(아니면 0).
    static const SceneMaterialRef& GrassMapMaterial(const TerrainEntry& entry) noexcept;
    uint64 GrassMapMaterialVersion(const TerrainEntry& entry) const noexcept;

    // 다음 packet에 값을 싣게 한다.
    static void MarkTerrainDirty(TerrainEntry& entry) noexcept;
    static void CopyCustomPrimitiveData(TerrainEntry& entry, Span<const float> values) noexcept;
    // 가상 텍스처에 그리는 component의 고친 자리를 모은다. scaleBias는 그 텍스처의 것이다.
    static void AddVirtualTextureEdit(TerrainEntry& entry, const Vec4& scaleBias,
                                      const TerrainTextureEdit& edit, bool movesSurface) noexcept;
    // 지형 항목을 찾는다(모르는 handle은 null).
    TerrainEntry* FindTerrain(SlotHandle component) noexcept;
    const TerrainEntry* FindTerrain(SlotHandle component) const noexcept;
    // 이 World가 아는 머티리얼인가다. 다른 World의 런타임 머티리얼 번호는 받지 않는다(연결 하나에
    // World가 여럿 붙을 수 있다).
    bool IsKnownTerrainMaterial(const SceneMaterialRef& material) const noexcept;
    // 머티리얼 인자를 검사하고 항목의 보낼 값으로 둔다(옛 보낼 머티리얼 사용자는 놓는다). 오류:
    // InvalidArgument, 할당 실패(항목 그대로).
    Result<void> SetTerrainValues(TerrainEntry& entry, const render::TerrainRenderDesc& desc,
                                  Span<const SceneMaterialRef> materials) noexcept;
    // 보낼 머티리얼의 사용자를 잡고 준비됐는지 본다(실패는 null로 바꾼다).
    bool PrepareTerrain(TerrainEntry& entry) noexcept;
    void ReleaseStaleTerrainMaterials(TerrainEntry& entry) noexcept;
    // 머티리얼의 사용자와 텍스처의 기록을 모두 놓는다.
    void ReleaseTerrainMaterials(TerrainEntry& entry) noexcept;
    static bool AreSameMaterials(Span<const SceneMaterialRef> left,
                                 Span<const SceneMaterialRef> right) noexcept;
    // 머티리얼이 준비된 component의 텍스처를 쓰는 크기를 적고, 머티리얼을 바꾸는 값이 새 텍스처를
    // 기다려야 하는지 정한다(Docs/Design/TextureStreaming 5.10.6절).
    void RecordTerrainTextureUse(TextureUseRecorder& recorder, TerrainEntry& entry,
                                 ErrorCode& failure) noexcept;
    // component가 텍스처를 쓰는 값이다. sections가 density를 가리키므로 옮기지 않는다.
    struct TerrainTextureUser {
        TerrainTextureUser() noexcept = default;
        TerrainTextureUser(const TerrainTextureUser&) = delete;
        TerrainTextureUser& operator=(const TerrainTextureUser&) = delete;

        MeshUvDensity density;
        TextureUserValues values;
        TextureUserSections sections;
        // 지형의 Z축 방향이다. 축의 길이가 0이면 0이다.
        Vec3d up;
    };
    static void ReadTerrainTextureUser(const TerrainEntry& entry, TerrainTextureUser& out) noexcept;
    // 페이지에 그리는 크기를 적고, 텍스처가 선명해진 component의 페이지를 다시 그리게
    // 한다(RenderScenePageTextures.cpp).
    void RecordTerrainPages(TextureUseRecorder& recorder, TerrainEntry& entry,
                            ErrorCode& failure) noexcept;
    void RedrawTerrainPages(TerrainEntry& entry) noexcept;
    // component의 지금 값을 record에 적는다. 바뀐 것이 없으면 기록자를 부르지 않는다. 적지 못하면
    // 거짓이고 failure에 까닭을 둔다.
    bool WriteTerrainTextureUse(TextureUseRecorder& recorder, const TerrainEntry& entry,
                                TextureUserRecord& record, ErrorCode& failure) noexcept;
    // 렌더러에 간 산 component 값이 가리키는 텍스처들이다(TerrainTextureKey 값). 오류: 할당
    // 실패.
    Result<void> CollectSentTerrainTextures(HashSet<uint64>& out) const noexcept;
    // 런타임 머티리얼의 값이나 렌더러가 아직 빌린 사본이 그 텍스처를 가리키는가다.
    bool IsRuntimeMaterialTexture(render::RenderHandle texture) const noexcept;
    // 받아들여진 packet에 실은 회수 대기 텍스처 가운데 아무도 쓰지 않는 것을 회수한다.
    void RetireTerrainTextures() noexcept;
    Result<void> BuildTerrainChanges(FrameArena& arena, render::SceneChangeList& out) noexcept;
    // 편집 표시(45.2.14절)를 out에 싣는다(BuildTerrainChanges가 추가를 정한 뒤 부른다).
    Result<void> BuildTerrainEditorDisplays(FrameArena& arena,
                                            render::SceneChangeList& out) noexcept;
    // 메시 component의 인스턴스 가운데 이번 packet 뒤에도 렌더러에 있을 것이다. 없거나 준비하지
    // 못한 머티리얼이 있으면 null이다. 렌더러는 그런 섹션을 머티리얼이 없는 섹션과 가르지 못한다.
    render::RenderInstanceId PacketInstanceOf(ObjectHandle component) noexcept;
    void CommitTerrain(bool accepted) noexcept;
    // 연결을 뗄 때 모든 지형 항목·텍스처를 놓는다(텍스처는 바로 회수한다).
    void ClearTerrain() noexcept;

    // World의 모든 컴포넌트 handle을 out에 담는다(먼저 비운다 — 늦은 연결이 다시 표시할 목록).
    // 오류: 할당 실패.
    Result<void> CollectWorldComponents(Array<ObjectHandle>& out) noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    detail::RenderSceneCommandTarget commandTarget_{this};
    RenderSceneConnection* connection_ = nullptr;
    // 연결을 붙인 횟수다(ConnectionSerial — 1부터).
    uint64 connectionSerial_ = 0;
    render::RenderSceneId scene_{};
    RenderTargetScene renderTargets_;
    RuntimeMaterialStore runtimeMaterials_;
    RuntimeMaterialScene runtimeMaterialScene_{*this};
    PostProcessAssetCache postProcessAssets_;
    // 미리 쥔 머티리얼이다. 처음 쥘 때 만든다(HoldMaterial).
    SharedPtr<detail::RenderMaterialHoldList> materialHolds_;
    RenderSceneStaticLighting staticLighting_;
    Array<SentParameterCollection> parameterCollections_;
    // 굽지 않은 정적 메시의 라이트맵 크기 질의와 다음 Prepare가 다시 물을 것인가다.
    RenderUnbuiltLightmapQuery unbuiltLightmapQuery_;
    bool unbuiltLightmapsDirty_ = false;
    Array<Primitive> primitives_;
    // 천 렌더 갱신을 만들 때 컴포넌트 천 값을 받는 자리다(천 14.3절 — 결과 배열 재사용).
    ClothSimulationUpdate clothScratch_;
    Array<uint32> freePrimitives_;
    // 컴포넌트가 놓았지만 아직 빼지 않은 인스턴스의 칸이다(다음 Prepare까지).
    HashMap<ObjectHandle, uint32> heldInstances_;
    // 놓기로 했지만 아직 놓지 않은 사용자다(FlushReleasedUses).
    Array<RenderMeshKey> releasedMeshes_;
    Array<SceneMaterialRef> releasedMaterials_;
    Array<AssetId> releasedTextures_;
    // 입자 행이 놓은 머티리얼이다. 입자는 텍스처 크기를 재지 않아(MaterialUserKind::Unmeasured)
    // Measured로 놓는 releasedMaterials_와 나눈다.
    Array<SceneMaterialRef> releasedParticleMaterials_;
    // 입자 행(10.18.3절 — 키는 프리미티브 칸)과 프레임 공급자, 공급자를 부르는 중인지다.
    HashMap<uint32, ParticleRow> particleRows_;
    RenderParticleSource* particleSource_ = nullptr;
    bool buildingParticles_ = false;
    Array<uint32> instanceGenerations_;
    // 인스턴스 index → 프리미티브 index다(FindComponent — 할당 때 정한다).
    Array<uint32> instancePrimitives_;
    Array<uint32> freeInstances_;
    Array<render::RenderInstanceId> removes_;
    usize removesInFlight_ = 0;
    // 이번 프레임 SVT 요청이다(id는 BuildChanges가 연결에서 찾는다).
    struct SparseVolumeTextureRequest {
        AssetId svt;
        render::RenderSparseVolumeTextureRequest request;
    };
    Array<SparseVolumeTextureRequest> sparseVolumeTextureRequests_;
    // 앞 프레임 view들이다(SetStreamingViews).
    Array<SparseVolumeStreamingView> streamingViews_;
    // KeepLodView로 남긴 view들과 앞 프레임 view들의 LOD 고르기 값, id, 다음 SetStreamingViews가
    // 이어 쓸지다(순서가 같다).
    Array<MeshLodView> lodViews_;
    Array<render::ViewId> lodViewIds_;
    Array<bool> lodViewsKept_;
    Array<Optional<streaming::StreamingViewpoint>> textureViewpoints_;
    // lodViews_ 가운데 Polyte를 그리는 것이 있는지다. 아직 view가 없으면 그린다고 본다.
    bool lodViewsDrawPolyte_ = true;
    // 이번 프레임에 MeasureMeshes가 잴 메시다.
    Array<ObjectHandle> measuredMeshes_;
    // CollectTextureUses가 다시 쓰는 목록과, 기록 실패를 이미 알렸는지다.
    Array<TextureUse> textureUses_;
    bool textureUseFailureReported_ = false;
    // 페이지의 기록에 마지막으로 쓴 볼륨과 타일 설정의 번호와, 마지막으로 본
    // TextureUseRecorder::SharperRevision이다.
    uint64 pageVolumesSeen_ = 0;
    uint64 pageSettingsSeen_ = 0;
    uint64 pageSharperSeen_ = 0;
    // NoteRuntimeTexturesChanged가 준 것이다. 다음 Prepare의 끝까지만 가리킨다.
    const RuntimeMaterialRenderCache* changedRuntimeMaterials_ = nullptr;
    MeshLodTable meshLods_;
    HashMap<ObjectHandle, SkinnedLodPreload> lodPreloads_;
    HashMap<ObjectHandle, SkinnedPolyteBlocker> polyteBlockers_;
    // 대체 머티리얼을 고를 때 본 렌더러의 답과, 고르다 메모리가 모자란 것을 이미 알렸는지다.
    render::RenderPolyteUse polyteUse_;
    bool polyteOverrideFailureReported_ = false;
    // PrepareSkinnedLod가 다시 쓰는 목록이다. 첫 칸이 leader다.
    Array<SkinnedLodMember> lodMembers_;
    uint32 lodSerial_ = 0;
    int32 forcedLod_ = -1;
    float lodDistanceScale_ = 1.0f;
    // 이번 PrepareMeshLods에 메모리가 모자랐는지와 그것을 이미 알렸는지다.
    bool lodFailed_ = false;
    bool lodFailureReported_ = false;
    bool defaultSent_ = false;
    bool defaultInFlight_ = false;
    Array<Light> lights_;
    Array<uint32> freeLights_;
    Array<uint32> lightIdGenerations_;
    Array<uint32> freeLightIds_;
    Array<render::RenderLightId> lightRemoves_;
    usize lightRemovesInFlight_ = 0;
    // 반사 capture 제거다(Renderer 30.3절 RS7b — id는 광원 id 공간에서 받는다, 렌더러 테이블은
    // 따로).
    Array<render::RenderReflectionCaptureId> captureRemoves_;
    Array<render::RenderLocalFogVolumeId> localFogVolumeRemoves_;
    Array<render::RenderHeterogeneousVolumeId> heterogeneousVolumeRemoves_;
    // 시각화 컴포넌트 목록(39.5e절 RS13d2)과 프레임 작업 목록이다.
    // sprite 텍스처 사용(연결 사용자 — 39.5e절 RS13d2b)과 실패 보고 마커다.
    struct VisualizerTexture {
        AssetId id{};
        bool used = false;
        bool reported = false;
    };

    struct Visualizer {
        ObjectHandle component;
        RenderVisualizerKind kind = RenderVisualizerKind::Arrow;
        uint32 generation = 0;
        bool live = false;
        // 지금 그리는 sprite 텍스처다.
        VisualizerTexture texture;
        // 다 올라오면 texture를 대신할 텍스처다(없으면 null id). 그때까지 앞 그림을 그린다.
        VisualizerTexture nextTexture;
        // 둘 가운데 아직 올라오지 않은 것이 있다.
        bool waitsForTexture = false;
    };

    Array<Visualizer> visualizers_;
    Array<uint32> freeVisualizers_;
    bool visualizersChanged_ = false;
    // waitsForTexture인 항목이 있을 수 있다.
    bool visualizersWaiting_ = false;
    Array<render::RenderSimpleLine> visualizerLines_;
    // 물체에 가리지 않는 선이다(ShapeLine::isForeground).
    Array<render::RenderSimpleLine> visualizerForegroundLines_;
    Array<render::RenderSimplePoint> visualizerPoints_;
    Array<render::RenderSimpleTriangle> visualizerTriangles_;
    Array<render::RenderSimpleSprite> visualizerSprites_;
    // 모양과 선택 선을 만드는 임시 칸이다(프레임마다 다시 할당하지 않으려고 둔다).
    ShapeLineList visualizerShapeLines_;
    // 편집 요소 picking 고리(49.8절 SP-RN2c)다: 프레임 번호와 칸 → 컴포넌트(칸 + 1이 요소 id, 빈
    // 칸은 null)다. 다음에 덮어쓸 칸과 칸 상한 Warning을 알렸는가다.
    struct VisualizerPickFrame {
        explicit VisualizerPickFrame(Allocator& allocator) noexcept : components(allocator) {
        }

        uint64 frame = 0;
        // 그 프레임의 packet을 만든 차례다(changesBuilt_).
        uint64 build = 0;
        Array<ObjectHandle> components;
    };

    const VisualizerPickFrame* FindPickFrame(uint64 frame) const noexcept;

    Array<VisualizerPickFrame> visualizerPickFrames_;
    // 마지막 BuildVisualizerElements가 id를 매긴 때의 칸 → 컴포넌트다(요소를 낸 칸만 — 아니면
    // null). NoteEditorPickFrame은 이것을 찍는다: 빌드 뒤 World가 바뀌어 칸이 다시 쓰여도 그
    // 프레임의 id는 빌드 때 컴포넌트를 가리킨다.
    Array<ObjectHandle> visualizerBuiltComponents_;
    uint32 visualizerPickNext_ = 0;
    bool visualizerIdLimitReported_ = false;
    // sprite 텍스처 사용을 원하는 asset에 맞춘다(연결 UseTexture·UnuseTexture — 실패는 Warning 한
    // 번).
    void UpdateVisualizerTexture(VisualizerTexture& texture, AssetId wanted) noexcept;
    // 그 텍스처의 상태가 더 바뀌지 않는지다(Ready, 실패, 쓰지 않음).
    bool IsVisualizerTextureSettled(const VisualizerTexture& texture) const noexcept;
    bool IsVisualizerTextureReady(const VisualizerTexture& texture) const noexcept;
    // sprite 텍스처를 잡고, 지금 그릴 수 있으면 info를 채워 참을 돌려준다(Billboard·EditorSprite
    // 공통). visible이 거짓이어도 텍스처는 잡는다. 그릴 수 없는 텍스처는 칸마다 한 번 Warning이다.
    bool ResolveVisualizerSprite(Visualizer& visualizer, AssetId sprite, bool visible,
                                 TextureRenderInfo& info) noexcept;
    // 모든 시각화 항목을 놓는다(텍스처 사용 포함 — 연결을 뗄 때).
    void ReleaseVisualizers() noexcept;
    usize captureRemovesInFlight_ = 0;
    usize localFogVolumeRemovesInFlight_ = 0;
    usize heterogeneousVolumeRemovesInFlight_ = 0;
    // 편집 선택 표시 테이블(49.5절 SP-RN2b — None이 아닌 것만)·섹션 값 테이블(49.10절 SP-RN2d —
    // 기본값이 아닌 것만)과 두 테이블이 바뀐 번호다. 받아들여진 packet이 본 번호와 다르면
    // BuildChanges가 보낸 인스턴스의 표시와 섹션 값을 다시 본다.
    HashMap<ObjectHandle, EditorSelection> editorSelections_;
    EditorSelectionOutlineIds editorOutlines_;
    HashMap<ObjectHandle, EditorSections> editorSections_;
    // BuildChanges를 부른 횟수다. 늦게 온 picking 결과가 본 메시를 가린다.
    uint64 changesBuilt_ = 0;
    uint64 selectionSerial_ = 0;
    uint64 selectionSerialInFlight_ = 0;
    uint64 selectionSerialSent_ = 0;
    // 보낸 인스턴스 플래그가 따른 CVar render.shadow.force_single_sample_stationary 값이다.
    bool forcesSingleSampleInFlight_ = false;
    bool forcesSingleSampleSent_ = false;
    bool selectionAllocationReported_ = false;
    uint64 nextLightOrder_ = 0;
    // 장면 sky light를 다시 보내야 한다(sky 추가·제거·값 바뀜).
    bool skyDirty_ = false;
    bool skyInFlight_ = false;
    // 구운 조명이 바뀔 때마다 올린다(RenderSkyLightDesc::captureRevision).
    uint32 skyCaptureRevision_ = 0;
    // 렌더러에 보낸 장면 sky의 지정 cube(사용자 하나)와 이번 packet에 실은 것이다(30.3절 RS7b5a).
    AssetId skyCubemapSent_{};
    AssetId skyCubemapInFlight_{};
    // 광원 텍스처의 내용을 마지막으로 살핀 번호다(RenderSceneConnection::TextureContentEpoch).
    uint64 lightContentEpoch_ = 0;
    // 이번 BuildChanges의 적재 중 지정 cube 수다(pendingLoads에 더한다).
    uint32 pendingTextures_ = 0;
    // 로드가 끝나고 view가 있는 동안 텍스처의 큰 mip을 기다린 프레임 수다(WaitsForTextures).
    uint32 textureSettleFrames_ = 0;
    // 마지막으로 만든 packet의 texturesSettling과, 그것이 거짓으로 바뀐 것을 아직 묻지 않았는지다.
    bool texturesSettling_ = false;
    bool textureWaitEnded_ = false;
    // 이번 BuildChanges가 컴포넌트를 읽지 못해 옛 값으로 남은 광원 수다.
    uint32 unreadLights_ = 0;
    // height fog 다시 보내기(28.2절 — sky와 같은 규칙)다.
    bool fogDirty_ = false;
    bool fogInFlight_ = false;
    // 장면 대기를 다시 보낼지·보낸 packet이 아직 commit 전인지다(Renderer 28.5절).
    bool atmosphereDirty_ = false;
    bool atmosphereInFlight_ = false;
    // 장면 볼륨 구름 다시 보내기(Renderer 44.5a절 VC1 — 대기와 같은 규칙)다.
    bool cloudDirty_ = false;
    bool cloudInFlight_ = false;
    // 렌더러가 쥔 구름 머티리얼의 사용자를 잡고 있는 구름 컴포넌트다. 없으면 null이다. 이것이 살아
    // 있는 동안 새 구름의 머티리얼이 올라오는 중이면 앞 구름을 그대로 그린다.
    ObjectHandle cloudMaterialOwner_{};
    ObjectHandle cloudMaterialOwnerInFlight_{};
    // Stationary Light Overlap 광원 목록(Ignis 14.19.4절 — 다시 보내기는 대기와 같은 규칙)이다.
    Array<render::RenderOverlapLight> stationaryLightOverlap_;
    bool hasStationaryLightOverlap_ = false;
    bool stationaryLightOverlapDirty_ = false;
    bool stationaryLightOverlapInFlight_ = false;
    // 보기 모드 LightmapTexels의 texel 상태(Ignis 14.19.6절)다.
    RenderSceneLightmapTexels lightmapTexels_;
    // 지형(Renderer 45.2.1절 TNR1): 삽입 텍스처(키 = handle slot index << 32 | generation), 회수할
    // 텍스처(다음 받아들여진 packet 뒤 — 앞 inFlight개가 이번 packet 전에 놓인 것), component
    // 항목과 렌더러 제거다.
    HashMap<uint64, TerrainTexture> terrainTextures_;
    Array<render::RenderHandle> terrainTextureRetires_;
    usize terrainTextureRetiresInFlight_ = 0;
    Array<TerrainEntry> terrains_;
    Array<uint32> freeTerrains_;
    Array<render::RenderTerrainId> terrainRemoves_;
    usize terrainRemovesInFlight_ = 0;
    TerrainEditorDisplaySender terrainEditorDisplays_;
    TerrainPolyteLinks terrainPolyteLinks_;
    TerrainGrassMapQueue terrainGrassMaps_;
    SurfaceMaterialTraceQueue surfaceMaterialTraces_;
    VirtualTextureVolumeSender virtualTextureVolumes_;
    // 등록된 볼륨 컴포넌트다. 연결과 상관없이 남는다.
    Array<ObjectHandle> virtualTextureVolumeComponents_;
    InstanceLodLists instanceLods_;
    // 간접 메시다. 목록마다 LOD가 하나다. 필요한지, 읽는 view 없이 지난 Prepare 수, LOD를 고른
    // 목표, 이번 Prepare에 모두 다시 봐야 하는지를 함께 둔다.
    InstanceLodLists indirectMeshes_;
    bool indirectMeshesNeeded_ = false;
    uint32 indirectIdleFrames_ = 0;
    float indirectTargetScreenSize_ = 0.0f;
    bool indirectMeshesChanged_ = false;
    // 삽입 텍스처의 내용이 바뀔 때마다 오른다(머티리얼이 어느 것을 읽는지는 모른다).
    uint64 terrainTextureSerial_ = 0;
    // decal 제거다(Renderer 30.5절 RS7d — id는 광원 id 공간에서 받는다, 렌더러 테이블은 따로).
    Array<render::RenderDecalId> decalRemoves_;
    usize decalRemovesInFlight_ = 0;
    bool planeCaptureReported_ = false;
    bool multipleSkyReported_ = false;
    bool multipleCloudReported_ = false;
};

// 대기 프리미티브를 보고하는 프레임 수다(23.7절 — 한 번 Info).
inline constexpr uint32 RenderSceneLongWaitFrames = 300;

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::RenderSceneSubsystem, ROCKS_WORLDINTEGRATION_API)
