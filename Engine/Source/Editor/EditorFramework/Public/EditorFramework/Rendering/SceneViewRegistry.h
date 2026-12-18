#pragma once

#include <EditorFramework/Rendering/SceneViewProvider.h>
#include <EditorFramework/Rendering/SceneViewRegistration.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 셸 장면 view 등록부다(Docs/Design/RocksStrata 37장 37.12절 2 — STD192·STD200). viewport 패널이
// World에 view 공급자를 걸고(Add — 토큰), 장면 프레임이 World마다 등록 순으로 view를 채운다
// (FillViews — 렌더 장면 연결 BuildFrame의 view 함수 ViewSource). 프레임이 받아들여지면 채운
// 공급자에 알린다(NotifyDrawn), 거부·건너뜀이면 목록만 비운다(DiscardFrame).
//
// - view id는 등록 슬롯 handle이다. 빈 슬롯을 다시 쓰면 generation이 오른다(새 viewport가 옛 view
//   history를 물려받지 않는다).
// - World는 포인터로만 비교하고 역참조하지 않는다(레벨을 닫은 뒤 패널 관찰자가 토큰을 놓기 전에도
//   안전하다 — 그 사이 장면 프레임은 없다).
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

    // world 공급자를 등록 순으로 불러 out 앞에서부터 채우고 채운 수를 돌려준다(거짓을 돌려준
    // 공급자는 건너뛴다). out 칸 수를 넘는 공급자는 공급자마다 Error 한 번 뒤 빠진다(다음 프레임에
    // 다시 남기지 않는다). 채운 공급자를 이번 프레임 목록에 더한다.
    uint32 FillViews(World& world, Span<render::ViewDesc> out) noexcept;

    // 렌더 장면 연결의 view 함수 꼴(RenderSceneViewSource)이다. user는 이 등록부다. World에 렌더
    // 장면 subsystem이 있고 장면 id가 비지 않았으면 그 id를 먼저 적고(NoteScene) 채운다.
    static uint32 ViewSource(void* user, World& world, Span<render::ViewDesc> out) noexcept;

    // view(이번 프레임에 FillViews가 채운 것 — id는 등록 슬롯)의 공급자에 편집 단순 요소를 묻는다
    // (37.14절 2 STD222). 오류: 이번 프레임에 채운 view가 아니면 NotFound, 그 밖은 공급자 오류.
    Result<void> DrawViewElements(const render::ViewDesc& view, SceneViewElements& out) noexcept;

    // world 공급자의 장면 id를 적는다(37.13절 4 — 바뀜 마커가 장면 id로 공급자를 찾는다).
    void NoteScene(const World& world, render::RenderSceneId scene) noexcept;

    // scene을 적은 공급자에 OnSceneChanged를 부른다(받아들여진 프레임의 바뀐 packet — 37.13절 4).
    // 이번 프레임에 view를 채운 공급자는 건너뛴다(렌더러가 바뀜을 적용한 뒤 그 view를 그렸다 —
    // NotifyDrawn보다 먼저 부른다). 모르는 장면은 아무 일도 없다.
    void NotifySceneChanged(render::RenderSceneId scene) noexcept;

    // 이번 프레임 목록의 공급자에 OnSceneViewDrawn을 부르고 목록을 비운다(프레임이 받아들여짐).
    void NotifyDrawn() noexcept;

    // 이번 프레임 목록을 알리지 않고 비운다(프레임 거부·건너뜀).
    void DiscardFrame() noexcept;

    // world에 걸린 공급자 수다.
    usize ViewCount(const World& world) const noexcept;

    // 모든 등록 수다.
    usize Size() const noexcept {
        return entries_.Size();
    }

private:
    friend class SceneViewRegistration;

    struct Entry {
        const World* world = nullptr;
        SceneViewProvider* provider = nullptr;
        // World의 장면 id다(NoteScene — 적기 전에는 빈 값).
        render::RenderSceneId scene{};
        bool sceneNoted = false;
        // 칸 수를 넘었다고 이미 Error를 남겼다.
        bool overflowReported = false;
    };

    void Remove(SlotHandle slot) noexcept;
    // slot이 이번 프레임 목록(drawn_)에 있는가다.
    bool IsDrawnThisFrame(SlotHandle slot) const noexcept;

    SlotArray<Entry> entries_;
    // 등록 순서다(슬롯은 다시 쓰므로 순서는 따로 둔다).
    Array<SlotHandle> order_;
    // 이번 프레임에 view를 채운 등록이다.
    Array<SlotHandle> drawn_;
    // NotifyDrawn이 drawn_을 도는 중이다(Remove가 목록을 건드리지 않는다).
    bool notifying_ = false;
};

} // namespace rocks::editor
