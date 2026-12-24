#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PolyteSettings.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/SceneTableBuffer.h>

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

class PolytePageStreaming;
class RendererPolyte;

// 이 장치의 Polyte 능력이다(Docs/Design/Polyte 1.3절): 64 bit 이미지 원자 연산이 필요하다.
ROCKS_RENDERER_API PolyteCaps PolyteCapsOf(const graphics::Device& device) noexcept;

// Polyte 셰이더가 묶는 자원이다(Docs/Design/Polyte 4.1절). 그것을 준비한 그래프의 pass를 넣는
// 동안만 쓴다.
struct PolyteBinding {
    // raw view다.
    GraphBufferView pages;
    GraphBufferView hierarchy;
    GraphBufferView meshes;
    GraphBufferView leaves;
    // culling이 계층을 내려가는 단계 수다.
    uint32 maxHierarchyDepth = 0;
};

// Polyte의 GPU 버퍼다: page 버퍼와 계층·메시·잎 bit 표를 갖고 CPU 상태(RendererPolyte)를 따라
// 올린다. page 버퍼는 두 배씩 늘리고 옛 내용을 그래프에서 복사한다. RendererGpu가 하나를 갖는다.
//
// 사용 예(장면 pass 앞):
//   (void)polyte.Prepare(frame, renderer.Polyte());
//   if (const PolyteBinding* binding = polyte.Binding(); binding != nullptr) { ... }
//   polyte.Release(retired);                    // 장치를 닫을 때
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API PolyteGpu {
public:
    explicit PolyteGpu(Allocator& allocator) noexcept;
    PolyteGpu(const PolyteGpu&) = delete;
    PolyteGpu& operator=(const PolyteGpu&) = delete;

    // 이 그래프에 자원을 둔다. 렌더러 프레임의 첫 장면에서만 올린다. Polyte가 꺼져 있으면 자원을
    // 모두 놓는다. 오류: 표가 장치 상한을 넘으면 CapacityExceeded, 할당·장치 실패(그 프레임에는
    // Binding이 없고, 올리지 못한 것은 다음 프레임에 올린다).
    Result<void> Prepare(const SceneGpuFrame& frame, RendererPolyte& polyte) noexcept;

    // 마지막 Prepare가 준비한 자원이다. 그릴 수 있는 메시가 없으면 null이다.
    const PolyteBinding* Binding() const noexcept {
        return binding_.pages.IsNull() ? nullptr : &binding_;
    }

    void Release(Array<RenderHandle>& retired) noexcept;

    // page 버퍼의 handle과 칸 수다(시험·진단). 자원이 없으면 null과 0이다.
    RenderHandle Pages() const noexcept {
        return pages_;
    }

    uint32 SlotCapacity() const noexcept {
        return slotCapacity_;
    }

private:
    Result<void> Upload(const SceneGpuFrame& frame, RendererPolyte& polyte) noexcept;
    Result<GraphBuffer> UploadPages(const SceneGpuFrame& frame,
                                    const PolytePageStreaming& streaming,
                                    uint32 slotLimit) noexcept;
    void ReportSettled(const PolytePageStreaming& streaming) noexcept;

    Allocator* allocator_;
    RenderHandle pages_;
    uint32 slotCapacity_ = 0;
    SceneTableBuffer hierarchy_;
    SceneTableBuffer meshes_;
    SceneTableBuffer leaves_;
    // 이번 그래프의 자원이다.
    PolyteBinding binding_;
    uint64 preparedFrame_ = NumericLimits<uint64>::Max();
    // 표를 구간과 상관없이 다시 올려야 한다(page 버퍼를 잃었다).
    bool tablesStale_ = true;
    // 마지막으로 알린 다 올라온 상태다.
    uint32 reportedMeshes_ = 0;
    uint32 reportedPages_ = 0;
};

} // namespace rocks::render
