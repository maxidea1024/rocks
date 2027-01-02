#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/TerrainTargetDrawing.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/RenderIdleMovableReport.h>
#include <RenderData/RenderPolyteReport.h>
#include <RenderData/RenderVirtualTextureTileSettings.h>
#include <World/Materials/SceneMaterialRef.h>
#include <WorldIntegration/Materials/RuntimeMaterialRenderCache.h>
#include <WorldIntegration/Rendering/MissingMips.h>
#include <WorldIntegration/Rendering/RenderLightmapAtlasKey.h>
#include <WorldIntegration/Rendering/RenderMaterialHoldStatus.h>
#include <WorldIntegration/Rendering/RenderSceneResources.h>
#include <WorldIntegration/Rendering/RenderSceneShaderReadiness.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks {

namespace render {
class EngineShaderHost;
struct RenderTargetDrawTag;
} // namespace render

class RenderSceneSubsystem;
class SceneMesh;
struct SceneMeshRecord;
class World;
struct RenderVolumeLightmapHold;

// 렌더 장면 연결이 한 프레임에 만든 값이다(프레임 arena 안).
struct RenderSceneFrame {
    // 월드 순 packet이다(전역 추가는 첫 packet, 전역 제거는 마지막 packet).
    Span<const render::RendererFramePacket> packets;
    // 지난 프레임 이후 사라진 월드의 장면이다(lane 처리기가 Renderer::RemoveScene).
    Span<const render::RenderSceneId> removedScenes;
};

// 한 World packet에 싣는 view 상한이다(Docs/Design/Renderer 41.6b절 RS14b — UE 에디터 4분할 +
// 여유).
inline constexpr uint32 RenderSceneMaxViewsPerWorld = 8;

// 월드의 view를 채우는 함수다(Docs/Design/Renderer 41.6b절 RS14b). out은
// RenderSceneMaxViewsPerWorld 칸이고 칸마다 월드 시계 시간(time·realTime·deltaTime)이 이미 채워져
// 있다. 앞에서부터 채운 view 수를 돌려준다(0이면 view 없음 — 칸 수를 넘으면 계약 위반: BuildFrame이
// Error·InvalidArgument). 같은 World의 viewport 여러 개는 view 여럿이다(ViewId는 장면 안에서 유일).
// postMaterials 목록과 값은 BuildFrame이 packet arena에 복사하므로 함수가 돌아온 뒤 BuildFrame이
// 끝날 때까지만 살아 있으면 된다.
//
// 사용 예(호스트 — 플레이어 카메라 하나):
//   static uint32 ViewsOf(void* user, World& world, Span<render::ViewDesc> out) noexcept {
//       out[0].id = render::ViewId{SlotHandle{0, 1}};
//       out[0].cameraLocation = camera.location;   // 크기·화각·출력 대상도 채운다
//       return 1;
//   }
using RenderSceneViewSource = uint32 (*)(void* user, World& world,
                                         Span<render::ViewDesc> out) noexcept;

// 게임 lane과 렌더러 사이의 장면 연결이다(Docs/Design/Renderer 23.7절 RS0b4b). 렌더러 전역 메시·
// 머티리얼·profile(subsurface·toon) id 테이블(모든 월드의 사용자 수)를 갖고, 월드마다
// RenderSceneSubsystem의 변경을 모아 프레임 packet을 만든다.
//
// - subsurface·toon profile(Renderer 32.6.12절, ToonShading 5절)의 사용자는 머티리얼이다. 머티리얼
// 추가를 처음 실을 때
//   그 머티리얼의 profile 칸마다·override에 하나씩 사용자를 잡고 그 목록을 기록하며, 머티리얼
//   사용자가 0이 될 때 기록한 목록으로 놓는다. profile 추가는 머티리얼 추가와 같은 packet(렌더러는
//   profile 추가를 먼저 적용한다)이고, 제거는 그 profile의 마지막 사용자 머티리얼 제거와 같은
//   packet이거나(렌더러는 머티리얼 제거를 먼저 적용한다) 그보다 뒤의 packet이다.
//
// - 변경은 Commit(true)가 올 때까지 쌓인다(제출 실패·건너뛴 프레임은 다음 packet에 다시 싣는다).
// - 전역 제거(메시·머티리얼)를 실은 packet이 받아들여지면 그 뒤 lane 마커를 달고, 마커가 도달한
//   뒤(Update) 자원을 놓는다(UE FScene::RemovePrimitive 뒤 fence). id index는 제거가 받아들여진 뒤
//   다시 쓴다.
// - lane 처리기는 RenderSceneFrame::removedScenes를 packet보다 먼저 적용한다(사라진 장면의
// 인스턴스가
//   먼저 빠져야 같은 프레임의 전역 제거가 Busy가 아니다 — RendererLaneScenes::Record가 그 순서다).
// - 월드가 없어도 전역 제거가 쌓이면 관리용 장면(index 0) packet 하나로 보낸다.
// - 엔진 기본 머티리얼(EngineDefaultSurfaceMaterialId)을 Start에서 요청하고 Ready 전에는 packet을
//   만들지 않는다(엔진 시작 gate 대용). Failed면 Log::Fatal이다(쿠킹 필수 항목 — 계약 위반). 각
//   월드의 첫 packet에 engineDefaultMaterial을 싣는다.
// - 셰이더 호스트(AttachShaderHost)가 있고 소스 실행(공급자 Project 집합 — MaterialSystem 11.6절
//   MDS-3c)이면 기본 머티리얼의 셰이더 묶음이 렌더 lane 게시에 들어올 때까지도 packet을 만들지
//   않는다. 공급자가 그 묶음을 Failed·Unknown으로 답하거나 게시 형식 artifact가 없으면 Fatal이다.
// - 다시 저장한 에셋의 새 판(Docs/Design/RocksStrata 49.4절)은 BuildFrame 시작에서 한꺼번에 바꾼다.
//   머티리얼과 라이트맵 atlas는 id를 지키고 materialReplaces·lightmapAtlasReplaces로 내용을 바꾸고,
//   SVT는 새 id로 추가한 뒤 옛 id를 지운다. 옛 판의 자원은 그것을 쓰지 않는 packet이 lane에서 끝난
//   뒤 놓는다.
//
// 사용 예(호스트 — 게임 lane, 프레임 끝):
//   connection.Update();                         // 자원 캐시 Update 뒤
//   RenderSceneFrame frame;
//   connection.BuildFrame(arena, &ViewOf, this, frame);
//   const bool accepted = /* frame.packets를 실은 lane 프레임 SubmitFrame 결과 */;
//   connection.Commit(accepted);
//
// 스레드: 게임 lane 전용이다. 수명: resources·lane은 이 객체보다 오래 산다. 월드 서브시스템은
// Deinitialize에서 RemoveWorld를 부른다.
class ROCKS_WORLDINTEGRATION_API RenderSceneConnection {
public:
    RenderSceneConnection(Allocator& allocator, RenderSceneResources& resources,
                          render::RenderLane& lane) noexcept;
    ~RenderSceneConnection() noexcept;

    RenderSceneConnection(const RenderSceneConnection&) = delete;
    RenderSceneConnection& operator=(const RenderSceneConnection&) = delete;

    // 엔진 기본 머티리얼을 요청한다. 오류: 자원 요청 오류.
    Result<void> Start() noexcept;

    // 렌더 lane이 계속 도는데 연결을 먼저 없앨 때 부른다(에디터 셸 종료). 엔진 기본 머티리얼을
    // 놓아, 다음 packet이 렌더러의 기본 머티리얼 해제와 남은 전역 제거를 모두 싣게 한다. 렌더러는
    // 쿠킹 머티리얼 데이터를 빌려 쓰므로, 그 packet이 lane에서 끝나 PendingReleases()가 0이 된 뒤
    // 연결을 부숴야 한다. 월드가 남아 있으면 Error를 남기고 무동작이다. 부른 뒤에는 월드를 붙이지
    // 않는다. lane을 먼저 멈추는 호스트는 이것 대신 Shutdown을 부른다.
    //
    // 사용 예(게임 lane — 프레임을 보내는 쪽은 BuildFrame·Commit을 평소처럼 부른다):
    //   connection.Stop();
    //   scenes.Frame();                 // 제거 packet
    //   lane.WaitMarker(lane.PostMarker().Value());
    //   connection.Update();            // PendingReleases() == 0
    void Stop() noexcept;

    // 렌더 lane을 연결보다 먼저 닫는 호스트(게임)가 lane의 자원 closure 확인
    // (RenderLane::CloseResources) 전에 부른다. 쥐고 있는 자원을 모두 놓는다. 장면
    // 메시(SceneMesh)의 버퍼는 이 연결이 lane에 직접 만들었으므로, 부르지 않으면 lane이 살아 있는
    // handle을 보고 닫지 못한다(Busy). 월드가 모두 떨어지고 낸 프레임이 끝난 뒤여야 한다. 월드가
    // 남아 있으면 Error를 남기고 무동작이다. 부른 뒤에는 월드를 붙이지 못하고(ShuttingDown)
    // 프레임을 만들지 않는다. 다시 불러도 된다. 소멸자는 부르지 않은 연결에서 같은 일을 한다.
    //
    // 사용 예(엔진 종료 hook — 월드 파괴 뒤):
    //   Result<void> CompleteInFlightWork(Engine&) noexcept override {
    //       auto idle = lane.WaitFramesIdle();
    //       connection.Shutdown();
    //       return idle;
    //   }
    void Shutdown() noexcept;

