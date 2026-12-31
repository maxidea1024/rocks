#pragma once

#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorFramework/Rendering/ShellSceneContent.h>
#include <EditorFramework/Rendering/ShellSceneTestFrame.h>

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/RenderNotices.h>
#include <Renderer/LaneSceneRenderer.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks {

class MaterialRenderCache;
struct MaterialDraftDefault;
class RenderSceneCaches;
class RenderSceneConnection;
class TextureRenderCache;

} // namespace rocks

namespace rocks::graphics {

class Device;

} // namespace rocks::graphics

namespace rocks::ui {

class LaneUiRenderer;

} // namespace rocks::ui

namespace rocks::render {

class SceneLaneRenderer;

} // namespace rocks::render

namespace rocks::editor {

// 시험 장면 id의 세션 칸이다(37.10절 2 — 렌더 장면 연결이 주는 세션과 겹치지 않는다).
inline constexpr uint64 ShellSceneTestSession = NumericLimits<uint64>::Max();

// 셸 장면 렌더 서비스다(Docs/Design/RocksStrata 37장 STD191·STD199·STD202, 37.10절 2). 셸 렌더
// lane의 장면 렌더러로 장면 프레임을 보내고, viewport가 그릴 렌더 타깃(UI 렌더 타깃 — UI가 같은
// id를 이미지로 그린다)을 만든다. 프레임은 창 집합의 그리기 앞 갱신(UiToolkit 33.22절)에서
// Frame()이 보낸다 — UI 프레임보다 먼저 lane에 가므로 UI는 이번 프레임 장면을 그린다. 렌더 장면
// 연결(37.13절 1 — 셸 재료가 AttachConnection으로 붙인다)이 있으면 편집 World의 packet을 만들어
// 등록부 view로 그리고, 시험 입구(SubmitTestFrame)의 장면을 함께 싣는다.
//
// 사용 예(viewport — 셸 스레드):
//   auto target = scenes.CreateRenderTarget(width, height);
//   ...배치 크기가 바뀌면 scenes.ResizeRenderTarget(target.Value(), w, h);
//   ...view를 채울 때마다 scenes.RenderTargetHandle(target.Value())를 다시 읽는다(STD200)
//   scenes.ReleaseRenderTarget(target.Value());   // 패널을 닫을 때(view 토큰을 놓은 뒤)
//
// 스레드: 셸 스레드(창 집합 Step을 부르는 게임 lane) 전용이다. 수명: lane·장면 렌더러·UI 렌더러는
// 이 객체보다 오래 산다. 셸은 패널·레벨·Tryout보다 먼저 만들고 나중에, lane Shutdown 전에 부순다
// (STD201). 프레임 함수(Frame) 밖에서만 자원을 놓는다.
class ROCKS_EDITORFRAMEWORK_API ShellSceneRendering {
public:
    // Advance가 먼저 부르는 에셋 갱신이다(SetAssetUpdate).
    using AssetUpdate = Delegate<void()>;
    // 장면의 에셋이 저장된 내용과 맞는지 답한다(SetAssetUpdate).
    using ContentQuery = Delegate<ShellSceneContent()>;

    // device는 lane의 장치다(재료의 텍스처 캐시가 쓴다 — Device()).
    ShellSceneRendering(Allocator& allocator, render::RenderLane& lane, graphics::Device& device,
                        render::SceneLaneRenderer& laneRenderer, ui::LaneUiRenderer& ui) noexcept;
    // 남은 렌더 타깃은 수를 Warning 한 줄로 남기고 놓는다. 연결이 아직 붙어 있으면 Error다(재료가
    // 먼저 떼야 한다 — STD201).
    ~ShellSceneRendering() noexcept;

    ShellSceneRendering(const ShellSceneRendering&) = delete;
    ShellSceneRendering& operator=(const ShellSceneRendering&) = delete;

