#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Math/Vector3.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowRedrawReference.h>

namespace rocks::render {

struct VirtualShadowInvalidation;
struct VirtualShadowMap;

// 무효화 하나가 mip에서 버리는 페이지 사각형(양 끝을 포함한다)이다.
struct VirtualShadowInvalidatedPages {
    bool any = false;
    uint32 firstX = 0;
    uint32 firstY = 0;
    uint32 lastX = 0;
    uint32 lastY = 0;

    bool operator==(const VirtualShadowInvalidatedPages&) const noexcept = default;
};

// VirtualShadowInvalidateCompute의 셈을 배정밀도로 한 것이다(9.3절). camera는 상자와 맵의 원점을 잰
// 점, slack은 사각형을 더 넓히는 texel 수다. slack을 작은 양수와 음수로 준 두 답이 다르면 GPU의
// 단정밀도가 어느 쪽으로든 갈 수 있는 상자다.
ROCKS_RENDERER_API VirtualShadowInvalidatedPages VirtualShadowInvalidatedPagesOf(
    const VirtualShadowMap& map, uint32 mip, const VirtualShadowInvalidation& invalidation,
    const Vec3d& camera, double slack = 0.0) noexcept;

// 가상 그림자 페이지 관리의 CPU 기준 구현이다(Docs/Design/VirtualShadows 3.5·7.2절). GPU의
// 결과(VirtualShadowPagesGpu)와 칸마다 견주는 데만 쓴다. 셰이더의 식을 옮기지 않고 규칙을 목록으로
// 풀어 쓴 것이라 느리다.
//
// 사용 예:
//   VirtualShadowPageReference reference(allocator, 512);
//   auto ran = reference.Run(run);
//   const uint32 entry = reference.Table()[cell];
class VirtualShadowPageReference {
public:
    // 풀의 페이지 하나다.
    struct Page {
        uint32 map = 0;
        uint32 mip = 0;
        uint32 x = 0;
        uint32 y = 0;
        uint32 requested = 0;
        uint32 drawn = 0;
        // 정적 층을 마지막으로 그린 프레임이다.
        uint32 staticDrawn = 0;
        // 비어 있으면 거짓이다. 나머지는 Shared/VirtualShadowPageLayout.h의 같은 이름의 bit다.
        bool used = false;
        bool staticValid = false;
        bool dynamicValid = false;
        bool staticClean = false;
        bool dynamicStale = false;
        bool dynamicClean = false;
        bool drawnDetail = false;
        bool coarseRequest = false;
        bool staticLodPending = false;
        bool dynamicLodPending = false;
        // 위의 둘을 적을 때까지 올라온 Polyte page의 번호다.
        uint32 staticLodPage = 0;
        uint32 dynamicLodPage = 0;
        // HZB의 상태(VirtualShadowHzbReady, VirtualShadowHzbPrevious, VirtualShadowHzbChanged)다.
        bool hzbReady = false;
        bool hzbPrevious = false;
        bool hzbChanged = false;
    };

    // HZB를 만들 페이지다. staticLayer면 정적 층으로 만든다.
    struct HzbPage {
        uint32 page = 0;
        bool staticLayer = false;
    };

    // 초기화할 페이지다. mode는 VirtualShadowInitBoth, VirtualShadowInitDynamic,
    // VirtualShadowInitCopyStatic 가운데 하나다.
    struct InitPage {
        uint32 page = 0;
        uint32 mode = 0;
    };

    ROCKS_RENDERER_API VirtualShadowPageReference(Allocator& allocator, uint32 pageCount) noexcept;
    VirtualShadowPageReference(const VirtualShadowPageReference&) = delete;
    VirtualShadowPageReference& operator=(const VirtualShadowPageReference&) = delete;

    // 실행 한 번이다. 오류면 할당 실패(OutOfMemory)이고 상태는 정해지지 않는다.
    ROCKS_RENDERER_API Result<void> Run(const VirtualShadowPageRun& run) noexcept;

    // 풀에 무엇이든 그린 것으로 적는다. 시험이 래스터 대신 부른다.
    void MarkDrawn(uint32 page, bool staticLayer) noexcept {
        Page& target = pages_[page];
        target.staticClean = target.staticClean && !staticLayer;
        target.dynamicClean = target.dynamicClean && staticLayer;
    }

    // 제자리에서 변하는 물체가 덮은 것으로 적는다(9.4절). 시험이 culling 대신 부른다.
    void MarkStale(uint32 page) noexcept {
        pages_[page].dynamicStale = true;
    }

