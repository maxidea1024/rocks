#pragma once

#include "NetPartialReferences.h"
#include "NetTokenTable.h"

#include <Object/ObjectRegistry.h>

namespace rocks::net {

// 다음에 다시 하면 될 수 있는 오류다. 받은 값을 버리지 않는다.
constexpr bool IsTransient(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::Busy;
}

// 받았지만 쓰지 못한 까닭이다. 로그를 까닭마다 따로 묶는다.
enum class NetApplyRejection : uint8 {
    Class,     // 필드가 받지 않거나 이쪽에 없는 클래스
    Reference, // 필드가 받지 않는 타입의 객체
    Field,     // 그 밖에 필드가 거절한 값
};

class NetClientReplication;

// 받는 쪽의 참조 변환이다. 상대가 보낸 번호와 내용을 믿지 않는다.
class ROCKS_NETREPLICATION_API NetClientReferences final : public NetPartialReferences {
public:
    NetClientReferences(const NetClientReplication& replication, ObjectRegistry& registry,
                        const ObjectAccessContext& access, uint32 maxObjects,
                        uint32 maxNewNames) noexcept;

    // 처음으로 돌아간다. 상대가 정의한 토큰을 잊고 오류를 다시 알린다.
    void Reset() noexcept {
        tokens_.Clear();
        for (uint32& reported : reported_) {
            reported = 0;
        }
    }

    // 받을 수 없는 값을 로그로 남길지다. 같은 값을 다시 쓸 때마다 알리므로 수를 묶는다. 한 까닭이
    // 많아도 다른 까닭의 첫 오류는 남는다.
    bool ShouldReport(NetApplyRejection rejection) noexcept;

    // 이제 읽을 frame에서 객체 번호의 폭이다.
    void SetIndexBits(uint32 indexBits) noexcept {
        indexBits_ = indexBits;
    }

    Result<ObjectHandle> ObjectOf(const NetObjectReference& reference,
                                  TypeId expected) noexcept override;
    NetObjectReference ReadObject(NetBitReader& reader) noexcept override;
    Result<Name> ReadName(NetBitReader& reader) noexcept override;
    Result<AssetId> ReadAsset(NetBitReader& reader) noexcept override;
    Result<TypeId> ReadClass(NetBitReader& reader) noexcept override;
    Result<void> CheckClass(TypeId type, TypeId base) noexcept override;

private:
    Result<Guid> ReadId(NetBitReader& reader, NetTokenKind kind) noexcept;

    const NetClientReplication* replication_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetReceivedTokens tokens_;
    uint32 maxObjects_;
    uint32 indexBits_ = 0;
    uint32 reported_[static_cast<usize>(NetApplyRejection::Field) + 1]{};
};

} // namespace rocks::net