    // viewport 렌더 타깃(UI 렌더 타깃, Rgba8Srgb·샘플 Image — 장면 표시 형식 RGBA8 sRGB)을 만든다.
    // 크기는 물리 픽셀이다(STD198). 오류: 크기 0 InvalidArgument, UI 렌더러 CreateTexture의 오류.
    Result<ui::UiTextureId> CreateRenderTarget(uint32 width, uint32 height) noexcept;

    // 크기를 바꾼다(id는 그대로, 렌더 handle은 새것 — 이미 보낸 프레임은 옛 handle을 쓴다). 오류:
    // 이 서비스가 만들지 않은 id·크기 0 InvalidArgument, UI 렌더러 ResizeRenderTarget의 오류.
    Result<void> ResizeRenderTarget(ui::UiTextureId target, uint32 width, uint32 height) noexcept;

    // 렌더 타깃을 놓는다(모르는 id는 무동작). 그 id를 그리던 UI 프레임은 lane 규칙대로 GPU 완료
    // 뒤 회수된다.
    void ReleaseRenderTarget(ui::UiTextureId target) noexcept;

    // 렌더 타깃의 지금 크기(물리 픽셀)다. 모르는 id·읽기 실패는 0 크기다(self-test 캡처 판정).
    IntVec2 RenderTargetSize(ui::UiTextureId target) const noexcept;

    // 렌더 타깃의 지금 렌더 handle이다(view 출력 대상 — ResizeRenderTarget 뒤 바뀐다). 모르는 id는
    // 빈 handle이다.
    render::RenderHandle RenderTargetHandle(ui::UiTextureId target) const noexcept;

    // 받아들여진 장면 프레임이 이 타깃을 그렸다(view 공급자가 그려졌다는 통지에서 부른다 — Docs/
    // Design/UiToolkit 41.18절). UI 렌더러에 내용 바뀜을 알려, 그 타깃을 그리는 창이 그리기 목록이
    // 같아도 다음 프레임에 다시 제출하게 한다. 이 서비스가 만들지 않은 id는 무동작이다.
    void NoteTargetDrawn(ui::UiTextureId target) noexcept;

    // 장치에 올라간 텍스처를 UI 텍스처 id로 잇는다(LaneUiRenderer::RegisterExternalTexture와 같은
    // 규칙·오류). 화소를 복사하지 않는다. 주인은 handle을 놓기 전에 ReleaseSharedTexture를 부른다.
    Result<ui::UiTextureId> ShareTexture(render::RenderHandle handle, uint32 width,
                                         uint32 height) noexcept;
    void ReleaseSharedTexture(ui::UiTextureId texture) noexcept;

    usize LiveRenderTargets() const noexcept {
        return targets_.Size();
    }

    // 이 서비스가 만든 렌더 타깃이다(만든 순서 — self-test가 viewport 타깃을 캡처한다). 다음
    // Create·Release 전까지 유효하다.
    Span<const ui::UiTextureId> RenderTargets() const noexcept {
        return targets_.View();
    }

    // 렌더 타깃을 읽는다(그 앞에 보낸 장면·UI 프레임이 끝난 뒤의 픽셀 — lane 마커를 기다린다,
    // 결정적). rgba는 위에서 아래로 width × height × 4 byte다. viewport 화면 찍기와 self-test가
    // 쓴다. 오류: 이 서비스가 만들지 않은 id InvalidArgument, UI 렌더러
    // RequestCapture·WaitCapture·TakeCapture의 오류.
    Result<void> CaptureRenderTarget(ui::UiTextureId target, Array<uint8>& rgba) noexcept;

    // 장면 프레임을 보낸다(그리기 앞 갱신 — UiWindowSet::SetPreDrawUpdate, 37.13절 4). lane 통지를
    // 늘 거두고(셸에서 거두는 곳은 여기 하나 — 연결이 없으면 버린다) 연결이 있으면 캐시에 나눠
    // 캐시·연결을 올린 뒤, 연결 World·시험 일이 없으면 프레임 slot을 잡지 않는다(STD202 — GPU
    // 완료를 기다리지 않는다). 받아들여진 프레임은 view 공급자에 장면 바뀜·그려짐을 알린다. 연결
    // packet 만들기가 실패하면 그 변경은 다음 프레임에 다시 싣고 대기한 시험 일만 보낸다. 프레임
    // 실패는 원인 Error 뒤 그 프레임을 버린다(대기한 시험 프레임도 버린다). 같은 오류가 이어지면
    // 처음 한 번만 남긴다.
    void Frame() noexcept;
    // World 프레임을 갱신하기 직전에 프레임마다 부른다(37.19절 STD377 — view 공급자에게 알린다).
    void BeginWorldFrame() noexcept;

