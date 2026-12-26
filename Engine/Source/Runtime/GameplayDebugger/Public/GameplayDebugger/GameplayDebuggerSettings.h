#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

class World;

// 게임플레이 디버거 설정이다(설정 branch Engine, 섹션 GameplayDebugger — Docs/Design/
// GameplayDebugger 3.7절, UE UGameplayDebuggerConfig). 키는 입력 액션과 같은 이름으로 적고,
// 비었으면 기본 키다. 디버거는 World를 열 때 읽는다.
//
// 사용 예(Engine.json5):
//   { "GameplayDebugger": { "activationKey": "F9", "maxSelectDistance": 5000 } }
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "GameplayDebugger"),
             DisplayName = "Gameplay Debugger",
             Help = "Keys and pawn selection of the gameplay debugger.")
struct GameplayDebuggerSettings {
    ROCKS_GENERATED_BODY()

    explicit GameplayDebuggerSettings(Allocator& allocator) noexcept
        : activationKey(allocator), nextRowKey(allocator), previousRowKey(allocator),
          cameraKey(allocator), gameUiKey(allocator), categoryKeys(allocator),
          enabledCategories(allocator), disabledCategories(allocator) {
    }

    // 리플렉션 검증 hook이다. 모르는 키 이름, 두 곳에 적힌 키, 열이 넘는 categoryKeys, 0 이하의
    // 거리와 각도, 0인 holdMilliseconds면 Warning 뒤 InvalidArgument다(그 층을 얹지 않는다).
    ROCKS_GAMEPLAYDEBUGGER_API static Result<void>
    Validate(const GameplayDebuggerSettings& settings) noexcept;

    // world 설정 문맥의 값이다. 문맥이 없거나 등록되지 않았으면 null이다. 다음 Sync까지 유효하다.
    ROCKS_GAMEPLAYDEBUGGER_API static const GameplayDebuggerSettings*
    Find(const World& world) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Input",
                   Help = "Tap to open or close the debugger, hold to pick the pawn in view. Empty "
                          "means Apostrophe.")
    String activationKey;
    ROCKS_PROPERTY(Edit, Category = "Input",
                   Help = "Shows the next ten categories. Empty means Add.")
    String nextRowKey;
    ROCKS_PROPERTY(Edit, Category = "Input",
                   Help = "Shows the previous ten categories. Empty means Subtract.")
    String previousRowKey;
    ROCKS_PROPERTY(Edit, Category = "Input",
                   Help = "Turns the free camera on and off. Empty means Tab.")
    String cameraKey;
    ROCKS_PROPERTY(Edit, Category = "Input",
                   Help = "Pressed together with Ctrl, hides and shows the game UI. Empty means "
                          "Tilde.")
    String gameUiKey;
    ROCKS_PROPERTY(Edit, Category = "Input",
                   Help = "Keys that toggle the categories 0 to 9 of the row. Missing entries mean "
                          "NumPadZero to NumPadNine.")
    Array<String> categoryKeys;
    ROCKS_PROPERTY(Edit, Category = "Selection", Units = "Centimeters",
                   Help = "Pawns farther away than this are not picked.")
    double maxSelectDistance = 25000.0;
    ROCKS_PROPERTY(Edit, Category = "Selection", Units = "Degrees",
                   Help = "Largest angle between the view direction and a pawn that is picked.")
    float maxSelectAngle = 45.0f;
    ROCKS_PROPERTY(Edit, Category = "Input", Units = "Milliseconds",
                   Help = "Holding the activation key at least this long picks a pawn. Must be "
                          "above 0.")
    uint32 holdMilliseconds = 200;
    // 기본과 다르게 켜고 끈 항목의 이름이다. 디버거가 사용자 설정에 적는다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Categories",
                   Help = "Categories that are on although they are off by default.")
    Array<String> enabledCategories;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Categories",
                   Help = "Categories that are off although they are on by default.")
    Array<String> disabledCategories;
};

} // namespace rocks
