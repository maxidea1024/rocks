#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <WorldIntegration/Rendering/RenderSceneResources.h>
#include <WorldIntegration/Rendering/RenderSceneShaderReadiness.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks {

namespace render {
class EngineShaderHost;
}

class RenderSceneSubsystem;
class SceneMaterialInstance;
class SceneMaterialRecord;
class SceneMesh;
struct SceneMeshRecord;
class World;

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
//   머티리얼은 id를 지키고 materialReplaces로 내용을 바꾸고, SVT는 새 id로 추가한 뒤 옛 id를
//   지운다. 옛 판의 자원은 그것을 쓰지 않는 packet이 lane에서 끝난 뒤 놓는다.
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

    // material의 셰이더 묶음 판정이다(같은 규칙). 자원이 아직 준비되지 않은 머티리얼은 기본
    // 묶음처럼 Waiting이다. 그림에 기본 머티리얼이 대신 그려졌는지 가리는 도구(에셋 썸네일)가 쓴다.
    RenderSceneShaderReadiness ShaderReadinessOf(const AssetId& material) const noexcept;

    // 쓰이는 머티리얼 가운데 자원은 준비됐지만 셰이더 묶음을 아직 기다리는 것이 있는가다. 그동안
    // 렌더러는 그 머티리얼을 엔진 기본 머티리얼로 그린다(MaterialSystem 11.6절 MDS7). 거짓이 된 뒤
    // 만드는 프레임부터 제 모습이다. 묶음 만들기가 실패했거나 공급자가 모르는 묶음은 기다림이
    // 아니다(끝없이 참이지 않다). 자원 로드·업로드는 렌더 캐시의 상태로 본다.
    //
    // 사용 예(다 갖춘 그림을 기다리는 도구):
    //   const bool settled = !loading && !connection.IsWaitingForMaterialShaders();
    bool IsWaitingForMaterialShaders() const noexcept;

    // --- 월드(RenderSceneSubsystem이 부른다) ---
    Result<render::RenderSceneId> AddWorld(RenderSceneSubsystem& world) noexcept;
    void RemoveWorld(RenderSceneSubsystem& world) noexcept;

    // --- 전역 id(월드 프리미티브가 쓴다 — 사용자 수) ---
    // 메시는 (에셋, LOD, 종류, 판) 키마다 렌더 메시 하나다(Renderer 38.5d절 RS12d2). held는
    // mesh.version의 lease다(MeshRenderCache::Acquire).
    Result<render::RenderMeshId> UseMesh(const RenderMeshKey& mesh,
                                         const AssetLease* held = nullptr) noexcept;
    void UnuseMesh(const RenderMeshKey& mesh) noexcept;
    // material이 null이면 null id다(머티리얼 없음 — 기본 머티리얼로 대체).
    Result<render::RenderMaterialId> UseMaterial(AssetId material) noexcept;
    void UnuseMaterial(AssetId material) noexcept;
    bool FindMesh(const RenderMeshKey& mesh, MeshRenderInfo& out) const noexcept;
    // 메시·머티리얼 추가가 렌더러에 갔거나 이번 BuildFrame에 실렸는가다(인스턴스 추가 조건 — null
    // 머티리얼은 참).
    bool IsMeshSendable(const RenderMeshKey& mesh) const noexcept;
    bool IsMaterialSendable(AssetId material) const noexcept;
    // 사용자가 있는 머티리얼의 렌더 id다(없으면 null — 사용자 수는 그대로다).
    render::RenderMaterialId MaterialIdOf(AssetId material) const noexcept;

    // BuildFrame 뒤 Commit 전이다(그 사이 프리미티브·자원을 놓으면 Fatal — 계약).
    bool IsBuildOpen() const noexcept {
        return buildOpen_;
    }

    bool FindMaterial(AssetId material, MaterialRenderInfo& out) const noexcept;

    // --- 장면 동적 머티리얼(SceneMaterialInstance — Docs/Design/UiToolkit 53.11.7절 UH6e1) ---
    // instance 사용자를 하나 더하고 렌더 머티리얼 id를 준다. 첫 사용자면 부모 머티리얼의 사용자도
    // 하나 잡는다. 부모가 준비되면 다음 BuildFrame이 부모의 기술에 바꾼 값을 입혀 추가하고, 그 뒤
    // 값이 바뀌면 갱신 하나를 싣는다. 사용자가 0이 되면 인스턴스를 먼저, 부모를 나중에 지운다.
    // 부모가 Failed면 추가하지 않는다(쓰는 쪽이 부모 상태를 본다). 오류: null InvalidArgument, 부모
    // 요청 오류, id 한도 CapacityExceeded, 할당 실패.
    Result<render::RenderMaterialId>
    UseMaterialInstance(const SharedPtr<SceneMaterialInstance>& instance) noexcept;
    void UnuseMaterialInstance(const SceneMaterialInstance& instance) noexcept;
    // 인스턴스의 렌더 머티리얼 id다(잡은 사용자가 없으면 null).
    render::RenderMaterialId
    MaterialInstanceIdOf(const SceneMaterialInstance& instance) const noexcept;
    // 어느 프리미티브가 인스턴스를 쓰는가다. 새것이 준비되기를 기다리며 옛 모습을 그리는 것도 쓴다.
    bool IsMaterialInstanceUsed(const SceneMaterialInstance& instance) const noexcept;
    // 인스턴스 추가가 렌더러에 갔거나 이번 BuildFrame에 실렸는가다.
    bool IsMaterialInstanceSendable(const SceneMaterialInstance& instance) const noexcept;

    uint32 LiveMaterialInstances() const noexcept {
        return static_cast<uint32>(materialInstances_.Count());
    }

    // --- 실행 중 만든 메시(SceneMesh — Docs/Design/UiToolkit 53.11.7절 UH6e2) ---
    // mesh 사용자를 하나 더하고 렌더 메시 id를 준다. 첫 사용자면 버퍼를 올린다. 다음 BuildFrame이
    // 추가를 싣는다(기다리는 자원이 없다). 다음 BuildFrame까지 사용자가 0이면 제거를 싣고,
    // 받아들여진 뒤 lane 마커가 도달하면 버퍼를 놓는다. 그 전에 다시 잡으면 id와 버퍼가 그대로다.
    // 오류: null InvalidArgument, id 한도 CapacityExceeded, lane·할당 실패.
    Result<render::RenderMeshId> UseSceneMesh(const SharedPtr<SceneMesh>& mesh) noexcept;
    void UnuseSceneMesh(const SceneMesh& mesh) noexcept;
    // 메시 추가가 렌더러에 갔거나 이번 BuildFrame에 실렸는가다.
    bool IsSceneMeshSendable(const SceneMesh& mesh) const noexcept;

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
    // --- 삽입 텍스처(지형 heightmap·weightmap — Renderer 45.2.1절 TNR1, 에셋이 아니다) ---
    // 렌더 lane에 텍스처를 만든다(pixels는 TextureDesc 초기 픽셀 배치 — 복사한다). 돌려준 handle은
    // 생성 전에도 쓸 수 있다(렌더러가 Pending 동안 대체 텍스처로 그린다). 오류: 픽셀 byte 수가
    // TextureDataBytes와 다름 InvalidArgument, 할당·lane 오류.
    Result<render::RenderHandle> CreateLaneTexture(const graphics::TextureDesc& desc,
                                                   Span<const uint8> pixels) noexcept;
    // 사각형 하나를 올린다(RenderLane::UpdateTextureRegion — 꽉 찬 행 pixels를 복사한다). 오류:
    // 할당·lane 오류(사각형 검사는 장치가 한다 — 잘못된 사각형은 lane이 버린다).
    Result<void> UpdateLaneTextureRegion(render::RenderHandle texture, uint32 mipLevel,
                                         const graphics::TextureRegion2D& region,
                                         uint64 sourceRowPitch, Span<const uint8> pixels) noexcept;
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
    // 모든 월드의 packet을 arena에 만든다(쌓인 변경을 싣는다 — Commit 전까지 지우지 않는다).
    // 오류: arena 할당 실패, 월드 변경 만들기 오류.
    Result<void> BuildFrame(FrameArena& arena, RenderSceneViewSource views, void* user,
                            RenderSceneFrame& out) noexcept;
    // 마지막 BuildFrame의 packet이 받아들여졌는지다. 참이면 실은 변경을 지우고 Release 대기 항목에
    // lane 마커를 단다.
    void Commit(bool accepted) noexcept;

    uint32 WorldCount() const noexcept {
        return static_cast<uint32>(worlds_.Size());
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

    uint32 LiveSubsurfaceProfiles() const noexcept {
        return static_cast<uint32>(subsurfaceProfiles_.Count());
    }

    uint32 LiveToonProfiles() const noexcept {
        return static_cast<uint32>(toonProfiles_.Count());
    }

    // profile 사용자 수다(머티리얼 칸·override 수의 합 — 없으면 0).
    uint32 SubsurfaceProfileUsers(AssetId profile) const noexcept;
    uint32 ToonProfileUsers(AssetId profile) const noexcept;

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
        return static_cast<uint32>(releases_.Size());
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
        // 렌더러에 추가를 보냈다(받아들여짐).
        bool added = false;
        // 이번 BuildFrame에 추가를 실었다.
        bool addInFlight = false;
        // 머티리얼 profile 잡기 실패를 알렸다(성공하면 지운다 — 실패가 이어져도 한 번만 알린다).
        bool profileFailureReported = false;
        // 머티리얼 SVT 목록 기록 실패를 알렸다(위와 같은 규칙).
        bool sparseVolumeFailureReported = false;
        // 머티리얼 내용이 바뀌어 렌더러에 다시 보내야 한다(added일 때만 — 받아들여지면 지운다).
        bool replaceNeeded = false;
        // 이번 BuildFrame에 교체를 실었다.
        bool replaceInFlight = false;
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
            : subsurface(allocator), toon(allocator) {
        }

        ProfileUse subsurface;
        ProfileUse toon;
    };

    enum class RetiringKind : uint8 {
        Mesh,
        Material,
        // 렌더러 제거 없음 — 다음 Commit(true)의 마커 뒤 놓는다.
        Texture,
        // 놓을 자원 없음 — 렌더러 제거와 id index 재사용만이다.
        SubsurfaceProfile,
        ToonProfile,
        // 메시와 같다(렌더러 제거 → 표지 → 자원 Release).
        SparseVolumeTexture,
        // 렌더러에는 머티리얼 하나다(id 풀도 같다). 표지 뒤 파라미터 표를 놓는다.
        MaterialInstance,
        // 렌더러에는 메시 하나다(id 풀도 같다). 표지 뒤 버퍼를 놓는다.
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
        // 메시는 mesh, 나머지는 asset이다.
        AssetId asset{};
        RenderMeshKey mesh{};
        SlotHandle slot;
        RetiringKind kind = RetiringKind::Mesh;
        // Superseded가 놓을 옛 판 수다.
        RenderResourceRetired superseded{};
        // 렌더러에 제거를 실어야 한다(추가를 보냈던 것).
        bool removeNeeded = false;
        // 이번 BuildFrame에 제거를 실었다.
        bool removeInFlight = false;
        // 제거가 받아들여진 뒤의 lane 마커다(markerSet이 거짓이면 아직).
        render::LaneMarker marker;
        bool markerSet = false;
        // 자원을 이미 놓았다(목록에서 지울 항목 — lane이 멈춘 종료 경로).
        bool released = false;
        // MaterialInstance의 파라미터 표다(렌더러가 빌려 쓴다 — 항목을 지울 때까지 산다).
        SharedPtr<SceneMaterialRecord> instance;
        // SceneMesh의 버퍼와 기술이다.
        SharedPtr<SceneMeshRecord> sceneMesh;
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
    Result<void> AcquireShared(AssetId material, const AssetLease* held) noexcept;
    void ReleaseShared(const RenderMeshKey& mesh) noexcept;
    void ReleaseShared(AssetId material) noexcept;
    // 마지막 사용자를 놓을 때의 키별 일이다(머티리얼은 profile·SVT 사용자를 놓는다).
    void OnLastUnuse(const RenderMeshKey& mesh, Retiring& entry) noexcept;
    void OnLastUnuse(AssetId material, Retiring& entry) noexcept;
    void ReleaseResource(const Retiring& entry) noexcept;
    SlotPool& PoolOf(RetiringKind kind) noexcept;
    // 머티리얼의 profile 칸·override마다 사용자를 잡고 목록을 기록한다. 이미 기록이 있으면(새 판)
    // 새것을 잡은 다음 옛것을 놓고 profile 값도 새것으로 바꾼다. 원자적이다(실패하면 이번에 잡은
    // 것을 되돌린다 — 옛 기록은 그대로). 오류: id 한도, 할당 실패.
    Result<void> UseProfiles(AssetId material, const MaterialRenderInfo& info) noexcept;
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
    void UnuseProfiles(AssetId material) noexcept;
    void UnuseProfileRecord(const MaterialProfiles& record) noexcept;
    template <class Value>
    void UnuseProfileSet(ProfileTable<Value>& table, RetiringKind kind,
                         const ProfileUse& record) noexcept;
    template <class Value>
    void UnuseProfile(ProfileTable<Value>& table, RetiringKind kind, AssetId profile) noexcept;
    // 텍스처의 새 판을 받은 material의 toon 패턴을 그 profile의 보내는 값에 옮긴다(나머지 값은
    // 그대로 — 다른 머티리얼이 먼저 가져온 새 값을 옛 값으로 덮지 않는다).
    void RefreshToonPatterns(AssetId material) noexcept;
    // 머티리얼 추가 desc 복사본의 텍스처 표를 arena로 옮긴다.
    static Result<void> CopyTextures(FrameArena& arena, render::RenderMaterialDesc& desc) noexcept;
    // 기록한 profile의 연결 id 표(arena)와 override id다(기록이 null이면 비어 있다).
    template <class Id, class Value>
    Result<void> FillProfileSetIds(FrameArena& arena, const ProfileTable<Value>& table,
                                   const ProfileUse* record, Span<const Id>& ids, uint32& count,
                                   Id& override) const noexcept;
    // 머티리얼 추가 desc 복사본에 기록한 profile의 연결 id를 채운다(arena).
    Result<void> FillProfileIds(FrameArena& arena, AssetId material,
                                render::RenderMaterialDesc& desc) const noexcept;
    // 머티리얼의 SVT 표 칸마다 사용자를 잡고 목록을 기록한다(MaterialSystem 6.14절 8항). 이미
    // 기록이 있으면(새 판) 새것을 잡은 다음 옛것을 놓는다. 잡지 못한 칸은 null로 기록하고 Warning을
    // 남긴다(그 SVT 없이 그린다). 오류: 목록 할당 실패(아무 사용자도 잡지 않는다).
    Result<void> UseMaterialSparseVolumes(AssetId material,
                                          const MaterialRenderInfo& info) noexcept;
    // 기록한 목록으로 SVT 사용자를 놓고 기록을 지운다(기록이 없으면 아무것도 하지 않는다).
    void UnuseMaterialSparseVolumes(AssetId material) noexcept;
    // 기록한 SVT가 모두 정해졌는가다(렌더러에 갔거나 이번 packet에 실림, 또는 캐시 항목이 Failed).
    // 머티리얼 추가는 그 뒤에 싣는다.
    bool MaterialSparseVolumesSettled(AssetId material) const noexcept;
    // 머티리얼 추가 desc 복사본에 기록한 SVT의 연결 id를 채운다(arena — 실을 수 없는 칸은 null).
    Result<void> FillSparseVolumeIds(FrameArena& arena, AssetId material,
                                     render::RenderMaterialDesc& desc) const noexcept;
    // --- 실행 중 만든 메시(RenderSceneMeshes.cpp) ---
    // 버퍼를 만들어 올린다. 오류: lane 오류, 할당 실패.
    Result<render::RenderHandle> UploadSceneMesh(const SceneMesh& mesh) noexcept;
    // 버퍼를 회수한다. 실패는 Warning이다.
    void RetireSceneMeshBuffer(render::RenderHandle buffer) noexcept;
    // 사용자가 없는 기록을 지우고 제거를 줄 세운다(월드의 Prepare 뒤, 추가를 세기 전).
    void RetireUnusedSceneMeshes() noexcept;
    // 이번 packet에 실을 추가를 정하고 그 수를 준다.
    usize PrepareSceneMeshes() noexcept;
    void FillSceneMeshes(Span<render::RenderMeshAdd> adds) const noexcept;
    void CommitSceneMeshes(bool accepted) noexcept;
    // 남은 메시의 버퍼를 모두 회수한다(ReleaseAll).
    void ReleaseSceneMeshes() noexcept;
    // 쥐고 있는 자원을 모두 놓는다(Shutdown·소멸자, 한 번만).
    void ReleaseAll() noexcept;

    // --- 장면 동적 머티리얼의 프레임(RenderSceneMaterialInstances.cpp) ---
    // 부모가 준비된 인스턴스의 값을 맞추고, 이번 packet에 실을 추가·교체·갱신을 정해 수를 더한다.
    // 부모 머티리얼의 이번 추가가 정해진 뒤 부른다.
    void PrepareMaterialInstances(usize& adds, usize& replaces, usize& updates) noexcept;
    // 새 판으로 바뀐 부모·텍스처를 쓰는 인스턴스에 다시 보낼 표시를 남긴다(PublishRefreshed).
    void NoteMaterialInstancesRefreshed(const RenderResourceSwap& swap) noexcept;
    // parent를 쓰는 인스턴스에 부모가 바뀌었다고 알린다.
    void NoteParentChanged(AssetId parent) noexcept;
    // 새 판을 아직 싣지 못한 인스턴스가 있는가다(렌더러가 옛 판을 쓴다).
    bool HasPendingInstanceReplaces() const noexcept;
    // 사용자가 없는 기록을 지우고 제거를 줄 세운다(월드의 Prepare 뒤, 추가를 세기 전). 부모와
    // 텍스처의 사용자도 이때 놓는다.
    void RetireUnusedMaterialInstances() noexcept;
    // 정한 추가·교체·갱신을 채운다(칸 수는 PrepareMaterialInstances가 센 수다). 오류: arena 할당
    // 실패.
    Result<void> FillMaterialInstances(FrameArena& arena, Span<render::RenderMaterialAdd> adds,
                                       Span<render::RenderMaterialAdd> replaces,
                                       Span<render::RenderMaterialUpdate> updates) noexcept;
    // packet이 받아들여졌는지를 알린다. 바뀐 표가 있으면 참이다(마커를 달아야 한다).
    bool CommitMaterialInstances(bool accepted) noexcept;
    void MarkMaterialInstanceTables(const render::LaneMarker* marker) noexcept;

    // 이번 BuildFrame에 실은 SVT 추가의 소스 참조를 더한다(BuildFrame 성공 직전 — 제출 전).
    void NoteSparseVolumeTextureAddsSent() noexcept;
    // --- 새 판(Docs/Design/RocksStrata 49.4절) ---
    // 준비된 새 판을 보이는 판으로 바꾸고, 다시 보낼 머티리얼·광원·SVT에 표시를 남긴다(BuildFrame
    // 시작 — 월드 Prepare 전).
    void PublishRefreshed() noexcept;
    // 새 판 머티리얼을 셰이더 묶음 판정으로 가른다(MaterialNextJudge).
    static MaterialNextVerdict JudgeNext(void* context, AssetId material,
                                         const MaterialRenderInfo& next) noexcept;
    // 렌더러에 있는 SVT에 새 id를 주고 옛 id의 제거를 건다. 그 SVT를 쓰는 머티리얼은 다시 보낸다.
    void RenewSparseVolumeTextureId(AssetId svt) noexcept;
    // 교체를 기다리는 머티리얼이 있는가다(렌더러가 아직 옛 판을 쓴다).
    bool HasPendingReplaces() const noexcept;
    // 이번 BuildFrame의 추가·교체 마커를 지운다(추가를 실은 월드 packet이 없는 프레임 —
    // Commit(true)가 보내지 않은 추가를 added로 만들지 않게).
    void ClearInFlight() noexcept;

    Allocator& allocator_;
    RenderSceneResources& resources_;
    render::RenderLane& lane_;
    Array<RenderSceneSubsystem*> worlds_;
    HashMap<RenderMeshKey, Shared, RenderMeshKeyHash> meshes_;
    HashMap<AssetId, Shared, AssetIdHash> materials_;
    // 장면 동적 머티리얼이다(기록이 인스턴스를 쥐므로 주소가 다시 쓰이지 않는다).
    HashMap<const SceneMaterialInstance*, SharedPtr<SceneMaterialRecord>, AddressHash>
        materialInstances_;
    // 실행 중 만든 메시다(기록이 메시를 쥐므로 주소가 다시 쓰이지 않는다).
    HashMap<const SceneMesh*, SharedPtr<SceneMeshRecord>, AddressHash> sceneMeshes_;
    // 텍스처 사용자 수다(Shared::users만 쓴다).
    HashMap<AssetId, Shared, AssetIdHash> textures_;
    SubsurfaceProfileTable subsurfaceProfiles_;
    ToonProfileTable toonProfiles_;
    HashMap<AssetId, Shared, AssetIdHash> sparseVolumeTextures_;
    // 머티리얼 에셋 → 사용자를 잡은 profile 목록이다.
    HashMap<AssetId, MaterialProfiles, AssetIdHash> materialProfiles_;
    // 머티리얼 에셋 → 사용자를 잡은 SVT 목록이다(SVT 표 순, null이면 없는 칸).
    HashMap<AssetId, Array<AssetId>, AssetIdHash> materialSparseVolumes_;
    SlotPool meshSlots_;
    SlotPool materialSlots_;
    SlotPool subsurfaceProfileSlots_;
    SlotPool toonProfileSlots_;
    SlotPool sparseVolumeTextureSlots_;
    Array<Retiring> releases_;
    Array<render::RenderSceneId> removedScenes_;
    // PublishRefreshed가 다시 쓰는 목록이다.
    RenderResourceSwap swap_;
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
    uint32 notReadyFrames_ = 0;
    bool notReadyReported_ = false;
};

} // namespace rocks
