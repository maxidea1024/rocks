#pragma once

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <PlumeSchema/PlumeGraphSchema.h>
#include <PlumeSchema/PlumeNodeKind.h>

// 스크립트 그래프 도메인의 등록과 종류 조회다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md
// 6.11.5절, SoundGraphCatalog 꼴).
//
// Register가 핀 타입 표를 만들고 도메인 schema(PlumeGraphSchema)와 노드 종류 20개를
// NodeTypeRegistry에 등록한다. 고정 핀(Source·Dest 등)은 정적 핀이고, 속성에 따라 달라지는 핀은
// 동적 핀 함수가 만든다(6.11.3절 표).
//
// 사용 예:
//   PlumeSchemaCatalog catalog(allocator);
//   if (auto registered = catalog.Register(registry, lease); !registered) { ... }
//   PlumeNodeKind kind;
//   if (catalog.FindKind(node.type, kind) && kind == PlumeNodeKind::Op) { ... }
//   catalog.Unregister(registry);
//
// 스레드: 등록·해제는 NodeTypeRegistry 소유 lane이다. 조회는 등록 뒤 읽기만이라 여러 스레드에서
// 부를 수 있다.
// 수명: allocator는 catalog보다 오래 산다. 해제하지 않고 없애면 안 된다(registry가 schema를
// 가리킨다 — 소멸자가 assert한다).
namespace rocks {

class ROCKS_PLUMESCHEMA_API PlumeSchemaCatalog {
public:
    explicit PlumeSchemaCatalog(Allocator& allocator) noexcept;
    ~PlumeSchemaCatalog() noexcept;

    PlumeSchemaCatalog(const PlumeSchemaCatalog&) = delete;
    PlumeSchemaCatalog& operator=(const PlumeSchemaCatalog&) = delete;

    // registry(Initialize 뒤)에 schema와 종류 전체를 등록한다. 이름은 registry의 NamePool에
    // intern한다. 오류: 이미 등록함 AlreadyExists, registry 등록 오류(같은 도메인·종류가 이미 있음
    // AlreadyExists 등), intern·할당 오류. 실패하면 이 등록을 모두 되돌린다.
    Result<void> Register(nodegraph::NodeTypeRegistry& registry, ModuleLease lease) noexcept;

    // 등록을 해제한다(종류 → schema 순). 등록하지 않았으면 NotFound다. registry에서 이미 빠진
    // 종류(NotFound)는 빠진 것으로 본다. 그 밖의 해제 오류는 그대로 돌려주고 남은 등록은 둔다(다시
    // 부를 수 있다).
    Result<void> Unregister(nodegraph::NodeTypeRegistry& registry) noexcept;

    bool IsRegistered() const noexcept {
        return registered_;
    }

    // 도메인 이름 토큰이다(등록 뒤).
    Name Domain() const noexcept {
        return domain_;
    }

    // 종류 이름 토큰이다(등록 뒤 — 전에는 None).
    Name TypeName(PlumeNodeKind kind) const noexcept;

    // 종류 이름 토큰의 종류다. Plume 종류가 아니면 거짓이다.
    bool FindKind(Name type, PlumeNodeKind& out) const noexcept;

    const PlumeGraphSchema& Schema() const noexcept {
        return schema_;
    }

    // 핀 타입 표다(등록 동안 — 전에는 빈 표).
    const nodegraph::PinTypeTable& PinTypes() const noexcept {
        return pinTypes_;
    }

private:
    struct Entry {
        Name type;
        nodegraph::NodeTypeRegistrationId id;
    };

    Result<void> BuildPinTypes() noexcept;
    Result<void> RegisterTypes(nodegraph::NodeTypeRegistry& registry, ModuleLease lease) noexcept;
    void Rollback(nodegraph::NodeTypeRegistry& registry) noexcept;

    Allocator& allocator_;
    PlumeGraphSchema schema_;
    Array<Entry> entries_;
    String pinTypeNames_;
    Array<nodegraph::PinTypeInfo> pinTypeInfos_;
    nodegraph::PinTypeTable pinTypes_;
    nodegraph::SchemaRegistrationId schemaId_;
    Name domain_;
    Name typeNames_[PlumeNodeKindCount];
    bool schemaRegistered_ = false;
    bool registered_ = false;
};

} // namespace rocks