    // 엔진 셰이더 호스트(호스트 서비스 EngineShaderHost)를 붙인다 — 소스 실행의 기본 묶음 게시를
    // 읽는다. null이면 뗀다(지금 규칙만 본다). host는 이 객체보다 오래 살거나 떼어진 뒤 파괴된다.
    //
    // 사용 예(호스트):
    //   connection.AttachShaderHost(modules.Services().Find<render::EngineShaderHost>());
    void AttachShaderHost(const render::EngineShaderHost* host) noexcept {
        shaderHost_ = host;
    }

    // 기본 머티리얼 셰이더 묶음 판정이다(JudgeMaterialShaderReadiness — 호스트가 없으면
    // NotSource).
    RenderSceneShaderReadiness ShaderReadiness() const noexcept;

    // material(에셋이나 런타임 머티리얼)의 셰이더 묶음 판정이다(같은 규칙). 자원이 아직 준비되지
    // 않은 머티리얼은 기본 묶음처럼 Waiting이다. 그림에 기본 머티리얼이 대신 그려졌는지 가리는
    // 도구(에셋 썸네일)와, 머티리얼을 바꾸는 컴포넌트가 새 셰이더를 기다릴 때 쓴다.
    RenderSceneShaderReadiness ShaderReadinessOf(const SceneMaterialRef& material) const noexcept;

    // 쓰이는 머티리얼 가운데 자원은 준비됐지만 셰이더 묶음을 아직 기다리는 것이 있는가다. 그동안
    // 렌더러는 그 머티리얼을 엔진 기본 머티리얼로 그린다(MaterialSystem 11.6절 MDS7). 거짓이 된 뒤
    // 만드는 프레임부터 제 모습이다. 묶음 만들기가 실패했거나 공급자가 모르는 묶음은 기다림이
    // 아니다(끝없이 참이지 않다). 자원 로드·업로드는 렌더 캐시의 상태로 본다.
    //
    // 다시 저장한 머티리얼의 새 판이 셰이더 묶음을 기다리는 동안에도 참이다(마지막 BuildFrame의
    // 판정). 그동안 옛 판을 그리므로 장면은 바뀌지 않지만, 렌더 lane은 프레임을 받아야 새 묶음을
    // 채택한다. 호스트는 참인 동안 프레임을 보낸다.
    //
    // 사용 예(다 갖춘 그림을 기다리는 도구):
    //   const bool settled = !loading && !connection.IsWaitingForMaterialShaders();
    bool IsWaitingForMaterialShaders() const noexcept;
    // 끝나지 않은 render target 그리기가 있는 World가 있는가다. 프레임이 돌아야 끝나므로, 화면이
    // 그대로면 쉬는 호스트는 그동안 프레임을 낸다(Docs/Design/RenderTargetTexture 7.1절).
    bool HasRenderTargetDraws() const noexcept;

    // world가 새로 쓰기 시작한 뒤 큰 mip이 아직 다 올라오지 않은 텍스처의 수다(TextureStreamer::
    // SettlingTextures(world)). 스트리밍하지 않으면 0이다. world는
    // RenderSceneSubsystem::TextureWorld다.
    uint32 SettlingTextures(uint32 world) const noexcept {
        return resources_.SettlingTextures(world);
    }

    // 공급자가 마지막으로 만든 엔진·머티리얼 셰이더 라이브러리의 순번이다. 어느 쪽이든 다시
    // 만들면 오른다. 렌더 lane은 프레임을 받을 때만 새 라이브러리를 채택하므로, 호스트는 순번이
    // 바뀌면 그릴 것이 없어도 프레임을 하나 보낸다. 셰이더 호스트나 공급자가 없는 실행(쿠킹된
    // 게임)과 lane이 아직 열리지 않은 동안에는 0이다.
    uint64 ShaderLibraryRevision() const noexcept;

    // --- 월드(RenderSceneSubsystem이 부른다) ---
    Result<render::RenderSceneId> AddWorld(RenderSceneSubsystem& world) noexcept;
    void RemoveWorld(RenderSceneSubsystem& world) noexcept;

    // 렌더러가 world의 스킨 메시를 Polyte로 그릴 수 있는지다. view의 렌더 경로는 보지
    // 않는다(Docs/Design/Polyte 8.1.1절). 렌더러가 앞 packet들을 적용하며 적은 답이다. 아직 답이
    // 없으면 그린다고 본다.
    render::RenderPolyteUse PolyteUseOf(const RenderSceneSubsystem& world) const noexcept;
    // 렌더러가 world의 장면에서 마지막으로 센, 움직이지 않는 Movable 메시다(Docs/Design/Renderer
    // 43.5h절). 아직 세지 않았으면 isCounted가 거짓이다. 물체는 그 뒤에 없어졌을 수 있으므로
    // RenderSceneSubsystem::FindComponent로 찾는다.
    render::RenderIdleMovableList IdleMovablesOf(const RenderSceneSubsystem& world) const noexcept;

    // --- 전역 id(월드 프리미티브가 쓴다 — 사용자 수) ---
    // 렌더 자원이 에셋을 manager에서 읽는가다. World가 다른 manager를 쓰면(에디터의 Tryout은
    // 자기 AssetManager로 로드하고 셸의 렌더 캐시로 그린다) UseMesh에 held를 주지 않는다.
    bool UsesAssetManager(const AssetManager& manager) const noexcept;
    // 메시는 (에셋, LOD, 종류, 판) 키마다 렌더 메시 하나다(Renderer 38.5d절 RS12d2). held는
    // mesh.version의 lease다(MeshRenderCache::Acquire).
    Result<render::RenderMeshId> UseMesh(const RenderMeshKey& mesh,
                                         const AssetLease* held = nullptr) noexcept;
    void UnuseMesh(const RenderMeshKey& mesh) noexcept;
    // 머티리얼 에셋이나 런타임 머티리얼(지형 14.4.1절 TNR1c1)이다. material이 null이면 null id다
    // (머티리얼 없음 — 기본 머티리얼로 대체). 런타임 머티리얼의 값이 바뀌면 BuildFrame이 스스로
    // 값 교체(SceneChangeList::materialUpdates)를 싣는다 — 쓰는 쪽은 아무것도 다시 보내지 않는다.
    // 오류: 이 연결에 붙은 World의 것이 아닌 런타임 머티리얼 NotFound, 자원 요청 오류, id 한도
    // CapacityExceeded, 할당 실패. kind는 쓰는 쪽이 텍스처의 크기를 TextureUses로 따로 알리는지다
    // (Docs/Design/TextureStreaming 5.7.4절). 놓을 때 같은 값을 준다.
    Result<render::RenderMaterialId>
    UseMaterial(const SceneMaterialRef& material,
                MaterialUserKind kind = MaterialUserKind::Unmeasured) noexcept;
    void UnuseMaterial(const SceneMaterialRef& material,
                       MaterialUserKind kind = MaterialUserKind::Unmeasured) noexcept;
    // 텍스처를 쓰는 크기를 적는 곳이다(RenderSceneResources::TextureUses — null 가능).
    TextureUseRecorder* TextureUses() noexcept {
        return resources_.TextureUses();
    }

    // 붙은 모든 World의 텍스처 관찰 지점이다(Docs/Design/TextureStreaming 5.7.4절). 호스트가
    // TextureRenderCache::Update에 넣는다. 다음에 부를 때까지 유효하다. 메모리가 모자라면 앞의
    // 목록을 준다(비우면 화면에 있는 텍스처가 흐려진다).
    //
    // 사용 예(호스트의 프레임마다):
    //   (void)textures.Update({.viewpoints = connection.TextureViewpoints()});
    Span<const streaming::StreamingViewpoint> TextureViewpoints() noexcept;

    bool FindMesh(const RenderMeshKey& mesh, MeshRenderInfo& out) const noexcept;
    // 메시·머티리얼 추가가 렌더러에 갔거나 이번 BuildFrame에 실렸는가다(인스턴스 추가 조건 — null
    // 머티리얼은 참).
    bool IsMeshSendable(const RenderMeshKey& mesh) const noexcept;
    // 사용자가 있는 메시 항목의 Empty(LOD 없음)를 처음 알릴 때 참이다(항목마다 한 번 — 입자 메시
    // 칸이 Warning을 낼지 정한다, Plume 10.21.3절). 사용자가 없는 키면 참이다(기억하지 못하지만
    // 조용히 넘기지 않는다).
    bool ReportEmptyMeshOnce(const RenderMeshKey& mesh) noexcept;
    bool IsMaterialSendable(const SceneMaterialRef& material) const noexcept;
    // 사용자가 있는 머티리얼의 렌더 id다(없으면 null — 사용자 수는 그대로다).
    render::RenderMaterialId MaterialIdOf(const SceneMaterialRef& material) const noexcept;

    // BuildFrame 뒤 Commit 전이다(그 사이 프리미티브·자원을 놓으면 Fatal — 계약).
    bool IsBuildOpen() const noexcept {
        return buildOpen_;
    }