    // Advance가 부를 에셋 갱신과 Content가 물을 곳을 건다(빈 delegate면 뗀다). 갱신은 프레임
    // 갱신이 하는 것과 같은 일이다: 저장으로 바뀐 에셋을 알리고, 에셋 소스가 준비한 것을 거두고,
    // AssetManager를 한 번 돌린다. 소유자가 자기 수명 안에 뗀다.
    void SetAssetUpdate(AssetUpdate update, ContentQuery content) noexcept;

    // 장면의 에셋이 저장된 내용과 맞는가다. 묻는 곳을 걸지 않았으면 Current다(에셋이 바뀌지 않는
    // 명령).
    ShellSceneContent Content() const noexcept;

    // 프레임 루프 밖에서 장면을 한 걸음 진행한다(Docs/Design/RocksStrata 55.3.1절). 그리기의 결과를
    // 기다리는 쪽(저장 직전의 지형 grass map, 창 없는 명령)이 결과가 올 때까지 되풀이해 부른다.
    // 에셋을 갱신하고, view 없는 장면 프레임을 보내 GPU가 끝낼 때까지 기다리고, 도착한 통지를
    // 나눈다. 셰이더를 기다리는 동안에는 빈 프레임이라도 보내 렌더 lane이 컴파일이 끝난 셰이더를
    // 채택하게 한다. 아직 읽거나 컴파일하는 것이 있으면 1 ms를 쉰다. 창의 배치와 입력은 돌지 않고,
    // viewport picking의 답과 대기한 시험 프레임은 다음 Frame()까지 그대로 둔다. 연결이 없으면
    // 무동작이다.
    //
    // World의 변경은 부르기 전에 World::UpdateEditorFrame(0)으로 처리해 둔다. World Tick이나 hook
    // 안에서 부르지 않는다. Frame이나 Advance 안에서 다시 부르면 Error 뒤 무동작이다.
    //
    // 사용 예:
    //   while (!done) {
    //       (void)world.UpdateEditorFrame(0.0);
    //       scenes.Advance();
    //       done = TakeResults();
    //   }
    void Advance() noexcept;

    // 붙은 연결을 멈추고(RenderSceneConnection::Stop) 남은 일(사라진 World의 장면 제거·기본
    // 머티리얼까지 모든 자원 제거)을 보낸 뒤 렌더 lane이 끝낼 때까지 기다린다(37.13절 5). 재료가
    // 떼기 전에 부른다 — 렌더러는 쿠킹 머티리얼 데이터를 빌려 쓰므로 기다리지 않고 놓으면 lane이
    // 해제된 데이터를 읽는다. 연결이 없으면 무동작이다. 실패와 남은 자원은 Error다.
    void StopConnection() noexcept;

    // 시험 프레임을 다음 Frame()에 보낸다(self-test 전용 입구 — 37.10절 2). 시험 장면 하나·view
    // 하나로 target 전체에 그린다. 오류: 이 서비스가 만들지 않은 target InvalidArgument, 이미
    // 대기 중 Busy.
    Result<void> SubmitTestFrame(const ShellSceneTestFrame& frame) noexcept;

    // 다음 Frame()이 시험 장면을 렌더러에서 뺀다. 대기한 시험 프레임은 보내지 않는다. 시험 장면이
    // 렌더러에 들어간 적이 없으면 뺄 것이 없다(무동작).
    void RemoveTestScene() noexcept;

