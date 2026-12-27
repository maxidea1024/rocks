#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {

class ProceduralMeshComponent;

} // namespace rocks

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class EditorAssetSession;
class StaticMeshConversionDialogs;

// 절차 메시 컴포넌트를 정적 메시 에셋으로 저장한다(Docs/Design/DynamicMesh 4.7절 — UE
// FProceduralMeshComponentDetails::ClickedOnConvertToStaticMesh). component의 값을 먼저 읽고 새
// 에셋의 경로를 묻는다. 사용자가 확인하면 그 경로에 만든다. 경로를 묻는 동안 component가 바뀌거나
// 사라져도 누른 때의 모양을 저장한다. 실패는 dialogs로 알리고 로그에 남긴다.
//
// from은 대화 상자를 열 창에 붙은 요소다. 그 요소가 도중에 사라져도 창이 살아 있으면 알린다.
// allocator와 assets는 대화 상자보다 오래 산다.
//
// 사용 예(단추를 눌렀을 때):
//   StartStaticMeshConversion(allocator, component, *button, assets, dialogs);
void StartStaticMeshConversion(Allocator& allocator, const ProceduralMeshComponent& component,
                               const ui::Element& from, EditorAssetSession& assets,
                               const SharedPtr<StaticMeshConversionDialogs>& dialogs) noexcept;

} // namespace rocks::editor
