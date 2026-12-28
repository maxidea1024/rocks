#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/PolyteFallbackRows.h>
#include <Renderer/PolyteShadingBinTable.h>

namespace rocks::render {

class GpuScene;
class PolyteSectionTable;
class RendererPolyte;
class RenderMeshTable;
class RenderScene;

// 장면의 행을 Polyte로 그릴 수 있는가를 본다(Docs/Design/Polyte 5.1.1절). 메인 view와 그림자가 같은
// 판정을 쓴다. view의 조건과, 주 pass에서 숨긴 행을 어떻게 할지는 부르는 쪽이 정한다.
//
// 사용 예:
//   const PolyteRowSource polyte(scene, gpuScene, meshes, rendererPolyte);
//   if (polyte.Draws(row)) { ... 이 행의 인스턴스를 culling 후보로 넣는다 ... }
//
// 가리키는 것들이 이 값보다 오래 살아야 한다.
class ROCKS_RENDERER_API PolyteRowSource {
public:
    PolyteRowSource(const RenderScene& scene, const GpuScene& gpuScene,
                    const RenderMeshTable& meshes, const RendererPolyte& polyte) noexcept;

    // 거짓이면 모든 행이 보통 메시다.
    bool IsActive() const noexcept {
        return sections_ != nullptr;
    }

    // 행을 Polyte로 그리는가다. 인스턴스 묶음은 모든 인스턴스가 같은 답이다. 거짓이면 보통 메시로
    // 그린다.
    bool Draws(uint32 sceneRow) const noexcept;

    // 행의 GPU Scene 행을 아는 테이블이다.
    const GpuScene& GetGpuScene() const noexcept {
        return *gpuScene_;
    }

    // GpuScene::HasAllRows다.
    bool HasAllGpuRows(uint32 sceneRow) const noexcept;

    // 보통 메시로 그리는 이유다. None이면 Draws가 참이다.
    PolyteFallbackReason FallbackReasonOf(uint32 sceneRow) const noexcept;

    // 행이 쓰는 메시의 page가 마지막으로 올라온 번호다(PolytePageStreaming::RevisionOf). Draws가
    // 참인 행에만 부른다.
    uint64 PageRevisionOf(uint32 sceneRow) const noexcept;

    // 섹션마다의 셰이딩 bin이다. Draws가 참인 행에만 부른다.
    Span<const uint32> BinsOf(uint32 sceneRow) const noexcept;

    // bin 번호의 표다. IsActive일 때만 부른다.
    const PolyteShadingBinTable& Bins() const noexcept;

private:
    PolyteFallbackReason UnusableReasonOf(uint32 sceneRow) const noexcept;
    // 행의 모든 GPU Scene 행을 culling 후보에 담을 수 있는가다(PolyteRowMask).
    bool HasUsableGpuRows(uint32 sceneRow) const noexcept;

    const RenderScene* scene_;
    const GpuScene* gpuScene_;
    const RenderMeshTable* meshes_;
    const RendererPolyte* polyte_;
    // Polyte를 쓰지 않으면 null이다.
    const PolyteSectionTable* sections_ = nullptr;
};

// 셰이딩 bin 번호의 집합이다. 행마다의 bin을 모아 중복 없는 목록을 만든다.
//
// 사용 예:
//   (void)used.Reset(source.Bins());
//   used.Add(source.BinsOf(row));
//   (void)used.AppendTo(source.Bins(), bins);
class ROCKS_RENDERER_API PolyteBinSet {
public:
    explicit PolyteBinSet(Allocator& allocator) noexcept : words_(allocator) {
    }

    // 비우고 table의 번호를 모두 담을 자리를 둔다. 오류: 할당 실패.
    Result<void> Reset(const PolyteShadingBinTable& table) noexcept;

    void Add(Span<const uint32> bins) noexcept;

    // 번호 오름차순으로 out 뒤에 붙인다. bin 0은 base pass에 그리지 않는 섹션이라 뺀다. 오류: 할당
    // 실패.
    Result<void> AppendTo(const PolyteShadingBinTable& table,
                          Array<PolyteShadingBin>& out) const noexcept;

private:
    // 번호마다 1 bit다.
    Array<uint32> words_;
};

} // namespace rocks::render
