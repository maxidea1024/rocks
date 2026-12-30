#pragma once

#include <EditorFramework/Rendering/SceneViewProvider.h>
#include <EditorFramework/Rendering/SceneViewRegistration.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks {

class RenderSceneSubsystem;
class World;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

class ScenePostProcessState;

// 셸 장면 view 등록부다(Docs/Design/RocksStrata 37장 37.12절 2 — STD192·STD200). viewport 패널이
// World에 view 공급자를 걸고(Add — 토큰), 장면 프레임이 World마다 등록 순으로 view를 채운다
// (FillViews — 렌더 장면 연결 BuildFrame의 view 함수 ViewSource). 프레임이 받아들여지면 채운
// 공급자에 알린다(NotifyDrawn), 거부·건너뜀이면 목록만 비운다(DiscardFrame).
//
// - view id는 등록 슬롯 handle이다. 빈 슬롯을 다시 쓰면 generation이 오른다(새 viewport가 옛 view
//   history를 물려받지 않는다).
// - World는 포인터로만 비교하고 역참조하지 않는다(레벨을 닫은 뒤 패널 관찰자가 토큰을 놓기 전에도
//   안전하다 — 그 사이 장면 프레임은 없다). NotePickFrame만 이번 프레임에 view를 채운 World를
//   쓴다(같은 프레임 안이라 살아 있다).
// - 등록마다 레벨 내용 대기가 있다(37.16절 STD236): 로드·업로드가 처음 다 끝난 프레임의 view에
//   cut을 켜서 노출·시간 이력이 빈 장면을 이어받지 않게 한다(UE는 맵을 동기로 읽어 첫 프레임에
//   내용이 있다). 그때까지는 노출 전 배율도 1로 고정해 빈 화면의 노출을 이어받지 않는다(Renderer
//   51.4.1절).
//
// 사용 예(패널 — 레벨이 열릴 때):
//   auto token = scenes.Views().Add(*levels.GetWorld(), *this);
//   if (token) { registration_ = Move(token.Value()); }
//
// 셸 UI 스레드 전용이다. 수명: 공급자는 토큰을 놓을 때까지, 등록부는 모든 토큰보다 오래 산다.
class ROCKS_EDITORFRAMEWORK_API SceneViewRegistry {
public:
    explicit SceneViewRegistry(Allocator& allocator) noexcept;
    // 남은 등록이 있으면 그 수를 Error로 남긴다(토큰이 먼저 놓여야 한다 — STD201).
    ~SceneViewRegistry() noexcept;

    SceneViewRegistry(const SceneViewRegistry&) = delete;
    SceneViewRegistry& operator=(const SceneViewRegistry&) = delete;

    // provider를 world에 건다(등록 순 끝). 오류: 같은 World·같은 공급자가 이미 있으면
    // AlreadyExists, 할당 실패 OutOfMemory.
    Result<SceneViewRegistration> Add(World& world, SceneViewProvider& provider) noexcept;

    // 렌더 캐시에 로드·업로드가 남았는지 묻는 함수 꼴이다(37.16절 STD236). user는
    // SetContentLoadingQuery에 준 값이다.
    using ContentLoadingQuery = bool (*)(void* user) noexcept;

    // 레벨 내용 대기 판정에 쓸 질의를 건다(셸 장면 렌더가 자기 캐시로 건다 — 37.16절 STD236).
    // null이면 로드가 없는 것으로 본다(시험·연결 없는 호스트). user는 질의보다 오래 산다.
    //
    // 사용 예:
    //   views_.SetContentLoadingQuery(&ShellSceneRendering::ContentLoading, this);
    void SetContentLoadingQuery(ContentLoadingQuery query, void* user) noexcept;

    // settings의 설정이나 콘솔 변수가 바뀔 때마다 모든 view를 다시 그리게 한다(37.13절 STD358 —
    // 렌더 설정은 view를 채울 때 읽으므로 장면의 바뀜으로 오지 않는다). settings는 등록부보다 오래
    // 산다. 오류: 이미 따라가면 AlreadyExists, OutOfMemory.
    Result<void> FollowSettings(config::ConfigContext& settings) noexcept;

