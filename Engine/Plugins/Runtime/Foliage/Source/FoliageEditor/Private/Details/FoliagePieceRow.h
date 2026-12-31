#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Foliage/FoliageAllocator.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class FoliageEditorWorldService;
class ObjectRegistry;

namespace editor {

class EditorNotifications;

} // namespace editor

// 세부 정보에 보이는 `Foliage Meshes` 줄 하나다(Docs/Design/Foliage 11.12절 FL3a7b). 줄의 칸이 나눠
// 쥐고, FoliagePieceChecks는 약하게 가리킨다.
struct FoliagePieceRow {
    // 등록을 놓으면 null이 된다. 그 뒤의 줄은 아무 일도 하지 않는다.
    FoliageEditorWorldService* service = nullptr;
    editor::EditorNotifications* notifications = nullptr;
    // 세부 정보의 대상이다. registry는 보기보다 오래 산다.
    ObjectRegistry* registry = nullptr;
    Array<ObjectHandle> objects{FoliageAllocator()};
    // 대상 가운데 액터 타입의 에셋이다. 메시만 그리지 않는(staticMeshOnly가 꺼진) 것도 있다.
    Array<AssetId> types{FoliageAllocator()};
    // 줄을 지을 때 objects마다 적혀 있던 메시의 수다. 메시만 그리지 않던 것은 비었다. 지금과 다르면
    // 줄을 다시 짓는다.
    Array<Optional<usize>> pieces{FoliageAllocator()};
    // 칸을 만드는 재료다. 줄을 지을 때마다 새로 받는다.
    editor::InspectorRowUi ui;
    // 줄을 다시 짓는다.
    editor::InspectorRefreshRequest refresh;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
