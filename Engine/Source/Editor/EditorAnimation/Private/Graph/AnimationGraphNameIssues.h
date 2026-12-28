#pragma once

#include "AnimationGraphNameLists.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Object/InstancedStruct.h>

namespace rocks {

class NamePool;
struct AnimationLayeredBlendProperties;

} // namespace rocks

namespace rocks::editor {

// 없는 이름 하나다. path는 GraphNodeObject에서 그 이름까지의 경로다("properties.slot"). 배열 안의
// 이름이면 배열의 경로에도 하나 있다.
struct AnimationNameIssue {
    String path;
    // 없는 이름이다.
    String name;
    // 사람에게 보일 까닭이다.
    Text text{};
};

// 노드가 가리키는 이름 가운데 그래프나 스켈레톤에 없는 것을 찾는다(Docs/Design/AnimationGraph
// 24.8.3절). Details가 그 줄에 노란 표시를 단다. 빈 이름, 지금 설정에서 쓰지 않는 이름, 커브와 동기
// 그룹은 보지 않는다. 스켈레톤을 고르지 않았으면 스켈레톤의 이름도 보지 않는다.
//
// 목록을 한 번 읽어 여러 노드에 쓴다. 문서나 스켈레톤이 바뀌면 새로 만든다.
//
// 사용 예:
//   AnimationNameIssueFinder finder(allocator, lists, names);
//   Array<AnimationNameIssue> issues(allocator);
//   for (...) { (void)finder.Collect(node.properties, reader, issues); }
class AnimationNameIssueFinder final {
public:
    // lists와 names는 이 객체보다 오래 산다.
    AnimationNameIssueFinder(Allocator& allocator, const AnimationGraphNameLists& lists,
                             NamePool& names) noexcept;
    ~AnimationNameIssueFinder() noexcept;

    AnimationNameIssueFinder(const AnimationNameIssueFinder&) = delete;
    AnimationNameIssueFinder& operator=(const AnimationNameIssueFinder&) = delete;

    // 노드 하나의 것을 out의 뒤에 더한다. 이미 있는 path는 더하지 않는다. AnimationMaxNameIssues를
    // 넘으면 나머지는 배열의 줄에만 보인다. 오류: 목록을 읽을 수 없음, 할당 실패.
    Result<void> Collect(const InstancedStruct<>& properties, const AnimationNameReader& reader,
                         Array<AnimationNameIssue>& out) noexcept;

private:
    struct NameList {
        explicit NameList(Allocator& allocator) noexcept : names(allocator) {
        }

        Array<String> names;
        bool isRead = false;
    };

    Result<void> CheckLayers(const AnimationLayeredBlendProperties& layers,
                             Array<AnimationNameIssue>& out) noexcept;
    Result<void> CheckState(Name state, const AnimationNameReader& reader,
                            Array<AnimationNameIssue>& out) noexcept;
    // name이 없으면 paths마다 더한다.
    Result<void> Check(AnimationNameSource source, Name name, Span<const StringView> paths,
                       Array<AnimationNameIssue>& out) noexcept;
    Result<void> Check(AnimationNameSource source, Name name, StringView path,
                       Array<AnimationNameIssue>& out) noexcept;
    // 빈 이름과 보지 않는 이름이면 참이다.
    Result<bool> IsKnown(AnimationNameSource source, Name name) noexcept;
    Result<void> Add(AnimationNameSource source, Name name, StringView path,
                     Array<AnimationNameIssue>& out) noexcept;

    Allocator& allocator_;
    const AnimationGraphNameLists& lists_;
    NamePool& names_;
    // 차례는 AnimationNameSource다. 상태의 목록은 노드마다 달라 두지 않는다.
    Array<NameList> read_;
    bool hasSkeleton_ = false;
};

// 한 번에 표시할 이름의 수다.
inline constexpr usize AnimationMaxNameIssues = 256;

} // namespace rocks::editor