    // world 공급자를 등록 순으로 불러 out 앞에서부터 채우고 채운 수를 돌려준다(거짓을 돌려준
    // 공급자는 건너뛴다). out 칸 수를 넘는 공급자는 공급자마다 Error 한 번 뒤 빠진다(다음 프레임에
    // 다시 남기지 않는다). 채운 공급자를 이번 프레임 목록에 더한다.
    // 내용 대기 중인 등록(Add 뒤 아직 cut 프레임이 받아들여지지 않음)의 view는 로드가 없으면
    // cut을 켠다(37.16절 STD236 — 공급자가 켠 cut은 그대로). 질의는 대기 중인 등록이 있을 때만
    // 호출마다 한 번 부른다.
    // 채운 view마다 프로젝트 후처리 기본값과 그 카메라 위치의 후처리 볼륨, 공급자의 카메라 층을
    // 싣는다(Renderer 51.9.4절 — UE 레벨 에디터처럼 Realtime과 관계없다). 섞지 못하면 원인이 바뀔
    // 때 한 번 Error를 남기고 그 view는 볼륨 없이 그린다.
    // 지난번 채운 뒤 world의 후처리 볼륨이 바뀌었으면 먼저 world 공급자에 OnSceneChanged를 부른다
    // (37.13절 STD358 — Realtime이 꺼진 view도 이번 프레임에 새 값으로 그린다).
    uint32 FillViews(World& world, Span<render::ViewDesc> out) noexcept;

    // 렌더 장면 연결의 view 함수 꼴(RenderSceneViewSource)이다. user는 이 등록부다. World에 렌더
    // 장면 subsystem이 있고 장면 id가 비지 않았으면 그 id를 먼저 적고(NoteScene) 채운다. 채운 적이
    // 있지만 이번에는 다시 그리지 않은 view는 메시 LOD 고르기에 남긴다(EngineRuntime 30.9.3절 —
    // RenderSceneSubsystem::KeepLodView).
    static uint32 ViewSource(void* user, World& world, Span<render::ViewDesc> out) noexcept;

    // view(이번 프레임에 FillViews가 채운 것 — id는 등록 슬롯)의 공급자에 편집 단순 요소를 묻는다
    // (37.14절 2 STD222). 오류: 이번 프레임에 채운 view가 아니면 NotFound, 그 밖은 공급자 오류.
    Result<void> DrawViewElements(const render::ViewDesc& view, SceneViewElements& out) noexcept;

    // view(이번 프레임에 FillViews가 채운 것)의 공급자에 편집 picking 요청을 묻고, 더한 요청의 view
    // 칸을 view.id로 채운다(Docs/Design/RocksStrata 42.9절 3). 오류: 이번 프레임에 채운 view가
    // 아니면 NotFound, 그 밖은 공급자 오류(그때 공급자가 더한 요청은 out에서 다시 뺀다).
    Result<void> CollectPicks(const render::ViewDesc& view,
                              Array<render::EditorPickRequest>& out) noexcept;

    // picking 결과를 result.view 슬롯의 공급자에 넘긴다(42.9절 3). 슬롯이 비었거나 generation이
    // 다르면(그 사이 등록이 풀림) 버리고 Debug 한 줄이다.
    void DeliverPickResult(const render::EditorPickResult& result) noexcept;

    // 결과 하나를 잃었음을 모든 공급자에 알린다(42.9절 3 — 요청 번호를 모른다).
    void NotifyPickResultLost() noexcept;

    // picking 요청을 실은 scene packet의 lane 프레임 번호를 그 World의 렌더 장면에 알린다(Renderer
    // 49.8절 6 NoteEditorPickFrame — 결과의 편집 요소 id를 컴포넌트로 되찾는 표). 그 packet의
    // BuildFrame 뒤, 다음 BuildFrame 전에 부른다. 오류: 이번 프레임에 view를 채운 공급자 가운데 그
    // 장면이 없으면 NotFound, 그 밖은 NoteEditorPickFrame 오류.
    Result<void> NotePickFrame(render::RenderSceneId scene, uint64 frame) noexcept;

    // world 공급자의 장면 id를 적는다(37.13절 4 — 바뀜 마커가 장면 id로 공급자를 찾는다).
    void NoteScene(const World& world, render::RenderSceneId scene) noexcept;

    // scene을 적은 공급자에 OnSceneChanged를 부른다(받아들여진 프레임의 바뀐 packet — 37.13절 4).
    // 이번 프레임에 view를 채운 공급자는 건너뛴다(렌더러가 바뀜을 적용한 뒤 그 view를 그렸다 —
    // NotifyDrawn보다 먼저 부른다). 모르는 장면은 아무 일도 없다.
    void NotifySceneChanged(render::RenderSceneId scene) noexcept;

