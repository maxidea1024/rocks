#pragma once

#include "MaterialGraphChoice.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::nodegraph {

struct Graph;
struct GraphNode;
class GraphReadView;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 결과가 되는 노드 종류다(머티리얼의 결과 노드와 함수·레이어의 출력 노드).
inline constexpr usize MaterialResultTypeCount = 3;
Span<const StringView> MaterialResultTypeNames() noexcept;

// 값이 정적으로 정해질 수 있는 스위치 종류다(Static Switch와 그 파라미터).
Span<const StringView> MaterialStaticSwitchTypeNames() noexcept;

// 문서 안의 노드 자리다(그래프 번호와 그 안의 노드 번호).
struct MaterialNodeIndex {
    usize graph = 0;
    usize node = 0;

    bool operator==(const MaterialNodeIndex&) const noexcept = default;
};

enum class MaterialNodeUse : uint8 {
    Unused,
    // 쓰이지 않지만 남기는 노드다: 안의 노드가 쓰이는 접은 노드와 Keep을 부른 노드.
    Kept,
    Used
};

// 결과에서 입력 쪽으로 걸으며 쓰이는 노드를 찾는다(Docs/Design/MaterialEditor 13.3절 MED62, 14.3절
// MED87). 결과 노드, custom 출력 노드, 함수와 레이어의 출력 노드에서 시작한다. 이름 있는 재경유의
// 사용 노드는 그 선언으로 이어지고, 접은 노드는 안팎이 이어진다. 종류를 모르는 노드는 결과인지 알
// 수 없으므로 시작점으로 본다. 조건을 주면 스위치에서 고른 쪽만 따라가고, 접은 노드도 쓰이는
// 핀으로만 드나든다.
//
// 사용 예:
//   MaterialUsedNodes used(view, catalog, allocator);
//   if (auto walked = used.Walk({.quality = MaterialQualityLevel::Epic}); !walked) { … }
//   if (used.UseOf({graph, node}) == MaterialNodeUse::Unused) { … }
//
// 수명: view와 catalog를 빌린다.
class MaterialUsedNodes final {
public:
    MaterialUsedNodes(const nodegraph::GraphReadView& view,
                      const material::MaterialNodeCatalog& catalog, Allocator& allocator) noexcept;

    MaterialUsedNodes(const MaterialUsedNodes&) = delete;
    MaterialUsedNodes& operator=(const MaterialUsedNodes&) = delete;

    // 한 번만 부른다. 오류: 할당 실패, 속성 Record 오류.
    Result<void> Walk(const MaterialGraphChoice& choice = {}) noexcept;

    // 쓰이지 않는 노드 place를 남긴다고 적는다(그 노드를 품은 접은 노드도 남는다). Walk 뒤에 쓴다.
    void Keep(const MaterialNodeIndex& place) noexcept;

    // Walk 뒤에 쓴다.
    MaterialNodeUse UseOf(const MaterialNodeIndex& place) const noexcept {
        return uses_[starts_[place.graph] + place.node];
    }

    // 접은 그래프인지다.
    bool IsInner(usize graph) const noexcept;
    // 접은 그래프 graph를 가진 노드다(없으면 비었다).
    Optional<MaterialNodeIndex> OwnerOf(usize graph) const noexcept;

private:
    // 스위치의 입력 하나를 고르는 종류다.
    struct SwitchTypes {
        Name quality;
        Name tier;
        Name parameter;
        Name fixed;
    };

    // 따라갈 입력이다. 처음 값은 모든 입력이다.
    struct FollowedPins {
        bool all = true;
        Name chosen;
        // 고른 입력과 함께 따라가는 입력이다(Static Switch의 Value).
        Name with;
    };

    // 닿은 노드와 그 출력 핀이다. 핀이 비었으면 노드 전체다.
    struct ReachedPin {
        MaterialNodeIndex place;
        Name pin;

        bool operator==(const ReachedPin&) const noexcept = default;
    };

    bool IsRoot(Name type) const noexcept;
    Optional<MaterialNodeIndex> FindIn(usize graph, Guid id) const noexcept;
    Optional<MaterialNodeIndex> FindAnywhere(Guid id) const noexcept;
    const nodegraph::GraphNode& NodeAt(const MaterialNodeIndex& place) const noexcept;
    // pin에 이어진 첫 노드다.
    Optional<MaterialNodeIndex> SourceOf(const MaterialNodeIndex& place, Name pin) const noexcept;
    bool IsWired(const MaterialNodeIndex& place, Name pin) const noexcept;

    // 접은 노드와 그 경계 노드만 pin을 가린다.
    Result<void> Reach(const MaterialNodeIndex& place, Name pin = {}) noexcept;
    void KeepOwners(usize graph) noexcept;
    // only가 비지 않았으면 그 입력만 따라간다.
    Result<void> ReachInputs(const MaterialNodeIndex& place, Name only = {}) noexcept;
    Result<void> ReachInner(Guid owner, Name pin) noexcept;
    Result<void> Visit(const ReachedPin& reached) noexcept;

    // 사용 노드가 가리키는 선언이다(없으면 비었다).
    Result<Optional<MaterialNodeIndex>>
    DeclarationOf(const nodegraph::GraphNode& usage) const noexcept;
    Result<FollowedPins> PinsToFollow(const MaterialNodeIndex& place) const noexcept;
    // 연결이 없으면 Default 입력을 따라간다.
    FollowedPins ChosenOrDefault(const MaterialNodeIndex& place, StringView pin) const noexcept;
    Result<bool> ReadBool(const nodegraph::GraphNode& node, StringView field) const noexcept;
    // Static Switch의 값이다. 정해지지 않으면 비었다.
    Result<Optional<bool>> StaticSwitchValue(const MaterialNodeIndex& place) const noexcept;

    const nodegraph::GraphReadView& view_;
    Span<const nodegraph::Graph> graphs_;
    const material::MaterialNodeCatalog& catalog_;
    const NamePool& names_;
    Allocator& allocator_;
    MaterialGraphChoice choice_;
    // 접은 노드를 핀마다 가려 걷는지다. Clean Up은 접은 노드를 통째로 본다(MED62).
    bool followsPins_ = false;
    // 그래프마다 첫 노드의 uses_ 자리다.
    Array<usize> starts_;
    Array<MaterialNodeUse> uses_;
    Array<ReachedPin> pending_;
    // 이미 닿은 접은 노드와 경계 노드의 핀이다.
    Array<ReachedPin> passed_;
    Name usage_;
    SwitchTypes switches_;
    Name results_[MaterialResultTypeCount];
};

} // namespace rocks::editor
