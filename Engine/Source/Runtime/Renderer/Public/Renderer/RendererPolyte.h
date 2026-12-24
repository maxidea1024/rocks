#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/PolytePageStreaming.h>
#include <Renderer/PolyteSettings.h>

namespace rocks::render {

// 렌더러의 Polyte 상태다(Docs/Design/Polyte 4.1절): 메시의 page 스트리밍을 갖고, 장치와 설정이
// 허락하고 Polyte 메시가 있을 때만 켠다. Renderer가 하나를 갖는다.
//
// 사용 예(Renderer::ApplyFrame):
//   polyte.TrackMesh(index, *desc.polyte);      // 메시 추가
//   polyte.Update(frame);                       // GPU Scene 갱신 앞
//   polyte.UntrackMesh(index);                  // 메시 제거
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RendererPolyte {
public:
    explicit RendererPolyte(Allocator& allocator) noexcept;
    RendererPolyte(const RendererPolyte&) = delete;
    RendererPolyte& operator=(const RendererPolyte&) = delete;

    void SetSettings(const PolyteSettings& settings) noexcept;
    void SetCaps(const PolyteCaps& caps) noexcept;

    const PolyteSettings& Settings() const noexcept {
        return settings_;
    }

    // PolytePageStreaming::Track·Untrack·RowOf다. 켜져 있지 않아도 메시마다 부른다.
    Result<void> TrackMesh(uint32 meshIndex, const RenderMeshPolyteDesc& desc) noexcept {
        return streaming_.Track(meshIndex, desc);
    }

    void UntrackMesh(uint32 meshIndex) noexcept {
        streaming_.Untrack(meshIndex);
    }

    uint32 RowOf(uint32 meshIndex) const noexcept {
        return streaming_.RowOf(meshIndex);
    }

    // 켤지 정하고, 켜져 있으면 스트리밍을 한 번 갱신한다. 한 렌더러 프레임에 장면이 여럿이면 첫
    // 호출만 갱신한다: 뒤 장면에서 더한 메시는 다음 프레임부터 Polyte로 그린다. 오류: 할당 실패.
    Result<void> Update(uint64 frame) noexcept;

    // page 버퍼가 가질 수 있는 칸 수다(장치 상한).
    uint32 PageSlotLimit() const noexcept;

    // 켜져 있는가다. 거짓이면 GPU 쪽이 자원을 놓는다.
    bool IsActive() const noexcept {
        return active_;
    }

    PolytePageStreaming& Streaming() noexcept {
        return streaming_;
    }

    const PolytePageStreaming& Streaming() const noexcept {
        return streaming_;
    }

private:
    void ApplyCapacity() noexcept;

    PolyteSettings settings_;
    PolyteCaps caps_;
    PolytePageStreaming streaming_;
    uint64 updatedFrame_ = NumericLimits<uint64>::Max();
    bool active_ = false;
    bool unsupportedReported_ = false;
};

} // namespace rocks::render
