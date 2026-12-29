#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderIds.h>
#include <Renderer/VirtualTexturePage.h>

namespace rocks::render {

class RenderMaterialTable;
class RenderMeshTable;
class VirtualTextureSystem;

// 페이지를 그릴 때 준비되지 않아 빠진 것 하나다.
struct RuntimeVirtualTextureWait {
    enum class Kind : uint8 {
        // 무엇을 기다리는지 모른다. 몇 프레임 뒤에 다시 그려 본다.
        Retry,
        // 섹션의 머티리얼이다. id가 null이면 엔진 기본 머티리얼이다.
        Material,
        // 메시의 정점과 index 버퍼다.
        Mesh,
        // 텍스처 하나다. 지형의 heightmap이 쓴다.
        Texture,
    };

    static RuntimeVirtualTextureWait ForMaterial(RenderMaterialId id) noexcept {
        return RuntimeVirtualTextureWait{Kind::Material, id.slot};
    }

    static RuntimeVirtualTextureWait ForMesh(RenderMeshId id) noexcept {
        return RuntimeVirtualTextureWait{Kind::Mesh, id.slot};
    }

    static RuntimeVirtualTextureWait ForTexture(RenderTextureRef texture) noexcept {
        return RuntimeVirtualTextureWait{Kind::Texture, texture.slot};
    }

    Kind kind = Kind::Retry;
    SlotHandle slot;

    bool operator==(const RuntimeVirtualTextureWait&) const noexcept = default;
};

// waits[first] 뒤에 같은 것이 없으면 wait를 더한다. 페이지 하나에서 빠진 것을 모을 때 쓴다. 오류:
// 할당 실패.
ROCKS_RENDERER_API Result<void>
AddRuntimeVirtualTextureWait(Array<RuntimeVirtualTextureWait>& waits, usize first,
                             const RuntimeVirtualTextureWait& wait) noexcept;

// 기다리는 것이 끝났는지 볼 때 읽는 표다.
struct RuntimeVirtualTextureWaitSource {
    const RenderMaterialTable& materials;
    const RenderMeshTable& meshes;
    const RenderHandleTable& handles;

    // 아직 기다려야 하는가다. 실패했거나 없어진 것은 기다리지 않는다.
    bool IsWaiting(const RuntimeVirtualTextureWait& wait) const noexcept;
};

// 다시 그려야 하는 페이지다.
struct VirtualTexturePageRef {
    VirtualTextureId texture;
    VirtualTexturePage page;

