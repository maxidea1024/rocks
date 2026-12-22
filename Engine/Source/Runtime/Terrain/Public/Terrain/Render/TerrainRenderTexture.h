#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class RenderTerrainScene;

// 지형 component들이 나누어 쓰는 heightmap 텍스처 한 장이다(Docs/Design/Terrain 2.4절 렌더 데이터
// 규칙 4·3.10.2절 — UE heightmap UTexture2D). CPU mip 사슬(BGRA8, mip 0부터 꽉 찬 행)을 들고, 처음
// 쓰는 component가 렌더 텍스처를 만들고 마지막 component가 놓는다. 한 텍스처는 한 proxy 안
// component만 묶는다.
//
// 렌더 텍스처의 수명은 쓰는 수로 정한다. 렌더 연결이 바뀌면(RenderTerrainScene::ConnectionSerial)
// 옛 렌더 텍스처는 이미 사라졌으므로 다음 Acquire가 새 연결에 다시 만든다.
//
// 사용 예(지형 도구가 만들고 component가 쓴다):
//   auto heightmap = TerrainRenderTexture::Create(IntVec2(512, 256), 7, Move(mipChain));
//   // component 렌더 상태:
//   if (heightmap.Value()->Acquire(*scene)) {
//       desc.heightmap = render::RenderTextureRef{heightmap.Value()->RenderTexture()};
//   }
//   heightmap.Value()->Release(scene, acquiredSerial);
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_TERRAIN_API TerrainRenderTexture {
public:
    // texel byte 수(BGRA8)다.
    static constexpr usize BytesPerTexel = 4;

    // 크기 size(mip 0 texel)·mip mipCount개의 텍스처 값을 만든다. mipChain은 mip 0부터 이은
    // 사슬이다(MipChainByteSize byte). 오류: 크기·mip 수(마지막 mip 한 변이 1 이상)나 사슬 byte
    // 수가 맞지 않음 InvalidArgument, 할당 실패 OutOfMemory(둘 다 mipChain은 그대로다).
    static Result<SharedPtr<TerrainRenderTexture>> Create(IntVec2 size, int32 mipCount,
                                                          Array<uint8>&& mipChain) noexcept;

    // 직접 부르지 않는다(Create가 검사한 값으로 부른다).
    TerrainRenderTexture(IntVec2 size, int32 mipCount, Array<uint8>&& mipChain) noexcept;

    TerrainRenderTexture(const TerrainRenderTexture&) = delete;
    TerrainRenderTexture& operator=(const TerrainRenderTexture&) = delete;

    // mip 사슬의 byte 수다. 예: MipChainByteSize(IntVec2(4, 4), 2) == (16 + 4) * 4.
    static usize MipChainByteSize(IntVec2 size, int32 mipCount) noexcept;

    IntVec2 Size() const noexcept {
        return size_;
    }

    int32 MipCount() const noexcept {
        return mipCount_;
    }

    Span<const uint8> MipChain() const noexcept {
        return mipChain_.View();
    }

    // component 하나가 쓰기 시작한다. 지금 연결에 렌더 텍스처가 없으면 만들고 쓰는 수를 1로 두고,
    // 있으면 수만 늘린다. 부른 쪽은 그때의 scene.ConnectionSerial()을 기억했다가 Release에
    // 넘긴다. 오류(쓰는 수는 그대로다): 렌더 연결 없음 NotReady, AddTexture의 오류.
    Result<void> Acquire(RenderTerrainScene& scene) noexcept;

    // component 하나가 그만 쓴다. serial은 Acquire 때의 연결 번호다: 지금 렌더 텍스처를 만든 연결과
    // 다르면 그 사용은 이미 사라진 것이라 아무것도 하지 않는다. 마지막 사용이면 렌더 텍스처를
    // 놓는다(scene이 null이거나 연결이 바뀌었으면 기억만 지운다).
    void Release(RenderTerrainScene* scene, uint64 serial) noexcept;

    // 지금 렌더 텍스처다(없으면 null).
    SlotHandle RenderTexture() const noexcept {
        return texture_;
    }

    // 렌더 텍스처를 쓰는 component 수다.
    uint32 UserCount() const noexcept {
        return users_;
    }

    // 정사각 영역 하나를 모든 mip에서 바꾼다(편집 붓). texelOffset·texels는 mip 0 값이고 mip m은 둘
    // 다 >> m이다. mips는 영역의 mip 사슬(꽉 찬 행)이다. CPU 사슬을 먼저 바꾸고, 지금 연결에 렌더
    // 텍스처가 있으면 mip마다 값이 달라진 texel을 감싸는 사각형만 올린다(14.7.3절). 달라진 것이
    // 없으면 렌더 장면을 부르지 않는다.
    //
    // 오류: 영역이 텍스처 밖·mip마다 나누어떨어지지 않음·byte 수가 다름 InvalidArgument(아무것도
    // 바뀌지 않는다). 올리기 실패는 그 오류다. CPU 사슬은 새 값이고, 올리지 못한 사각형은 텍스처가
    // 기억했다가 다음 UpdateRegion이 (같은 값이어도) 함께 올린다.
    Result<void> UpdateRegion(RenderTerrainScene* scene, IntVec2 texelOffset, int32 texels,
                              Span<const uint8> mips) noexcept;

private:
    // 마지막 mip 한 변이 1 이상이므로 int32 크기의 mip은 이보다 많을 수 없다.
    static constexpr int32 MaxMips = 31;

    // 아직 올리지 못한 사각형이다(그 mip의 texel, max는 뺀 끝). 비었으면 min = max다.
    struct PendingRegion {
        IntVec2 min{};
        IntVec2 max{};
    };

    // CPU 사슬의 mip 하나에서 영역을 바꾸고, track이면 달라진 사각형을 pending_에 더한다. pixels는
    // 영역의 그 mip, mipStart는 그 mip이 사슬에서 시작하는 byte다.
    void ReplaceMip(int32 mip, IntVec2 offset, int32 side, const uint8* pixels, usize mipStart,
                    bool track) noexcept;
    // pending_의 사각형을 모두 올린다. 실패한 것부터는 남는다.
    Result<void> UploadPending(RenderTerrainScene& scene) noexcept;

    IntVec2 size_{};
    int32 mipCount_ = 0;
    Array<uint8> mipChain_;
    SlotHandle texture_{};
    // texture_를 만든 렌더 연결 번호다.
    uint64 serial_ = 0;
    uint32 users_ = 0;
    PendingRegion pending_[MaxMips]{};
};

} // namespace rocks
