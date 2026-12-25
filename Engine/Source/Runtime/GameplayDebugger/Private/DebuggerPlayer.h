#pragma once

#include "DebuggerCamera.h"
#include "DebuggerCategory.h"
#include "DebuggerGameUi.h"
#include "DebuggerInput.h"
#include "DebuggerKeys.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <GameplayDebugger/GameplayDebuggerContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class GameplayDebuggerCatalog;
class World;

namespace detail {

class DebuggerChoices;

// 로컬 플레이어 하나가 보는 디버거다(Docs/Design/GameplayDebugger 3.2절). 켜졌는지, 대상, 줄, 항목
// 객체와 보고서를 가진다. 플레이어의 시점은 GameplayDebuggerSubsystem이 매 프레임 넣는다.
class DebuggerPlayer {
public:
    DebuggerPlayer(Allocator& allocator, ObjectHandle localPlayer) noexcept;

    DebuggerPlayer(const DebuggerPlayer&) = delete;
    DebuggerPlayer& operator=(const DebuggerPlayer&) = delete;

    // 항목 객체를 한 번만 만든다. 만들지 못한 항목은 Error를 남기고 뺀다. 오류: 할당
    // 실패(OutOfMemory — 다시 부르면 다시 만든다).
    Result<void> Prepare(const GameplayDebuggerCatalog& catalog, const DebuggerKeys& keys,
                         const DebuggerChoices& choices) noexcept;

    ObjectHandle LocalPlayer() const noexcept {
        return localPlayer_;
    }

    bool IsActive() const noexcept {
        return isActive_;
    }

    // 끄면 보고서를 비운다. 객체와 대상은 남긴다.
    void SetActive(bool isActive) noexcept;

    ObjectHandle Target() const noexcept {
        return target_;
    }

    // 대상의 이름이다. 대상이 사라졌어도 마지막 이름이 남는다. 고른 적이 없으면 비었다.
    StringView TargetName() const noexcept {
        return targetName_.View();
    }

    // target은 살아 있는 Actor이거나 null이다.
    void SetTarget(World& world, ObjectHandle target) noexcept;
    // 사라졌거나 파괴 대기인 대상을 비운다.
    void CheckTarget(World& world) noexcept;

    // 항목은 자리의 차례다.
    Span<const DebuggerCategory> Categories() const noexcept {
        return categories_.View();
    }

    // 그 이름의 항목이다(대소문자를 가리지 않는다). 없으면 항목의 수다.
    usize FindCategory(StringView name) const noexcept;
    // 지금 줄에서 slot번째 숫자 키의 항목이다. 없으면 항목의 수다.
    usize FindSlot(usize slot) const noexcept;
    void SetCategoryEnabled(usize index, bool isEnabled) noexcept;

    usize Row() const noexcept {
        return row_;
    }

    usize RowCount() const noexcept;
    // 끝을 넘으면 반대쪽으로 돈다.
    void MoveRow(bool forward) noexcept;

    Span<const DebuggerKeyBinding> Bindings() const noexcept {
        return bindings_.View();
    }

    // binding번째 키를 항목에 알린다. 항목이 꺼져 있으면 아무 일도 하지 않는다.
    void PressKey(World& world, usize binding) noexcept;
    // 켠 항목의 보고서를 채운다. now는 실제 시간(초)이다.
    void Collect(World& world, double now) noexcept;

    // GameInstance 목록의 번호다. 앞의 플레이어가 나가면 앞당겨진다.
    uint32 index = 0;
    ObjectHandle controller;
    // 그 PlayerController가 조종하는 Pawn이다. 시점과 함께 읽는다.
    ObjectHandle pawn;
    Vec3d viewLocation;
    Vec3d viewDirection{1.0, 0.0, 0.0};
    // 게임 UI가 숨어 있다. 시점과 함께 읽는다.
    bool isGameUiHidden = false;
    DebuggerInput input;
    DebuggerCamera camera;
    DebuggerGameUi gameUi;

private:
    GameplayDebuggerContext MakeContext(World& world) const noexcept;

    // 자리를 정해 차례에 맞게 넣는다.
    Result<void> AddCategory(Array<DebuggerCategory>& categories,
                             const GameplayDebuggerCategoryType& type, usize slot,
                             const DebuggerChoices& choices) const noexcept;
    Result<void> BindKeys(const Array<DebuggerCategory>& categories, const DebuggerKeys& keys,
                          Array<DebuggerKeyBinding>& bindings) const noexcept;

    Allocator& allocator_;
    ObjectHandle localPlayer_;
    ObjectHandle target_;
    String targetName_;
    Array<DebuggerCategory> categories_;
    Array<DebuggerKeyBinding> bindings_;
    usize row_ = 0;
    bool isPrepared_ = false;
    bool isActive_ = false;
};

} // namespace detail
} // namespace rocks
