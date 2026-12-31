#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Edit/FoliageInvalidSearch.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct FoliageToolContext;

// 식생 모드의 한 번에 끝나는 일이다(Docs/Design/Foliage 11.8절): 고르기, 지우기, 바닥에 붙이기,
// 틀린 것 찾기, 채우기. 하지 못한 까닭은 알린다.
//
// 붙이기와 틀린 것 찾기는 바로 끝나지 않는다. 타입의 값이나 앞의 편집이 화면에 나오기를 기다리고,
// 많은 식생은 여러 Tick에 나눠 본다. NeedsTick이 참인 동안 Tick을 부른다.
//
// 수명: context를 빌린다. 스레드: World의 게임 스레드 전용이다.
class FoliageEditActions {
public:
    // 틀린 것을 찾을 때 Tick 하나에 보는 수다.
    static constexpr usize InvalidChecksPerTick = 4096;
    // 고친 것이 충돌에 나타나기까지 기다릴 Tick이다. 모드의 Tick과 World의 Tick 가운데 어느 것이
    // 먼저인지 모르므로 하나 더 기다린다.
    static constexpr int32 SettleTicks = 2;

    explicit FoliageEditActions(FoliageToolContext& context) noexcept : context_(context) {
    }

    FoliageEditActions(const FoliageEditActions&) = delete;
    FoliageEditActions& operator=(const FoliageEditActions&) = delete;

    // key를 고른다. toggles면 켜고 끄고, 아니면 그것만 남긴다. 빈 곳이면 toggles가 아닐 때
    // 비운다.
    void Pick(const Optional<FoliageInstanceKey>& key, bool toggles) noexcept;
    // 놓인 식생을 모두 고른다. 꺼진 타입도 든다.
    void SelectAll() noexcept;
    void ClearSelection() noexcept;

    // 고른 것 가운데 지금 있는 것이 있는지다.
    bool HasPresentSelection() const noexcept;

    // 고른 것을 지운다.
    void RemoveSelected() noexcept;
    // 고른 것을 바닥에 붙이기를 시작한다.
    void SnapSelected() noexcept;
    // 틀린 것을 찾기 시작한다. 다 찾으면 고른다. types가 비면 고른 것을 비우고 모든 타입에서 찾고,
    // 아니면 types에서 찾아 앞서 고른 것에 더한다.
    void FindInvalid(Span<const AssetId> types = {}) noexcept;

    // actor를 켜진 타입으로 채우면 놓일 수의 어림이다. 비움이면 까닭을 알렸다.
    Optional<uint64> EstimateFill(ObjectHandle actor) noexcept;
    void Fill(ObjectHandle actor) noexcept;
    // actor 위의 켜진 타입을 지운다.
    void EraseOn(ObjectHandle actor) noexcept;

    bool NeedsTick() const noexcept {
        return isSnapWanted_ || isInvalidWanted_;
    }

    void Tick() noexcept;

    // 식생이 바뀌었다. 찾던 것은 처음부터 다시 찾고, 붙이기는 새 모습을 기다린다.
    void OnFoliageChanged() noexcept;
    // 기다리던 일을 버린다.
    void Forget() noexcept;

private:
    enum class ActorWork : uint8 {
        Fill,
        Erase
    };

    void RunOnActor(ObjectHandle actor, ActorWork work) noexcept;
    void Snap() noexcept;
    void StepInvalid() noexcept;
    Result<Array<FoliageInstanceKey>> PresentKeys() const noexcept;

    FoliageToolContext& context_;
    bool isSnapWanted_ = false;
    int32 settleTicks_ = 0;
    bool isInvalidWanted_ = false;
    // 찾을 타입이다. 비면 모두다.
    Array<AssetId> invalidTypes_{FoliageAllocator()};
    Optional<FoliageInvalidSearch> invalid_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
