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

// 전처리기 단계가 붙인 입력 전처리기를 뜻하는 기록 줄 마디 번호다(47.3절 — 예약 이름 preprocessor).
inline constexpr uint16 PreprocessorIndex = 0xFFFD;

enum class ParitySuite : uint8 {
    Layout,
    Routing,
    Focus
};

enum class NodeType : uint8 {
    Probe,
    Box,
    VStack,
    HStack,
    Overlay,
    Canvas,
    Grid,
    Wrap,
    VWrap,
    Fit,
    Scale,
    // UE SMenuAnchor 같은 창 메뉴 ↔ MenuAnchor다(47.3.4절). 자식은 내용·메뉴 내용 둘이다.
    Menu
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
    Focus,
    SetDpi,
    Preprocessor,
    SetVisibility,
    SetEnabled,
    Frame,
    OpenMenu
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
    FocusLost
};

enum class ParityPhase : uint8 {
    Preview,
    Bubble,
    Direct
};

// 경계 규칙이다(UE EUINavigationRule·Rocks NavigationRule 순서 — 47.3.5절).
enum class ParityNavRule : uint8 {
    Escape,
    Stop,
    Wrap,
    Explicit,
    Custom,
    CustomBoundary
};

// Navigation 줄의 결과는 돌려준 규칙 이름(Escape…CustomBoundary)이고, 다른 줄은
// Handled·Unhandled·None이다.
enum class ParityResult : uint8 {
    Handled,
    Unhandled,
    None,
    Escape,
    Stop,
    Wrap,
    Explicit,
    Custom,
    CustomBoundary
};

// 방향 수다(UE EUINavigation 앞 여섯·Rocks FocusDirection — 생성기 NavigationDirections와 같은
// 순서).
inline constexpr usize ParityNavDirections = 6;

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

enum class ParityVisibility : uint8 {
    Visible,
    Collapsed,
    Hidden,
    HitTestInvisible,
    SelfHitTestInvisible
};

// 정렬이다(47.3.1절 — UE Left·Top은 Start, Right·Bottom은 End).
enum class ParityAlign : uint8 {
    Fill,
    Start,
    Center,
    End
};

enum class ParityFlow : uint8 {
    Inherit,
    LeftToRight,
    RightToLeft
};

// UE EStretch 이름이다(ScaleBySafeZone은 생성기가 받지 않는다 — 47.3.1절).
enum class ParityStretch : uint8 {
    None,
    Fill,
    ScaleToFit,
    ScaleToFitX,
    ScaleToFitY,
    ScaleToFill,
    UserSpecified,
    UserSpecifiedWithClipping
};

enum class ParityStretchDirection : uint8 {
    Both,
    DownOnly,
    UpOnly
};

// 지정 없음을 뜻하는 크기다(UE FOptionalSize 미설정).
inline constexpr float NoSize = -1.0f;

// Grid 채움 비중을 줄 수 있는 칸 수다(생성기 UeUiParitySchema.MaxGridTracks와 같다).
inline constexpr usize MaxGridTracks = 8;

struct ParityVec2 {
    float x = 0;
    float y = 0;
};

// 왼쪽·위·오른쪽·아래다(UE FMargin 순서).
struct ParityMargin {
    float left = 0;
    float top = 0;
    float right = 0;
    float bottom = 0;
};

// 마디 종류별 속성이다(47.3.1절 표 — 멤버 순서는 생성기 UeUiParitySchema 표 순서와 같다).
struct ProbeProps {
    ParityVec2 size{};
    bool focusable = false;
    uint32 handles = 0;
    uint32 previewHandles = 0;
    uint32 captures = 0;
    uint32 releases = 0;
    // 거짓이면 처리하지 않는 KeyDown을 navigation으로 바꾸지 않는다(47.3.5절).
    bool keyNavigation = true;
    // 방향마다의 경계 규칙과 대상 마디 id다(Explicit·Custom·CustomBoundary만 대상이 있다).
    ParityNavRule navigationRule[ParityNavDirections]{};
    StringView navigationTarget[ParityNavDirections]{};
};

struct BoxProps {
    float width = NoSize;
    float height = NoSize;
    float minWidth = NoSize;
    float minHeight = NoSize;
    float maxWidth = NoSize;
    float maxHeight = NoSize;
    float minAspect = NoSize;
    float maxAspect = NoSize;
    ParityMargin padding{};
    ParityAlign hAlign = ParityAlign::Fill;
    ParityAlign vAlign = ParityAlign::Fill;
};

struct StackProps {
    ParityFlow flow = ParityFlow::Inherit;
};

