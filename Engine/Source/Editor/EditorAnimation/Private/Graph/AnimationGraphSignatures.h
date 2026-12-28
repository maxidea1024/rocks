#pragma once

#include <AnimationGraphTools/AnimationGraphAppliedSignature.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AnimationDocumentNodeRegistry;
class EditorPackageSet;
class NamePool;
struct AnimationGraphSignature;

} // namespace rocks

namespace rocks::editor {

// 열린 창이 붙잡은 그래프의 적용한 서명이다(Docs/Design/AnimationGraph 24.5절). 창에서 고치는
// 그래프를 다른 그래프가 부르면, 고치는 중인 문서 대신 이 서명으로 컴파일한다. 등록이 하나를 갖고
// 모든 창과 저장 전 hook이 함께 쓴다. 소유 스레드 전용이다.
//
// 사용 예:
//   (void)signatures.Read(packages, graph, object, nodes);   // 붙잡은 뒤, 적용하거나 저장한 뒤
//   ... UpdateAnimationGraphProgram(..., {.appliedSignatures = signatures.View(nodes)}) ...
//   signatures.Remove(graph);                                // 놓을 때
class AnimationGraphSignatures final {
public:
    explicit AnimationGraphSignatures(Allocator& allocator) noexcept;
    ~AnimationGraphSignatures() noexcept;

    AnimationGraphSignatures(const AnimationGraphSignatures&) = delete;
    AnimationGraphSignatures& operator=(const AnimationGraphSignatures&) = delete;

    // graph의 지금 문서에서 서명을 읽어 넣거나 바꾼다. 번호가 커진다. nodes가 다른 NamePool의
    // 것이면 있던 것을 모두 비운다. 이름이 옛 pool의 것이기 때문이다. 오류: 서명 읽기와 할당의
    // 오류. 실패하면 graph의 서명을 뺀다. 그때 부르는 그래프는 문서를 읽는다.
    Result<void> Read(EditorPackageSet& packages, AssetId graph, ObjectHandle object,
                      const AnimationDocumentNodeRegistry& nodes) noexcept;

    // 없으면 할 일이 없다.
    void Remove(AssetId graph) noexcept;
    void Clear() noexcept;

    // 컴파일에 줄 목록이다. nodes가 서명을 읽은 때와 다른 NamePool의 것이면 비어 있다. 다음 Read,
    // Remove, Clear까지 유효하다.
    Span<const AnimationGraphAppliedSignature>
    View(const AnimationDocumentNodeRegistry& nodes) const noexcept;

    // caller가 부르는 graph의 서명을 out에 읽는다. 적용한 서명이 있으면 입력 pose와 파라미터는
    // 그것이다. 컴파일이 보는 것과 같다. 패키지를 열지 않는다. 오류: 열려 있지 않음 NotFound, 서명
    // 읽기와 할당의 오류.
    Result<void> Resolve(EditorPackageSet& packages, AssetId graph, AssetId caller,
                         const AnimationDocumentNodeRegistry& nodes,
                         AnimationGraphSignature& out) const noexcept;

    // graph의 서명을 읽은 번호다. 읽을 때마다 커지고 되풀이되지 않는다. 없으면 0이다.
    uint64 RevisionOf(AssetId graph) const noexcept;

private:
    struct Entry {
        UniquePtr<AnimationGraphSignature> signature;
        uint64 revision = 0;
    };

    // 없으면 IndexNone이다.
    usize Find(AssetId graph) const noexcept;
    Result<void> Keep(AssetId graph, UniquePtr<AnimationGraphSignature>&& signature) noexcept;

    Allocator& allocator_;
    // 둘은 같은 순서다. view_는 entries_의 서명을 가리킨다.
    Array<Entry> entries_;
    Array<AnimationGraphAppliedSignature> view_;
    const NamePool* names_ = nullptr;
    uint64 lastRevision_ = 0;
};

} // namespace rocks::editor
