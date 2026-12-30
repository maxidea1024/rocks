#pragma once

#include <Base/Guid.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// Move To 선택기의 폴더 하나다(OutlinerFolderActions::MoveCandidates가 경로 순으로 채운다). path는
// 맨 위 폴더부터 이은 이름이다("Lights/Interior").
struct OutlinerFolderCandidate {
    explicit OutlinerFolderCandidate(Allocator& allocator) noexcept : path(allocator) {
    }

    Guid id{};
    String path;
};

} // namespace rocks::editor
