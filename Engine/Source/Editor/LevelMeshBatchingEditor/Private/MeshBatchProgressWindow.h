#pragma once

#include "MeshBatchProgress.h"

#include <Core/Memory/Allocator.h>
#include <EditorFramework/Progress/ItemProgress.h>

namespace rocks::editor {

// 묶기의 진행을 셸 진행 창으로 보인다(Docs/Design/RocksStrata 58.3절). 묶음이 둘 이상이면 Cancel을
// 받는다. 만들면 창이 열리고 소멸이 닫는다.
class MeshBatchProgressWindow final : public MeshBatchProgress {
public:
    // total은 처리할 묶음의 수다.
    explicit MeshBatchProgressWindow(usize total) noexcept;

    bool Enter(StringView name) noexcept override;
    void Leave() noexcept override;

private:
    bool warned_ = false;
    ItemProgress progress_;
};

} // namespace rocks::editor
