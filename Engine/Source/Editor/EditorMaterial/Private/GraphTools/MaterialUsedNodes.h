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
struct MaterialNodePlace {
    usize graph = 0;
    usize node = 0;
};

enum class MaterialNodeUse : uint8 {
    Unused,
    // 안의 노드가 쓰여서 남기는 접은 노드다. 제 입출력은 쓰이지 않을 수 있다.
    Kept,
    Used
};

// 결과에서 입력 쪽으로 걸으며 쓰이는 노드를 찾는다(Docs/Design/MaterialEditor 13.3절 MED62, 14.3절
// MED87). 결과 노드, custom 출력 노드, 함수와 레이어의 출력 노드에서 시작한다. 이름 있는 재경유의
// 사용 노드는 그 선언으로 이어지고, 접은 노드는 안팎이 이어진다. 종류를 모르는 노드는 결과인지 알
// 수 없으므로 시작점으로 본다. 조건을 주면 스위치에서 고른 쪽만 따라간다.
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

    // Walk 뒤에 쓴다.
    MaterialNodeUse UseOf(const MaterialNodePlace& place) const noexcept {
        return uses_[starts_[place.graph] + place.node];
    }

    // 접은 그래프인지다.
    bool IsInner(usize graph) const noexcept;
    // 접은 그래프 graph를 가진 노드다(없으면 비었다).
    Optional<MaterialNodePlace> OwnerOf(usize graph) const noexcept;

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

    bool IsRoot(Name type) const noexcept;
    Optional<MaterialNodePlace> FindIn(usize graph, Guid id) const noexcept;
    Optional<MaterialNodePlace> FindAnywhere(Guid id) const noexcept;
    const nodegraph::GraphNode& NodeAt(const MaterialNodePlace& place) const noexcept;
    // pin에 이어진 첫 노드다.
    Optional<MaterialNodePlace> SourceOf(const MaterialNodePlace& place, Name pin) const noexcept;
    bool IsWired(const MaterialNodePlace& place, Name pin) const noexcept;

    Result<void> Reach(const MaterialNodePlace& place) noexcept;
    void KeepOwners(usize graph) noexcept;
    Result<void> ReachInputs(const MaterialNodePlace& place) noexcept;
    Result<void> ReachInner(Guid owner) noexcept;
    Result<void> Visit(const MaterialNodePlace& place) noexcept;

    // 사용 노드가 가리키는 선언이다(없으면 비었다).
    Result<Optional<MaterialNodePlace>>
    DeclarationOf(const nodegraph::GraphNode& usage) const noexcept;
    Result<FollowedPins> PinsToFollow(const MaterialNodePlace& place) const noexcept;
    // 연결이 없으면 Default 입력을 따라간다.
    FollowedPins ChosenOrDefault(const MaterialNodePlace& place, StringView pin) const noexcept;
    Result<bool> ReadBool(const nodegraph::GraphNode& node, StringView field) const noexcept;
    // Static Switch의 값이다. 정해지지 않으면 비었다.
    Result<Optional<bool>> StaticSwitchValue(const MaterialNodePlace& place) const noexcept;

    const nodegraph::GraphReadView& view_;
    Span<const nodegraph::Graph> graphs_;
    const material::MaterialNodeCatalog& catalog_;
    const NamePool& names_;
    Allocator& allocator_;
    MaterialGraphChoice choice_;
    // 그래프마다 첫 노드의 uses_ 자리다.
    Array<usize> starts_;
    Array<MaterialNodeUse> uses_;
    Array<MaterialNodePlace> pending_;
    Name usage_;
    SwitchTypes switches_;
    Name results_[MaterialResultTypeCount];
};

} // namespace rocks::editor
