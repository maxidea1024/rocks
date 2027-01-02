#pragma once

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphSchema.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>

// `Plant` 도메인의 schema와 노드 종류를 노드 등록표에 등록한다(Docs/Design/Foliage 15.4절).
//
// 사용 예:
//   PlantGraphCatalog catalog(allocator);
//   if (auto registered = catalog.Register(registry, ModuleLease()); !registered) { ... }
//   const PlantNodeType* type = catalog.Find(node.type);
//   (void)catalog.Unregister(registry);
//
// 수명: allocator는 이 값보다 오래 산다. 등록을 푼 뒤에 소멸한다. 등록과 해제는 등록표의 소유
// 스레드에서 한다.
namespace rocks::plant {

class ROCKS_PLANTGRAPHTOOLS_API PlantGraphCatalog {
public:
    // 한 종류의 입력 핀 수 상한이다.
    static constexpr usize MaxInputs = 16;

    explicit PlantGraphCatalog(Allocator& allocator) noexcept;
    ~PlantGraphCatalog() noexcept;

    PlantGraphCatalog(const PlantGraphCatalog&) = delete;
    PlantGraphCatalog& operator=(const PlantGraphCatalog&) = delete;

    // schema와 모든 노드 종류를 등록한다. 실패하면 등록한 것을 모두 푼다. 오류: 이미 등록했으면
    // AlreadyExists, NodeTypeRegistry의 등록 오류, 할당 실패.
    Result<void> Register(nodegraph::NodeTypeRegistry& registry, ModuleLease lease) noexcept;

    // 등록을 푼다. 오류: 등록하지 않았으면 NotFound, NodeTypeRegistry의 해제 오류.
    Result<void> Unregister(nodegraph::NodeTypeRegistry& registry) noexcept;

    bool IsRegistered() const noexcept {
        return registered_;
    }

    // 도메인 이름이다(등록 전이면 None).
    Name Domain() const noexcept {
        return domain_;
    }

    // type의 표 행이다. 이 도메인의 종류가 아니면 null이다.
    const PlantNodeType* Find(Name type) const noexcept;

    // 저장되는 이름이 type인 종류의 Name이다. Subgraph에 쓰는 세 노드(PlantSubgraphNodes.h)도
    // 찾는다. 없으면 None이다.
    Name TypeName(StringView type) const noexcept;

    // type의 설정 struct다. Subgraph에 쓰는 세 노드도 찾는다. 이 도메인의 종류가 아니면 null이다.
    const TypeSchema* SettingsOf(Name type) const noexcept;

    // type의 index번째 입력 핀 키다. 범위 밖이면 None이다.
    Name InputKey(Name type, usize index) const noexcept;

    // node에서 열린 입력 핀의 비트다(PlantNodeType::openInputs). 이 도메인의 종류가 아니면 모두
    // 열려 있고, 설정을 읽을 수 없으면 모두 닫혀 있다. 오류: 할당 실패.
    Result<uint32> OpenInputs(Allocator& allocator,
                              const nodegraph::GraphNode& node) const noexcept;

    // 모든 종류의 출력 핀 키다(등록 전이면 None).
    Name OutputKey() const noexcept {
        return output_;
    }

private:
    struct Entry {
        Name type;
        const PlantNodeType* node;
        nodegraph::NodeTypeRegistrationId id;
        Name inputs[MaxInputs];
    };

    // 표에 없는 Subgraph의 노드다.
    struct SubgraphEntry {
        Name type;
        const TypeSchema* settings;
        nodegraph::NodeTypeRegistrationId id;
    };

    const Entry* FindEntry(Name type) const noexcept;
    Result<void> RegisterSubgraphTypes(nodegraph::NodeTypeRegistry& registry,
                                       const ModuleLease& lease) noexcept;
    Result<void> RegisterTypes(nodegraph::NodeTypeRegistry& registry, ModuleLease lease) noexcept;
    void Rollback(nodegraph::NodeTypeRegistry& registry) noexcept;

    PlantGraphSchema schema_;
    Array<Entry> entries_;
    Array<SubgraphEntry> subgraphEntries_;
    Name domain_;
    Name output_;
    nodegraph::SchemaRegistrationId schemaId_{};
    bool schemaRegistered_ = false;
    bool registered_ = false;
};

} // namespace rocks::plant