    // 보낸 장면 프레임 수다.
    uint64 FramesSubmitted() const noexcept {
        return framesSubmitted_;
    }

    // 마지막으로 보낸 장면 프레임에 실은 편집 단순 요소 선 수다(37.14절 7 — self-test·진단).
    uint64 LastEditorElementLines() const noexcept {
        return lastEditorElementLines_;
    }

    // 같은 프레임의 편집 단순 요소 삼각형 수다(42.8절 gizmo — self-test·진단).
    uint64 LastEditorElementTriangles() const noexcept {
        return lastEditorElementTriangles_;
    }

    // 보낸 장면 프레임에 실은 편집 picking 요청 수의 누계다(42.9절 3 — self-test·진단).
    uint64 EditorPicksSubmitted() const noexcept {
        return editorPicksSubmitted_;
    }

    // view 공급자에 넘긴 picking 결과 수의 누계다(42.9절 3 — self-test의 결과 도착 gate).
    uint64 EditorPickResultsDelivered() const noexcept {
        return editorPickResultsDelivered_;
    }

    // view 등록부다(37.12절 2 — viewport 패널이 World에 공급자를 건다).
    SceneViewRegistry& Views() noexcept {
        return views_;
    }

    const SceneViewRegistry& Views() const noexcept {
        return views_;
    }

    // 렌더 장면 연결과 그 자원 캐시를 붙인다(37.13절 1 — 셸 재료가 Start 끝에, 셋 함께). 모두
    // null이면 뗀다(재료 소멸 첫 단계). 붙인 동안 셋은 이 객체에 등록된 채 산다. 하나만 null이면
    // 계약 위반이라 Error 뒤 뗀다.
    //
    // 사용 예(재료):
    //   scenes.AttachConnection(connection.Get(), caches.Get(), textures.Get());
    //   ...
    //   scenes.AttachConnection(nullptr, nullptr, nullptr);   // 소멸 — 연결보다 먼저
    void AttachConnection(RenderSceneConnection* connection, RenderSceneCaches* caches,
                          TextureRenderCache* textures) noexcept;

    // 붙은 렌더 장면 연결이다(없으면 null — self-test가 World 수를 본다).
    RenderSceneConnection* SceneConnection() const noexcept {
        return connection_;
    }

    // 렌더 장면 연결이 있는가다(STD193 — 없으면 viewport가 안내 글을 그린다).
    bool IsSceneConnected() const noexcept {
        return connection_ != nullptr;
    }

    // 장면을 그릴 수 있는가다: 연결이 있고, 렌더 장치를 잃지 않았고, 엔진 기본 머티리얼의 셰이더를
    // 만들 수 있다(만들지 못하면 연결은 프레임을 내지 않는다). 아직 컴파일하는 중이면 참이다.
    bool CanRender() const noexcept;

    // 붙은 텍스처 캐시다(없으면 null — 텍스처 미리보기가 장면과 GPU 텍스처를 나눠 쓴다,
    // Docs/Design/TextureEditor.ko.md 7.2절).
    TextureRenderCache* Textures() const noexcept {
        return textures_;
    }

    // 붙은 머티리얼 캐시다(없으면 null — 머티리얼 미리보기가 그 머티리얼의 준비·실패를 읽는다,
    // Docs/Design/MaterialEditor 6.3절 4).
    const MaterialRenderCache* Materials() const noexcept;

    // material을 장면 없이 쓴다고 캐시에 알린다(MaterialRenderCache::Acquire). UI 머티리얼
    // 미리보기가 레벨과 같은 판을 얻는다. 오류: 연결이 없음 NotReady, 캐시의 오류.
    //
    // 사용 예:
    //   (void)scenes.AcquireMaterial(id);
    //   MaterialRenderInfo info;
    //   if (scenes.Materials()->Find(id, info) && info.desc != nullptr) { ... }
    //   scenes.ReleaseMaterial(id);
    Result<void> AcquireMaterial(AssetId material) noexcept;
    // 사용을 그친다. 연결이 이미 없으면(셸 종료) 무동작이다.
    void ReleaseMaterial(AssetId material) noexcept;
    // owner(머티리얼이나 함수)의 아직 적용하지 않은 수 기본값을 모든 장면과 미리보기에 보인다
    // (MaterialRenderCache::SetDraftDefaults). 오류: 연결이 없음 NotReady, 캐시의 오류.
    Result<void> SetDraftDefaults(AssetId owner, Span<const MaterialDraftDefault> drafts) noexcept;
    // 값을 더 주지 않는다(MaterialRenderCache::ReleaseDraftDefaults). 연결이 이미 없으면
    // 무동작이다.
    void ReleaseDraftDefaults(AssetId owner) noexcept;

