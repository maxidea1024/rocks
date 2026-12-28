#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderStreamSource.h>

// 메모리 바이트를 읽는 스트리밍 소스다(Docs/Design/Renderer 48.9절 1 — 시험·
// 도구). 조각마다 바이트를 빌리고, Read가 복사한 뒤 그 자리에서 complete를 부른다.
//
// 사용 예:
//   MemoryRenderStreamSource source(allocator);
//   const Span<const uint8> parts[] = {part0.View()};
//   (void)source.SetParts(parts);
//   add.desc.streamSource = &source;     // IsReleased()가 참이 될 때까지 산다
//
// 스레드: 렌더 lane에서 Read·Cancel·OnRendererReleased를 부른다(SetFrames는 넘기기 전에).
namespace rocks::render {

class ROCKS_RENDERER_API MemoryRenderStreamSource final : public RenderStreamSource {
public:
    explicit MemoryRenderStreamSource(Allocator& allocator) noexcept;
    ~MemoryRenderStreamSource() noexcept = default;
    MemoryRenderStreamSource(const MemoryRenderStreamSource&) = delete;
    MemoryRenderStreamSource& operator=(const MemoryRenderStreamSource&) = delete;

    // 조각마다 바이트를 빌린다(바이트는 이 소스보다 오래 산다). 오류: 할당 실패(앞
    // 조각 그대로).
    Result<void> SetParts(Span<const Span<const uint8>> parts) noexcept;

    // 조각 범위 밖이나 바이트 범위 밖은 CorruptData로 complete한다(그 자리에서).
    Result<void> Read(RenderStreamRead& read, RenderStreamPriority priority) noexcept override;

    // 읽기가 그 자리에서 끝나므로 무동작이다.
    void Cancel(RenderStreamRead& read) noexcept override;

    void OnRendererReleased() noexcept override;

    bool IsReleased() const noexcept {
        return released_;
    }

    uint32 ReadCount() const noexcept {
        return readCount_;
    }

    uint32 CriticalReadCount() const noexcept {
        return criticalReadCount_;
    }

private:
    Array<Span<const uint8>> parts_;
    uint32 readCount_ = 0;
    uint32 criticalReadCount_ = 0;
    bool released_ = false;
};

} // namespace rocks::render