    bool FindMaterial(const SceneMaterialRef& material, MaterialRenderInfo& out) const noexcept;
    // render target을 쓰고 읽는 캐시다(없으면 null — RenderSceneResources::RenderTargetCache).
    TextureRenderCache* RenderTargetCache() noexcept {
        return resources_.RenderTargetCache();
    }

    // 런타임 머티리얼의 렌더 쪽 사본이다(값 종류 확인·삽입 텍스처 사용 여부를 묻는다).
    const RuntimeMaterialRenderCache& RuntimeMaterials() const noexcept {
        return runtimeMaterials_;
    }
    // UI 에셋 브러시에 잇는 것이다(ui::UiAssetBrushes::AttachRuntimeMaterials). packet을 만드는
    // 동안(IsBuildOpen)에는 바꾸지 않는다.
    RuntimeMaterialRenderCache& RuntimeMaterials() noexcept {
        return runtimeMaterials_;
    }

    // 이번 packet까지 보내면 렌더러가 material을 저장한 내용 그대로, 텍스처의 모든 mip과 함께
    // 그리는가다. 한 번 그린 결과를 두고 쓰는 쪽(지형 grass map — Renderer 55.7절, 머티리얼로
    // render target 그리기 — RenderTargetTexture 7.4절)이 월드의 변경을 만든 뒤
    // (RenderSceneSubsystem::BuildChanges) 묻는다. 모든 mip을 스스로 요구하므로
    // (RequireFullTextures) 답을 받을 때까지 프레임마다 다시 물으면 된다.
    //
    // missingMips는 큰 mip을 끝내 읽지 못했을 때의 동작이다.
    //
    // 오류: 셰이더, 텍스처나 새 판을 기다리면 NotReady. 머티리얼, 텍스처, 셰이더나 가장 나중의 새
    // 판이 실패했거나, null 머티리얼이거나, 사용자가 없는 머티리얼이면 DependencyFailed.
    //
    // 사용 예(보내기 직전):
    //   auto latest = connection.RequireLatestMaterial(material, MissingMips::UseResident);
    //   if (!latest && latest.Error() == ErrorCode::NotReady) { return; } // 다음 프레임에 다시
    Result<void> RequireLatestMaterial(const SceneMaterialRef& material,
                                       MissingMips missingMips) noexcept;
    // 미리 쥔 머티리얼(RenderSceneSubsystem::HoldMaterial)이 어디까지 준비됐는지를 지금 판으로
    // 판정한다(Docs/Design/MaterialHold 3.2절). Empty와 NoRenderer는 나오지 않는다. 사용자가 없는
    // 머티리얼이면 Loading이다. 월드의 변경을 만든 뒤에 묻는다.
    //
    // RequireLatestMaterial은 저장한 내용 그대로를 한 번 그리는 쪽의 답이라 다르다. 여기서는 새
    // 판을 기다리는 동안에도 앞 판이 나오면 Ready이고, 읽지 못한 텍스처, 큰 mip, sparse volume
    // texture가 있어도 Ready이며 error로 알린다. 모든 mip을 스스로 요구하지 않는다
    // (RequireFullTextures를 따로 부른다).
    //
    // 사용 예(UseMaterial로 잡은 뒤, 프레임마다):
    //   connection.RequireFullTextures(material);
    //   const RenderMaterialHoldStatus status = connection.JudgeHeldMaterial(material);
    //   if (status.state == RenderMaterialHoldState::Loading) { return; } // 다음 프레임에 다시
    RenderMaterialHoldStatus JudgeHeldMaterial(const SceneMaterialRef& material) const noexcept;
    // Polyte로 그릴 때 material 대신 쓸 머티리얼이다(MaterialRenderInfo::polyteOverride — 로드하지
    // 못한 것일 수도 있다). 준비되지 않았거나 없으면 null이다. 답은 새 판에서 바뀔 수 있다.
    //
    // 사용 예(대체도 함께 잡는다):
    //   const SceneMaterialRef polyte = connection.PolyteOverrideOf(material);
    //   if (!polyte.IsNull()) { (void)connection.UseMaterial(polyte, kind); }
    SceneMaterialRef PolyteOverrideOf(const SceneMaterialRef& material) const noexcept;
    // material의 물리 재질 출력마다의 재질이다(MaterialRenderInfo::physicalMaterialOutputs). 이번
    // packet까지 보내면 렌더러가 그리는 판의 것이고, 그런 출력이 없으면 비어 있다. 출력이 있으면
    // 화면처럼 그릴 수 있는지도 본다(지금 올라온 mip으로 읽는다). 돌려준 span은 이번 BuildFrame
    // 동안 유효하다. 월드의 변경을 만든 뒤에 묻는다(Docs/Design/MaterialSystem 21.7절).
    //
    // 오류: RequireLatestMaterial과 같다. 출력이 없는 머티리얼은 텍스처와 셰이더를 보지 않는다.
    Result<Span<const AssetId>>
    FindPhysicalMaterialOutputs(const SceneMaterialRef& material) const noexcept;
    // material이 읽는 텍스처의 모든 mip을 요구한다. 아직 물을 차례가 아닌 머티리얼을 미리 올릴 때
    // 부른다. 요구는 마지막으로 부른 뒤 BuildFrame 120번 동안 남는다. 준비되지 않은 머티리얼과
    // null에는 아무것도 하지 않는다. 할당에 실패하면 다음 호출이 다시 한다.
    void RequireFullTextures(const SceneMaterialRef& material) noexcept;
    // material의 에셋(런타임 머티리얼은 부모)이 보이는 값의 번호다(MaterialRenderInfo::revision).
    // 사용자가 없으면 0이다.
    uint64 MaterialRevision(const SceneMaterialRef& material) const noexcept;

    // --- 실행 중 만든 메시(SceneMesh — Docs/Design/UiToolkit 53.11.7절 UH6e2) ---
    // mesh 사용자를 하나 더하고 렌더 메시 id를 준다. 첫 사용자면 버퍼를 올린다. 다음 BuildFrame이
    // 추가를 싣는다(기다리는 자원이 없다). 다음 BuildFrame까지 사용자가 0이면 제거를 싣고,
    // 받아들여진 뒤 lane 마커가 도달하면 버퍼를 놓는다. 그 전에 다시 잡으면 id와 버퍼가 그대로다.
    // 오류: null InvalidArgument, id 한도 CapacityExceeded, lane·할당 실패.
    Result<render::RenderMeshId> UseSceneMesh(const SharedPtr<SceneMesh>& mesh) noexcept;
    void UnuseSceneMesh(const SceneMesh& mesh) noexcept;
    // 메시 추가가 렌더러에 갔거나 이번 BuildFrame에 실렸는가다.
    bool IsSceneMeshSendable(const SceneMesh& mesh) const noexcept;
    // 렌더 버퍼에 올라간 정점의 판 번호다(SceneMesh::VertexRevision). 올리기에 실패했으면 메시의
    // 판보다 작다. UseSceneMesh로 잡은 메시여야 한다.
    uint64 UploadedSceneMeshVertices(const SceneMesh& mesh) const noexcept;

    uint32 LiveSceneMeshes() const noexcept {
        return static_cast<uint32>(sceneMeshes_.Count());
    }

    // --- 텍스처(지정 cube가 쓴다 — 사용자 수, Renderer 30.3절 RS7b5a) ---
    // texture 사용자를 하나 더한다(첫 사용자면 자원을 요청한다). 렌더러 id는 없다(desc가 lane
    // handle을 바로 싣는다). 사용자가 0이 되면 다음 Commit(true)의 lane 마커가 도달한 뒤 놓는다 —
    // 쓰는 쪽은 옛 handle을 실은 desc를 바꾼 packet이 받아들여진 뒤 Unuse한다. 오류: 자원 요청
    // 오류, 할당 실패.
    Result<void> UseTexture(AssetId texture) noexcept;
    void UnuseTexture(AssetId texture) noexcept;
    bool FindTexture(AssetId texture, TextureRenderInfo& out) const noexcept;
    // render target의 내용 번호 가운데 가장 큰 것이다(TextureRenderInfo::contentRevision). 앞 값과
    // 같으면 바뀐 내용이 없다.
    uint64 TextureContentEpoch() const noexcept;

    // --- sparse volume texture(Renderer 48.9절 10 — SVT3b, 소비자가 쓴다 — 사용자 수) ---
    // 머티리얼이 참조하는 SVT의 사용자는 연결이 스스로 잡고 놓는다(MaterialSystem 6.14절 8항).
    // svt 사용자를 하나 더하고 렌더러 id를 준다(첫 사용자면 자원을 요청하고 id를 잡는다). 자원이
    // Ready가 되면 다음 BuildFrame이 추가를 첫 packet에 싣는다. 사용자가 0이 되면 제거를 마지막
    // packet에 싣고, 받아들여진 뒤 lane 마커가 도달하면 자원을 놓는다(메시와 같다). 오류: null id
    // InvalidArgument, 자원 요청 오류, id 한도 CapacityExceeded, 할당 실패.
    Result<render::RenderSparseVolumeTextureId> UseSparseVolumeTexture(AssetId svt) noexcept;
    void UnuseSparseVolumeTexture(AssetId svt) noexcept;
    bool FindSparseVolumeTexture(AssetId svt, SparseVolumeTextureRenderInfo& out) const noexcept;
    // svt에 사용자가 있는가다(요청 API가 본다).
    bool UsesSparseVolumeTexture(AssetId svt) const noexcept;
    // svt 추가가 렌더러에 갔거나 이번 BuildFrame에 실렸으면 그 id를 out에 쓰고 참이다(요청을
    // 실을 수 있다).
    bool FindSendableSparseVolumeTexture(AssetId svt,
                                         render::RenderSparseVolumeTextureId& out) const noexcept;

