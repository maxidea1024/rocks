#pragma once

#include <NetReplication/NetPartialReferences.h>
#include "NetPlacedNames.h"
#include "NetReferenceChecks.h"
#include "NetTokenTable.h"

#include <Core/Memory/UniquePtr.h>
#include <NetReplication/NetObjectOrigin.h>

namespace rocks::net {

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
                        const ObjectAccessContext& access, NetPlacedDirectory* directory,
                        uint32 maxObjects, uint32 maxNewNames) noexcept;

    // 처음으로 돌아간다. 상대가 정의한 토큰을 잊고 오류를 다시 알린다.
    void Reset() noexcept {
        tokens_.Clear();
        placed_.Clear();
        placedRevision_ = NoRevision;
        for (uint32& reported : reported_) {
            reported = 0;
        }
    }

    const NetPlacedNames& PlacedNames() const noexcept {
        return placed_;
    }

    // 이쪽의 저장된 객체가 생기거나 없어졌으면, 그것을 가리키는 값마다
    // rewrite(const NetObjectReference&)를 부른다. 받은 값을 쓰기 전에 부른다. verify면 바뀌었다는
    // 말이 없어도 모두 물어, 답이 달라진 것을 항목마다 한 번 알린다. 결과는 그 수다.
    template <class Rewrite>
    uint32 RefreshPlaced(bool verify, Rewrite&& rewrite) noexcept {
        const uint32 missed = LookAgain(verify);
        for (const NetPlacedNames::Change& change : placed_.Changes()) {
            rewrite(NetObjectReference{.part = change.number});
        }

        placed_.ClearChanges();
        return missed;
    }

    // 받을 수 없는 값을 로그로 남길지다. 같은 값을 다시 쓸 때마다 알리므로 수를 묶는다. 한 까닭이
    // 많아도 다른 까닭의 첫 오류는 남는다.
    bool ShouldReport(NetApplyRejection rejection) noexcept;

    // 이제 읽을 frame에서 객체 번호의 폭이다.
    void SetIndexBits(uint32 indexBits) noexcept {
        indexBits_ = indexBits;
    }

    // 서버가 이 객체를 가리킬 때 쓸 값이다. 이쪽에만 있는 객체는 null이다. 예측한 값을 받은 값과
    // 견주려고 담을 때 쓴다. 오류: OutOfMemory.
    Result<NetObjectReference> FindObject(ObjectHandle object, bool allowPlaced) noexcept override;
    Result<void> CheckName(Name name) noexcept override;
    Result<ObjectHandle> ObjectOf(const NetObjectReference& reference,
                                  TypeId expected) noexcept override;
    Result<NetObjectReference> ReadObject(NetBitReader& reader) noexcept override;
    Result<Name> ReadName(NetBitReader& reader) noexcept override;
    Result<AssetId> ReadAsset(NetBitReader& reader) noexcept override;
    Result<TypeId> ReadClass(NetBitReader& reader) noexcept override;
    Result<void> CheckClass(TypeId type, TypeId base) noexcept override;
    // 객체의 출처다. 규칙에 맞지 않으면 reader가 실패하고 null이다. 오류: OutOfMemory.
    Result<UniquePtr<NetKeptOrigin>> ReadOrigin(NetBitReader& reader) noexcept;

private:
    static constexpr uint64 NoRevision = NumericLimits<uint64>::Max();

    // 저장된 이름으로 이쪽의 객체를 찾는다. 없으면 null이다. 오류: 구성이 다르면 TypeMismatch,
    // OutOfMemory.
    Result<ObjectHandle> FindPlaced(uint32 number) noexcept;
    // 이름표의 답이 달라졌으면 Changes에 모은다. 말없이 달라진 것의 수를 돌려준다.
    uint32 LookAgain(bool verify) noexcept;
    Result<Guid> ReadId(NetBitReader& reader, NetTokenKind kind) noexcept;

    const NetClientReplication* replication_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetReceivedTokens tokens_;
    NetPlacedDirectory* directory_;
    NetPlacedNames placed_;
    // 이름표의 모든 항목이 이 판의 답이다.
    uint64 placedRevision_ = NoRevision;
    uint32 maxObjects_;
    uint32 indexBits_ = 0;
    uint32 reported_[static_cast<usize>(NetApplyRejection::Field) + 1]{};
};

} // namespace rocks::net