    // view를 채웠던 공급자에 OnSceneChanged를 부른다. 렌더러가 그 view를 더 그려야 한다고 알렸을
    // 때다(Docs/Design/VirtualTexture 4.6절). 그 사이 등록이 풀렸으면 아무 일도 없다.
    void NotifyViewUnsettled(render::ViewId view) noexcept;

    // 모든 공급자에 OnSceneChanged를 부른다. packet에 실리지 않는 까닭으로 같은 장면의 그림이
    // 달라질 때다(머티리얼 셰이더 컴파일 — 37.16절 STD321). 프레임을 채우기 전에 부른다.
    void NotifyContentChanged() noexcept;

    // 모든 공급자에 OnWorldFrameStarting을 부른다. 셸이 World 프레임을 갱신하기 직전에 부른다.
    void NotifyWorldFrame() noexcept;

    // 이번 프레임 목록의 공급자에 OnSceneViewDrawn을 부르고 목록을 비운다(프레임이 받아들여짐).
    // 이번 프레임에 내용 대기 cut을 실은 등록은 대기를 끈다(37.16절 STD236).
    void NotifyDrawn() noexcept;

    // 이번 프레임 목록을 알리지 않고 비운다(프레임 거부·건너뜀). 내용 대기는 남는다(다음 프레임에
    // 다시 cut이다).
    void DiscardFrame() noexcept;

    // world에 걸린 공급자 수다.
    usize ViewCount(const World& world) const noexcept;

    // 모든 등록 수다.
    usize Size() const noexcept {
        return entries_.Size();
    }

private:
    friend class SceneViewRegistration;

    // world의 후처리 볼륨이 지난번 채운 때와 다른가다(지금 값을 기억한다).
    bool HasPostProcessChanged(World& world) noexcept;
    // world에 남은 등록이 없으면 기억한 후처리를 버린다.
    void ForgetPostProcess(const World* world) noexcept;

    struct Entry {
        World* world = nullptr;
        SceneViewProvider* provider = nullptr;
        // World의 장면 id다(NoteScene — 적기 전에는 빈 값).
        render::RenderSceneId scene{};
        bool sceneNoted = false;
        // 칸 수를 넘었다고 이미 Error를 남겼다.
        bool overflowReported = false;
        // 레벨 내용이 처음 준비된 프레임의 cut을 기다린다(Add 때 켬 — 37.16절 STD236).
        bool awaitingContent = true;
        // 이번 프레임에 내용 대기 cut을 실었다(받아들여지면 대기를 끈다).
        bool contentCutFilled = false;
        // 마지막 후처리 섞기 오류다(바뀔 때만 알린다).
        ErrorCode postProcessError = ErrorCode::None;
    };

    void KeepUndrawnViews(const World& world, RenderSceneSubsystem& scene) noexcept;

    // view에 world의 후처리와 entry의 카메라 층을 싣는다.
    void ApplyPostProcess(World& world, Entry& entry, render::ViewDesc& view) noexcept;

    void Remove(SlotHandle slot) noexcept;
    // slot이 이번 프레임 목록(drawn_)에 있는가다.
    bool IsDrawnThisFrame(SlotHandle slot) const noexcept;

    SlotArray<Entry> entries_;
    // 등록 순서다(슬롯은 다시 쓰므로 순서는 따로 둔다).
    Array<SlotHandle> order_;
    // 이번 프레임에 view를 채운 등록이다.
    Array<SlotHandle> drawn_;
    // view를 채운 World마다 마지막으로 본 후처리 볼륨이다.
    Array<UniquePtr<ScenePostProcessState>> postProcessStates_;
    // 따라가는 설정이다(FollowSettings).
    config::ConfigContext* settings_ = nullptr;
    DelegateHandle settingsSynced_{};
    // NotifyDrawn이 drawn_을 도는 중이다(Remove가 목록을 건드리지 않는다).
    bool notifying_ = false;
    // 레벨 내용 로드 질의다(null이면 로드 없음 — 37.16절 STD236).
    ContentLoadingQuery contentLoading_ = nullptr;
    void* contentLoadingUser_ = nullptr;
};

} // namespace rocks::editor