// UE SWrapBox 속성이다. lineAlign은 줄 정렬(UE HAlign)이다.
struct WrapProps {
    float preferredSize = 100;
    ParityVec2 innerPadding{};
    bool useAllottedSize = false;
    ParityAlign lineAlign = ParityAlign::Start;
};

// UE SScaleBox 속성이다.
struct FitProps {
    ParityStretch stretch = ParityStretch::None;
    ParityStretchDirection direction = ParityStretchDirection::Both;
    float userScale = 1;
    ParityAlign hAlign = ParityAlign::Center;
    ParityAlign vAlign = ParityAlign::Center;
    bool ignoreInheritedScale = false;
};

struct ScaleProps {
    float scale = 1;
};

// 칸마다의 채움 비중이다. 0은 지정 없음과 같다(UE는 0인 칸을 측정 크기로 쓴다 — 47.3.1절).
struct GridProps {
    float columnFill[MaxGridTracks]{};
    float rowFill[MaxGridTracks]{};
};

// 부모 종류별 slot이다. stack은 rule…maxSize와 padding…vAlign, Overlay는 padding…zOrder, Canvas는
// anchors…canvasZOrder, Grid는 column…nudge와 padding…vAlign, Wrap은 forceNewLine…vAlign을 쓴다.
// maxSize 0은 제한 없음이다(UE SBoxPanel MaxSize와 같다). 기본값은 UE slot 기본값이다(생성기가 늘
// 채운다).
struct SlotDesc {
    SlotRule rule = SlotRule::Auto;
    float weight = 1;
    float shrink = 1;
    float minSize = 0;
    float maxSize = 0;
    // Canvas anchor다. left·top이 최소, right·bottom이 최대다(UE FAnchors).
    ParityMargin anchors{};
    ParityMargin offset{0, 0, 1, 1};
    ParityVec2 alignment{0.5f, 0.5f};
    bool autoSize = false;
    // UE SConstraintCanvas ZOrder는 float이다(Overlay zOrder와 다르다).
    float canvasZOrder = 0;
    int32 column = 0;
    int32 row = 0;
    int32 columnSpan = 1;
    int32 rowSpan = 1;
    int32 layer = 0;
    ParityVec2 nudge{};
    bool forceNewLine = false;
    bool fillEmptySpace = false;
    // 지정 없음은 NoSize다(UE TOptional).
    float fillLineWhenSizeLessThan = NoSize;
    ParityMargin padding{};
    ParityAlign hAlign = ParityAlign::Fill;
    ParityAlign vAlign = ParityAlign::Fill;
    bool hasZOrder = false;
    int32 zOrder = 0;
};

// 장면 마디 하나다. 마디는 앞 순회 순서로 놓이고 parent는 부모 마디 번호다. 자기 종류의
// 속성 묶음과(부모에 slot 표가 있으면) slot만 뜻이 있다.
struct NodeDesc {
    StringView id;
    NodeType type = NodeType::Probe;
    uint16 parent = NoIndex;
    ParityVisibility visibility = ParityVisibility::Visible;
    // UE SWidget::SetEnabled·Element::SetEnabled다(47.3.3절).
    bool enabled = true;
    ProbeProps probe{};
    BoxProps box{};
    StackProps stack{};
    GridProps grid{};
    WrapProps wrap{};
    FitProps fit{};
    ScaleProps scale{};
    SlotDesc slot{};
};

struct StepDesc {
    StringView id;
    StepKind kind;
    float x;
    float y;
    ParityButton button;
    // UE FKey 이름이다(키 단계만).
    StringView key;
    // focus·setVisibility·setEnabled·openMenu 단계의 대상 마디다(NoIndex는 없음).
    uint16 node;
    uint8 user;
    // setDpi 단계의 새 창 DPI다.
    float dpi;
    // preprocessor 단계의 전처리기가 처리할 사건(EventBit 합)이다.
    uint32 handles;
    // setVisibility·setEnabled 단계의 새 값이다.
    ParityVisibility visibility;
    bool enabled;
    // openMenu 단계가 메뉴에 초점을 넣는지다(UE SetIsOpen의 bFocusMenu).
    bool focus;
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
    // 열린 Menu 마디다(없으면 NoIndex — 47.3절).
    uint16 menu;
};

struct SceneDesc {
    StringView id;
    ParitySuite suite;
    float windowX;
    float windowY;
    float dpi;
    // 앱 배율이다(UE SetApplicationScale). Rocks 루트 배율은 dpi × appScale이다(47.3절).
    float appScale;
    uint8 users;
    Span<const NodeDesc> nodes;
    Span<const StepDesc> steps;
    // 줄이 없는 마디(접힘 — 47.3절)는 빠져 있다.
    Span<const LayoutLine> layout;
    Span<const RecordLine> records;
    Span<const StateLine> states;
};

} // namespace rocks::ui::ue_parity
