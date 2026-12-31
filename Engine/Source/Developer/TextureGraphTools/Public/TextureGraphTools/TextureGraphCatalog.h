#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TextureGraphTools/TextureGraphSchema.h>
#include <TextureGraphTools/TextureNodeType.h>

// `Texture` 도메인의 schema와 노드 종류를 노드 등록표에
// 등록한다(Docs/Design/TextureGraph.ko.md 4.2절).
//
// 사용 예:
//   TextureGraphCatalog catalog(allocator);
//   if (auto registered = catalog.Register(registry, ModuleLease()); !registered) { ... }
//   const TextureNodeType* type = catalog.Find(node.type);
//   (void)catalog.Unregister(registry);
//
// 수명: allocator는 이 값보다 오래 산다. 등록을 푼 뒤에 소멸한다. 등록과 해제는 등록표의 소유
// 스레드에서 한다.
namespace rocks::texturegraph {

class ROCKS_TEXTUREGRAPHTOOLS_API TextureGraphCatalog {
public:
    explicit TextureGraphCatalog(Allocator& allocator) noexcept;
    ~TextureGraphCatalog() noexcept;

    TextureGraphCatalog(const TextureGraphCatalog&) = delete;
    TextureGraphCatalog& operator=(const TextureGraphCatalog&) = delete;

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

    // Output 노드 종류의 이름이다(등록 전이면 None).
    Name OutputType() const noexcept {
        return outputType_;
    }

    // type의 표 행이다. 이 도메인의 종류가 아니면 null이다.
    const TextureNodeType* Find(Name type) const noexcept;

    // type의 index번째 입력 핀 키다. 범위 밖이면 None이다.
    Name InputKey(Name type, usize index) const noexcept;

    // type의 key 입력 핀이다. 없으면 null이다.
    const TextureNodePin* FindInput(Name type, Name key) const noexcept;

    // type의 key 출력 핀 색인이다. 없으면 IndexNone이다.
    usize FindOutputIndex(Name type, Name key) const noexcept;

private:
    struct Entry {
        Name type;
        const TextureNodeType* node;
        nodegraph::NodeTypeRegistrationId id;
        Name inputs[MaxTextureNodeInputs];
        Name outputs[MaxTextureNodeOutputs];
    };

    const Entry* FindEntry(Name type) const noexcept;
    Result<void> RegisterTypes(nodegraph::NodeTypeRegistry& registry, ModuleLease lease) noexcept;
    void Rollback(nodegraph::NodeTypeRegistry& registry) noexcept;

    TextureGraphSchema schema_;
    Array<Entry> entries_;
    Name domain_;
    Name outputType_;
    nodegraph::SchemaRegistrationId schemaId_{};
    bool schemaRegistered_ = false;
    bool registered_ = false;
};

} // namespace rocks::texturegraph
