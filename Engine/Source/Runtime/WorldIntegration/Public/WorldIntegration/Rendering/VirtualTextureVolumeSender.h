#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>

namespace rocks {

class FrameArena;

namespace render {
struct SceneChangeList;
} // namespace render

// World의 가상 텍스처 볼륨을 렌더러로 보낸다(Docs/Design/VirtualTexture 5.3절).
// RenderSceneSubsystem이 하나를 가진다. 추가, 갱신, 제거를 모았다가 변경 목록에 싣고, 렌더러가
// 거부하면 다음 프레임에 다시 싣는다. 볼륨에 등록 순서 번호를 준다.
//
// 스레드: World의 게임 스레드 전용이다. Add, Update, Remove, Clear는 Build와 Commit 사이에 부르지
// 않는다(RenderSceneSubsystem이 막는다).
//
// 사용 예(RenderSceneSubsystem 안):
//   auto id = volumes_.Add(desc);          // 컴포넌트의 Render 상태를 만들 때
//   volumes_.Update(id.Value(), desc);     // 변환이나 에셋의 값이 바뀔 때
//   auto built = volumes_.Build(arena, changes);
//   volumes_.Commit(accepted);
class ROCKS_WORLDINTEGRATION_API VirtualTextureVolumeSender {
public:
    explicit VirtualTextureVolumeSender(Allocator& allocator) noexcept;

    VirtualTextureVolumeSender(const VirtualTextureVolumeSender&) = delete;
    VirtualTextureVolumeSender& operator=(const VirtualTextureVolumeSender&) = delete;

    // 등록 순서 번호를 새로 준다. World마다 1부터 는다.
    uint64 NextOrder() noexcept {
        return ++lastOrder_;
    }

    // 볼륨을 넣는다. desc.order는 NextOrder가 준 번호다. 뺐다가 다시 넣는 볼륨은 전의 번호를 써서
    // 순서를 지킨다. 뺀 것을 아직 보내지 않았으면 그 볼륨을 되살려 갱신으로 보내고 전의 id를 준다.
    // 그래야 컴포넌트가 렌더 상태를 다시 만들어도 렌더러의 가상 텍스처가 남는다. 오류: order가
    // 0이거나 texture가 null이면 InvalidArgument, 자리가 없으면 CapacityExceeded, 할당 실패.
    Result<render::RenderVirtualTextureVolumeId>
    Add(const render::RenderVirtualTextureVolumeDesc& desc) noexcept;

    // 볼륨의 값을 바꾼다. texture와 order는 넣을 때의 것을 그대로 쓴다. 모르는 id면 무동작이다.
    void Update(render::RenderVirtualTextureVolumeId id,
                const render::RenderVirtualTextureVolumeDesc& desc) noexcept;

    // 볼륨을 뺀다. 모르는 id(Clear 앞에 받은 것 등)면 무동작이다.
    void Remove(render::RenderVirtualTextureVolumeId id) noexcept;

    // 보낼 것을 arena에 만들어 out에 싣는다. 오류: 할당 실패(Commit(false)를 부른 것과 같다).
    Result<void> Build(FrameArena& arena, render::SceneChangeList& out) noexcept;

    // Build로 만든 packet의 결과다. 거부됐으면 다음 Build가 다시 싣는다.
    void Commit(bool accepted) noexcept;

    // 연결을 뗀다. 모두 잊지만 순서 번호와 id의 generation은 이어 간다.
    void Clear() noexcept;

    // 넣은 볼륨의 수다.
    uint32 Count() const noexcept {
        return count_;
    }

private:
    enum class EntryState : uint8 {
        Free,
        Live,
        // 뺐지만 렌더러가 아직 모른다.
        Leaving,
    };

    struct Entry {
        render::RenderVirtualTextureVolumeDesc desc;
        uint32 generation = 0;
        EntryState state = EntryState::Free;
        // 렌더러가 추가를 받았다.
        bool sent = false;
        bool dirty = false;
        bool inFlight = false;
    };

    Entry* Find(render::RenderVirtualTextureVolumeId id) noexcept;
    // 빼는 중인 같은 볼륨의 자리다. 없으면 entries_.Size()다.
    usize FindLeaving(const render::RenderVirtualTextureVolumeDesc& desc) const noexcept;
    // 자리를 비운다. generation은 남긴다.
    static void Reset(Entry& entry) noexcept;
    void Free(usize index) noexcept;

    Array<Entry> entries_;
    // 비우기가 실패하지 않게 entries_만큼의 자리를 늘 잡아 둔다.
    Array<uint32> freeEntries_;
    uint64 lastOrder_ = 0;
    uint32 count_ = 0;
};

} // namespace rocks