    // --- 라이트맵 atlas(구운 조명이 쓴다 — 사용자 수, Renderer 30.6.3절 RS7e1) ---
    // atlas 사용자를 하나 더하고 렌더러 id를 준다(첫 사용자면 텍스처를 모두 요청하고 id를 잡는다).
    // 텍스처가 모두 Ready가 되면 다음 BuildFrame이 추가를 첫 packet에 싣는다. 사용자가 0이 되면
    // 제거를 마지막 packet에 싣고, 받아들여진 뒤 lane 마커가 도달하면 텍스처를 놓는다(메시와 같다).
    // 오류: 계수 텍스처 없음 InvalidArgument, 자원 요청 오류, id 한도 CapacityExceeded, 할당 실패.
    //
    // 사용 예:
    //   auto id = connection.UseLightmapAtlas(key);
    //   if (id && connection.LightmapAtlasState(key) == RenderLightmapAtlasState::Ready) {
    //       desc.staticLighting.atlas = id.Value();
    //   }
    //   connection.UnuseLightmapAtlas(key);
    Result<render::RenderLightmapAtlasId>
    UseLightmapAtlas(const RenderLightmapAtlasKey& atlas) noexcept;
    void UnuseLightmapAtlas(const RenderLightmapAtlasKey& atlas) noexcept;
    RenderLightmapAtlasState LightmapAtlasState(const RenderLightmapAtlasKey& atlas) const noexcept;

    // 에셋이 아니라 CreateLaneTexture나 CreateEmptyLaneTexture로 만든 텍스처로 atlas를 만든다(굽는
    // 중의 미리보기 — Docs/Design/Ignis 14.20.6절). 성공하면 desc의 텍스처는 이 연결의 것이고,
    // RetireLightmapAtlas가 함께 놓는다. 다음 BuildFrame이 추가를 싣는다. 텍스처가 모두 Ready가 된
    // 뒤에 부른다(그 전에는 렌더러가 검게 읽는다). ForEachLightmapAtlas에는 나오지 않는다. 오류:
    // 계수 텍스처가 없거나 크기가 0이면 InvalidArgument, id 한도 CapacityExceeded, 할당 실패(그때
    // 텍스처는 부르는 쪽의 것이다).
    //
    // 사용 예:
    //   auto texture = connection.CreateEmptyLaneTexture(textureDesc);
    //   ... UpdateLaneTextureRegion으로 채우고, LaneTextureState가 Ready가 되면 ...
    //   desc.coefficients = render::RenderTextureRef{texture.Value().slot};
    //   auto atlas = connection.AllocateLightmapAtlas(desc);
    //   ... 인스턴스가 atlas를 쓴다. 다 쓰면 인스턴스를 바꾼 packet과 함께 ...
    //   connection.RetireLightmapAtlas(atlas.Value());
    Result<render::RenderLightmapAtlasId>
    AllocateLightmapAtlas(const render::RenderLightmapAtlasDesc& desc) noexcept;
    // AllocateLightmapAtlas의 atlas를 놓는다. 다음 BuildFrame이 제거를 싣고, 받아들여진 뒤 lane
    // 마커가 도달하면 텍스처를 회수한다. 보낸 적이 없으면 바로 회수한다. 모르는 id면 할 일이 없다.
    void RetireLightmapAtlas(render::RenderLightmapAtlasId atlas) noexcept;

    uint32 LiveLaneLightmapAtlases() const noexcept {
        return static_cast<uint32>(laneAtlases_.Size());
    }

    // --- 볼륨 라이트맵(장면마다 따로 갖는다 — Renderer 30.6.11절 RS7e4) ---
    // 렌더러 id를 하나 준다. 쓰고 나면 반드시 RetireVolumeLightmap으로 돌려준다. 오류: id 한도
    // CapacityExceeded, 할당 실패.
    //
    // 사용 예(RenderSceneVolumeLightmaps):
    //   auto id = connection.AllocateVolumeLightmap();
    //   ... 추가 packet의 desc.status가 hold->status를 가리킨다 ...
    //   ... 제거 packet이 받아들여진 뒤(Commit 안) ...
    //   connection.RetireVolumeLightmap(id.Value(), Move(hold), true);
    Result<render::RenderVolumeLightmapId> AllocateVolumeLightmap() noexcept;
    // id와 hold를 돌려준다. wasSent가 참이면 렌더러가 받은 볼륨이다. 다음 Commit(true)의 lane
    // 마커가 도달한 뒤에 hold를 놓고 id를 다시 쓴다. 거짓이면 바로 놓는다. 부르는 쪽은 그
    // Commit까지의 packet이 볼륨이나 장면을 제거하게 한다.
    void RetireVolumeLightmap(render::RenderVolumeLightmapId id,
                              UniquePtr<RenderVolumeLightmapHold> hold, bool wasSent) noexcept;

    uint32 LiveVolumeLightmaps() const noexcept {
        return liveVolumeLightmaps_;
    }

    // 구운 조명을 읽는가다(render::ProjectShaderSettings::allowStaticLighting과 같은 값). 거짓이면
    // 월드는 굽지 않은 것처럼 모든 광원을 동적으로 그린다. 월드를 붙이기 전에 정한다. 기본은
    // 참이다.
    //
    // 사용 예(호스트):
    //   connection.SetStaticLighting(startup.project.allowStaticLighting);
    void SetStaticLighting(bool enabled) noexcept {
        staticLighting_ = enabled;
    }

    bool UsesStaticLighting() const noexcept {
        return staticLighting_;
    }

    // 고품질 라이트맵을 읽어도 되는가다. 참이어도 고품질 계수를 굽거나 쿠킹하지 않은 자료는
    // 저품질로 읽는다(TargetProfile highQualityLightmaps가 거짓이면 쿠킹이 고품질 텍스처를 뺀다).
    // 월드를 붙이기 전에 정한다. 기본은 참이다.
    void SetHighQualityLightmaps(bool highQuality) noexcept {
        highQualityLightmaps_ = highQuality;
    }

    bool UsesHighQualityLightmaps() const noexcept {
        return highQualityLightmaps_;
    }

    // 렌더러가 런타임 가상 텍스처의 타일 수를 정하는 설정이다. 페이지에 그리는 텍스처의 크기를 이
    // 값으로 구하므로(Docs/Design/TextureStreaming 5.10.6절) 렌더러에 주는 것과 같아야 한다.
    // 호스트가 프레임마다 BuildFrame 전에 준다. 주지 않으면 기본 설정으로 본다.
    //
    // 사용 예(호스트의 프레임마다):
    //   packet.system = render::RendererSystemSettingsFromCVars();
    //   connection.SetVirtualTextureTileSettings(packet.system.virtualTexture.TileSettings());
    void SetVirtualTextureTileSettings(
        const render::RenderVirtualTextureTileSettings& settings) noexcept {
        if (!(virtualTextureTiles_ == settings)) {
            virtualTextureTiles_ = settings;
            ++virtualTextureTilesRevision_;
        }
    }

    const render::RenderVirtualTextureTileSettings& VirtualTextureTileSettings() const noexcept {
        return virtualTextureTiles_;
    }

    // 설정이 달라질 때마다 바뀐다.
    uint64 VirtualTextureTileSettingsRevision() const noexcept {
        return virtualTextureTilesRevision_;
    }

    // --- 삽입 텍스처(지형 heightmap·weightmap — Renderer 45.2.1절 TNR1, 에셋이 아니다) ---
    // 렌더 lane에 텍스처를 만든다(pixels는 TextureDesc 초기 픽셀 배치 — 복사한다). 돌려준 handle은
    // 생성 전에도 쓸 수 있다(렌더러가 Pending 동안 대체 텍스처로 그린다). 오류: 픽셀 byte 수가
    // TextureDataBytes와 다름 InvalidArgument, 할당·lane 오류.
    Result<render::RenderHandle> CreateLaneTexture(const graphics::TextureDesc& desc,
                                                   Span<const uint8> pixels) noexcept;
    // 픽셀 없이 만든다(TextureDesc::deferredContents). 내용이 정해지지 않으므로 그리기 전에
    // UpdateLaneTextureRegion으로 모든 texel을 채운다. 오류: lane 오류.
    Result<render::RenderHandle> CreateEmptyLaneTexture(const graphics::TextureDesc& desc) noexcept;
    // CreateLaneTexture나 CreateEmptyLaneTexture로 만든 텍스처의 상태다. 이미 회수되어 모르는
    // handle이면 Retired다.
    render::RenderResourceState LaneTextureState(render::RenderHandle texture) const noexcept;
    // 사각형 하나를 올린다(RenderLane::UpdateTextureRegion — 꽉 찬 행 pixels를 복사한다). 그
    // 텍스처를 보이는 런타임 머티리얼은 다음 packet에 다시 실린다(그림자 캐시와 voxel이 낡는다).
    // 오류: 할당·lane 오류(사각형 검사는 장치가 한다 — 잘못된 사각형은 lane이 버린다).
    Result<void> UpdateLaneTextureRegion(render::RenderHandle texture, uint32 mipLevel,
                                         const graphics::TextureRegion2D& region,
                                         uint64 sourceRowPitch, Span<const uint8> pixels) noexcept;
    // 지형을 render target에 그린다(render::DrawTerrainTargetOnLane). 먼저 올린 텍스처 작업 뒤,
    // 뒤에 거는 Retire 앞에 돈다. 오류: 할당·lane 오류.
    Result<void> DrawTerrainTarget(render::TerrainTargetDrawing&& drawing) noexcept;
    // 텍스처를 회수한다(lane Retire — 쓰는 쪽은 그 텍스처를 가리키던 값을 바꾼 packet이 받아들여진
    // 뒤 부른다). 실패는 Warning이다.
    void RetireLaneTexture(render::RenderHandle texture) noexcept;