    // 장면이 쓰는 메시·머티리얼·텍스처의 로드나 업로드, 머티리얼 셰이더 컴파일이 남았는가다(연결이
    // 없으면 거짓). 컴파일이 실패한 머티리얼은 기다리지 않는다.
    // self-test가 다 갖춘 그림을 기다리는 gate다.
    bool IsContentLoading() const noexcept;

    // 로드가 끝난 뒤 텍스처의 큰 mip을 기다릴 때 쓴다(Docs/Design/TextureStreaming 5.7.7절). 연결이
    // 없으면 0과 참이다.
    // - SettlingTextures: 새로 쓰기 시작한 뒤 아직 다 올라오지 않은 텍스처의 수다. 장면이 움직여도
    //   0이 된다.
    // - AreTexturesSettled: 지금 카메라에 필요한 mip과 뷰포트 아이콘의 텍스처가 모두 올라왔는가다.
    //   어느 뷰포트든 움직이는 것이 있으면 끝내 참이 되지 않을 수 있으므로 상한을 둔다.
    uint32 SettlingTextures() const noexcept;
    bool AreTexturesSettled() const noexcept;

    // 셸 UI 렌더러다(재료가 쿠킹 텍스처와 머티리얼을 UI에 잇는다).
    ui::LaneUiRenderer& UiRenderer() const noexcept {
        return ui_;
    }

    // Realtime이 꺼진 view를 그린 프레임의 답을 기다리는가다. 가상 텍스처가 자리 잡지 않았으면 그
    // 답이 view를 한 번 더 그리게 한다(Docs/Design/VirtualTexture 4.6절). 참인 동안 셸은 오래 쉬지
    // 않는다.
    bool IsWaitingForViews() const noexcept {
        return scenes_.IsWaitingForViews();
    }

    // Advance를 되풀이하면 끝나는 일의 남은 수다: 연결의 준비, 로드와 업로드, 셰이더를 기다리는
    // 머티리얼, 저장한 새 내용 읽기. 0이면 장면은 지금 내용을 그대로 그린다. 수가 바뀌면 일이
    // 나아가는 것이다.
    uint64 PendingContentCount() const noexcept;

    // 셸 렌더 lane과 그 장치다(재료가 캐시·연결을 만든다).
    render::RenderLane& Lane() const noexcept {
        return lane_;
    }

