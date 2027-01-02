#pragma once

#include <EditorBackend/WorldEditing/PrefabPivot.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 고른 Actor로 prefab을 만들 때 창이 묻는 값이다(UE FNewLevelInstanceParams).
struct MakePrefabOptions {
    PrefabPivotKind pivot = PrefabPivotKind::BottomCenter;
    // pivot이 Actor일 때만 쓴다.
    ObjectHandle pivotActor{};
    // 거짓이면 다음부터 창을 띄우지 않는다.
    bool alwaysShowDialog = true;
};

} // namespace rocks::editor
