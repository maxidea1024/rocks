#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::nodegraph {

class GraphCommandList;

} // namespace rocks::nodegraph

namespace rocks::editor {

class GraphCanvas;
class GraphViewModel;

// canvas가 보이는, 지금 고칠 수 있는 모델이다(닫혔거나 읽기 전용이면 null).
SharedPtr<GraphViewModel> EditableMaterialGraph(const WeakPtr<GraphCanvas>& canvas) noexcept;

// 명령을 undo 하나로 실행한다. 실패는 "could not {what}" Error 로그와 거짓이다.
//
// 사용 예:
//   (void)RunMaterialGraphEdit(*model, list, Text(CleanUpTitle), "remove the unused nodes");
bool RunMaterialGraphEdit(GraphViewModel& model, const nodegraph::GraphCommandList& list,
                          const Text& title, StringView what) noexcept;

} // namespace rocks::editor
