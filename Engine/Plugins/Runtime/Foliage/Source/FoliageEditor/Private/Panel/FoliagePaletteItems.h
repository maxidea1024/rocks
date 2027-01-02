#pragma once

#include "FoliagePaletteItem.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/AssetId.h>

namespace rocks {

class FoliageToolTypes;

namespace editor {

class EditorAssetSession;

} // namespace editor

// 팔레트가 보이는 타입의 목록이다(Docs/Design/Foliage 11.9절). 이름으로 거르고 차례를 정한다.
//
// 사용 예:
//   (void)items.SetSearch("oak");
//   if (auto updated = items.Update(mode.Session().Types(), assets); !updated) { return updated; }
//   for (const FoliagePaletteItem& item : items.Shown()) { ... }
//
// 셸 UI 스레드 전용이다.
class FoliagePaletteItems {
public:
    // 다음 Update부터 이름에 text가 든 것만 보인다(대소문자 무시, 비면 모두). 오류: 할당 실패.
    Result<void> SetSearch(StringView text) noexcept;
    StringView Search() const noexcept {
        return search_.View();
    }

    // 다음 Update부터 이름의 차례를 뒤집는다.
    void SetDescending(bool isDescending) noexcept {
        isDescending_ = isDescending;
    }
    bool IsDescending() const noexcept {
        return isDescending_;
    }

    // types와 assets의 지금 값으로 다시 만든다. assets는 null일 수 있다(이름을 모른다). 오류: 할당
    // 실패. 그때는 앞의 목록 그대로다.
    Result<void> Update(const FoliageToolTypes& types, editor::EditorAssetSession* assets) noexcept;

    // 다음 Update까지 유효하다.
    Span<const FoliagePaletteItem> Shown() const noexcept {
        return shown_.View();
    }
    const FoliagePaletteItem* Find(uint64 key) const noexcept;
    const FoliagePaletteItem* Find(const AssetId& type) const noexcept;

    // --- 거르지 않은 전체의 수다.

    usize TypeCount() const noexcept {
        return typeCount_;
    }
    // 볼륨이 심은 것은 빠진다.
    usize PlacedCount() const noexcept {
        return placedCount_;
    }
    usize StaleTypeCount() const noexcept {
        return staleTypeCount_;
    }

private:
    Result<uint64> KeyOf(const AssetId& type) noexcept;

    Array<FoliagePaletteItem> shown_{FoliageAllocator()};
    // 본 타입이다. 자리에 1을 더한 것이 키다. 늘기만 한다.
    Array<AssetId> known_{FoliageAllocator()};
    String search_{FoliageAllocator()};
    bool isDescending_ = false;
    usize typeCount_ = 0;
    usize placedCount_ = 0;
    usize staleTypeCount_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
