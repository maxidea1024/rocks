#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>

namespace rocks::nodegraph {

struct Graph;
struct GraphDocument;
struct GraphNode;

} // namespace rocks::nodegraph

namespace rocks::plant {

class PlantGraphNodeRegistry;

// 화면에 보일 수 있는 노드의 출력이다(Docs/Design/Foliage 21.10절). 설정을 나르는 핀은 뺀다.
struct PlantNodeOutputs {
    struct Output {
        explicit Output(Allocator& allocator) noexcept : name(allocator) {
        }

        Name pin{};
        String name;
    };

    explicit PlantNodeOutputs(Allocator& allocator) noexcept : items(allocator) {
    }

    // wanted가 있으면 그것이고 없으면 첫 출력이다. 볼 것이 없으면 비었다.
    Name Choose(Name wanted) const noexcept;

    Array<Output> items;
};

// node의 출력을 out에 담는다(먼저 비운다). 오류: 노드의 핀을 읽는 오류, 할당 실패.
Result<void> ListPlantNodeOutputs(const PlantGraphNodeRegistry& nodes,
                                  const nodegraph::GraphDocument& document,
                                  const nodegraph::Graph& graph, const nodegraph::GraphNode& node,
                                  PlantNodeOutputs& out) noexcept;

} // namespace rocks::plant