    // --- 프레임 ---
    // 마커가 도달한 Release 대기 자원을 놓는다. 기본 머티리얼이 Failed거나 셰이더 묶음 판정이 Fatal
    // 갈래(IsRenderSceneShaderFatal)면 Fatal이다.
    void Update() noexcept;
    // 기본 머티리얼이 Ready이고 소스 실행이면 그 셰이더 묶음도 게시됐는가다(아니면 BuildFrame은 빈
    // 프레임).
    bool IsReady() const noexcept;
    // 장치 한도로 장면 하나에 들어가는 인스턴스 수다(RenderSceneSubsystem::MaxSceneInstances).
    uint32 MaxSceneInstances() const noexcept;
    // 모든 월드의 packet을 arena에 만든다(쌓인 변경을 싣는다 — Commit 전까지 지우지 않는다).
    // 오류: arena 할당 실패, 월드 변경 만들기 오류.
    Result<void> BuildFrame(FrameArena& arena, RenderSceneViewSource views, void* user,
                            RenderSceneFrame& out) noexcept;
    // 마지막 BuildFrame의 packet이 받아들여졌는지다. 참이면 실은 변경을 지우고 Release 대기 항목에
    // lane 마커를 단다.
    void Commit(bool accepted) noexcept;

    // --- 렌더러의 결과(지형 grass map — Renderer 55.7절 TNR10, render target 그리기) ---
    // 이 프로세스에서 겹치지 않는 요청 번호다(0은 주지 않는다). 연결을 다시 만들어도 lane에 남은 옛
    // 통지와 섞이지 않는다.
    static uint32 NextTerrainGrassMapRequest() noexcept;
    // 거둔 통지 가운데 grass map과 render target 그리기(Docs/Design/RenderTargetTexture 7.4절)의
    // 결과를 가져와 그것을 요청한 월드에 넘기고, 끝난 그리기의 done을 부른다. 호스트가 lane의
    // 통지를 거둔 뒤 프레임마다 한 번 부른다(다른 통지는 보지 않는다). 통지가 없어도 부른다.
    //
    // 사용 예(호스트 — 게임 lane, 프레임 처음):
    //   lane.Notices().TakeAll(notices);
    //   connection.DeliverResults(notices.View());
    void DeliverResults(Span<const render::RenderNotice> notices) noexcept;

    uint32 WorldCount() const noexcept {
        return static_cast<uint32>(worlds_.Size());
    }

    // 붙은 월드다(index < WorldCount()). 월드가 붙거나 떨어지면 순서가 바뀐다.
    RenderSceneSubsystem& WorldAt(uint32 index) const noexcept {
        return *worlds_[index];
    }

    uint32 LiveMeshes() const noexcept {
        return static_cast<uint32>(meshes_.Count());
    }

    uint32 LiveMaterials() const noexcept {
        return static_cast<uint32>(materials_.Count());
    }

    uint32 LiveTextures() const noexcept {
        return static_cast<uint32>(textures_.Count());
    }

    uint32 LiveSparseVolumeTextures() const noexcept {
        return static_cast<uint32>(sparseVolumeTextures_.Count());
    }

    uint32 LiveLightmapAtlases() const noexcept {
        return static_cast<uint32>(lightmapAtlases_.Count());
    }

    // 쥔 atlas가 늘거나 줄 때마다 커지는 번호다. 같으면 ForEachLightmapAtlas의 답이 같다.
    uint64 LightmapAtlasRevision() const noexcept {
        return lightmapAtlasRevision_;
    }

    // 쥔 atlas마다 visitor(const RenderLightmapAtlasKey&, render::RenderLightmapAtlasId)를 부른다.
    // 순서는 정해져 있지 않다. visitor 안에서 atlas를 쥐거나 놓지 않는다.
    template <class Visitor>
    void ForEachLightmapAtlas(Visitor&& visitor) const noexcept {
        lightmapAtlases_.ForEach(
            [&visitor](const RenderLightmapAtlasKey& key, const Shared& shared) noexcept {
                visitor(key, render::RenderLightmapAtlasId{shared.slot});
            });
    }

    uint32 LiveSubsurfaceProfiles() const noexcept {
        return static_cast<uint32>(subsurfaceProfiles_.Count());
    }

    uint32 LiveToonProfiles() const noexcept {
        return static_cast<uint32>(toonProfiles_.Count());
    }

    uint32 LiveSpecularProfiles() const noexcept {
        return static_cast<uint32>(specularProfiles_.Count());
    }

    // profile 사용자 수다(머티리얼 칸·override 수의 합 — 없으면 0).
    uint32 SubsurfaceProfileUsers(AssetId profile) const noexcept;
    uint32 ToonProfileUsers(AssetId profile) const noexcept;
    uint32 SpecularProfileUsers(AssetId profile) const noexcept;

    // 바꿀 새 판이 있는가다. 월드가 없어도 참이면 프레임을 만들어야 새 판이 보인다(텍스처
    // 편집기처럼 장면 없이 보는 창).
    bool HasReadyRefresh() const noexcept {
        return resources_.HasReadyNext();
    }

    // 붙은 월드의 컴포넌트가 에셋을 기다리는가다. 메시 캐시는 컴포넌트가 다 읽은 뒤에 시작하므로
    // 캐시 상태만으로는 로드가 끝났는지 알 수 없다.
    bool HasPendingAssets() const noexcept;

    // Release를 기다리는 자원 수다(마커 대기).
    uint32 PendingReleases() const noexcept {
        return static_cast<uint32>(releases_.Size() + volumeReleases_.Size());
    }

    // PendingReleases 가운데 볼륨 라이트맵의 상태 칸 수다.
    uint32 PendingVolumeReleases() const noexcept {
        return static_cast<uint32>(volumeReleases_.Size());
    }

private:
    struct AssetIdHash {
        uint64 operator()(const AssetId& id) const noexcept {
            return Hash<Guid>{}(id.value);
        }
    };

    struct AddressHash {
        uint64 operator()(const void* address) const noexcept {
            return MixHash(reinterpret_cast<uint64>(address));
        }
    };

    // 전역 자원 하나(메시·머티리얼·profile)다.
    struct Shared {
        SlotHandle slot;
        uint32 users = 0;
        // users 가운데 텍스처의 크기를 재지 않는 머티리얼 사용자다. 하나라도 있는 동안 자원을
        // MaterialUserKind::Unmeasured로 하나 더 잡는다.
        uint32 unmeasuredUsers = 0;
        // 렌더러에 추가를 보냈다(받아들여짐).
        bool added = false;
        // 이번 BuildFrame에 추가를 실었다.
        bool addInFlight = false;
        // 머티리얼 profile 잡기 실패를 알렸다(성공하면 지운다 — 실패가 이어져도 한 번만 알린다).
        bool profileFailureReported = false;
        // 머티리얼 SVT 목록 기록 실패를 알렸다(위와 같은 규칙).
        bool sparseVolumeFailureReported = false;
        // 입자 메시 칸이 이 메시 항목의 Empty(LOD 없음)를 알렸다(항목마다 한 번 — Plume
        // 10.21.3절 PUD464).
        bool emptyReported = false;
        // 머티리얼이나 라이트맵 atlas의 내용이 바뀌어 렌더러에 다시 보내야 한다(added일 때만 —
        // 받아들여지면 지운다).
        bool replaceNeeded = false;
        // 이번 BuildFrame에 교체를 실었다.
        bool replaceInFlight = false;
        // 이번 BuildFrame에 머티리얼 값 교체를 실었다(런타임 머티리얼의 새 값, render target의 새
        // 내용, 아래의 새 횟수).
        bool updateInFlight = false;
        // 쓰는 텍스처의 settledRevision 가운데 가장 큰 것과, 그것이 커진 횟수다. 렌더러에 간
        // 머티리얼의 모양이 텍스처에 달렸을 때만 센다. 새 횟수를 아직 보내지 못했으면
        // settledUpdateNeeded가 참이다(받아들여지면 지운다).
        uint64 settledTextures = 0;
        uint64 settledCount = 0;
        bool settledUpdateNeeded = false;
        // 머티리얼이 render target을 읽는다(마지막으로 실은 텍스처 기준).
        bool readsRenderTarget = false;
        // 렌더러가 받은, 그리고 이번 BuildFrame에 실은 render target 내용 번호다.
        uint64 contentSent = 0;
        uint64 contentInFlight = 0;
        // 라이트맵 atlas의 새 판을 그릴 수 없다고 알렸다(그릴 수 있게 되면 지운다).
        bool replaceFailureReported = false;
        // 기록한 profile·SVT 목록이 지난 판의 것이다(새 목록을 잡으면 지운다).
        bool profilesStale = false;
        bool sparseVolumesStale = false;
    };

