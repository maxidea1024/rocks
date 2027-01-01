#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Name.h>
#include <NetLoad/NetLoadRun.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
struct SpawnParams;
} // namespace rocks

namespace rocks::net {

class NetLoadServer;

// 장면의 Actor와 접속자의 자리다. 자리는 번호와 tick만으로 정해지므로 같은 seed면 언제나 같다.
class NetLoadField {
public:
    // desc는 IsValid여야 한다.
    explicit NetLoadField(const NetLoadDesc& desc) noexcept;

    // 어느 장면에나 드는 값이 맞는지다.
    static bool IsValid(const NetLoadDesc& desc) noexcept;

    // 재기 전부터 있을 Actor를 모두 만든다. 오류: World의 것, OutOfMemory.
    Result<void> TryFill(NetLoadServer& server) noexcept;
    // 걷는 것과 접속자의 Pawn을 이 tick의 자리로 옮긴다. tick은 하나씩 는다.
    Result<void> Move(NetLoadServer& server, uint32 tick) noexcept;

    Result<void> TrySpawnBurst(NetLoadServer& server) noexcept;
    Result<void> DestroyBurst(NetLoadServer& server) noexcept;
    // author의 level에 Burst의 레벨이 가질 Actor를 놓는다. ID도 번호로 정한다. TryFill 뒤에 부른다.
    Result<void> TryPlaceLevel(World& author, ObjectHandle level) noexcept;

    // Pawn의 소유자에게 RPC 하나를 보낸다. 아직 없는 Pawn이면 아무것도 하지 않는다.
    void CallPawn(World& world, ObjectHandle pawn, uint32 number, bool reliable) noexcept;

    // 접속자가 지금의 tick에 있을 자리다. player는 NetLoadServer::Pawns의 번호다.
    Vec3d PlayerPlace(uint32 player) const noexcept;

    // 맵의 한 변(cm)이다. desc가 정하지 않았으면 맵의 가장자리에서 먼 접속자의 둘레에 걷는 것
    // desc.neighbors개가 들게 한다. 가장자리에서는 그보다 적다.
    double Side() const noexcept {
        return side_;
    }

private:
    // 처음 자리와 걷는 방향이다.
    struct Walker {
        Vec3d start;
        Vec3d step; // tick마다의 이동이다
    };

    // 번호마다 다른 난수로 정한다. isCrowd면 맵의 가운데에 모은다.
    Walker WalkerOf(uint32 kind, uint32 number, bool isCrowd) const noexcept;
    // 맵의 끝에서 되돌아온다.
    Vec3d PlaceAt(const Walker& walker, uint32 tick) const noexcept;
    Result<ObjectHandle> TrySpawn(World& world, const Vec3d& place, uint32 number) noexcept;
    Result<ObjectHandle> TrySpawn(World& world, const SpawnParams& params, uint32 number) noexcept;
    // Mixed에서 number번이 하는 일이다.
    enum class Role : uint8 {
        Carrier,
        Sitter,
        Stroller,
        Circler,
    };

    static Role RoleOf(uint32 number) noexcept {
        return static_cast<Role>(number % RoleCount);
    }

    // 이 tick에 걷는 속도(cm/s)다. 맵의 끝에서 뒤집힌다.
    Vec3d VelocityAt(const Walker& walker, uint32 tick) const noexcept;
    Result<ObjectHandle> TrySpawnCarrier(World& world, const Vec3d& place) noexcept;
    // rider를 carrier의 루트에 붙인다.
    Result<void> Board(World& world, ObjectHandle rider, ObjectHandle carrier) noexcept;
    Result<void> MoveMixed(World& world, uint32 tick, uint32 number) noexcept;
    Result<void> MoveActor(World& world, ObjectHandle actor, const Vec3d& place, uint32 tick,
                           uint32 number) noexcept;

    const NetLoadDesc& desc_;
    // 서버의 네트워크 할당기와 섞이지 않게 따로 둔다.
    SystemAllocator allocator_;
    double side_ = 0.0;
    uint32 tick_ = 0;
    double tickSeconds_ = 0.0;
    static constexpr uint32 RoleCount = 4;
    static constexpr uint32 TitleCount = 64;
    Name titles_[TitleCount];
    // 앞의 movers개가 걷는다.
    Array<ObjectHandle> actors_{allocator_};
    Array<Walker> walkers_{allocator_};
    // 앞의 crowdMovers개가 걷는다.
    Array<ObjectHandle> crowd_{allocator_};
    Array<Walker> crowdWalkers_{allocator_};
    Array<ObjectHandle> burst_{allocator_};
};

} // namespace rocks::net
