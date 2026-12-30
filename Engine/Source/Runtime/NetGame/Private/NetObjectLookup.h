#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <NetReplication/NetObjectId.h>
#include <NetReplication/NetStateText.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

class NetWorldReceiver;
class NetWorldReplication;

// 두 쪽 가운데 열려 있는 복제다. 하나는 null이다.
struct NetObjectSide {
    NetWorldReplication* server = nullptr;
    const NetWorldReceiver* client = nullptr;

    NetObjectId IdAt(uint32 index) const noexcept;
    NetObjectId Find(ObjectHandle actor) const noexcept;
    ObjectHandle RootOf(NetObjectId id) const noexcept;
    void WhyNotReplicated(ObjectHandle actor, StringBuilderBase& out) const noexcept;
};

// Actor의 표시 이름이다. 배포 빌드에는 없다.
class NetActorLabels final : public NetObjectLabels {
public:
    explicit NetActorLabels(World& world) noexcept : world_(world) {
    }

    void AppendLabel(ObjectHandle root, StringBuilderBase& out) const noexcept override;

private:
    World& world_;
};

// 콘솔 명령이 받은 글이 가리키는 객체를 찾는다(net.object, net.why): 번호("12", "#12.3")이거나
// Actor의 표시 이름이나 클래스 이름이다. 큰따옴표로 묶으면 수로 보여도 이름이다. 하나로 정하지
// 못하면 그 까닭이나 목록을 out에 쓰고 id는 null이다. 번호를 다른 것이 다시 쓰고 있으면 그렇게
// 쓰고 지금의 것을 준다. 오류: OutOfMemory, out의 것.
Result<void> FindNetObject(World& world, const NetObjectSide& side, StringView target,
                           NetObjectId& id, StringBuilderBase& out) noexcept;

} // namespace rocks::net
