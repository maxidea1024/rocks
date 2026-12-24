#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/DirtyElementList.h>
#include <Renderer/ElementRangeAllocator.h>

namespace rocks::render {

class RenderMeshTable;
class RenderScene;

// 줄의 자리는 GPU Scene 항목에 float로 들어간다. 자리 + 1이 정확히 표현되는 수까지만 쓴다.
inline constexpr uint32 PolyteSectionCapacity = (1u << 24) - 1u;

// 장면 하나의 Polyte 섹션 상태 표다(Docs/Design/Polyte 6.3절, 배치는
// Shared/PolyteVisibilityLayout.h). 메시에 Polyte 데이터가 있는 정적 메시 행마다 섹션 수만큼의 줄을
// 갖는다. 줄의 값은 보통 메시의 그리기 항목에서 얻으므로 두 경로가 같은 상태로 그린다.
//
// 사용 예(Renderer::ApplyFrame, GPU Scene 갱신 앞):
//   if (sections.Update(scene, meshes)) {
//       scene.ClearChangedSectionRows();
//   }
//   if (sections.IsDrawable(row)) { ... Polyte로 그린다 ... }
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API PolyteSectionTable {
public:
    explicit PolyteSectionTable(Allocator& allocator,
                                uint32 capacity = PolyteSectionCapacity) noexcept;

    // scene.ChangedSectionRows()의 줄을 다시 만든다. 용량을 넘은 행은 줄이 없고 IsDrawable이
    // 거짓이다(Warning 한 번). 오류: 할당 실패. 그때는 목록을 비우지 말고 다음에 다시 부른다.
    Result<void> Update(const RenderScene& scene, const RenderMeshTable& meshes) noexcept;

    // GPU Scene 항목에 적는 값이다. 줄의 시작 + 1이고, 줄이 없으면 0이다. 인스턴스가 사는 동안
    // 바뀌지 않는다.
    uint32 StartOf(uint32 sceneRow) const noexcept;

    // 줄이 있고 모든 섹션을 고정 기능으로 그릴 수 있는가다. 머티리얼 셰이더가 깊이나 velocity를
    // 정하는 섹션이 있으면 거짓이다.
    bool IsDrawable(uint32 sceneRow) const noexcept;

    Span<const uint32> States() const noexcept {
        return states_.View();
    }

    // 올리지 않은 구간이다. MarkUploaded까지 쌓인다.
    Span<const ElementRange> DirtyRanges() const noexcept {
        return dirty_.Ranges();
    }

    void MarkUploaded() noexcept {
        dirty_.Clear();
    }

    // 용량이 모자라 줄이 없던 행이 줄을 얻었으면 참을 주고 지운다. 그 행의 GPU Scene 항목은 줄이
    // 없는 값(0)이므로 다시 올려야 한다(GpuScene::RequestResync).
    bool TakeRecovered() noexcept {
        const bool recovered = recovered_;
        recovered_ = false;
        return recovered;
    }

private:
    struct Row {
        uint32 first = 0;
        uint32 count = 0;
        bool drawable = false;
        bool overflowed = false;
    };

    Result<void> Resize(Row& row, uint32 count) noexcept;
    Result<void> WriteStates(const RenderScene& scene, uint32 sceneRow, Row& row) noexcept;

    Array<Row> rows_;
    Array<uint32> states_;
    Array<uint32> scratch_;
    ElementRangeAllocator ranges_;
    DirtyElementList dirty_;
    bool overflowReported_ = false;
    bool recovered_ = false;
};

} // namespace rocks::render
