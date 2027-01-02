#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetTypeSchema.h>
#include <NetTransport/NetCaptureNotes.h>

namespace rocks {
class TypeRegistry;
class World;
} // namespace rocks

namespace rocks::net {

// 표에 드는 타입을 연다: 클래스이거나 입력 struct다. 오류: TypeRegistry::Acquire와
// AcquireValueType의 것.
Result<TypeLease> AcquireNetType(TypeRegistry& types, TypeId type) noexcept;

// World 하나가 복제하는 타입의 표다(Docs/Design/GameNetworking 6.23절). 서버와 클라이언트가 같은
// 방법으로 만들어 번호가 같다. World를 열 때 만들고 닫을 때 없앤다. 있는 동안 그 타입들의 모듈을
// 내릴 수 없다.
class ROCKS_NETGAME_API NetReplicatedTypes {
public:
    NetReplicatedTypes() noexcept = default;
    NetReplicatedTypes(const NetReplicatedTypes&) = delete;
    NetReplicatedTypes& operator=(const NetReplicatedTypes&) = delete;

    // 등록된 클래스를 모은다. 자기 복제 필드나 RPC가 있는 클래스와, 둘 다 없는 component가 함께
    // 쓰는 Component 하나, 그리고 입력 struct(NetInput)다. EditorOnly 타입은 뺀다. 한 번 부른다.
    // 오류: 복제할 수 없는 필드나 매개변수가 있는 클래스나 담을 수 없는 값이 있는 입력이 하나라도
    // 있으면 NetTypeSchema::TryMake와 NetInputSchema::TryMake의 오류(타입마다 까닭을 로그에
    // 남긴다), OutOfMemory, TypeRegistry의 오류, NetTransform이 등록되지 않았으면 NotFound.
    Result<void> TryBuild(TypeRegistry& types) noexcept;

    NetSchemaCache& Schemas() noexcept {
        return schemas_;
    }

    const NetSchemaTable& Table() const noexcept {
        return table_;
    }

    // 캡처의 주석에 이름을 붙이는 표다(NetSchemaNames.h). 처음 부를 때 만들고 그 뒤로 같은 것을
    // 준다. 만들 메모리가 없으면 null이고 다음에 다시 만든다.
    const SharedPtr<const NetCaptureNames>& CaptureNames() noexcept;

    // 자기 schema로 복제하는 타입인지다. 자기 필드도 RPC도 없는 component는 표의 Component로
    // 보낸다(NetServerReplication::AddSubobject의 as).
    bool Contains(TypeId type) const noexcept;

    // Actor가 처음부터 갖는 복제 부분이다. 맨 앞은 위치를 나르는 NetTransform의 자리이고 객체는
    // 부르는 쪽이 만들어 채운다. 나머지는 Actor가 처음부터 갖는 복제 component다. 타입은 클래스가
    // 정한 것이고, 순서는 클래스의 표 순서라 양쪽이 같다. 이미 없거나 게임이 다른 것으로 바꾼
    // 자리는 객체가 null이다. 오류: Resolve의 오류(StaleHandle, Destroyed), OutOfMemory.
    Result<void> ReadBaseParts(World& world, ObjectHandle actor,
                               Array<NetBasePart>& parts) const noexcept;

private:
    NetSchemaCache schemas_;
    NetSchemaTable table_;
    SharedPtr<const NetCaptureNames> captureNames_;
    bool isShortageTold_ = false;
};

} // namespace rocks::net