    // page가 덜 올라와 성기게 그린 것으로 적는다(9.6절). 시험이 culling 대신 부른다.
    void MarkLodPending(uint32 page, bool staticLayer, uint32 revision) noexcept {
        Page& target = pages_[page];
        (staticLayer ? target.staticLodPending : target.dynamicLodPending) = true;
        (staticLayer ? target.staticLodPage : target.dynamicLodPage) = revision;
    }

    // Polyte가 그린 것으로 적는다. MarkDrawn에 HZB를 다시 만들어야 한다는 표시를 더한 것이다.
    // usesStaticLayer는 그 페이지의 맵이 정적 층을 쓰는가다(11.2절).
    void MarkPolyteDrawn(uint32 page, bool staticLayer, bool usesStaticLayer) noexcept {
        MarkDrawn(page, staticLayer);
        Page& target = pages_[page];
        target.hzbChanged = target.hzbChanged || staticLayer || !usesStaticLayer;
    }

    // 페이지의 HZB 상태를 그대로 적는다. 시험이 GPU의 기록을 고쳐 쓸 때 함께 부른다. 쓰지 않는
    // 페이지면 아무 일도 하지 않는다.
    void SetHzbState(uint32 page, bool ready, bool previous, bool changed) noexcept {
        Page& target = pages_[page];
        if (target.used) {
            target.hzbReady = ready;
            target.hzbPrevious = previous;
            target.hzbChanged = changed;
        }
    }

    // HZB를 다시 만들 페이지를 모으고 만든 것으로 적는다. 차례는 페이지 번호의 차례다. last는 이
    // 화면의 마지막 고르기인가다. 만드는 일 자체는 VirtualShadowHzbReference::Build가 한다. 오류:
    // 할당 실패.
    ROCKS_RENDERER_API Result<void> BuildHzbPages(Span<const VirtualShadowMap> maps, bool last,
                                                  Array<HzbPage>& out) noexcept;

    // 이 프레임에 그림자의 목록이 넘친 것으로 적는다(9.6절). 그 프레임의 첫 Run 뒤에 부른다.
    void NoteOverflow() noexcept {
        redraw_.NoteOverflow();
    }

    const VirtualShadowRedrawReference& Redraw() const noexcept {
        return redraw_;
    }

    // 페이지 표(VirtualShadowLayout.h의 bit)와 플래그 버퍼다. GPU의 내용과 같아야 한다.
    Span<const uint32> Table() const noexcept {
        return table_.View();
    }

    Span<const uint32> Flags() const noexcept {
        return flags_.View();
    }

    Span<const Page> Pages() const noexcept {
        return pages_.View();
    }

    // 오래 쓰지 않은 것부터의 페이지 번호다.
    Span<const uint32> Order() const noexcept {
        return order_.View();
    }

    // 초기화할 페이지다. 차례는 뜻이 없다.
    Span<const InitPage> InitPages() const noexcept {
        return init_.View();
    }

    // 새 요청에 줄 수 있던 페이지, 표에 없던 요청, 받지 못한 요청의 수다.
    uint32 FreePages() const noexcept {
        return free_;
    }

    uint32 NewRequests() const noexcept {
        return wanted_;
    }

    uint32 FailedRequests() const noexcept {
        return failed_;
    }

    // 더 자세한 단계를 기다리다 마지막 Run이 다시 그리기로 한 층의 수다(9.6절).
    uint32 RefinedLayers() const noexcept {
        return refinedLayers_;
    }

private:
    // 요청된 칸이다. 표와 같은 자리에 있다.
    struct Request {
        bool requested = false;
        bool detail = false;
    };

    Result<void> Mark(const VirtualShadowPageRun& run) noexcept;
    void Invalidate(const VirtualShadowPageRun& run) noexcept;
    Result<void> UpdatePages(const VirtualShadowPageRun& run) noexcept;
    Result<void> Allocate(const VirtualShadowPageRun& run) noexcept;
    void Link(const VirtualShadowPageRun& run) noexcept;
    void MoveMask(const VirtualShadowPageRun& run, uint32 number, uint32 x, uint32 y,
                  uint32 steps) noexcept;
    Result<void> Prepare(const VirtualShadowPageRun& run) noexcept;

    uint32 pageCount_;
    VirtualShadowRedrawReference redraw_;
    bool started_ = false;
    Array<Page> pages_;
    Array<uint32> order_;
    Array<uint32> table_;
    Array<uint32> flags_;
    Array<Request> requests_;
    Array<InitPage> init_;
    uint32 free_ = 0;
    uint32 wanted_ = 0;
    uint32 failed_ = 0;
    uint32 refinedLayers_ = 0;
};

} // namespace rocks::render
