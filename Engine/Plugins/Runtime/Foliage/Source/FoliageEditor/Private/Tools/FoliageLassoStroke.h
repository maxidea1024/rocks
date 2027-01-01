#pragma once

#include "../Selection/FoliageSelection.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <FoliageTools/Surface/FoliageBaseLookup.h>
#include <FoliageTools/Surface/FoliageSurfaceTracer.h>

namespace rocks {

struct FoliageToolContext;

// 누른 때부터 뗄 때까지의 붓으로 고르기 하나다(Docs/Design/Foliage 11.8절 Lasso). 붓에 닿은, 켜진
// 타입의 식생을 고른다. 고른 것은 끄는 동안 바로 보이고, 끝나면 되돌리기 하나가 남는다.
//
// 수명: context를 빌린다. 스레드: World의 게임 스레드 전용이다.
class FoliageLassoStroke {
public:
    explicit FoliageLassoStroke(FoliageToolContext& context) noexcept : context_(context) {
    }

    ~FoliageLassoStroke();

    FoliageLassoStroke(const FoliageLassoStroke&) = delete;
    FoliageLassoStroke& operator=(const FoliageLassoStroke&) = delete;

    bool IsActive() const noexcept {
        return surfaces_.Get() != nullptr;
    }

    // 시작한다. 켜진 타입이 없거나 할당에 실패하면 까닭을 알리고 거짓이다.
    bool Begin() noexcept;

    // center에 붓을 한 번 댄다. isRemoving이면 고른 것에서 뺀다. 실패하면 그만두고 알린다.
    void Stamp(const Vec3d& center, bool isRemoving) noexcept;

    void End() noexcept;
    // 처음 고른 것으로 돌아간다.
    void Cancel() noexcept;
    // 지금 고른 것을 둔 채 그만둔다. 되돌리기가 고른 것을 바꾼 뒤다.
    void Forget() noexcept;

private:
    // 획 동안 기억하는 바닥과 면의 답이다.
    struct Surfaces {
        explicit Surfaces(World& world) noexcept : bases(world), tracer(world) {
        }

        FoliageBaseLookup bases;
        FoliageSurfaceTracer tracer;
    };

    Result<void> Collect(const Vec3d& center, Array<FoliageInstanceKey>& out) noexcept;
    Result<bool> IsOnFilteredBase(const FoliageInstanceKey& key) noexcept;
    void SetCurrent(FoliageSelection next) noexcept;

    FoliageToolContext& context_;
    UniquePtr<Surfaces> surfaces_;
    FoliageSelection before_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