    graphics::Device& Device() noexcept {
        return device_;
    }

private:
    bool IsOwnTarget(ui::UiTextureId target) const noexcept;
    // lane 통지를 모두 notices_로 거둔다(실패는 같은 오류가 이어지면 한 번 Error). picking의 답은
    // heldPicks_로 옮긴다.
    void TakeNotices() noexcept;
    // 거둔 통지를 캐시에 나누고 텍스처 캐시 → 장면 캐시 → 연결 순으로 올린다(연결이 없으면
    // 무동작).
    void UpdateConnection() noexcept;
    // 방금 만든 packet에서 텍스처 기다림이 끝났거나 텍스처의 내용만 바뀐 장면을 다시 그리게 한다.
    // 미룬 첫 반사 캡처와 sky 캡처와, 굽는 중에 나아지는 라이트맵이 Realtime을 끈 viewport에도
    // 나온다 (Docs/Design/TextureStreaming 5.7.7절, Ignis 14.20.8절).
    void RedrawChangedTextures() noexcept;
    // 이번 프레임에 연결 packet을 만들 일이 있는가다(World가 있거나 남은 제거·놓기가 있다 — 준비된
    // 연결만).
    bool HasConnectionWork() const noexcept;
    // 연결 일·시험 일을 한 프레임으로 보내고 결과를 남긴다(Frame·StopConnection·Advance 공통).
    // withViews가 거짓이면 등록부의 view를 싣지 않는다. adoption이 참이면 실을 것이 없어도 보낸다:
    // 렌더 lane은 프레임을 그리기 전에만 컴파일이 끝난 셰이더 묶음을 채택하기 때문이다.
    void SendFrame(bool withViews) noexcept;
    Result<void> SubmitPending(bool connectionWork, bool withViews, bool adoption) noexcept;
    // 연결이나 머티리얼이 렌더 lane의 셰이더 묶음 채택을 기다리는가다.
    bool IsWaitingForShaders() const noexcept;
    // 연결 packet 만들기 오류를 남긴다(같은 오류가 이어지면 처음 한 번).
    void ReportConnectionError(ErrorCode error) noexcept;
    // 시험 packet을 arena에 만든다(packets 뒤에 붙인다).
    Result<Span<const render::RendererFramePacket>>
    AppendTestPacket(FrameArena& arena, Span<const render::RendererFramePacket> packets) noexcept;
    // packet의 editorView view마다 공급자의 편집 단순 요소를 물어 그 packet의 simpleElements 끝에
    // Editor 수집 집합으로 더한 packet 목록을 arena에 만든다(37.14절 2 STD222 — 낸 선이 없으면
    // packets 그대로). 공급자 오류는 그 view만 빼고 Warning 한 번이다. 오류: arena 할당 실패.
    Result<Span<const render::RendererFramePacket>>
    AppendViewElements(FrameArena& arena, Span<const render::RendererFramePacket> packets) noexcept;
    // packet의 editorView view마다 공급자의 picking 요청을 물어 그 packet의 editorPicks로 건 packet
    // 목록을 arena에 만든다(42.9절 3 — 요청이 없으면 packets 그대로). 요청을 실은 장면에는
    // frameNumber(lane 프레임 번호)를 알려 편집 요소 표를 남긴다(실패하면 Warning 한 번 — 그
    // 결과의 편집 요소는 빈 곳이다). 공급자 오류는 그 view만 빼고 Warning 한 번이다. 오류: arena
    // 할당 실패.
    Result<Span<const render::RendererFramePacket>>
    AppendViewPicks(FrameArena& arena, Span<const render::RendererFramePacket> packets,
                    uint64 frameNumber) noexcept;
    // 거둔 picking 답(heldPicks_)을 꺼내 풀어 view 공급자에 넘긴다(42.9절 3 — 통지 순서에 기대지
    // 않는다). 꺼내기·풀기 실패는 그 결과를 잃고 Warning 한 번이며 공급자에 잃음을 알린다.
    void DeliverPickResults() noexcept;
    // picking 답 하나를 잃었다고 공급자에 알린다(같은 오류가 이어지면 Warning은 한 번).
    void LosePickResult(ErrorCode error) noexcept;
    // 받아들여진 프레임 뒤 공급자에 그려짐·장면 바뀜을 알린다.
    void NotifyAccepted(Span<const render::RendererFramePacket> packets) noexcept;
    // view 등록부의 레벨 내용 로드 질의다(37.16절 STD236 — user는 이 서비스). 연결이 없으면
    // 로드 없음이다.
    static bool ContentLoading(void* user) noexcept;

