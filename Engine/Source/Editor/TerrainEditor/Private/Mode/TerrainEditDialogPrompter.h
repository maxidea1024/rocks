#pragma once

#include "TerrainEditPrompter.h"

#include <Core/Memory/Allocator.h>

namespace rocks {

// 까닭을 메시지 창으로 보인다. 창을 열지 못하면 Warning을 남긴다. UI 스레드 전용이다.
class TerrainEditDialogPrompter final : public TerrainEditPrompter {
public:
    explicit TerrainEditDialogPrompter(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    void ShowBlocked(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                     TerrainEditBlock block) noexcept override;

private:
    Allocator& allocator_;
};

} // namespace rocks
