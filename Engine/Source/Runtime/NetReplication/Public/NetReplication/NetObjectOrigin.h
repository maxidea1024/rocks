#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 받는 쪽이 클래스가 아니라 prefab에서 만들 객체의 출처다(Docs/Design/GameNetworking 6.59절).
namespace rocks::net {

// 어느 prefab의 어느 자리인지다. 이 모듈은 prefab을 모른다. 값을 옮기고 규칙에 맞는지만 본다.
//
// 사용 예:
//   replication.Register({.root = actor, .subobjects = parts,
//                         .origin = {.prefab = asset, .layout = hash, .root = 0}}, context);
struct NetObjectOrigin {
    // 이만큼보다 작은 루트 번호만 보낸다.
    static constexpr uint32 MaxRoots = 1024;
    // 배치 번호의 상한이다.
    static constexpr uint32 MaxPlacedIndex = 1023;

    // prefab 에셋의 ID다. 비었으면 출처가 없고 클래스로 만든다.
    Guid prefab{};
    // 그 prefab의 구조의 해시다. 두 쪽이 다르면 같은 자리가 아니다.
    uint32 layout = 0;
    // prefab 안의 루트 번호다.
    uint32 root = 0;
    // 스스로는 복제하지 않는, 복제하는 것 옆에 함께 생긴 객체다. 기본 부분은 루트와 자리를 담은
    // 것(NetClientReplicationDesc::placementType) 둘이다.
    bool companion = false;
    // 함께 만든 것들의 ID다. 루트가 하나인 prefab이면 비운다.
    Guid instance{};
    // 레벨 인스턴스 안에 만들었으면 그것의 ID다. instance가 있을 때만 있다.
    Guid levelInstance{};
    // 권한 쪽이 함께 만들 때 뺀 루트의 번호다. 커지는 차례이고 instance가 있을 때만 있다. 뒤에
    // 없앤 것은 넣지 않는다.
    Span<const uint32> removedRoots{};
    // 권한 쪽이 만들 때 뺀 component의 배치 번호다. 1부터이고 커지는 차례다.
    Span<const uint32> removed{};

    bool IsNull() const noexcept {
        return prefab == Guid{};
    }

    // 보낼 수 있는 값인지다. 출처가 없는 것도 참이다.
    ROCKS_NETREPLICATION_API bool IsValid() const noexcept;
};

// 뺀 번호의 내용까지 견준다.
ROCKS_NETREPLICATION_API bool operator==(const NetObjectOrigin& left,
                                         const NetObjectOrigin& right) noexcept;

// 복사해 쥔 출처다. 복제가 객체마다 갖는다.
class NetKeptOrigin {
public:
    explicit NetKeptOrigin(Allocator& allocator) noexcept
        : removedRoots_(allocator), removed_(allocator) {
    }

    NetKeptOrigin(const NetKeptOrigin&) = delete;
    NetKeptOrigin& operator=(const NetKeptOrigin&) = delete;

    // 한 번 부른다. 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> TryAssign(const NetObjectOrigin& origin) noexcept;

    // 이것이 사는 동안 유효하다.
    const NetObjectOrigin& Get() const noexcept {
        return origin_;
    }

private:
    Array<uint32> removedRoots_;
    Array<uint32> removed_;
    NetObjectOrigin origin_{};
};

} // namespace rocks::net
