#pragma once

#include "MaterialNodeDraft.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphCommand.h>

namespace rocks {

class TextLiteral;

} // namespace rocks

namespace rocks::editor {

// canvas가 보이는, 지금 고칠 수 있는 모델이다(닫혔거나 읽기 전용이면 null).
SharedPtr<GraphViewModel> EditableMaterialGraph(const WeakPtr<GraphCanvas>& canvas) noexcept;

// 명령을 undo 하나로 실행한다. 실패는 "could not {what}" Error 로그와 거짓이다.
//
// 사용 예:
//   (void)RunMaterialGraphEdit(*model, list, Text(CleanUpTitle), "remove the unused nodes");
bool RunMaterialGraphEdit(GraphViewModel& model, const nodegraph::GraphCommandList& list,
                          const Text& title, StringView what) noexcept;

// canvas가 보이는 그래프를 읽어 read(context)에 준다. read는 Result<void>를 주고, context는
// 그동안만 산다. 읽기 전용 모델도 읽는다. 오류: 캔버스나 모델 없음 NotReady, 모델을 읽지 못함,
// read의 오류.
//
// 사용 예:
//   (void)ReadMaterialGraph(canvas, catalog, allocator,
//                           [&](const MaterialGraphEditContext& context) noexcept {
//                               definition = FindMaterialNodeDefinition(context, node);
//                               return Result<void>::Success();
//                           });
template <typename Read>
Result<void> ReadMaterialGraph(const WeakPtr<GraphCanvas>& canvas,
                               const material::MaterialNodeCatalog& catalog, Allocator& allocator,
                               Read&& read) noexcept {
    const SharedPtr<GraphCanvas> shown = canvas.Lock();
    if (!shown || !shown->Model()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    nodegraph::GraphIdSource* ids = shown->Model()->Ids();
    auto opened = shown->Model()->Read();
    if (!opened || ids == nullptr) {
        return Result<void>::Failure(!opened ? opened.Error() : ErrorCode::NotReady);
    }

    return read(MaterialGraphEditContext{.view = opened.Value().View(),
                                         .layout = opened.Value().Layout(),
                                         .catalog = catalog,
                                         .ids = *ids,
                                         .allocator = allocator,
                                         .graph = shown->Graph()});
}

// EditMaterialGraph의 뒤쪽이다: built가 실패면 Error 로그를 남기고, 명령이 있으면 실행한다.
bool FinishMaterialGraphEdit(GraphViewModel& model, const Result<void>& built,
                             const nodegraph::GraphCommandList& list, const TextLiteral& title,
                             StringView what) noexcept;

// canvas가 보이는 그래프를 build(context, list)가 만든 명령으로 고친다(undo 하나, 이름은 title).
// 명령이 없으면 아무것도 하지 않고 참이다. 고칠 수 없는 그래프면 거짓이고, 실패는 "could not
// {what}" Error 로그와 거짓이다.
//
// 사용 예:
//   (void)EditMaterialGraph(canvas, catalog, allocator, AddPinTitle, "add a pin to a node",
//                           [&](const MaterialGraphEditContext& context,
//                               nodegraph::GraphCommandList& list) noexcept {
//                               return BuildAddMaterialPin(context, node, side, type, list);
//                           });
template <typename Build>
bool EditMaterialGraph(const WeakPtr<GraphCanvas>& canvas,
                       const material::MaterialNodeCatalog& catalog, Allocator& allocator,
                       const TextLiteral& title, StringView what, Build&& build) noexcept {
    const SharedPtr<GraphViewModel> model = EditableMaterialGraph(canvas);
    if (!model) {
        return false;
    }

    nodegraph::GraphCommandList list(allocator);
    const Result<void> built = ReadMaterialGraph(
        canvas, catalog, allocator,
        [&](const MaterialGraphEditContext& context) noexcept { return build(context, list); });
    return FinishMaterialGraphEdit(*model, built, list, title, what);
}

} // namespace rocks::editor
