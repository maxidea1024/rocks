#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/TerrainEditorDisplay.h>
#include <Renderer/TerrainMaterialPick.h>

namespace rocks::render {

class RenderMaterialTable;

// 지형 행의 편집 표시 테이블이다(Docs/Design/Renderer 45.2.14절 TNR5). 표시가 있는 행만 담는다.
// RenderTerrainTable이 가지며, 지형을 빼면 그 표시도 없앤다. 표시의 머티리얼마다 사용자 하나를 잡아
// 표시가 바뀔 때까지 머티리얼이 제거되지 않게 한다.
//
// 스레드: 렌더러 lane 전용이다.
//
// 사용 예:
//   const RenderTerrainEditorDisplays& displays = table.EditorDisplays();
//   const TerrainMaterialPick base = displays.ChooseBase(row, lod, materials);
//   if (base.outcome == TerrainMaterialOutcome::Draw) { /* 원래 머티리얼 대신 그린다 */ }
//   for (uint32 index = 0; index < displays.OverlayCount(row); ++index) {
//       const TerrainMaterialPick overlay = displays.ChooseOverlay(row, index, materials);
//   }
class ROCKS_RENDERER_API RenderTerrainEditorDisplays {
public:
    explicit RenderTerrainEditorDisplays(Allocator& allocator) noexcept;

    RenderTerrainEditorDisplays(const RenderTerrainEditorDisplays&) = delete;
    RenderTerrainEditorDisplays& operator=(const RenderTerrainEditorDisplays&) = delete;

    // 행의 표시를 바꾼다. 두 목록이 모두 비면 없앤다. 새 머티리얼의 사용자를 먼저 잡고 옛 사용자를
    // 놓는다. 머티리얼은 모두 살아 있어야 한다(부르는 쪽이 본다). 오류: 할당 실패(앞 표시 그대로).
    Result<void> Set(uint32 row, Span<const RenderMaterialId> baseMaterials,
                     Span<const TerrainEditorOverlay> overlays,
                     RenderMaterialTable& materials) noexcept;

    // 행의 표시를 없앤다(없으면 무동작).
    void Remove(uint32 row, RenderMaterialTable& materials) noexcept;

    // 모든 표시를 없앤다.
    void Clear(RenderMaterialTable& materials) noexcept;

    // 행에 표시가 있는가다.
    bool Has(uint32 row) const noexcept {
        return Find(row) != nullptr;
    }

    // 표시가 있는 행 수다.
    usize Count() const noexcept {
        return displays_.Count();
    }

    // LOD lod에서 원래 머티리얼 대신 그릴 머티리얼이다. Draw가 아니면 원래 머티리얼로 그린다. 표면
    // 영역이고 불투명 또는 마스크이며 Terrain 셰이더가 있는 머티리얼만 Draw다. 받을 수 없는
    // 머티리얼은 표시마다 Error를 한 번 남긴다. 텍스처나 셰이더 컴파일을 기다리는 머티리얼은
    // 알리지 않는다(Wait).
    TerrainMaterialPick ChooseBase(uint32 row, uint32 lod,
                                   const RenderMaterialTable& materials) const noexcept;

    // 행이 덧그릴 머티리얼 수다(표시가 없으면 0).
    uint32 OverlayCount(uint32 row) const noexcept;

    // index번째 덧그리기의 머티리얼이다. Draw가 아니면 그리지 않는다. 투명이고 Terrain 셰이더가
    // 있는 머티리얼만 Draw다. 로그 규칙은 ChooseBase와 같다.
    TerrainMaterialPick ChooseOverlay(uint32 row, uint32 index,
                                      const RenderMaterialTable& materials) const noexcept;

    // index번째 덧그리기가 wireframe인가다.
    bool OverlayWireframe(uint32 row, uint32 index) const noexcept;

private:
    struct Display {
        explicit Display(Allocator& allocator) noexcept
            : base(allocator), overlays(allocator), baseReported(allocator),
              overlayReported(allocator) {
        }

        Array<RenderMaterialId> base;
        Array<TerrainEditorOverlay> overlays;
        // 받을 수 없는 머티리얼을 이미 알렸는가다(const인 고르기가 바꾼다).
        mutable Array<bool> baseReported;
        mutable Array<bool> overlayReported;
    };

    const Display* Find(uint32 row) const noexcept;
    static void AddUsers(const Display& display, RenderMaterialTable& materials) noexcept;
    static void RemoveUsers(const Display& display, RenderMaterialTable& materials) noexcept;

    Allocator* allocator_;
    HashMap<uint32, UniquePtr<Display>> displays_;
};

} // namespace rocks::render