    render::RenderLane& lane_;
    graphics::Device& device_;
    render::LaneSceneRenderer scenes_;
    ui::LaneUiRenderer& ui_;
    RenderSceneConnection* connection_ = nullptr;
    RenderSceneCaches* caches_ = nullptr;
    TextureRenderCache* textures_ = nullptr;
    // lane 통지를 거두는 칸이다(프레임마다 비우고 다시 쓴다).
    Array<render::RenderNotice> notices_;
    // 거뒀지만 아직 공급자에 넘기지 않은 picking readback 통지다(ReadbackReady·
    // EditorPickReadbackTag). Advance가 거둔 것은 다음 Frame이 넘긴다.
    Array<render::RenderNotice> heldPicks_;
    AssetUpdate assetUpdate_;
    ContentQuery contentQuery_;
    // Frame이나 Advance가 도는 중이다.
    bool inFrame_ = false;
    // 마지막으로 받아들여진 연결 프레임의 World 수다(0이 되는 프레임 — 장면 제거 — 를 한 번 더
    // 보낸다).
    uint32 committedWorlds_ = 0;
    // 마지막으로 남긴 오류다(같은 오류가 이어지면 다시 남기지 않는다 — 성공하면 지운다). 통지
    // 거두기·연결 packet 만들기·프레임 보내기·끝나기를 기다리기가 따로 센다.
    ErrorCode reportedNoticeError_ = ErrorCode::None;
    ErrorCode reportedConnectionError_ = ErrorCode::None;
    ErrorCode reportedFrameError_ = ErrorCode::None;
    ErrorCode reportedIdleError_ = ErrorCode::None;
    // 이 서비스가 만든 렌더 타깃이다(만든 순서).
    Array<ui::UiTextureId> targets_;
    SceneViewRegistry views_;
    // view 하나의 편집 단순 요소를 받는 칸이다(view마다 비우고 다시 쓴다).
    SceneViewElements viewElements_;
    // 가상 텍스처가 자리 잡지 않아 다시 그릴 view를 받는 칸이다(프레임마다 비우고 다시 쓴다).
    Array<render::ViewId> unsettledViews_;
    // 이번에 만든 프레임의 편집 단순 요소 선 수(보내면 lastEditorElementLines_로 옮긴다)다.
    uint64 pendingEditorElementLines_ = 0;
    uint64 lastEditorElementLines_ = 0;
    // 같은 셈의 편집 단순 요소 삼각형 수다(42.8절 gizmo).
    uint64 pendingEditorElementTriangles_ = 0;
    uint64 lastEditorElementTriangles_ = 0;
    // 공급자 편집 요소 오류를 남겼다(성공하면 지운다).
    ErrorCode reportedViewElementsError_ = ErrorCode::None;
    // view 하나의 picking 요청을 받는 칸이다(view마다 비우고 다시 쓴다 — 42.9절 3).
    Array<render::EditorPickRequest> viewPicks_;
    // 푼 picking 결과 칸이다(결과마다 다시 쓴다).
    render::EditorPickResult pickResult_;
    // 이번에 만든 프레임의 picking 요청 수다(보내면 누계에 더한다).
    uint64 pendingEditorPicks_ = 0;
    uint64 editorPicksSubmitted_ = 0;
    uint64 editorPickResultsDelivered_ = 0;
    // 공급자 picking 요청 오류·결과 꺼내기·풀기 오류를 남겼다(성공하면 지운다).
    ErrorCode reportedViewPicksError_ = ErrorCode::None;
    ErrorCode reportedPickResultError_ = ErrorCode::None;
    // 편집 요소 표를 남기지 못한 오류다(성공하면 지운다).
    ErrorCode reportedPickFrameError_ = ErrorCode::None;
    ShellSceneTestFrame testFrame_{};
    bool testFramePending_ = false;
    bool testRemovePending_ = false;
    // 앞 프레임에 머티리얼 셰이더 묶음을 기다렸는가다(기다림이 끝난 프레임에 한 번 더 그린다).
    bool shadersWaiting_ = false;
    // 마지막으로 보낸 프레임이 채택하게 한 셰이더 라이브러리의 순번이다(37.16절 STD391).
    uint64 sentShaderRevision_ = 0;
    // 시험 장면이 렌더러에 들어가 있다(보낸 뒤·빼기 전).
    bool testSceneLive_ = false;
    uint64 framesSubmitted_ = 0;
};

} // namespace rocks::editor
