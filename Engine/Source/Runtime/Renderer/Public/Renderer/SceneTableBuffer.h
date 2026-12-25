#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/ElementRangeAllocator.h>

namespace rocks::render {

struct SceneGpuFrame;

// 표 하나의 CPU 쪽 내용이다.
struct SceneTableContents {
    Span<const uint8> bytes;
    // 바뀐 구간과, 구간 단위의 byte 수다.
    Span<const ElementRange> dirty;
    uint32 strideBytes = 0;
    // 셰이더가 읽는 view의 형식이다.
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    const char* name = "";
    // 구간과 상관없이 모두 올린다.
    bool all = false;
};

// CPU 표를 따라가는 GPU 버퍼다. 2의 거듭제곱으로 늘고, 바뀐 구간만 올린다. 내용이 줄어도 버퍼는
// 줄이지 않는다.
//
// 사용 예:
//   SceneTableContents contents;
//   contents.bytes = ...;
//   (void)table.Update(frame, allocator, contents);
//   auto view = table.Import(frame, contents);
//   table.Release(retired);
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API SceneTableBuffer {
public:
    // 내용을 올린다. 이름은 형식·칸 크기와 함께 부를 때마다 같아야 한다. 오류: 장치의 버퍼 view
    // 상한을 넘으면 CapacityExceeded(Error 한 번), 할당·장치 실패. 실패하면 부른 쪽이 바뀐 구간을
    // 남겨 두었다가 다시 부른다.
    Result<void> Update(const SceneGpuFrame& frame, Allocator& allocator,
                        const SceneTableContents& contents) noexcept;

    // 이 그래프에서 읽는 view다. Update가 성공한 뒤에 부른다.
    Result<GraphBufferView> Import(const SceneGpuFrame& frame,
                                   const SceneTableContents& contents) const noexcept;

    void Release(Array<RenderHandle>& retired, const char* name) noexcept;

private:
    RenderHandle handle_;
    uint64 capacityBytes_ = 0;
    // 버퍼 앞쪽에서 CPU 표와 같은 byte 수다.
    uint64 usedBytes_ = 0;
    bool tooLargeReported_ = false;
};

} // namespace rocks::render
