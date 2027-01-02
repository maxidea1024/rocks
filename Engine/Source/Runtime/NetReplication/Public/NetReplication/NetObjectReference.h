#pragma once

#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>
#include <NetReplication/NetObjectId.h>

namespace rocks::net {

// 복제 객체나 그 부분 하나를 가리킨다. 객체 참조 필드의 상태이고, 한 연결의 양쪽에서 같다
// (Docs/Design/GameNetworking 6.9·6.17절).
//
// 복제하지 않지만 레벨에 저장된 객체도 가리킨다(배치 참조 — 6.58절). 그때 object는 null이고 part는
// 이쪽의 이름표(NetPlacedNames)의 번호다. 이 번호는 두 쪽이 다르다.
struct NetObjectReference {
    // part에서 이 위는 실행 중에 더한 부분이고, 뺀 나머지가 직렬 번호다. 아래는 등록 때의 자리이며
    // 0이 루트다.
    static constexpr uint32 AddedPart = 0x1'0000;

    NetObjectId object{};
    uint32 part = 0;

    constexpr bool IsNull() const noexcept {
        return object.IsNull() && part == 0;
    }

    // 복제 객체의 번호로 가리킨다.
    constexpr bool IsNumbered() const noexcept {
        return !object.IsNull();
    }

    // 레벨에 저장된 객체를 이름으로 가리킨다.
    constexpr bool IsPlaced() const noexcept {
        return object.IsNull() && part != 0;
    }

    friend constexpr bool operator==(const NetObjectReference&,
                                     const NetObjectReference&) noexcept = default;
};

// 배치 참조는 쓰지 않는다. 그것은 자리 번호 0 뒤에 토큰으로 온다(6.58절).
ROCKS_NETREPLICATION_API void WriteObjectReference(NetBitWriter& writer,
                                                   const NetObjectReference& reference,
                                                   uint32 indexBits) noexcept;
// 틀린 값이거나 번호가 maxObjects 이상이면 reader가 실패한다. 배치 참조의 표지를 읽었으면 placed에
// 참을 적고 null을 돌려준다. 토큰은 부르는 쪽이 이어 읽는다. placed를 주지 않으면 틀린 값이다.
ROCKS_NETREPLICATION_API NetObjectReference ReadObjectReference(NetBitReader& reader,
                                                                uint32 indexBits, uint32 maxObjects,
                                                                bool* placed = nullptr) noexcept;

} // namespace rocks::net
