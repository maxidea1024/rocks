#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 클릭에 맞은 것이다(Docs/Design/RocksStrata/51-EditorModes.ko.md 51.5절). EditorMode::OnPicked가
// 받는다.
//
// 사용 예:
//   if (item.IsEmpty()) { ... } // 빈 곳을 눌렀다
//   if (item.instance >= 0) { ... } // item.component의 그 인스턴스를 눌렀다
struct EditorPickedItem {
    // 빈 곳을 눌렀는지다.
    bool IsEmpty() const noexcept {
        return component.IsNull();
    }

    ObjectHandle component{};
    // component가 인스턴스를 여럿 그리면(InstancedStaticMeshComponent) 맞은 인스턴스의 지금
    // 번호이고, 아니면 -1이다.
    int32 instance = -1;
};

} // namespace rocks::editor
