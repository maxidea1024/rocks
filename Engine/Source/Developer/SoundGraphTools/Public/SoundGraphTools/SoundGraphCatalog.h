#pragma once

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>
#include <SoundGraphTools/SoundGraphSchema.h>

// SoundGraph 문서 도메인의 등록과 종류 조회다(Docs/Design/AudioSystem 3.57.17절).
//
// Register가 도메인 schema(SoundGraphSchema)와 문서 노드 종류 표 전체(SoundDocumentNodeTypes)를
// NodeTypeRegistry에 등록한다. 핀 표는 런타임 노드 설명(고정 설정)에서 만든다 — 핀 키 = 런타임 핀
// 이름. Audio·Trigger 입력은 값 편집 숨김이다.
//
// 사용 예:
//   SoundGraphCatalog catalog(allocator);
//   if (auto registered = catalog.Register(registry, lease); !registered) { ... }
//   const SoundDocumentNodeType* type = catalog.Find(node.type);
//   catalog.Unregister(registry);
//
// 스레드: 등록·해제는 NodeTypeRegistry 소유 lane이다. Find·Domain·ConvertType은 등록 뒤 읽기만이라
// 여러 스레드에서 부를 수 있다.
// 수명: allocator는 catalog보다 오래 산다. 해제하지 않고 없애면 안 된다(registry가 schema를
// 가리킨다 — 소멸자가 assert한다).
namespace rocks::soundgraph {

class ROCKS_SOUNDGRAPHTOOLS_API SoundGraphCatalog {
public:
    explicit SoundGraphCatalog(Allocator& allocator) noexcept;
    ~SoundGraphCatalog() noexcept;

    SoundGraphCatalog(const SoundGraphCatalog&) = delete;
    SoundGraphCatalog& operator=(const SoundGraphCatalog&) = delete;

    // registry(Initialize 뒤)에 schema와 종류 전체를 등록한다. 이름은 registry의 NamePool에
    // intern한다. 오류: 이미 등록함 AlreadyExists, 런타임 노드 설명 실패(종류 표 결함)
    // InvalidArgument, registry 등록 오류(같은 도메인·종류가 이미 있음 AlreadyExists 등),
    // intern·할당 오류. 실패하면 이 등록을 모두 되돌린다.
    Result<void> Register(nodegraph::NodeTypeRegistry& registry, ModuleLease lease) noexcept;

    // 등록을 해제한다(종류 → schema 순). 등록하지 않았으면 NotFound다. registry에서 이미 빠진
    // 종류(NotFound)는 빠진 것으로 본다. 그 밖의 해제 오류(통지 콜백 안 Busy 등)는 그대로 돌려주고
    // 남은 등록은 둔다(다시 부를 수 있다).
    Result<void> Unregister(nodegraph::NodeTypeRegistry& registry) noexcept;

    bool IsRegistered() const noexcept {
        return registered_;
    }

    // 문서 노드 종류다. 없으면 nullptr이다.
    const SoundDocumentNodeType* Find(Name type) const noexcept;

    // 문서 노드 종류의 이름 토큰이다(type은 SoundDocumentNodeTypes의 원소). 등록하지 않았으면
    // NotFound다.
    Result<Name> FindName(const SoundDocumentNodeType& type) const noexcept;

    // 도메인 이름 토큰이다(등록 뒤).
    Name Domain() const noexcept {
        return domain_;
    }

    // from → to 변환 종류 이름 토큰이다. 변환이 없으면 None이다.
    Name ConvertType(SoundPinType from, SoundPinType to) const noexcept;

    // 기본 노드 종류 이름 토큰이다(schema CreateDefaultNodes).
    Name OnPlayType() const noexcept {
        return onPlayType_;
    }

    Name DefaultOutputType() const noexcept {
        return defaultOutputType_;
    }

    const SoundGraphSchema& Schema() const noexcept {
        return schema_;
    }

private:
    struct Entry {
        Name type;
        const SoundDocumentNodeType* document = nullptr;
        nodegraph::NodeTypeRegistrationId id;
    };

    Result<void> RegisterTypes(nodegraph::NodeTypeRegistry& registry, ModuleLease lease) noexcept;
    void Rollback(nodegraph::NodeTypeRegistry& registry) noexcept;

    Allocator& allocator_;
    SoundGraphSchema schema_;
    Array<Entry> entries_;
    nodegraph::SchemaRegistrationId schemaId_;
    Name domain_;
    Name onPlayType_;
    Name defaultOutputType_;
    Name convertTypes_[SoundPinTypeCount][SoundPinTypeCount];
    bool schemaRegistered_ = false;
    bool registered_ = false;
};

} // namespace rocks::soundgraph
