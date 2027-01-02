#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Base/Guid.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 레벨의 배치를 기록하다가 저장을 막았거나 저장이 버린 것 하나다(EditorLevelSession::
// PlacedPrefabIssues). 저장 결과 화면이 인스턴스와 객체를 고르게 한다.
struct PlacedPrefabIssue {
    // 인스턴스의 열쇠다(PlacedPrefab::key).
    Guid key;
    // 문제가 난 객체다. 어느 것인지 모르면 null이다.
    ObjectHandle node{};
    // 분류가 없으면 {}(None)이다.
    AssetDiagnosticCode code{};
    // 참이면 이것 때문에 저장하지 못했다.
    bool blocksSave = false;
};

} // namespace rocks::editor