    // profile 하나다(값은 첫 사용자 머티리얼의 것 — 추가 때 arena로 복사한다).
    template <class Value>
    struct ProfileShared {
        Shared shared;
        Value value{};
        // 새 판 머티리얼이 새 값을 가져왔다(added일 때만 — 받아들여지면 지운다).
        bool updateNeeded = false;
        // 이번 BuildFrame에 갱신을 실었다.
        bool updateInFlight = false;
    };

    template <class Value>
    using ProfileTable = HashMap<AssetId, ProfileShared<Value>, AssetIdHash>;
    using SubsurfaceProfileTable = ProfileTable<material::SubsurfaceProfileSettings>;
    using ToonProfileTable = ProfileTable<SharedPtr<ToonProfileRenderData>>;
    using SpecularProfileTable = ProfileTable<SharedPtr<SpecularProfileRenderData>>;

    // 머티리얼이 사용자를 잡은 한 종류의 profile이다(잡을 때 기록 — 놓을 때 캐시 항목을 다시 읽지
    // 않는다).
    struct ProfileUse {
        explicit ProfileUse(Allocator& allocator) noexcept : slots(allocator) {
        }

        // artifact 주인 번호 공간 순 칸이다.
        Array<AssetId> slots;
        // null이면 override 없음이다.
        AssetId override;
    };

    struct MaterialProfiles {
        explicit MaterialProfiles(Allocator& allocator) noexcept
            : subsurface(allocator), toon(allocator), specular(allocator) {
        }

        ProfileUse subsurface;
        ProfileUse toon;
        ProfileUse specular;
    };

    // 머티리얼 하나에 실은 렌더러 id 목록이다.
    struct MaterialIds {
        explicit MaterialIds(Allocator& allocator) noexcept
            : subsurfaceProfiles(allocator), toonProfiles(allocator), specularProfiles(allocator),
              sparseVolumeTextures(allocator) {
        }

        Array<render::RenderSubsurfaceProfileId> subsurfaceProfiles;
        render::RenderSubsurfaceProfileId subsurfaceProfileOverride;
        Array<render::RenderToonProfileId> toonProfiles;
        render::RenderToonProfileId toonProfileOverride;
        Array<render::RenderSpecularProfileId> specularProfiles;
        render::RenderSpecularProfileId specularProfileOverride;
        Array<render::RenderSparseVolumeTextureId> sparseVolumeTextures;
    };

    // 새 판의 목록을 잡은 뒤에도 옛 판의 값을 보내려고(교체를 기다리는 동안) 적어 둔 id다.
    struct MaterialIdRecord {
        explicit MaterialIdRecord(Allocator& allocator) noexcept
            : sent(allocator), next(allocator) {
        }

        // 렌더러가 받은 것과, 받아들여지면 sent가 될 이번 추가·교체의 것이다.
        MaterialIds sent;
        MaterialIds next;
    };

    enum class RetiringKind : uint8 {
        Mesh,
        Material,
        // 렌더러 제거 없음 — 다음 Commit(true)의 마커 뒤 놓는다.
        Texture,
        // 놓을 자원 없음 — 렌더러 제거와 id index 재사용만이다.
        SubsurfaceProfile,
        ToonProfile,
        SpecularProfile,
        // 메시와 같다(렌더러 제거 → 마커 → 자원 Release).
        SparseVolumeTexture,
        // 메시와 같다. 텍스처 셋을 함께 놓는다.
        LightmapAtlas,
        // 위와 같지만 텍스처가 에셋이 아니라 lane 텍스처다(AllocateLightmapAtlas).
        LaneLightmapAtlas,
        // 렌더러에는 메시 하나다(id 풀도 같다). 마커 뒤 버퍼를 놓는다.
        SceneMesh,
        // 새 판이 새 id를 받은 SVT의 옛 id다. 렌더러 제거와 id index 재사용만이다(자원은
        // Superseded가 놓는다).
        SparseVolumeTextureId,
        // 새 판에 자리를 내준 옛 자원 묶음이다(렌더러 제거 없음 — 교체가 모두 받아들여진 뒤의
        // 마커에서 놓는다).
        Superseded
    };

    // 사용자가 0이 된 뒤 렌더러 제거·자원 Release를 기다리는 항목이다.
    struct Retiring {
        // 메시는 mesh, 머티리얼은 material, 라이트맵 atlas는 atlas, 나머지는 asset이다.
        AssetId asset{};
        SceneMaterialRef material{};
        RenderMeshKey mesh{};
        RenderLightmapAtlasKey atlas{};
        // LaneLightmapAtlas가 회수할 텍스처다.
        render::RenderLightmapAtlasDesc laneAtlas{};
        SlotHandle slot;
        RetiringKind kind = RetiringKind::Mesh;
        // Superseded가 놓을 옛 판 수다.
        RenderResourceRetired superseded{};
        // 렌더러에 제거를 실어야 한다(추가를 보냈던 것).
        bool removeNeeded = false;
        // 이번 BuildFrame에 제거를 실었다.
        bool removeInFlight = false;
        // 렌더러가 놓았다(제거가 받아들여졌거나 뺄 것이 없다). 마커를 걸 차례다. 걸지 못하면 다음
        // Commit이 다시 건다.
        bool markerNeeded = false;
        // 제거가 받아들여진 뒤의 lane 마커다(markerSet이 거짓이면 아직).
        render::LaneMarker marker;
        bool markerSet = false;
        // SceneMesh의 버퍼와 기술이다.
        SharedPtr<SceneMeshRecord> sceneMesh;
    };

    // AllocateLightmapAtlas가 준 atlas다.
    struct LaneLightmapAtlas {
        SlotHandle slot;
        render::RenderLightmapAtlasDesc desc;
        // Shared의 것과 같다.
        bool added = false;
        bool addInFlight = false;
    };

    // 렌더러에서 뺀 볼륨 라이트맵이다. 제거는 이미 받아들여졌고 lane 마커만 기다린다.
    struct VolumeRelease {
        SlotHandle slot;
        UniquePtr<RenderVolumeLightmapHold> hold;
        render::LaneMarker marker;
        bool markerSet = false;
    };

    // index 할당기다(index는 제거가 받아들여진 뒤 다시 쓴다 — generation을 올린다).
    struct SlotPool {
        explicit SlotPool(Allocator& allocator) noexcept : generations(allocator), free(allocator) {
        }

        Array<uint32> generations;
        Array<uint32> free;
    };

