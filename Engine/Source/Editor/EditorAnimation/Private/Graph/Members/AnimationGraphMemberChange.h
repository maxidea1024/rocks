#pragma once

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationGraphParameter.h>
#include <AnimationGraph/AnimationValueType.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphMemberEdits.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

class EditCommands;
class GraphCommands;

// 멤버를 읽고 고칠 대상이다. 포인터가 가리키는 것은 쓰는 쪽이 놓을 때까지 산다.
struct AnimationGraphMemberTarget {
    EditorPackageSet* packages = nullptr;
    const AnimationDocumentNodeRegistry* nodes = nullptr;
    EditCommands* edits = nullptr;
    GraphCommands* graphs = nullptr;
    SharedPtr<GraphSessionModel> model;
    ObjectHandle object{};
};

// 파라미터 배열의 편집 하나다.
struct AnimationParameterChange {
    enum class Kind : uint8 {
        None,
        // value를 index에 넣는다.
        Insert,
        Remove,
        // index의 이름을 name으로 바꾼다.
        Rename,
        // index를 옮긴다. 옮긴 뒤의 번호가 to다.
        Move,
        // index의 타입을 type으로 바꾼다. 기본값은 0이 된다.
        Retype
    };

    Kind kind = Kind::None;
    usize index = 0;
    usize to = 0;
    Name name{};
    AnimationValueType type = AnimationValueType::Float;
    AnimationGraphParameter value{};
};

// 멤버의 편집 한 번이다. 파라미터 배열과 문서를 함께 고칠 수 있다.
struct AnimationGraphMemberChange {
    explicit AnimationGraphMemberChange(Allocator& allocator) noexcept : commands(allocator) {
    }

    AnimationParameterChange parameter;
    nodegraph::GraphCommandList commands;
};

// ReadAnimationGraphMembers가 준다. 호출 동안만 유효하다.
struct AnimationGraphMembersRead {
    const nodegraph::GraphReadView& view;
    const nodegraph::GraphDocumentLayout& layout;
    const AnimationGraphMemberContext& context;
};

// 문서와 파라미터를 함께 읽는다. read(const AnimationGraphMembersRead&)는 Result<void>를 준다. 읽는
// 동안에는 고칠 수 없다.
//
// 사용 예:
//   AnimationGraphMemberChange change(allocator);
//   auto built = ReadAnimationGraphMembers(target, allocator, [&](const auto& members) noexcept {
//       change.parameter = {.kind = AnimationParameterChange::Kind::Remove, .index = index};
//       return Result<void>::Success();
//   });
//   if (built) { built = ApplyAnimationGraphMemberChange(target, change, title); }
//
// 오류: 문서를 읽을 수 없음, read의 오류.
template <class Read>
Result<void> ReadAnimationGraphMembers(const AnimationGraphMemberTarget& target,
                                       Allocator& allocator, Read&& read) noexcept {
    auto document = target.model->Read();
    if (!document) {
        return Result<void>::Failure(document.Error());
    }

    const nodegraph::GraphReadView view = document.Value().View();
    return ReadObject<AnimationGraph>(
        target.packages->Registry(), target.packages->Access(), target.object,
        [&](const AnimationGraph& graph) noexcept {
            const AnimationGraphMemberContext context{.document = document.Value().Document(),
                                                      .catalog = target.nodes->Catalog(),
                                                      .parameters = graph.parameters.View(),
                                                      .names = target.nodes->Names(),
                                                      .allocator = allocator};
            return read(AnimationGraphMembersRead{
                .view = view, .layout = document.Value().Layout(), .context = context});
        });
}

// change를 실행 취소 하나로 넣는다. 배열과 문서 가운데 하나라도 실패하면 둘 다 그대로다. 할 것이
// 없으면 성공이고 아무것도 하지 않는다. change.parameter.value는 옮겨 간다.
//
// 오류: 문서가 읽기 전용이거나 다른 편집이 열려 있는 등 명령이 거부함(까닭은 로그에 남긴다), 할당
// 실패.
Result<void> ApplyAnimationGraphMemberChange(const AnimationGraphMemberTarget& target,
                                             AnimationGraphMemberChange& change,
                                             const TextLiteral& title) noexcept;

} // namespace rocks::editor
