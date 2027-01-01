#pragma once

#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <NetGame/NetComponentState.h>
#include <NetGame/NetTransform.h>
#include <NetReplication/NetObjectId.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class SceneComponent;
class World;
} // namespace rocks

namespace rocks::net {

class NetServerReplication;

// 붙은 component를 클라이언트에 가리키는 법이다.
struct NetAttachment {
    bool found = false;
    // 클라이언트가 그 Actor는 언제나 받지만 이 component는 모른다.
    bool unnamed = false;
    NetPlacementTarget target = NetPlacementTarget::Root;
    // component의 소유 Actor다. found가 아니어도 있다.
    ObjectHandle parent{};
    uint16 declared = 0;
};

// component 하나에서 두 상태 객체(NetTransform, NetComponentState)의 값을 만드는 데 읽는 것이다.
// socket의 이름만 따로 읽는다.
struct NetComponentValues {
    bool scene = false;
    NetComponentShown shown;
    // 아래는 scene일 때만 뜻이 있다.
    ObjectHandle parent{};
    // 부모의 socket 기준이다.
    Transform attached;
    uint8 absolute = 0;
    bool welded = false;
    bool follows = true; // SceneComponent::ReplicatesTransform

    // 자리에 관한 값이 모두 같은지다.
    bool IsSamePlace(const NetComponentValues& other) const noexcept {
        return scene == other.scene && parent == other.parent &&
               attached.translation == other.attached.translation &&
               attached.rotation == other.attached.rotation &&
               attached.scale == other.attached.scale && absolute == other.absolute &&
               welded == other.welded && follows == other.follows;
    }
};

// 서버 World의 자리를 NetPlacement로 옮길 때 루트(NetPlacementWriter)와
// component(NetComponentWriter)가 함께 쓰는 것이다(Docs/Design/GameNetworking 6.29절). 게임
// 스레드에서만 쓴다.
class NetPlacementSource {
public:
    NetPlacementSource(World& world, NetServerReplication& replication) noexcept
        : world_(world), replication_(replication) {
    }

    NetPlacementSource(const NetPlacementSource&) = delete;
    NetPlacementSource& operator=(const NetPlacementSource&) = delete;

    // object를 받는 연결에 component를 가리키는 법이다. component는 다른 Actor의 것이다.
    NetAttachment Find(NetObjectId object, ObjectHandle component) const noexcept;
    // component가 object 자신의 것이다. 받는 연결은 보지 않는다.
    NetAttachment FindOwn(NetObjectId object, ObjectHandle component) const noexcept;

    // socket의 이름이다. 비었으면 빈 이름이다. 오류: 보낼 수 없는 이름이면 ValidateNameFieldText의
    // 오류, NamePool::TryIntern의 오류.
    Result<Name> NameOf(StringView socket) const noexcept;
    TypeId TypeOf(ObjectHandle object) const noexcept;

    // 두 상태 객체를 쓰는 곳과, 놓인 Actor가 그대로인지 견주는 곳(NetPlacedValues)이 함께 쓴다.
    // 상태 객체에 싣는 값을 더하면 여기에도 더한다. 오류: component를 얻지 못한 오류.
    static Result<NetComponentValues> ReadValues(World& world, ObjectHandle component) noexcept;
    // next의 유한하지 않은 성분을 current의 값으로 바꾼다. 기준이 다른 값은 이어 쓸 수 없으므로
    // 그때는 중립값이다. 바꿨으면 참이다.
    static bool Repair(NetPlacement& next, const NetPlacement& current) noexcept;
    // next를 component(attachment가 가리키는 것)에 붙은 배치로 만든다.
    static void Attach(NetPlacement& next, const NetAttachment& attachment, ObjectHandle component,
                       Name socket) noexcept;
    // 배치가 없는 것으로 만든다. 횟수(follows, teleports)는 그대로다.
    static void Clear(NetPlacement& next) noexcept;

    static void SetTransform(NetPlacement& next, const Transform& transform) noexcept;
    // Attached로 쓴 placement가 가리키는 것이 아직 object의 scene이 바로 붙은 곳인지다. 다시 찾는
    // 만큼 든다. 빠른 길로 쓴 것을 디버그 빌드에서 확인하는 데 쓴다. 선언한 자리의 번호는 보지
    // 않는다. 게임이 그 필드에 다른 component를 넣어도 받는 쪽의 그 자리에는 처음 것이 있다.
    bool IsStillAttached(NetObjectId object, const SceneComponent& scene,
                         const NetPlacement& placement) const noexcept;
    // NetPlacement::absolute에 싣는 값이다.
    static uint8 AbsoluteFlags(const SceneComponent& component) noexcept;

private:
    NetAttachment FindIn(NetObjectId parent, ObjectHandle component) const noexcept;

    World& world_;
    NetServerReplication& replication_;
};

} // namespace rocks::net
