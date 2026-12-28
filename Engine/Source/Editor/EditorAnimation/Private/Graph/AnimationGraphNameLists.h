#pragma once

#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraphTools/AnimationGraphMembers.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <EditorBackend/Documents/FieldSuggestions.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AnimationDocumentNodeRegistry;
class EditorPackageSet;
class Skeleton;

} // namespace rocks

namespace rocks::editor {

class GraphViewModel;

// 노드의 속성이 이름으로 가리키는 것이다(Docs/Design/AnimationGraph 24.8.3절). BlendMask까지와
// Curve는 그래프의 스켈레톤에서, 나머지는 문서에서 찾는다.
enum class AnimationNameSource : uint8 {
    Slot,
    Bone,
    BlendProfile,
    BlendMask,
    Curve,
    SavedPose,
    StateMachine,
    State,
    SyncGroup,
    Count
};

// 스켈레톤에서 찾는 이름인지다.
constexpr bool IsSkeletonName(AnimationNameSource source) noexcept {
    return source <= AnimationNameSource::Curve;
}

// 이름을 가리키는 노드다. 상태의 목록은 노드가 든 그래프와 노드가 고른 상태 기계가 정한다.
struct AnimationNameReader {
    AnimationGraphMemberNode place{};
    AnimationNodeKind kind = AnimationNodeKind::Value;
    Name machine{};
};

// 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct AnimationGraphNameListsArgs {
    EditorPackageSet* packages = nullptr;
    const AnimationDocumentNodeRegistry* nodes = nullptr;
    SharedPtr<GraphViewModel> model{};
    // AnimationGraph 객체다.
    ObjectHandle object{};
};

// Details의 이름 칸에 그래프와 스켈레톤에 있는 이름을 제안한다. 보이는 노드를 먼저 알려 준다:
// 저장한 pose의 이름 칸은 쓰는 노드에서만 목록이 있고, 상태의 목록은 노드마다 다르다.
//
// 사용 예:
//   AnimationGraphNameLists lists(allocator);
//   lists.Start({.packages = &packages, .nodes = &nodes, .model = model, .object = graph});
//   nodeEditing.SetSuggestions(&lists);
//   (void)lists.SetReaders(readers);   // 보이는 노드가 바뀔 때마다
//   lists.Stop();                      // 그 뒤에는 제안이 없다
//
// UI 스레드 전용이다.
class AnimationGraphNameLists final : public FieldSuggestions {
public:
    explicit AnimationGraphNameLists(Allocator& allocator) noexcept;
    ~AnimationGraphNameLists() noexcept;

    void Start(AnimationGraphNameListsArgs&& args) noexcept;
    void Stop() noexcept;

    // 오류: 할당 실패. 실패하면 보이는 노드가 없는 것과 같다.
    Result<void> SetReaders(Span<const AnimationNameReader> readers) noexcept;

    bool Offers(const Guid& field) const noexcept override;
    Result<void> List(const Guid& field, Array<String>& out) const noexcept override;

    // source의 이름을 보일 순서로 모은다. out은 먼저 비운다. reader는 State만 본다. 스켈레톤을
    // 고르지 않았으면 스켈레톤의 이름은 비어 있다. 오류: 문서나 스켈레톤을 읽을 수 없음, 할당
    // 실패, Stop 뒤 NotReady.
    Result<void> Collect(AnimationNameSource source, const AnimationNameReader& reader,
                         Array<String>& out) const noexcept;

    // 그래프의 스켈레톤이다. 고르지 않았거나 읽을 수 없으면 빈 handle이다.
    ObjectHandle SkeletonObject() const noexcept;

private:
    Result<void> CollectSkeletonNames(const Skeleton& skeleton, AnimationNameSource source,
                                      Array<String>& out) const noexcept;
    // name을 out의 끝에 더한다. 빈 이름은 뺀다.
    Result<void> AddName(Name name, Array<String>& out) const noexcept;

    Allocator& allocator_;
    AnimationGraphNameListsArgs args_{};
    Array<AnimationNameReader> readers_;
};

} // namespace rocks::editor
