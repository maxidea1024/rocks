#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainRegionExport.h"

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

class TerrainEditMode;

// 복사본을 내보낼 파일을 하나씩 묻는 차례다(Docs/Design/Terrain 8.10.6절 TN8e4 — UE
// OnGizmoExportButtonClicked). 하나라도 답이 없으면 끝나지 않으므로 아무것도 쓰지 않는다.
//
// 사용 예:
//   steps.Start(mode);
//   if (const TerrainRegionExport::Item* item = steps.Current()) { ... item을 저장할 파일을 묻는다
//   }
//   ...
//   steps.Take(path);                                  // 창이 고른 파일
//   if (steps.IsDone()) { mode.ExportRegionFiles(steps.Files()); steps.Clear(); }
class TerrainRegionExportSteps final {
public:
    // mode의 복사본으로 처음부터 시작한다. 앞의 답은 버린다. 내보낼 것이 없거나 읽지 못하면(Error
    // 로그) Current가 null이다.
    void Start(const TerrainEditMode& mode) noexcept;
    // 지금 물을 것이다. 시작하지 않았거나 모두 답했으면 null이다.
    const TerrainRegionExport::Item* Current() const noexcept {
        return next_ < files_.items.Size() ? &files_.items[next_] : nullptr;
    }
    // Current의 파일을 정하고 다음으로 간다. 물을 것이 없으면 아무 일도 없다. path를 담지 못하면
    // Error 로그를 남기고 모두 버린다.
    void Take(StringView path) noexcept;
    // 모두 답했는지다.
    bool IsDone() const noexcept {
        return !files_.items.IsEmpty() && next_ == files_.items.Size();
    }
    // 앞에서 답한 파일이다. 없으면 비어 있다. 다음 창이 같은 폴더에서 열린다.
    StringView Previous() const noexcept {
        return next_ > 0 ? files_.items[next_ - 1].path.View() : StringView();
    }

    const TerrainRegionExport& Files() const noexcept {
        return files_;
    }
    void Clear() noexcept {
        files_ = {};
        next_ = 0;
    }

private:
    TerrainRegionExport files_;
    usize next_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
