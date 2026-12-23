#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <UiScreens/ScreenInputDevice.h>

namespace rocks {

class ObjectRegistry;

} // namespace rocks

// Sandbox HUD 동작 표시줄 견본의 입력·아이콘 에셋이다(Docs/Design/UiToolkit/51-Ut5Completion/
// 51.07-Ug3Design.ko.md "UG3c 구현 세부" 8항 UG3c4b, 51.10-Ug6Design.ko.md UG6a 2항).
// ui-sample-content가 HUD와 함께 만든다: 아이콘 그림 열(SVG → PNG 원본 → Texture2D), 점프·일시
// 정지·inventory 입력 액션, HUD 입력 context, 아이콘 자료 둘(키보드·패드). 모두 고정 id라 다시
// 만들어도 참조가 이어진다.
namespace rocks::ui {

// 아이콘 그림 하나다: Texture2D 경로·고정 id, 원본 PNG 파일 이름(`<프로젝트>/Sources/Ui/Icons/`
// 아래), 장치, 그 그림이 보이는 key(UE key 이름), SVG 원문.
struct SandboxIconImage {
    StringView path;
    AssetId id;
    StringView sourceFile;
    ScreenInputDevice device = ScreenInputDevice::KeyboardMouse;
    StringView key;
    StringView svg;
};

// 아이콘 그림 수와 PNG 한 변(px)이다.
inline constexpr usize SandboxIconImageCount = 10;
inline constexpr uint32 SandboxIconPixels = 64;
// 아이콘 자료가 그림에 주는 그리기 크기(UI 단위)다.
inline constexpr float SandboxIconDrawSize = 32;
// PNG 원본 디렉터리다(프로젝트 루트 기준).
inline constexpr StringView SandboxIconSourceDirectory = "Sources/Ui/Icons";

// 점프 입력 액션과 HUD 입력 context다.
inline constexpr StringView SandboxJumpActionPath = "/Game/Input/IA_SandboxJump";
inline constexpr AssetId SandboxJumpActionAssetId{Guid{0x53414e44494e5054ull, 1}};
inline constexpr StringView SandboxHudContextPath = "/Game/Input/IC_SandboxHud";
inline constexpr AssetId SandboxHudContextAssetId{Guid{0x53414e44494e5054ull, 2}};
// 점프 액션 표시 이름이다(에셋 문구 — 고정 Text id).
inline constexpr StringView SandboxJumpDisplayName = "Jump";
inline constexpr Guid SandboxJumpTextId{0x53414e4454455854ull, 1};
// 점프 바인딩 key다(키보드·패드 — 아이콘 그림의 key와 같다).
inline constexpr StringView SandboxJumpKeys[] = {"SpaceBar", "Gamepad_FaceButton_Bottom"};
// 일시 정지 입력 액션이다(UG6a — 패드 Start만 묶는다, 키보드 메뉴 열기는 없다).
inline constexpr StringView SandboxPauseActionPath = "/Game/Input/IA_SandboxPause";
inline constexpr AssetId SandboxPauseActionAssetId{Guid{0x53414e44494e5054ull, 3}};
inline constexpr StringView SandboxPauseDisplayName = "Pause";
inline constexpr Guid SandboxPauseTextId{0x53414e4454455854ull, 2};
inline constexpr StringView SandboxPauseKey = "Gamepad_Special_Right";
// inventory 견본을 여는 입력 액션이다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.07-Uh3Design.ko.md 53.7.5절 6항 c — 패드 View 단추와 키보드 I).
inline constexpr StringView SandboxInventoryActionPath = "/Game/Input/IA_SandboxInventory";
inline constexpr AssetId SandboxInventoryActionAssetId{Guid{0x53414e44494e5054ull, 4}};
inline constexpr StringView SandboxInventoryDisplayName = "Inventory";
inline constexpr Guid SandboxInventoryTextId{0x53414e4454455854ull, 3};
inline constexpr StringView SandboxInventoryKeys[] = {"Gamepad_Special_Left", "I"};

// 아이콘 자료다(키보드, 패드 — 패드 이름은 InputIconSettings::GenericGamepad).
inline constexpr StringView SandboxKeyboardIconsPath = "/Game/Ui/Icons/IIS_Keyboard";
inline constexpr AssetId SandboxKeyboardIconsAssetId{Guid{0x53414e4449495353ull, 1}};
inline constexpr StringView SandboxGamepadIconsPath = "/Game/Ui/Icons/IIS_Gamepad";
inline constexpr AssetId SandboxGamepadIconsAssetId{Guid{0x53414e4449495353ull, 2}};
inline constexpr StringView SandboxGamepadName = "Generic";

// 아이콘 그림 표다(뒤 다섯은 inventory 견본의 key다. SandboxIconImageCount개 — 키보드
// SpaceBar·Escape, 패드 South·East·Start 순서).
ROCKS_UISAMPLECONTENT_API Span<const SandboxIconImage> SandboxIconImages() noexcept;

// image의 SVG를 SandboxIconPixels 정사각 RGBA로 그려 PNG byte를 png 끝에 쓴다. 오류: rasterize·
// 부호화 오류(RasterizeVectorImage·EncodePng), 할당 실패.
ROCKS_UISAMPLECONTENT_API Result<void>
EncodeSandboxIcon(Allocator& allocator, const SandboxIconImage& image, Array<uint8>& png) noexcept;

// asset(InputAction)을 점프 액션으로 채운다(description = SandboxJumpDisplayName, Boolean). 오류:
// Resolve·Text 만들기 오류.
ROCKS_UISAMPLECONTENT_API Result<void> BuildSandboxJumpAction(ObjectRegistry& objects,
                                                              ObjectHandle asset) noexcept;

// asset(InputAction)을 일시 정지 액션으로 채운다(description = SandboxPauseDisplayName, Boolean).
// 오류: Resolve·Text 만들기 오류.
ROCKS_UISAMPLECONTENT_API Result<void> BuildSandboxPauseAction(ObjectRegistry& objects,
                                                               ObjectHandle asset) noexcept;

// asset(InputAction)을 inventory 열기 액션으로 채운다(description = SandboxInventoryDisplayName,
// Boolean). 오류: Resolve·Text 만들기 오류.
ROCKS_UISAMPLECONTENT_API Result<void> BuildSandboxInventoryAction(ObjectRegistry& objects,
                                                                   ObjectHandle asset) noexcept;

// context(InputContext)의 actions에 jump·pause·inventory(액션 에셋)를 잇고 SandboxJumpKeys·
// SandboxPauseKey·SandboxInventoryKeys 바인딩을 이 순서로 더한다. 바인딩의 액션 id는 액션의 실효
// id(에셋 id의 값)다. 오류: Resolve·참조·할당 오류.
ROCKS_UISAMPLECONTENT_API Result<void> BuildSandboxHudContext(ObjectRegistry& objects,
                                                              ObjectHandle context,
                                                              ObjectHandle jump, ObjectHandle pause,
                                                              ObjectHandle inventory) noexcept;

// set(InputIconSet)을 device의 아이콘 자료로 채운다: 패드면 패드 이름 SandboxGamepadName, 항목은
// SandboxIconImages() 중 그 장치의 것(key → images의 같은 번호 그림, 크기 SandboxIconDrawSize).
// images는 SandboxIconImages()와 같은 순서·수의 Texture2D handle이다(다른 장치 칸은 비어도 된다).
// 오류: images 수가 다름·쓸 칸이 빔 InvalidArgument, Resolve·참조·할당 오류.
ROCKS_UISAMPLECONTENT_API Result<void>
BuildSandboxIconSet(ObjectRegistry& objects, ObjectHandle set, ScreenInputDevice device,
                    Span<const ObjectHandle> images) noexcept;

} // namespace rocks::ui
