#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks {

class AnimationDocumentNodeRegistry;
class NamePool;

} // namespace rocks

namespace rocks::editor {

class GraphEditing;
class GraphVisualRegistry;

// 노드 등록부의 deleter다. 등록부를 가리키는 그래프 세션을 닫지 못했을 때 소유를 놓을 수 있도록
// UniquePtr의 기본 deleter를 쓰지 않는다.
struct AnimationDocumentNodesDeleter {
    Allocator* allocator = nullptr;

    void operator()(AnimationDocumentNodeRegistry* nodes) const noexcept;
};

// 애니메이션 그래프 편집기의 노드 등록부와 노드의 색이다(Docs/Design/AnimationGraph 24.3절). 에셋
// Registry의 NamePool마다 하나를 만든다. 창, 새로 만들기, 저장 전 hook이 함께 쓴다. 소유 스레드
// 전용이다.
//
// 사용 예:
//   if (auto ready = nodes.Prepare(packages.Registry().Names(), extensions.Graphs()); !ready) {
//       return ready;
//   }
//   AnimationDocumentNodeRegistry& documents = nodes.Documents();
//   ...
//   nodes.Release(extensions.Graphs());   // 모듈이 내려가기 전
class AnimationGraphEditorNodes final {
public:
    explicit AnimationGraphEditorNodes(Allocator& allocator) noexcept;
    // Release를 먼저 부른다.
    ~AnimationGraphEditorNodes() noexcept;

    AnimationGraphEditorNodes(const AnimationGraphEditorNodes&) = delete;
    AnimationGraphEditorNodes& operator=(const AnimationGraphEditorNodes&) = delete;

    // names의 등록부를 쓸 수 있게 한다. 없으면 만들고, pool이 바뀌었으면 다시 만들고, 게임 모듈이
    // 노드를 더하거나 뺐으면 맞춘다. 문서를 쓰기 전마다 부른다. graphs는 옛 등록부를 쓰는 세션을
    // 닫을 때 쓴다(없어도 된다).
    //
    // 오류: 빈 names NotReady, 등록과 할당의 오류.
    Result<void> Prepare(NamePool* names, GraphEditing* graphs) noexcept;

    // 등록부를 쓰는 그래프 세션을 닫고 모두 놓는다. 닫지 못하면 등록부를 부수지 않고 남긴다(Error
    // 로그). 여러 번 불러도 된다.
    void Release(GraphEditing* graphs) noexcept;

    bool IsReady() const noexcept {
        return static_cast<bool>(documents_);
    }

    // Prepare가 성공한 뒤에만 부른다. pool이 바뀌거나 Release할 때까지 유효하다.
    AnimationDocumentNodeRegistry& Documents() const noexcept;

    // 캔버스가 쓰는 색이다. 창이 함께 쥔다.
    const SharedPtr<const GraphVisualRegistry>& Visuals() const noexcept {
        return visuals_;
    }

private:
    Result<void> MakeDocuments(NamePool& names) noexcept;

    Allocator& allocator_;
    UniquePtr<AnimationDocumentNodeRegistry, AnimationDocumentNodesDeleter> documents_;
    SharedPtr<const GraphVisualRegistry> visuals_;
    // visuals_를 만든 때의 AnimationNodeRegistry::Revision이다.
    uint64 visualsRevision_ = 0;
};

} // namespace rocks::editor
