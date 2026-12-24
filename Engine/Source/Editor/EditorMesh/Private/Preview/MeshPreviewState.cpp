#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshPreviewState.h"

// 메시 편집기 창의 미리보기 값이다(Docs/Design/MeshEditor 13.2절 MXD32).
namespace rocks::editor {

MeshPreviewState::MeshPreviewState(Allocator& allocator) noexcept : changed_(allocator) {
}

void MeshPreviewState::SetLod(int32 lod) noexcept {
    const int32 next = lod < AutoLod ? AutoLod : lod;
    if (lod_ == next) {
        return;
    }

    lod_ = next;
    changed_.Broadcast();
}

void MeshPreviewState::KeepLodBelow(uint32 count) noexcept {
    if (lod_ != AutoLod && static_cast<uint32>(lod_) >= count) {
        SetLod(AutoLod);
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
