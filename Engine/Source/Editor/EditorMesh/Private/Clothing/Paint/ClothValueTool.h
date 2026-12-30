#pragma once

#include <Core/Optional.h>
#include <EditorViewport/EditorPreviewViewportTool.h>

namespace rocks::editor {

// 포인터 아래의 천 값을 아는 viewport 도구다. 이 도구를 품는 쪽(SkeletalMeshViewTool)이 칠하는 동안
// 그 값을 화면 글로 보인다(Docs/Design/MeshEditor 14.8절 8).
class ClothValueTool : public EditorPreviewViewportTool {
public:
    // 마지막으로 그릴 때 포인터 아래에 있던 값이다. 천을 가리키지 않으면 비어 있다.
    virtual Optional<float> HoverValue() const noexcept = 0;
};

} // namespace rocks::editor
