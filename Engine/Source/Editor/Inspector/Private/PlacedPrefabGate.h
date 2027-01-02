#pragma once

#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <Inspector/InspectorEditGate.h>

namespace rocks::editor {

// 레벨에 놓은 prefab 인스턴스의 값을 읽기 전용으로 보이고 까닭을 툴팁에 적는다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.16절). 무엇을 잠글지는 문서가 정한다(EditDocument::FieldIssue).
// 되돌리기만 되는 자리도 가린다.
//
// 수명: source는 이 객체보다 오래 산다.
class PlacedPrefabGate final : public InspectorEditGate {
public:
    explicit PlacedPrefabGate(EditorWorldSource& source) noexcept : source_(source) {
    }

    InspectorEditState EditState(ObjectHandle target, const PropertyPath& path) noexcept override;

private:
    EditorWorldSource& source_;
};

} // namespace rocks::editor