    bool operator==(const VirtualTexturePageRef&) const noexcept = default;
};

// 덜 그린 채 보이는 페이지(임시 타일)를 기억하고, 다시 그릴 때를 정한다(Docs/Design/VirtualTexture
// 6.6절). 페이지가 기다리는 것이 모두 끝나면 한 번 다시 그린다. 오래 걸리면 그 전에 한 번만 더
// 그린다. 끝나지 않는 기다림은 없다.
//
// 사용 예(장면마다):
//   for (const VirtualTexturePageRef& page : waits.Update(scene, source, system, frame)) {
//       system.InvalidatePage(page.texture, page.page, VirtualTextureDirty::Normal, frame);
//   }
//   ... // 페이지를 고르고 그린다. 그린 페이지마다 빠진 것을 적는다
//   auto kept = waits.Set(scene, VirtualTexturePageRef{texture, page}, missing, frame);
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RuntimeVirtualTextureWaits {
public:
    // 이보다 오래 기다리는 페이지는 기다림이 끝나기 전에 한 번 다시 그린다.
    static constexpr uint64 PatienceFrames = 60;
    // Retry로 다시 그리는 횟수의 상한이다. 사이는 1프레임에서 시작해 두 배씩 는다.
    static constexpr uint32 MaxRetries = 8;

    explicit RuntimeVirtualTextureWaits(Allocator& allocator) noexcept;

    RuntimeVirtualTextureWaits(const RuntimeVirtualTextureWaits&) = delete;
    RuntimeVirtualTextureWaits& operator=(const RuntimeVirtualTextureWaits&) = delete;

    // page를 그리면서 빠진 것이다. 그릴 때마다 부른다. 앞에 적은 것을 바꾸고, 비었으면 잊는다.
    // 오류: 할당 실패. 덜 그린 페이지를 기억하지 못하므로 이 프레임의 그림을 버려야 한다.
    Result<void> Set(const RenderSceneId& scene, const VirtualTexturePageRef& page,
                     Span<const RuntimeVirtualTextureWait> waits, uint64 frame) noexcept;

    // 그린 뒤에 빠진 것이 있음을 알았지만 무엇인지는 모른다. Set으로 적은 것에 Retry를 더한다.
    // 오류: 할당 실패(Set과 같다).
    Result<void> Retry(const RenderSceneId& scene, const VirtualTexturePageRef& page,
                       uint64 frame) noexcept;

    // 덜 그린 채 남은 페이지인가다. 더 그려 보지 않기로 한 것은 아니다.
    bool IsIncomplete(const VirtualTexturePageRef& page) const noexcept;

    // 장면의 페이지 가운데 이제 다시 그릴 것이다. 풀에서 빠진 페이지는 잊는다. 한 번 나온 페이지는
    // 다시 그려 Set할 때까지 나오지 않는다. 결과는 다음 Update까지 산다.
    Span<const VirtualTexturePageRef> Update(const RenderSceneId& scene,
                                             const RuntimeVirtualTextureWaitSource& source,
                                             const VirtualTextureSystem& system,
                                             uint64 frame) noexcept;

    // 장면의 것을 잊는다.
    void RemoveScene(const RenderSceneId& scene) noexcept;

    void Clear() noexcept {
        entries_.Clear();
        due_.Clear();
    }

    // 덜 그린 채 남은 이 장면의 페이지 수다. 자리 잡음을 기다리는 시험과 통계에 쓴다.
    usize Count(const RenderSceneId& scene) const noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : waits(allocator) {
        }

        RenderSceneId scene;
        VirtualTexturePageRef page;
        // 끝나지 않은 기다림이다. Retry는 넣지 않고 retryFrame으로 센다.
        Array<RuntimeVirtualTextureWait> waits;
        // 처음 덜 그린 프레임이다.
        uint64 since = 0;
        // 까닭을 모르는 것이 빠졌으면 이 프레임부터 다시 그린다.
        uint64 retryFrame = 0;
        uint32 retries = 0;
        bool canRetry = false;
        // 기다림이 끝나기 전에 이미 한 번 다시 그렸는가다.
        bool isImpatient = false;
        // 다시 그리라고 알렸고 아직 그리지 않았다.
        bool isQueued = false;
        // 마지막으로 그린 것이 우리가 다시 그리라고 한 것이었다.
        bool isAnswer = false;
        // 마지막으로 그린 것에 남은 것이 없다. 다음 Update에서 지운다. 바로 지우면 다시 그린 것이
        // 실행하다 또 실패할 때(Retry) 이미 그려 본 횟수를 잃는다.
        bool isDone = false;
    };

    // 가상 텍스처의 slot과 페이지 키다. 세대는 Entry가 견준다.
    static uint64 KeyOf(const VirtualTexturePageRef& page) noexcept {
        return uint64{page.texture.slot.index} << VirtualTexturePageKeyBits | page.page.Key();
    }

    // page의 것이다. 없으면 만든다. 오류: 할당 실패.
    Result<Entry*> FindOrAdd(const RenderSceneId& scene, const VirtualTexturePageRef& page,
                             uint64 frame) noexcept;
    // 다시 그려 볼 프레임을 정한다. 우리가 부탁해 그린 것만 센다. 횟수를 다 썼으면 있는 그대로
    // 둔다.
    static void ScheduleRetry(Entry& entry, uint64 frame) noexcept;

    Allocator* allocator_;
    HashMap<uint64, Entry> entries_;
    Array<VirtualTexturePageRef> due_;
};

} // namespace rocks::render