    Result<SlotHandle> Allocate(SlotPool& pool) noexcept;
    void Free(SlotPool& pool, SlotHandle slot) noexcept;
    // 공유 자원 사용자 규칙이다(메시 키·머티리얼 에셋 — 아래 키별 overload로 자원을 잡고 놓는다).
    template <class Key, class KeyHash>
    Result<void> Use(HashMap<Key, Shared, KeyHash>& table, SlotPool& pool, const Key& key,
                     SlotHandle& out, const AssetLease* held = nullptr) noexcept;
    template <class Key, class KeyHash>
    void Unuse(HashMap<Key, Shared, KeyHash>& table, const Key& key) noexcept;
    Result<void> AcquireShared(const RenderMeshKey& mesh, const AssetLease* held) noexcept;
    Result<void> AcquireShared(const SceneMaterialRef& material, const AssetLease* held) noexcept;
    Result<void> AcquireShared(const RenderLightmapAtlasKey& atlas, const AssetLease*) noexcept;
    void ReleaseShared(const RenderMeshKey& mesh) noexcept;
    void ReleaseShared(const SceneMaterialRef& material) noexcept;
    // 머티리얼 자원의 사용자를 하나 더하고 뺀다. 종류마다 따로 센다.
    Result<void> AcquireMaterialResource(const SceneMaterialRef& material,
                                         MaterialUserKind kind) noexcept;
    void ReleaseMaterialResource(const SceneMaterialRef& material, MaterialUserKind kind) noexcept;
    void ReleaseShared(const RenderLightmapAtlasKey& atlas) noexcept;
    // 마지막 사용자를 놓을 때의 키별 일이다(머티리얼은 profile·SVT 사용자를 놓는다).
    void OnLastUnuse(const RenderMeshKey& mesh, Retiring& entry) noexcept;
    void OnLastUnuse(const SceneMaterialRef& material, Retiring& entry) noexcept;
    void OnLastUnuse(const RenderLightmapAtlasKey& atlas, Retiring& entry) noexcept;
    // 마커가 없는 볼륨에 마커를 단다(packet이 받아들여진 뒤).
    void MarkVolumeReleases() noexcept;
    // 마커가 도달한 볼륨을 놓는다. all이면 모두 놓는다(lane이 멈췄다).
    void FreeVolumeReleases(bool all) noexcept;
    render::RenderLightmapAtlasDesc
    MakeLightmapAtlasDesc(const RenderLightmapAtlasKey& atlas) const noexcept;
    // desc의 lane 텍스처를 모두 회수한다.
    void RetireLaneAtlasTextures(const render::RenderLightmapAtlasDesc& desc) noexcept;
    // 로그에 적을 에셋이다(런타임 머티리얼이면 부모).
    AssetId LoggedAssetOf(const SceneMaterialRef& material) const noexcept;
    // 마커가 도달한 releases_[index]가 런타임 머티리얼의 마지막 제거면 캐시에 알린다(UI가 그
    // 머티리얼을 계속 쓸 수 있다). ReleaseResource 바로 앞에 부른다.
    void NoteMaterialRemoved(usize index) noexcept;
    void ReleaseResource(const Retiring& entry) noexcept;
    // 마커가 필요한 항목과 런타임 머티리얼 사본에 lane 마커를 하나 건다. lane이 멈췄으면 바로
    // 놓고, 할당 실패면 그대로 두어 다음 Commit이 다시 건다(lane이 아직 읽을 수 있다).
    void MarkRetiring() noexcept;
    SlotPool& PoolOf(RetiringKind kind) noexcept;
    // 머티리얼의 profile 칸·override마다 사용자를 잡고 목록을 기록한다. 이미 기록이 있으면(새 판)
    // 새것을 잡은 다음 옛것을 놓고 profile 값도 새것으로 바꾼다. 원자적이다(실패하면 이번에 잡은
    // 것을 되돌린다 — 옛 기록은 그대로). 오류: id 한도, 할당 실패.
    Result<void> UseProfiles(const SceneMaterialRef& material,
                             const MaterialRenderInfo& info) noexcept;
    // 한 종류의 profile 칸과 override를 잡아 record에 적는다. refresh면 이미 있는 profile의 값을 새
    // 값으로 바꾼다. 실패하면 record에 적힌 것까지만 잡혀 있다.
    template <class Value>
    Result<void> UseProfileSet(ProfileTable<Value>& table, SlotPool& pool,
                               Span<const AssetId> assets, Span<const Value> values,
                               AssetId override, const Value* overrideValue, bool refresh,
                               ProfileUse& record) noexcept;
    template <class Value>
    Result<void> UseProfile(ProfileTable<Value>& table, SlotPool& pool, AssetId profile,
                            const Value& value, bool refresh) noexcept;
    // 기록한 목록으로 사용자를 놓고 기록을 지운다(기록이 없으면 아무것도 하지 않는다).
    void UnuseProfiles(const SceneMaterialRef& material) noexcept;
    void UnuseProfileRecord(const MaterialProfiles& record) noexcept;
    template <class Value>
    void UnuseProfileSet(ProfileTable<Value>& table, RetiringKind kind,
                         const ProfileUse& record) noexcept;
    template <class Value>
    void UnuseProfile(ProfileTable<Value>& table, RetiringKind kind, AssetId profile) noexcept;
    // 텍스처의 새 판을 받은 material의 profile 텍스처를 그 profile의 보내는 값에 옮긴다(나머지 값은
    // 그대로 — 다른 머티리얼이 먼저 가져온 새 값을 옛 값으로 덮지 않는다).
    void RefreshProfileTextures(AssetId material) noexcept;
    // 머티리얼 추가·갱신 desc 복사본의 텍스처 테이블을 arena로 옮긴다.
    static Result<void> CopyTextures(FrameArena& arena, render::RenderMaterialDesc& desc) noexcept;
    // 기록한 profile의 연결 id 테이블(arena)과 override id다(기록이 null이면 비어 있다).
    template <class Id, class Value>
    Result<void> FillProfileSetIds(FrameArena& arena, const ProfileTable<Value>& table,
                                   const ProfileUse* record, Span<const Id>& ids, uint32& count,
                                   Id& override) const noexcept;
    // 머티리얼 추가 desc 복사본에 기록한 profile의 연결 id를 채운다(arena).
    Result<void> FillProfileIds(FrameArena& arena, const SceneMaterialRef& material,
                                render::RenderMaterialDesc& desc) const noexcept;
    // 머티리얼의 SVT 테이블 칸마다 사용자를 잡고 목록을 기록한다(MaterialSystem 6.14절 8항). 이미
    // 기록이 있으면(새 판) 새것을 잡은 다음 옛것을 놓는다. 잡지 못한 칸은 null로 기록하고 Warning을
    // 남긴다(그 SVT 없이 그린다). 오류: 목록 할당 실패(아무 사용자도 잡지 않는다).
    Result<void> UseMaterialSparseVolumes(const SceneMaterialRef& material,
                                          const MaterialRenderInfo& info) noexcept;
    // 기록한 목록으로 SVT 사용자를 놓고 기록을 지운다(기록이 없으면 아무것도 하지 않는다).
    void UnuseMaterialSparseVolumes(const SceneMaterialRef& material) noexcept;
    // 기록한 SVT가 모두 정해졌는가다(렌더러에 갔거나 이번 packet에 실림, 또는 캐시 항목이 Failed).
    // 머티리얼 추가는 그 뒤에 싣는다.
    bool MaterialSparseVolumesSettled(const SceneMaterialRef& material) const noexcept;
    // 머티리얼 추가 desc 복사본에 기록한 SVT의 연결 id를 채운다(arena — 실을 수 없는 칸은 null).
    Result<void> FillSparseVolumeIds(FrameArena& arena, const SceneMaterialRef& material,
                                     render::RenderMaterialDesc& desc) const noexcept;
    // 추가·교체에 실은 id를 적어 둔다(런타임 머티리얼만 — 받아들여지면 FillSentIds가 쓴다). 오류:
    // 할당 실패.
    Result<void> KeepMaterialIds(const SceneMaterialRef& material,
                                 const render::RenderMaterialDesc& desc) noexcept;
    // 렌더러가 마지막으로 받은 추가·교체의 id를 채운다. 오류: arena 할당 실패.
    Result<void> FillSentIds(FrameArena& arena, const SceneMaterialRef& material,
                             render::RenderMaterialDesc& desc) const noexcept;
    // 큰 mip이 새로 올라온 텍스처로 모양을 정하는 머티리얼을 표시한다(Docs/Design/TextureStreaming
    // 5.7.7절). 그림자 캐시와 voxel이 다시 그려진다.
    void NoteSettledTextures() noexcept;
    // material이 쓰는 텍스처의 settledRevision 가운데 가장 큰 것이다. 모양이 텍스처에 달리지 않은
    // 머티리얼은 0이다.
    uint64 SettledTexturesOf(const MaterialRenderInfo& material) const noexcept;
    // 렌더러가 가진 머티리얼 가운데 값이 바뀐 런타임 머티리얼, 읽는 render target의 내용이 바뀐
    // 머티리얼, NoteSettledTextures가 표시한 머티리얼의 값 교체를 arena에 만든다(updateInFlight를
    // 세운다). 오류: arena 할당 실패.
    Result<Span<const render::RenderMaterialUpdate>>
    BuildMaterialUpdates(FrameArena& arena) noexcept;
    // 머티리얼이 읽는 render target의 내용 번호 가운데 가장 큰 것이다(없으면 0).
    uint64 TextureContentOf(const MaterialRenderInfo& info, bool& readsRenderTarget) const noexcept;
    // desc에 render target의 내용 번호를 싣고 shared에 적는다(Commit이 받아들여지면 contentSent가
    // 된다).
    void CarryTextureContent(const MaterialRenderInfo& info, Shared& shared,
                             render::RenderMaterialDesc& desc) const noexcept;
    // --- 실행 중 만든 메시(RenderSceneMeshes.cpp) ---
    // 버퍼를 만들어 올린다. 오류: lane 오류, 할당 실패.
    Result<render::RenderHandle> UploadSceneMesh(const SceneMesh& mesh) noexcept;
    // 버퍼를 회수한다. 실패는 Warning이다.
    void RetireSceneMeshBuffer(render::RenderHandle buffer) noexcept;
    // 사용자가 없는 기록을 지우고 제거를 줄 세운다(월드의 Prepare 뒤, 추가를 세기 전).
    void RetireUnusedSceneMeshes() noexcept;
    // 이번 packet에 실을 추가를 정하고 그 수를 준다. 바뀐 정점을 lane에 올린다.
    usize PrepareSceneMeshes() noexcept;
    // 버퍼에 아직 없는 정점을 올린다. 실패는 Warning이고 다음 프레임에 다시 한다.
    void UpdateSceneMeshVertices(SceneMeshRecord& record) noexcept;
    Result<void> SendSceneMeshVertices(const SceneMeshRecord& record) noexcept;
    void FillSceneMeshes(Span<render::RenderMeshAdd> adds) const noexcept;
    void CommitSceneMeshes(bool accepted) noexcept;
    // 남은 메시의 버퍼를 모두 회수한다(ReleaseAll).
    void ReleaseSceneMeshes() noexcept;
    // 쥐고 있는 자원을 모두 놓는다(Shutdown·소멸자, 한 번만).
    void ReleaseAll() noexcept;

