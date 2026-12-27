#pragma once

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationValueType.h>
#include <AnimationGraphTools/AnimationGraphSchema.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks {

// 애니메이션 그래프 문서의 도메인 이름이다.
inline constexpr StringView AnimationGraphDomainName = "Animation";

// 실행 등록표의 노드를 문서의 노드 종류로 등록한다(Docs/Design/AnimationGraph 13.3절). 편집기와
// 컴파일러가 이것으로 노드의 핀과 속성을 안다.
//
// 게임 모듈이 노드를 더하거나 빼면 실행 등록표의 번호가 바뀐다. 문서를 열거나 컴파일하기 전에
// Sync를 불러 맞춘다.
//
// 사용 예:
//   AnimationGraphCatalog catalog(allocator, EngineAnimationNodes());
//   if (auto registered = catalog.Register(registry); !registered) { return registered; }
//   const AnimationNodeType* type = catalog.Find(node.type);
//   (void)catalog.Unregister(registry);
//
// 스레드: 등록, 맞춤, 해제는 registry의 소유 스레드에서 한다. 조회는 그 사이에 여러 스레드에서 해도
// 된다. 수명: allocator와 nodes는 이 객체보다, registry는 등록하는 동안 오래 산다. 해제하지 않고
// 없애면 안 된다.
class ROCKS_ANIMATIONGRAPHTOOLS_API AnimationGraphCatalog {
public:
    AnimationGraphCatalog(Allocator& allocator, const AnimationNodeRegistry& nodes) noexcept
        : allocator_(allocator), nodes_(nodes), schema_(*this, allocator), entries_(allocator) {
    }

    ~AnimationGraphCatalog() noexcept;

    AnimationGraphCatalog(const AnimationGraphCatalog&) = delete;
    AnimationGraphCatalog& operator=(const AnimationGraphCatalog&) = delete;

    // schema와 노드를 모두 등록한다. registry는 Initialize를 마친 것이다. 실패하면 되돌린다.
    //
    // 오류: 이미 등록함 AlreadyExists, registry의 등록 오류, 이름과 할당의 오류.
    Result<void> Register(nodegraph::NodeTypeRegistry& registry) noexcept;

    // 실행 등록표가 바뀌었으면 달라진 노드만 다시 등록한다. 바뀌지 않았으면 아무것도 하지 않는다.
    // 등록하지 못한 노드는 빠진 채 남고, 다음 Sync가 다시 해 본다.
    //
    // 오류: 등록하지 않았음 NotReady, registry의 오류(통지 콜백 안이면 Busy), 이름과 할당의 오류.
    Result<void> Sync(nodegraph::NodeTypeRegistry& registry) noexcept;

    // 등록을 푼다. 오류: 등록하지 않았음 NotFound, registry의 오류(남은 등록은 둔다. 다시 부를 수
    // 있다).
    Result<void> Unregister(nodegraph::NodeTypeRegistry& registry) noexcept;

    bool IsRegistered() const noexcept {
        return schemaRegistered_;
    }

    // 실행 등록표가 마지막 등록이나 맞춤 뒤에 바뀌지 않았는지다.
    bool IsCurrent() const noexcept {
        return schemaRegistered_ && revision_ == nodes_.Revision();
    }

    // 문서 노드 종류의 실행 서술이다. 없으면 nullptr이다. 다음 맞춤이나 해제까지 유효하다.
    const AnimationNodeType* Find(Name type) const noexcept;

    // 키가 key인 노드의 문서 이름이다. 없으면 빈 이름이다.
    Name FindName(StringView key) const noexcept;

    // from을 to로 바꾸는 노드의 이름이다. 저절로 바꾸지 않는 타입이면 빈 이름이다.
    Name ConversionType(AnimationPinType from, AnimationPinType to) const noexcept;

    Name Domain() const noexcept {
        return domain_;
    }

    const AnimationNodeRegistry& Nodes() const noexcept {
        return nodes_;
    }

    const AnimationGraphSchema& Schema() const noexcept {
        return schema_;
    }

private:
    // registry의 서술이 node를 가리키므로 주소가 바뀌지 않게 따로 할당한다.
    struct Entry {
        Name type;
        RegisteredAnimationNode node;
        nodegraph::NodeTypeRegistrationId id;
    };

    Result<void> AddMissing(nodegraph::NodeTypeRegistry& registry) noexcept;
    Result<void> Add(nodegraph::NodeTypeRegistry& registry,
                     const RegisteredAnimationNode& node) noexcept;
    // stale만이면 실행 등록표에서 없어진 것만 뺀다.
    Result<void> Remove(nodegraph::NodeTypeRegistry& registry, bool staleOnly) noexcept;

    Allocator& allocator_;
    const AnimationNodeRegistry& nodes_;
    AnimationGraphSchema schema_;
    Array<UniquePtr<Entry>> entries_;
    nodegraph::SchemaRegistrationId schemaId_;
    Name domain_;
    uint64 revision_ = 0;
    bool schemaRegistered_ = false;
};

} // namespace rocks
