#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <SoundGraphTools/SoundGraphMemberEdits.h>

// SoundGraph 창의 편집 하나를 만들고 실행하는 도우미다(Docs/Design/AudioSystem 3.60a.7–3.60a.8절).
// Members 탭, 붙여넣기, 핀 올리기가 함께 쓴다.
namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::soundgraph {

class SoundGraphNodeRegistry;

} // namespace rocks::soundgraph

namespace rocks::editor {

class GraphSessionModel;

// 읽고 고칠 문서다. 가리키는 것은 창이 놓을 때까지 산다.
struct SoundGraphEditTarget {
    EditorPackageSet* packages = nullptr;
    const soundgraph::SoundGraphNodeRegistry* nodes = nullptr;
    SharedPtr<GraphSessionModel> model;
    // SoundGraphPatch의 문서인지다.
    bool patch = false;
};

// 편집 하나를 만드는 동안의 재료다.
struct SoundGraphEditing {
    const soundgraph::SoundGraphMemberEditContext& context;
    const nodegraph::GraphDocumentLayout& layout;
    nodegraph::GraphIdSource& ids;
    nodegraph::GraphCommandList& commands;
};

using SoundGraphReader = Delegate<Result<void>(const soundgraph::SoundGraphMemberEditContext&)>;
using SoundGraphEditBuilder = Delegate<Result<void>(const SoundGraphEditing&)>;

// 문서를 읽어 read에 준다. 오류: 읽을 수 없음, read의 오류.
Result<void> ReadSoundGraph(const SoundGraphEditTarget& target, Allocator& allocator,
                            SoundGraphReader&& read) noexcept;

// build로 명령을 만들어 편집 하나(되돌리기 한 번)로 실행한다. 거짓이면 문서가 그대로다: 명령이
// 없거나 실패했다. 실패는 action("add a member" 등)을 넣은 Warning 로그다. title은 편집 기록에
// 보인다.
//
// 사용 예:
//   const bool added = EditSoundGraph(target, allocator, "add a member", Text(AddTitle),
//                                     SoundGraphEditBuilder::CreateLambda(
//                                         [&](const SoundGraphEditing& edit) noexcept { ... }));
bool EditSoundGraph(const SoundGraphEditTarget& target, Allocator& allocator, StringView action,
                    const Text& title, SoundGraphEditBuilder&& build) noexcept;

} // namespace rocks::editor
