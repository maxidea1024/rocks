#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/SceneChangeList.h>

namespace rocks::render {

class RenderVirtualTextureVolumeTable;

// 런타임 가상 텍스처에 그리는 장면 행 하나의 값이다(RenderInstanceDesc::virtualTexture의 사본).
struct VirtualTexturePrimitive {
    RenderVirtualTextureId textures[RenderMaxVirtualTexturesPerInstance];
    uint8 textureCount = 0;
    int8 lodBias = 0;
    uint8 cullMips = 0;
    uint8 minCoverage = 0;
    RenderVirtualTextureMainPass mainPass = RenderVirtualTextureMainPass::FromVirtualTexture;
    bool castHiddenShadow = false;
    // 가상 텍스처에 그릴 수 있는 종류인가다(Docs/Design/VirtualTexture 6.1절).
    bool canDraw = false;
    // 지금 볼륨과 설정으로는 주 pass에서 빼야 하는가다. 편집 선택은 보지 않는다.
    bool leavesMainPass = false;
    // 게임이 보낸 RenderInstanceFlagBits다. RenderScene::Flags는 여기서 숨길 것을 지운 값이다.
    uint32 flags = 0;

    Span<const RenderVirtualTextureId> Textures() const noexcept {
        return Span<const RenderVirtualTextureId>(textures, textureCount);
    }
};

// 런타임 가상 텍스처에 그리는 장면 행의 표다(Docs/Design/VirtualTexture 8.2절). RenderScene이 갖고,
// 행 번호는 장면의 행 번호다. 주 pass에서 뺄 행을 정하고 게임이 보낸 플래그를 그에 맞게 고친다.
// 가상 텍스처를 쓰지 않는 행에는 자료가 없다.
//
// 스레드: 렌더러 lane 전용이다.
class ROCKS_RENDERER_API VirtualTexturePrimitives {
public:
    explicit VirtualTexturePrimitives(Allocator& allocator) noexcept;

    VirtualTexturePrimitives(const VirtualTexturePrimitives&) = delete;
    VirtualTexturePrimitives& operator=(const VirtualTexturePrimitives&) = delete;

    // desc가 계약에 맞으면 nullptr, 아니면 까닭(영어 상수)이다.
    static const char* Violation(const RenderPrimitiveVirtualTextureDesc& desc) noexcept;

    // 추가할 행의 자료를 만든다. rowCount는 추가한 뒤의 장면 행 수다. 오류: 할당 실패.
    Result<void> Reserve(const SceneChangeList& changes, usize rowCount) noexcept;

    // 살아난 행이다. 장면이 쓸 플래그를 돌려준다. 주 pass에서 빼는 일은 다음 Update가 정한다.
    // desc는 Violation을 지났고 Reserve에 있던 것이어야 한다.
    uint32 Add(uint32 row, const RenderInstanceDesc& desc) noexcept;

    void Remove(uint32 row) noexcept;

    // 게임이 플래그를 바꿨다. 장면이 쓸 플래그를 돌려준다. 자료가 없는 행이면 flags 그대로다.
    uint32 SetFlags(uint32 row, uint32 flags) noexcept;

    // 주 pass에서 뺄 행을 다시 정한다. enabled는 가상 텍스처가 켜졌는가, shown은 빼야 할 물체를
    // 보이는 view가 있는가다. 볼륨을 고른(RenderVirtualTextureVolumeTable::Choose) 뒤에 부른다.
    // 참이면 Rows()의 플래그가 바뀌었을 수 있다.
    bool Update(const RenderVirtualTextureVolumeTable& volumes, bool enabled, bool shown) noexcept;

    // 장면이 쓸 플래그다. row에 자료가 있어야 한다.
    uint32 EffectiveFlags(uint32 row) const noexcept;

    // 보이는 view가 있어 플래그에는 남겼지만 다른 view는 빼야 하는 행인가다.
    bool HidesPerView(uint32 row) const noexcept;

    // HidesPerView인 행이 있을 수 있는가다.
    bool HasShownRows() const noexcept {
        return shown_ && !rows_.IsEmpty();
    }

    // 자료가 있는 살아 있는 행이다. 순서는 뜻이 없다.
    Span<const uint32> Rows() const noexcept {
        return rows_.View();
    }

    // 자료가 없거나 죽은 행이면 nullptr이다.
    const VirtualTexturePrimitive* Find(uint32 row) const noexcept;

    void Clear() noexcept;

private:
    struct Entry {
        VirtualTexturePrimitive primitive;
        // rows_의 자리다. 죽은 행이면 NoIndex다.
        uint32 listIndex = NoIndex;
    };

    static constexpr uint32 NoIndex = ~uint32{0};

    Entry* FindEntry(uint32 row) noexcept;

    Allocator* allocator_;
    // 장면 행마다 하나다. 가상 텍스처를 쓴 적이 없는 행은 null이다.
    Array<UniquePtr<Entry>> entries_;
    Array<uint32> rows_;
    uint64 choiceRevision_ = 0;
    bool enabled_ = false;
    bool shown_ = false;
    bool rowsAdded_ = false;
};

} // namespace rocks::render
