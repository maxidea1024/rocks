#pragma once

#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/TypeSchema.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::net {

// 참조 하나를 번호로 실을 때의 bit 상한이다. schema가 값의 최대 크기를 셀 때 쓴다.
inline constexpr uint32 NetMaxReferenceBits = 48;

// 이 프로세스에서만 뜻이 있는 값(객체 핸들, 이름, 에셋, 클래스)을 상대가 아는 번호로 바꾼다
// (Docs/Design/GameNetworking 6.9절). 객체 번호와 토큰 표를 가진 쪽이 구현한다.
//
// Read…는 상대가 보낸 bit를 읽는다. 문법이 틀리면 reader를 실패로 만들고, 번호는 맞지만 이쪽에
// 대상이 없으면 null을 돌려준다(위반이 아니다).
//
// Write…는 번호로 실을 때 NetMaxReferenceBits를 넘지 않는다. 표가 차서 글자를 싣는 예외만 넘을 수
// 있다.
class NetReferenceCodec {
public:
    virtual ~NetReferenceCodec() = default;

    virtual void WriteObject(NetBitWriter& writer, ObjectHandle object) noexcept = 0;
    virtual ObjectHandle ReadObject(NetBitReader& reader) noexcept = 0;

    virtual void WriteName(NetBitWriter& writer, Name name) noexcept = 0;
    virtual Name ReadName(NetBitReader& reader) noexcept = 0;

    virtual void WriteAsset(NetBitWriter& writer, AssetId asset) noexcept = 0;
    virtual AssetId ReadAsset(NetBitReader& reader) noexcept = 0;

    virtual void WriteClass(NetBitWriter& writer, TypeId type) noexcept = 0;
    virtual TypeId ReadClass(NetBitReader& reader) noexcept = 0;

    // 이름 키를 늘어놓는 순서다. left가 앞이면 음수, left == right(Name의 같음 — 대소문자 표기는
    // 보지 않는다)일 때만 0이다. 양쪽 프로세스에서 같아야 하므로 토큰 번호가 아니라 글자로 정하고,
    // 표기가 다른 같은 이름이 있을 수 있으므로 대소문자를 접어서 비교한다.
    virtual int CompareNames(Name left, Name right) noexcept = 0;

    // 참조 멤버(ObjectRef·WeakObjectRef)에 object를 넣는다. 강한 참조는 Registry를 거쳐야 하므로
    // 여기서 한다.
    virtual Result<void> StoreObject(void* member, ValueKind kind,
                                     ObjectHandle object) noexcept = 0;
};

} // namespace rocks::net
