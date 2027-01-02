#pragma once

#include "FoliageToolType.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Search/FoliageRowKey.h>
#include <Object/AssetId.h>

namespace rocks {

class FoliageCellComponent;
class FoliageTypeOpener;
class World;

// 식생 모드가 다루는 타입의 목록이다(Docs/Design/Foliage 11.7절). 타입마다 놓는 규칙과 크기를
// 읽는다. 메시와 Actor를 읽는 데 여러 프레임이 걸리므로 Tick마다 Update를 부른다.
//
// 사용 예:
//   FoliageToolTypes types(world, sources);
//   if (auto listed = types.Refresh(); !listed) { return listed; }
//   ...                                  // Tick마다
//   types.Update();
//   Array<const FoliagePaintType*> ready(FoliageAllocator());
//   auto added = types.AppendReady(ready, FoliageToolTypes::Which::Enabled);
//
// 수명: world와 sources를 빌린다. 스레드: World의 게임 스레드 전용이다.
class FoliageToolTypes {
public:
    enum class Which : uint8 {
        All,
        Enabled
    };

    FoliageToolTypes(World& world, FoliageTypeOpener& sources) noexcept;

    FoliageToolTypes(const FoliageToolTypes&) = delete;
    FoliageToolTypes& operator=(const FoliageToolTypes&) = delete;

    // 목록을 레벨의 팔레트와 놓인 식생의 타입으로 맞추고 놓인 수를 다시 센다. 이미 있는 것은 읽은
    // 값을 그대로 둔다. 오류: 할당 실패. 그때는 아무것도 빼지 않는다.
    Result<void> Refresh() noexcept;

    // 놓인 수만 다시 센다. 붓을 누르고 있는 동안 부른다. 타입은 빼지 않는다. 오류: 할당 실패.
    Result<void> RecountPlaced() noexcept;

    usize Count() const noexcept {
        return types_.Size();
    }

    const FoliageToolType& At(usize index) const noexcept {
        return *types_[index];
    }

    // 없으면 null이다.
    const FoliageToolType* Find(const AssetId& type) const noexcept;

    // 붓이 type을 다루게 하거나 말게 한다. 모르는 타입이거나 끈 것을 적을 메모리가 없으면
    // 거짓이다.
    bool SetEnabled(const AssetId& type, bool isEnabled) noexcept;

    // 사용자가 꺼 둔 타입이다. 지금 목록에 없는 것도 있다(다른 레벨의 것). 사용자 설정에 저장한다.
    Span<const AssetId> TurnedOff() const noexcept {
        return turnedOff_.View();
    }

    // 저장한 것을 넣는다. 목록의 타입도 켜고 끈다. 오류: 할당 실패(그대로다).
    Result<void> SetTurnedOff(Span<const AssetId> types) noexcept;

    bool HasEnabled() const noexcept;

    // 화면에 보일 것(목록, 놓인 수, 켜고 끈 것, 까닭)이 바뀔 때마다 는다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 목록에 없는 type을 Unpin까지 목록에 두고 값을 읽는다(바꿀 타입). 하나만 둔다. 오류: 할당
    // 실패.
    Result<void> Pin(const SoftObjectRef<FoliageType>& type) noexcept;
    void Unpin() noexcept;

    // 다음 Update가 types의 값을 다시 읽게 한다. 비면 모두다. 새로 읽을 때까지 앞의 값을 쓴다. 획을
    // 시작할 때와 에셋이 바뀔 때 부른다.
    void Reread(Span<const AssetId> types = {}) noexcept;

    // 읽어야 하는 타입을 읽는다. 아직 준비되지 않은 것은 다음에 다시 한다. 읽지 못한 타입은
    // Warning을 까닭마다 한 번 남긴다.
    void Update() noexcept;

    // 다음 Update가 할 일이 있는지다.
    bool IsWaiting() const noexcept;

    // 값을 읽어 둔 타입을 목록의 차례로 out 뒤에 붙인다. 포인터는 다음 Update까지 유효하다. 오류:
    // 할당 실패.
    Result<void> AppendReady(Array<const FoliagePaintType*>& out, Which which) const noexcept;

    // 켜진 타입의 하나씩 놓을 때의 radius 가운데 가장 큰 것(cm)이다.
    double LargestSingleRadius() const noexcept;

private:
    // 묶음 하나에서 볼륨이 심은 수다.
    struct Grown {
        // 셀 때의 FoliageCellComponent::BlockRevision이다.
        uint64 revision = 0;
        usize count = 0;
    };

    // 이미 있으면 그것이다. 오류: 할당 실패.
    Result<FoliageToolType*> Ensure(const SoftObjectRef<FoliageType>& type) noexcept;
    Result<void> ListPlaced() noexcept;
    // 칸의 묶음 하나에서 볼륨이 심은 수다. 바뀌지 않은 묶음은 known의 것을 쓰고, next에 적는다.
    static usize CountGrown(const FoliageCellComponent& cell, const FoliageRowKey& key,
                            const HashMap<FoliageRowKey, Grown>& known,
                            HashMap<FoliageRowKey, Grown>& next) noexcept;
    bool IsTurnedOff(const AssetId& type) const noexcept;
    void UpdateValues(FoliageToolType& entry) noexcept;
    Result<void> Read(FoliageToolType& entry) noexcept;
    // 어긋난 액터의 수다. 읽을 수 없으면 0이다.
    usize CountStale(const FoliageToolType& entry) noexcept;

    World& world_;
    FoliageTypeOpener& sources_;
    // 주소가 바뀌지 않게 하나씩 둔다.
    Array<UniquePtr<FoliageToolType>> types_{FoliageAllocator()};
    Array<AssetId> turnedOff_{FoliageAllocator()};
    // Pin한 것이다. 없으면 빈 참조다.
    SoftObjectRef<FoliageType> pinned_{FoliageAllocator()};
    // 볼륨을 아는 칸의 묶음이다. 마지막 Refresh가 본 것만 있다.
    HashMap<FoliageRowKey, Grown> grown_{FoliageAllocator()};
    uint64 revision_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
