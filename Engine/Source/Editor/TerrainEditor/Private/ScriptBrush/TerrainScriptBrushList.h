#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainScriptBrushChoice.h"
#include "TerrainScriptBrushEntry.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainToolTarget;
struct TerrainBrushFailure;

// 대상 지형의 고른 edit layer에 붙은 스크립트 brush의 목록이다(Docs/Design/Terrain 18.10.2절 — UE
// Edit Layer Blueprint Brushes의 자료). 먼저 그리는 brush부터다. 지형을 바꾸지 않는다(바꾸는 것은
// TerrainScriptBrushEditing이다).
//
// 사용 예:
//   TerrainScriptBrushList list(target);
//   if (list.Refresh() && list.AcceptsBrushes()) {
//       for (const TerrainScriptBrushEntry& entry : list.Entries()) { ... }
//   }
//
// 수명: target이 더 오래 산다. 게임 스레드 전용이다.
class TerrainScriptBrushList final {
public:
    explicit TerrainScriptBrushList(const TerrainToolTarget& target) noexcept : target_(target) {
    }

    TerrainScriptBrushList(const TerrainScriptBrushList&) = delete;
    TerrainScriptBrushList& operator=(const TerrainScriptBrushList&) = delete;

    // 지금 지형에서 다시 읽는다. 대상 지형이나 주인이 없으면 빈 목록이다. 오류(Error 로그, 목록은
    // 빈다): brush나 layer를 읽지 못한 오류, 할당 실패.
    Result<void> Refresh() noexcept;

    // 다음 Refresh까지 유효하다.
    Span<const TerrainScriptBrushEntry> Entries() const noexcept {
        return entries_.View();
    }
    // brush의 항목이다. 없으면 null이다.
    const TerrainScriptBrushEntry* Find(ObjectHandle brush) const noexcept;
    // 목록에서 brush의 자리다. 없으면 Entries().Size()다.
    usize IndexOf(ObjectHandle brush) const noexcept;

    // 목록의 edit layer다. 없으면 null이다.
    const Guid& Layer() const noexcept {
        return layer_;
    }
    // 그 layer의 종류가 brush를 받는지다. layer가 없으면 거짓이다.
    bool AcceptsBrushes() const noexcept {
        return acceptsBrushes_;
    }
    bool IsLayerLocked() const noexcept {
        return isLayerLocked_;
    }
    // 그 layer의 종류 이름이다. layer가 없으면 비어 있다.
    const Text& LayerKind() const noexcept {
        return layerKind_;
    }

    // 대상 지형의 layer에 붙일 수 있는 brush를 out에 담는다(앞 내용은 지운다): 지형의 주인과 같은
    // 레벨에 있고, 붙지 않았거나 붙은 곳의 지형이나 layer가 사라졌다. 숨긴 것도 든다. 오류:
    // Refresh와 같다.
    Result<void> ReadUnassigned(Array<TerrainScriptBrushChoice>& out) const noexcept;

private:
    Result<void> Read() noexcept;
    Result<void> ReadLayer() noexcept;
    Result<void> ReadEntry(ObjectHandle brush, TerrainScriptBrushEntry& out) const noexcept;
    // 그 단의 상태에서 이 brush의 상태를 정한다.
    Result<void> ReadState(TerrainScriptBrushEntry& entry) const noexcept;

    const TerrainToolTarget& target_;
    Array<TerrainScriptBrushEntry> entries_{TerrainAllocator()};
    Guid layer_{};
    Text layerKind_;
    bool acceptsBrushes_ = false;
    bool isLayerLocked_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