    // 이번 BuildFrame에 실은 메시·SVT 추가의 소스 참조를 더한다(BuildFrame 성공 직전 — 제출 전).
    void NoteStreamedAddsSent() noexcept;
    // --- 새 판(Docs/Design/RocksStrata 49.4절) ---
    // 준비된 새 판을 보이는 판으로 바꾸고, 다시 보낼 머티리얼·광원·SVT에 표시를 남긴다(BuildFrame
    // 시작 — 월드 Prepare 전).
    void PublishRefreshed() noexcept;
    // render target 그리기 하나의 결과를 그 World에 넘기고 lane의 자리를 비운다.
    void DeliverTargetDraw(const render::RenderNotice& notice,
                           const render::RenderTargetDrawTag& draw) noexcept;
    // 이번 packet까지 보내면 렌더러에 있는 판이 저장한 내용 그대로면 그 정보다. 오류: 새 판이나
    // 보내기를 기다리면 NotReady, 머티리얼이나 가장 나중의 새 판이 실패했거나 사용자가 없으면
    // DependencyFailed.
    Result<MaterialRenderInfo> FindLatestMaterial(const SceneMaterialRef& material) const noexcept;
    // Ready인 info의 텍스처와 셰이더로 그릴 수 있는가다. 오류는 RequireLatestMaterial과 같다.
    Result<void> CheckMaterialDrawable(const MaterialRenderInfo& info,
                                       MissingMips missingMips) const noexcept;
    // info의 텍스처가 모두 저장한 내용 그대로, 모든 mip과 함께 보이는가다(RequireLatestMaterial의
    // 텍스처 몫). info는 Ready다. 오류: 읽거나 올리는 중이거나 아직 덜 올라왔으면 NotReady, 실패한
    // 텍스처나 읽지 못하는 칸이 있으면 DependencyFailed. 큰 mip만 읽지 못한 텍스처는 missingMips를
    // 따른다.
    Result<void> CheckMaterialTextures(const MaterialRenderInfo& info,
                                       MissingMips missingMips) const noexcept;
    // JudgeHeldMaterial의 텍스처 몫이다. 모든 mip이 올라오는 중인 텍스처가 있으면 거짓이다. 읽지
    // 못한 텍스처나 큰 mip이 있으면 lacksTexture를 참으로 한다(없으면 그대로 둔다). info는 Ready다.
    bool JudgeHeldTextures(const MaterialRenderInfo& info, bool& lacksTexture) const noexcept;
    // material의 sparse volume texture 가운데 실패했거나 요청이 거부된 것이 있는가다.
    bool LacksSparseVolume(const SceneMaterialRef& material, const Shared& shared,
                           const MaterialRenderInfo& info) const noexcept;
    // asset과 asset을 부모로 쓰는 런타임 머티리얼을 다시 보내게 표시한다. listsStale이면
    // profile·SVT 목록도 새로 잡는다. 쓰는 머티리얼이 있었으면 참이다.
    bool MarkMaterialRefreshed(AssetId asset, bool listsStale) noexcept;
    // RequireFullTextures의 요구를 하나씩 늙히고 오래된 것을 놓는다. all이면 모두 놓는다.
    void ReleaseFullTextures(bool all) noexcept;
    // 새 판 머티리얼을 셰이더 묶음 판정으로 가른다(MaterialNextJudge).
    static MaterialNextVerdict JudgeNext(void* context, AssetId material,
                                         const MaterialRenderInfo& next) noexcept;
    // 렌더러에 있는 SVT에 새 id를 주고 옛 id의 제거를 건다. 그 SVT를 쓰는 머티리얼은 다시 보낸다.
    void RenewSparseVolumeTextureId(AssetId svt) noexcept;
    // 교체를 기다리는 머티리얼이 있는가다(렌더러가 아직 옛 판을 쓴다).
    bool HasPendingReplaces() const noexcept;
    // 텍스처가 새 판이 되어 교체를 기다리는 라이트맵 atlas가 있는가다.
    bool HasPendingAtlasReplaces() const noexcept;
    // 이번 BuildFrame의 추가·교체·값 교체 마커를 지운다(추가를 실은 월드 packet이 없는 프레임 —
    // Commit(true)가 보내지 않은 추가를 added로 만들지 않게).
    void ClearInFlight() noexcept;

    Allocator& allocator_;
    RenderSceneResources& resources_;
    render::RenderLane& lane_;
    Array<RenderSceneSubsystem*> worlds_;
    HashMap<RenderMeshKey, Shared, RenderMeshKeyHash> meshes_;
    RuntimeMaterialRenderCache runtimeMaterials_;
    HashMap<SceneMaterialRef, Shared> materials_;
    // 실행 중 만든 메시다(기록이 메시를 쥐므로 주소가 다시 쓰이지 않는다).
    HashMap<const SceneMesh*, SharedPtr<SceneMeshRecord>, AddressHash> sceneMeshes_;
    // 텍스처 사용자 수다(Shared::users만 쓴다).
    HashMap<AssetId, Shared, AssetIdHash> textures_;
    // RequireFullTextures가 UseTexture로 잡은 텍스처와, 마지막 요구 뒤의 BuildFrame 수다.
    struct FullTextureHold {
        AssetId texture;
        uint32 idleBuilds = 0;
    };
    Array<FullTextureHold> fullTextureHolds_;
    SubsurfaceProfileTable subsurfaceProfiles_;
    ToonProfileTable toonProfiles_;
    SpecularProfileTable specularProfiles_;
    HashMap<AssetId, Shared, AssetIdHash> sparseVolumeTextures_;
    HashMap<RenderLightmapAtlasKey, Shared, RenderLightmapAtlasKeyHash> lightmapAtlases_;
    // 머티리얼 → 사용자를 잡은 profile 목록이다.
    HashMap<SceneMaterialRef, MaterialProfiles> materialProfiles_;
    // 머티리얼 → 사용자를 잡은 SVT 목록이다(SVT 테이블 순, null이면 없는 칸).
    HashMap<SceneMaterialRef, Array<AssetId>> materialSparseVolumes_;
    // 런타임 머티리얼마다 렌더러가 받은 profile·SVT id다(하나라도 있을 때만).
    HashMap<SceneMaterialRef, MaterialIdRecord> sentMaterialIds_;
    SlotPool meshSlots_;
    SlotPool materialSlots_;
    SlotPool subsurfaceProfileSlots_;
    SlotPool toonProfileSlots_;
    SlotPool specularProfileSlots_;
    SlotPool sparseVolumeTextureSlots_;
    SlotPool lightmapAtlasSlots_;
    uint64 lightmapAtlasRevision_ = 0;
    // id는 lightmapAtlasSlots_에서 받는다.
    Array<LaneLightmapAtlas> laneAtlases_;
    SlotPool volumeLightmapSlots_;
    Array<Retiring> releases_;
    // 용량은 늘 살아 있는 볼륨 수를 더 담는다(RetireVolumeLightmap이 실패하지 않는다).
    Array<VolumeRelease> volumeReleases_;
    uint32 liveVolumeLightmaps_ = 0;
    // TextureViewpoints가 준 목록과, 만들지 못한 것을 이미 알렸는지다.
    Array<streaming::StreamingViewpoint> textureViewpoints_;
    bool textureViewpointFailureReported_ = false;
    Array<render::RenderSceneId> removedScenes_;
    // 렌더 lane이 World마다 답을 적는 자리다. 보낸 packet이 가리키므로 연결이 사라질 때 놓고,
    // 떠난 World의 자리(world가 null)는 다음 World가 쓴다.
    struct WorldReports {
        render::RenderPolyteReport polyte;
        render::RenderIdleMovableReport idleMovables;
    };
    struct WorldReportSlot {
        const RenderSceneSubsystem* world = nullptr;
        UniquePtr<WorldReports> reports;
    };
    Result<void> AttachReports(const RenderSceneSubsystem& world) noexcept;
    void DetachReports(const RenderSceneSubsystem& world) noexcept;
    WorldReports* FindReports(const RenderSceneSubsystem& world) const noexcept;
    Array<WorldReportSlot> worldReports_;
    // PublishRefreshed가 다시 쓰는 목록이다.
    RenderResourceSwap swap_;
    // NoteSettledTextures가 마지막으로 본 RenderSceneResources::SettledTextureRevision이다.
    uint64 seenSettledTextures_ = 0;
    // DeliverResults가 본, lane이 메모리 부족으로 버린 통지 수다.
    uint64 noticesDropped_ = 0;
    // 이번 PublishRefreshed에서 셰이더 묶음을 기다리느라 미룬 새 판이 있다.
    bool nextWaitsForShaders_ = false;
    // 이번 BuildFrame에 실은 사라진 장면 수다(Commit(true)가 앞에서 그만큼 지운다).
    usize removedScenesInFlight_ = 0;
    uint32 nextSceneIndex_ = 1;
    bool started_ = false;
    // Stop을 불렀다(기본 머티리얼 사용자를 이미 놓았다).
    bool stopping_ = false;
    // 자원을 모두 놓았다(Shutdown).
    bool released_ = false;
    bool defaultFatalReported_ = false;
    bool shaderFatalReported_ = false;
    const render::EngineShaderHost* shaderHost_ = nullptr;
    bool buildOpen_ = false;
    // 렌더러에 다 전한 내용 번호와, 이번 BuildFrame이 전하는 번호다. 갱신을 싣지 않은
    // BuildFrame(관리용 packet)이면 contentEpochCarried_가 거짓이다.
    uint64 contentEpochSent_ = 0;
    uint64 contentEpochInFlight_ = 0;
    bool contentEpochCarried_ = false;
    bool highQualityLightmaps_ = true;
    render::RenderVirtualTextureTileSettings virtualTextureTiles_;
    uint64 virtualTextureTilesRevision_ = 0;
    bool staticLighting_ = true;
    uint32 notReadyFrames_ = 0;
    bool notReadyReported_ = false;
};

} // namespace rocks
