#pragma once

#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/TypeSchema.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>
#include <NetReplication/NetObjectReference.h>
#include <NetReplication/NetPlacedDirectory.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::net {

// 참조 하나를 번호로 실을 때의 bit 상한이다. schema가 값의 최대 크기를 셀 때 쓴다.
inline constexpr uint32 NetMaxReferenceBits = 56;
// 에셋·클래스 하나의 상한이다. 정의(방식 2, 번호 24, ID 128)를 실을 때가 가장 크다. 이름은 글자의
// 길이가 저마다 달라 번호의 크기로 센다.
inline constexpr uint32 NetMaxIdReferenceBits = 154;

// 이 프로세스에서만 뜻이 있는 값(객체 핸들, 이름, 에셋, 클래스)을 상대가 아는 번호로 바꾼다
// (Docs/Design/GameNetworking 6.9절). 객체 번호와 토큰 표를 가진 쪽이 구현한다.
//
// Read…는 상대가 보낸 bit를 읽는다. 문법이 틀리면 reader를 실패로 만들고 성공을 돌려준다. 번호는
// 맞지만 이쪽에 대상이 없으면 null을 돌려준다(위반이 아니다). 오류는 OutOfMemory(다시 읽을 수
// 있다)와 이름을 더 받을 수 없을 때의 CapacityExceeded다.
//
// Write…는 번호로 실을 때 NetMaxReferenceBits를 넘지 않는다. 번호의 뜻이나 내용을 함께 실을 때만
// 넘을 수 있다.
class NetReferenceCodec {
public:
    virtual ~NetReferenceCodec() = default;

    // 필드에 든 object를 가리킬 값이다. 상대가 볼 수 있는 객체가 아니면 null이다. 번호가 없는
    // 객체를 레벨에 저장된 이름으로 가리키는 것은 allowPlaced가 참일 때뿐이다. 오류: OutOfMemory.
    // null로 쓰지 말고 다음에 다시 묻는다.
    virtual Result<NetObjectReference> FindObject(ObjectHandle object,
                                                  bool allowPlaced) noexcept = 0;
    // 번호가 가리키는 이쪽의 객체다. 아직 없거나 게임이 이미 없앴으면 null이다. expected(필드가
    // 받는 타입. 비면 아무 객체나)를 만족하지 않으면 TypeMismatch다. 다른 오류(Busy, OutOfMemory)는
    // 지금 알 수 없다는 뜻이다. null로 쓰지 말고 다음에 다시 묻는다.
    virtual Result<ObjectHandle> ObjectOf(const NetObjectReference& reference,
                                          TypeId expected) noexcept = 0;

    // 이 상대에게 아직 뜻이 있는 번호인지다. 권한 쪽에서만 부른다.
    virtual bool HasObject(const NetObjectReference& reference) noexcept = 0;

    virtual void WriteObject(NetBitWriter& writer,
                             const NetObjectReference& reference) noexcept = 0;
    virtual Result<NetObjectReference> ReadObject(NetBitReader& reader) noexcept = 0;
    // 상태에 든 배치 참조의 이름이다. 두 쪽이 같다.
    virtual NetPlacedName PlacedNameOf(const NetObjectReference& reference) noexcept = 0;
    // 배치 참조가 이 상태에서만 뜻이 있는 자리면 지금의 번호다. 아직 없으면 null이다. 다른 것은
    // 그대로 준다. 상태를 글로 쓸 때만 부른다.
    virtual NetObjectReference CurrentOf(const NetObjectReference& reference) noexcept {
        return reference;
    }

    // 표를 읽기만 해서 아는 답이다. 여러 작업이 게임 스레드가 기다리는 동안 함께 부른다(7.37절).
    // 모르면 null이나 거짓이고, 그러면 값을 담는 쪽이 나중에 한 스레드에서 위와 아래의 함수로 다시
    // 묻는다. FindNoted가 답하면 FindObject의 답과 같아야 하고, 나머지가 참이면 CheckName,
    // NoteAsset, NoteClass가 성공하며 아무것도 바꾸지 않아야 한다.
    virtual NetObjectReference FindNoted(ObjectHandle) const noexcept {
        return NetObjectReference{};
    }

    virtual bool IsNotedName(Name) const noexcept {
        return false;
    }

    virtual bool IsNotedAsset(AssetId) const noexcept {
        return false;
    }

    virtual bool IsNotedClass(TypeId) const noexcept {
        return false;
    }

    // 값을 상태로 담는 쪽이 이름, 에셋, 클래스마다 알린다. 번호의 표를 가진 쪽은 이때 번호를 준다.
    // 상태를 쓸 때에는 표를 읽기만 한다.
    virtual void NoteAsset(AssetId) noexcept {
    }

    virtual void NoteClass(TypeId) noexcept {
    }

    // 보낼 수 있는 이름인지다. 아니면 그 이유다. 성공하면 위와 같이 번호도 준다.
    virtual Result<void> CheckName(Name name) noexcept = 0;
    virtual void WriteName(NetBitWriter& writer, Name name) noexcept = 0;
    virtual Result<Name> ReadName(NetBitReader& reader) noexcept = 0;

    virtual void WriteAsset(NetBitWriter& writer, AssetId asset) noexcept = 0;
    virtual Result<AssetId> ReadAsset(NetBitReader& reader) noexcept = 0;

    virtual void WriteClass(NetBitWriter& writer, TypeId type) noexcept = 0;
    virtual Result<TypeId> ReadClass(NetBitReader& reader) noexcept = 0;
    // 받은 클래스를 base(비면 아무 클래스나)의 필드에 써도 되는지다. 이쪽에 없거나 파생이 아니면
    // TypeMismatch다. 폐기된 클래스는 받는다. 다른 오류는 ObjectOf와 같다.
    virtual Result<void> CheckClass(TypeId type, TypeId base) noexcept = 0;

    // CheckName이 성공했거나 ReadName이 준 이름의 글자다. 이름 키를 글자 순서로 늘어놓을 때 쓴다.
    // 이름 표의 잠금을 잡으므로 비교할 때마다가 아니라 이름마다 한 번 부른다.
    virtual NameLease TextOf(Name name) noexcept = 0;
};

} // namespace rocks::net
