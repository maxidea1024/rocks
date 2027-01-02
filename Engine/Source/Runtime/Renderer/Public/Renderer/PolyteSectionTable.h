#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/DirtyElementList.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/PolyteShadingBinTable.h>

namespace rocks::render {

class RenderMaterialTable;
class RenderMeshTable;
class RenderScene;
struct RenderMaterial;

// 줄의 자리는 GPU Scene 항목에 float로 들어간다. 자리 + 1이 정확히 표현되는 수까지만 쓴다.
inline constexpr uint32 PolyteSectionCapacity = (1u << 24) - 1u;

// 장면 하나의 Polyte 섹션 상태 표다(Docs/Design/Polyte 6.3절, 배치는
// Shared/PolyteVisibilityLayout.h). 메시에 Polyte 데이터가 있는 정적 메시 행마다 섹션 수만큼의 줄을
// 갖는다. 줄의 값은 보통 메시의 그리기 항목에서 얻으므로 두 경로가 같은 상태로 그린다. 위 16 bit는
// 셰이딩 bin이다(6.2.1절). 줄의 앞에는 섹션마다의 UV 밀도(9.2절)와
// 변위가 사라지는 깊이(9.4.2절)가 있다.
//
// 사용 예(Renderer::ApplyFrame, GPU Scene 갱신 앞):
//   if (sections.Update(scene, meshes, materials, settings.tessellation)) {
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
    // tessellates는 render.polyte.tessellation이다. 거짓이면 밀기만 하는 머티리얼을 보통 섹션으로
    // 적는다(9.4.2절). 값이 바뀌면 모든 줄의 상태를 다시 적는다.
    Result<void> Update(const RenderScene& scene, const RenderMeshTable& meshes,
                        const RenderMaterialTable& materials, bool tessellates) noexcept;

    // Polyte 셰이더가 없어 대체 메시로 그리는 머티리얼을 하나에 한 번 Warning으로 알린다. Polyte를
    // 쓰는 동안에만 부른다. 쓰지 않는 동안 적어 둔 머티리얼은 다음 호출이 알린다.
    void ReportMissingShaders(const RenderMaterialTable& materials) noexcept;

    // GPU Scene 항목에 적는 값이다. 줄의 시작 + 1이고, 줄이 없으면 0이다. 인스턴스가 사는 동안
    // 바뀌지 않는다.
    uint32 StartOf(uint32 sceneRow) const noexcept;

    // 줄이 있고 모든 섹션을 Polyte로 그릴 수 있는가다. 셰이딩 bin을 얻지 못한 섹션이나 머티리얼에
    // Polyte 셰이더가 없는 섹션이 있으면 거짓이다.
    bool IsDrawable(uint32 sceneRow) const noexcept;

    // 행의 섹션마다 셰이딩 bin이다(줄이 없으면 비었다). 0은 base pass에 그리지 않는 섹션이다.
    Span<const uint32> BinsOf(uint32 sceneRow) const noexcept;

    const PolyteShadingBinTable& Bins() const noexcept {
        return binTable_;
    }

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
        // 첫 섹션 상태의 자리다. 섹션마다의 값은 그 앞에 있다.
        uint32 first = 0;
        uint32 count = 0;
        bool drawable = false;
        bool overflowed = false;
    };

    // 변위가 없는 것과 같아 보통 섹션으로 적는 머티리얼인가다.
    bool DrawsFlatEverywhere(const RenderMaterial* material) const noexcept;
    Result<void> Resize(Row& row, uint32 count) noexcept;
    void ReleaseBins(const Row& row) noexcept;
    // 올린 값과 다르면 바꾸고 표시한다.
    Result<void> SetElement(uint32 element, uint32 value) noexcept;
    Result<void> WriteStates(const RenderScene& scene, const RenderMaterialTable& materials,
                             uint32 sceneRow, Row& row) noexcept;
    Result<void> WriteUvDensities(const RenderScene& scene, const RenderMeshTable& meshes,
                                  uint32 sceneRow, const Row& row) noexcept;
    Result<void> NoteMissingShaders(RenderMaterialId material) noexcept;
    Result<void> AssignBin(uint32 element, const PolyteShadingKey* key, Row& row) noexcept;

    Array<Row> rows_;
    Array<uint32> states_;
    // 줄마다 쥔 셰이딩 bin이다. states_는 장치에 올린 값이라 놓은 줄에도 옛 값이 남는다.
    Array<uint32> bins_;
    Array<uint32> scratch_;
    PolyteShadingBinTable binTable_;
    ElementRangeAllocator ranges_;
    DirtyElementList dirty_;
    // Polyte 셰이더가 없던 머티리얼이다(머티리얼마다 한 번). 앞의 reportedShaders_개는 이미 보았다.
    Array<RenderMaterialId> missingShaders_;
    usize reportedShaders_ = 0;
    bool overflowReported_ = false;
    bool binOverflowReported_ = false;
    bool recovered_ = false;
    bool tessellates_ = true;
    // tessellates_가 바뀐 뒤 아직 모든 줄을 다시 적지 못했다.
    bool rewritesAll_ = false;
};

} // namespace rocks::render
