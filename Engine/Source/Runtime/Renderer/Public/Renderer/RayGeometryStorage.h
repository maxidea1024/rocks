#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/ElementRangeAllocator.h>

namespace rocks::render {

struct SceneGpuFrame;

// 덩어리 하나의 byte다(UE GRHIGlobals.RayTracing 가속 구조 버퍼의 16 MB 단위).
inline constexpr uint64 RayStorageBlockBytes = 16ull * 1024 * 1024;

inline constexpr uint32 NoRayStorageBlock = NumericLimits<uint32>::Max();

// 저장소에서 받은 자리다. 단위는 graphics::AccelerationStructureAlignment byte다.
struct RayStorageRange {
    uint32 block = NoRayStorageBlock;
    ElementRange units;

    bool IsNull() const noexcept {
        return block == NoRayStorageBlock;
    }
};

// BLAS를 담는 버퍼들이다(Docs/Design/RayScene 4.1절). 16 MB 덩어리를 나눠 주고, 덩어리보다 큰
// 구조는 자기 버퍼를 갖는다.
//
// 사용 예:
//   auto range = storage.Allocate(frame, sizes.storageBytes);
//   auto buffer = storage.Import(frame, range.Value().block);     // 빌드 pass의 접근 선언
//   storage.Free(range.Value());                                  // BLAS를 놓을 때
//   storage.ReleaseEmptyBlocks(frame.retired);
//
// 놓은 자리는 바로 다시 쓸 수 있다: 덩어리를 쓰는 모든 pass가 그래프에 선언하므로 앞 프레임의
// 추적이 끝난 뒤에 빌드한다.
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RayGeometryStorage {
public:
    explicit RayGeometryStorage(Allocator& allocator) noexcept;

    // bytes는 AccelerationStructureAlignment의 배수(1 이상)다. 오류: 할당·장치 실패(그대로).
    Result<RayStorageRange> Allocate(const SceneGpuFrame& frame, uint64 bytes) noexcept;

    // 자리를 놓고 비운다(null이면 무동작).
    void Free(RayStorageRange& range) noexcept;

    // 쓰는 자리가 없는 버퍼를 놓는다.
    void ReleaseEmptyBlocks(Array<RenderHandle>& retired) noexcept;

    // 이 그래프의 버퍼다. 한 프레임에 한 번만 들인다.
    Result<GraphBuffer> Import(const SceneGpuFrame& frame, uint32 block) noexcept;

    // 버퍼 번호의 상한과 살아 있는 버퍼인가다.
    uint32 BlockCount() const noexcept {
        return static_cast<uint32>(blocks_.Size());
    }

    bool IsLive(uint32 block) const noexcept {
        return !blocks_[block].handle.IsNull();
    }

    RenderHandle BlockHandle(uint32 block) const noexcept {
        return blocks_[block].handle;
    }

    // 자리의 시작 byte다.
    static uint64 OffsetOf(const RayStorageRange& range) noexcept;

    // 버퍼들의 byte 합이다.
    uint64 Bytes() const noexcept {
        return bytes_;
    }

    void Release(Array<RenderHandle>& retired) noexcept;

private:
    struct Block {
        Block(Allocator& allocator, uint32 units) noexcept;

        RenderHandle handle;
        uint64 bytes = 0;
        ElementRangeAllocator ranges;
        GraphBuffer imported;
        uint64 importedFrame = NumericLimits<uint64>::Max();
    };

    Result<uint32> AddBlock(const SceneGpuFrame& frame, uint32 units) noexcept;

    Allocator* allocator_;
    Array<Block> blocks_;
    uint64 bytes_ = 0;
};

} // namespace rocks::render
