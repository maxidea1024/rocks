#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// UE 실행 기준값(Docs/Design/UiToolkit/47-UeParityDump.ko.md)의 장면·기록 형식이다. 생성 헤더
// UeParityBaselines.generated.h가 이 형식으로 장면과 기대값을 담는다. 열거 이름은 생성기
// (Programs/Rocks.Tooling.Checks/UeUiParityTables.cs)가 쓰는 이름과 같아야 한다.

namespace rocks::ui::ue_parity {

// 없는 마디·단계를 뜻하는 번호다(초점 없음, capture 없음, 부모 없음).
inline constexpr uint16 NoIndex = 0xFFFF;

// 창 자체를 뜻하는 번호다. UE는 초점 받을 마디가 없으면 SWindow에 초점을 준다. Rocks에는 창
// Element가 없어 이 값을 내지 않는다(47.3절).
inline constexpr uint16 WindowIndex = 0xFFFE;

enum class ParitySuite : uint8 {
    Layout,
    Routing,
    Focus
};

enum class NodeType : uint8 {
    Probe,
    VStack,
    HStack
};

enum class SlotRule : uint8 {
    Auto,
    Fill,
    FillContent
};

enum class StepKind : uint8 {
    Move,
    Down,
    Up,
    KeyDown,
    KeyUp,
    Focus
};

enum class ParityButton : uint8 {
    Left,
    Right,
    Middle
};

// 기록 줄 사건이다(47.3절 어휘). Probe의 처리·capture 집합은 이 순서의 bit다.
enum class ParityEvent : uint8 {
    PointerEnter,
    PointerLeave,
    PointerMove,
    PointerDown,
    PointerUp,
    KeyDown,
    KeyUp,
    Navigation,
    FocusReceived,
    FocusLost,
    Preprocessor
};

enum class ParityPhase : uint8 {
    Preview,
    Bubble,
    Direct
};

enum class ParityResult : uint8 {
    Handled,
    Unhandled,
    None
};

// 초점 원인이다. UE EFocusCause 이름을 생성기가 Rocks FocusCause 대응으로 바꾼 값이다(47.3절).
// None은 초점이 없을 때다.
enum class ParityFocusCause : uint8 {
    None,
    Pointer,
    Navigation,
    Direct
};

constexpr uint32 EventBit(ParityEvent event) noexcept {
    return 1u << static_cast<uint32>(event);
}

// 장면 마디 하나다. 마디는 앞 순회 순서로 놓이고 parent는 부모 마디 번호다.
struct NodeDesc {
    StringView id;
    NodeType type;
    uint16 parent;
    // Probe 속성이다.
    float sizeX;
    float sizeY;
    bool focusable;
    uint32 handles;
    uint32 previewHandles;
    uint32 captures;
    // 부모가 stack일 때의 slot이다. maxSize 0은 제한 없음이다(UE SBoxPanel MaxSize와 같다).
    SlotRule rule;
    float weight;
    float minSize;
    float maxSize;
};

struct StepDesc {
    StringView id;
    StepKind kind;
    float x;
    float y;
    ParityButton button;
    // UE FKey 이름이다(키 단계만).
    StringView key;
    // focus 단계의 대상 마디다(NoIndex는 없음).
    uint16 node;
    uint8 user;
};

struct LayoutLine {
    uint16 node;
    float x;
    float y;
    float w;
    float h;
    float scale;
};

struct RecordLine {
    uint16 step;
    uint16 node;
    ParityEvent event;
    ParityPhase phase;
    ParityResult result;
};

// 단계 하나가 끝난 뒤 사용자 하나의 상태다. capture·focus는 마디 번호, NoIndex(없음),
// WindowIndex(창) 중 하나다.
struct UserLine {
    uint8 user;
    uint16 capture;
    uint16 focus;
    ParityFocusCause cause;
};

// 단계 하나가 끝난 뒤의 상태다. users는 사용자 수만큼의 줄이다.
struct StateLine {
    uint16 step;
    Span<const UserLine> users;
};

struct SceneDesc {
    StringView id;
    ParitySuite suite;
    float windowX;
    float windowY;
    float dpi;
    uint8 users;
    Span<const NodeDesc> nodes;
    Span<const StepDesc> steps;
    Span<const LayoutLine> layout;
    Span<const RecordLine> records;
    Span<const StateLine> states;
};

} // namespace rocks::ui::ue_parity
