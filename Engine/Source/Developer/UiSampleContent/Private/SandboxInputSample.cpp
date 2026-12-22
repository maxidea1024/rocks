#include <UiSampleContent/SandboxInputSample.h>

#include <Base/InitializerList.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputContext.generated.h>
#include <Localization/CodeTextId.h>
#include <Object/ObjectRegistry.h>
#include <RasterCodec/RasterEncode.h>
#include <UiRender/VectorImageRaster.h>
#include <UiScreens/InputIconSet.generated.h>

namespace rocks::ui {

namespace {

// 키 덮개 그림이다(어두운 바탕 + 밝은 테두리 + 기호 — UI flat 규칙, 그라데이션 없음).
constexpr StringView SandboxSpaceBarSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"64\" height=\"64\" viewBox=\"0 0 64 64\">"
    "<rect x=\"3\" y=\"14\" width=\"58\" height=\"36\" rx=\"9\" fill=\"#2B2F36\" stroke=\"#E6E8EB\""
    " stroke-width=\"3\"/>"
    "<path d=\"M17 27v9h30v-9\" fill=\"none\" stroke=\"#E6E8EB\" stroke-width=\"4\""
    " stroke-linecap=\"round\" stroke-linejoin=\"round\"/></svg>";
constexpr StringView SandboxEscapeSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"64\" height=\"64\" viewBox=\"0 0 64 64\">"
    "<rect x=\"8\" y=\"8\" width=\"48\" height=\"48\" rx=\"9\" fill=\"#2B2F36\" stroke=\"#E6E8EB\""
    " stroke-width=\"3\"/>"
    "<path d=\"M23 23l18 18M23 35v-12h12\" fill=\"none\" stroke=\"#E6E8EB\" stroke-width=\"4\""
    " stroke-linecap=\"round\" stroke-linejoin=\"round\"/></svg>";
// 패드 단추 네 개 마름모 중 하나를 채운 그림이다(South = 아래, East = 오른쪽).
constexpr StringView SandboxPadSouthSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"64\" height=\"64\" viewBox=\"0 0 64 64\">"
    "<g fill=\"none\" stroke=\"#8A9099\" stroke-width=\"3\">"
    "<circle cx=\"32\" cy=\"13\" r=\"8\"/><circle cx=\"13\" cy=\"32\" r=\"8\"/>"
    "<circle cx=\"51\" cy=\"32\" r=\"8\"/></g>"
    "<circle cx=\"32\" cy=\"51\" r=\"10\" fill=\"#E6E8EB\"/></svg>";
constexpr StringView SandboxPadEastSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"64\" height=\"64\" viewBox=\"0 0 64 64\">"
    "<g fill=\"none\" stroke=\"#8A9099\" stroke-width=\"3\">"
    "<circle cx=\"32\" cy=\"13\" r=\"8\"/><circle cx=\"13\" cy=\"32\" r=\"8\"/>"
    "<circle cx=\"32\" cy=\"51\" r=\"8\"/></g>"
    "<circle cx=\"51\" cy=\"32\" r=\"10\" fill=\"#E6E8EB\"/></svg>";

// 패드 Start(가운데 오른쪽 작은 단추)를 채운 그림이다 — 가로 막대 셋(메뉴 기호)을 얹는다.
constexpr StringView SandboxPadStartSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"64\" height=\"64\" viewBox=\"0 0 64 64\">"
    "<rect x=\"6\" y=\"16\" width=\"52\" height=\"32\" rx=\"16\" fill=\"#E6E8EB\"/>"
    "<path d=\"M22 25h20M22 32h20M22 39h20\" fill=\"none\" stroke=\"#2B2F36\" stroke-width=\"4\""
    " stroke-linecap=\"round\"/></svg>";

// inventory 견본 key다: 글자 I, Enter(꺾어 돌아오는 화살표), Tab(막대로 가는 화살표).
constexpr StringView SandboxKeyISvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"64\" height=\"64\" viewBox=\"0 0 64 64\">"
    "<rect x=\"8\" y=\"8\" width=\"48\" height=\"48\" rx=\"9\" fill=\"#2B2F36\" stroke=\"#E6E8EB\""
    " stroke-width=\"3\"/>"
    "<path d=\"M26 21h12M32 21v22M26 43h12\" fill=\"none\" stroke=\"#E6E8EB\" stroke-width=\"4\""
    " stroke-linecap=\"round\" stroke-linejoin=\"round\"/></svg>";
constexpr StringView SandboxEnterSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"64\" height=\"64\" viewBox=\"0 0 64 64\">"
    "<rect x=\"8\" y=\"8\" width=\"48\" height=\"48\" rx=\"9\" fill=\"#2B2F36\" stroke=\"#E6E8EB\""
    " stroke-width=\"3\"/>"
    "<path d=\"M43 21v13H22M29 27l-7 7 7 7\" fill=\"none\" stroke=\"#E6E8EB\" stroke-width=\"4\""
    " stroke-linecap=\"round\" stroke-linejoin=\"round\"/></svg>";
constexpr StringView SandboxTabSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"64\" height=\"64\" viewBox=\"0 0 64 64\">"
    "<rect x=\"8\" y=\"8\" width=\"48\" height=\"48\" rx=\"9\" fill=\"#2B2F36\" stroke=\"#E6E8EB\""
    " stroke-width=\"3\"/>"
    "<path d=\"M19 32h21M33 25l7 7-7 7M46 23v18\" fill=\"none\" stroke=\"#E6E8EB\" "
    "stroke-width=\"4\""
    " stroke-linecap=\"round\" stroke-linejoin=\"round\"/></svg>";
// 패드 View(가운데 왼쪽 작은 단추 — 겹친 두 창)와 왼쪽 어깨 단추(글자 L)다.
constexpr StringView SandboxPadViewSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"64\" height=\"64\" viewBox=\"0 0 64 64\">"
    "<rect x=\"6\" y=\"16\" width=\"52\" height=\"32\" rx=\"16\" fill=\"#E6E8EB\"/>"
    "<g fill=\"none\" stroke=\"#2B2F36\" stroke-width=\"3\">"
    "<rect x=\"22\" y=\"23\" width=\"14\" height=\"11\" rx=\"2\"/>"
    "<path d=\"M40 29a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H30a2 2 0 0 1-2-2v-1\"/></g></svg>";
constexpr StringView SandboxPadLeftShoulderSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"64\" height=\"64\" viewBox=\"0 0 64 64\">"
    "<path d=\"M6 42V36C6 25 14 18 25 18h29a4 4 0 0 1 4 4v20a4 4 0 0 1-4 4H10a4 4 0 0 1-4-4z\""
    " fill=\"#E6E8EB\"/>"
    "<path d=\"M28 25v14h10\" fill=\"none\" stroke=\"#2B2F36\" stroke-width=\"4\""
    " stroke-linecap=\"round\" stroke-linejoin=\"round\"/></svg>";

// 그림 id의 앞 절반이다(뒤 절반이 번호).
constexpr uint64 SandboxIconIdHigh = 0x53414e4449434f4eull;

constexpr SandboxIconImage SandboxIconTable[SandboxIconImageCount] = {
    {"/Game/Ui/Icons/T_KeySpaceBar", AssetId{Guid{SandboxIconIdHigh, 1}}, "KeySpaceBar.png",
     ScreenInputDevice::KeyboardMouse, "SpaceBar", SandboxSpaceBarSvg},
    {"/Game/Ui/Icons/T_KeyEscape", AssetId{Guid{SandboxIconIdHigh, 2}}, "KeyEscape.png",
     ScreenInputDevice::KeyboardMouse, "Escape", SandboxEscapeSvg},
    {"/Game/Ui/Icons/T_PadSouth", AssetId{Guid{SandboxIconIdHigh, 3}}, "PadSouth.png",
     ScreenInputDevice::Gamepad, "Gamepad_FaceButton_Bottom", SandboxPadSouthSvg},
    {"/Game/Ui/Icons/T_PadEast", AssetId{Guid{SandboxIconIdHigh, 4}}, "PadEast.png",
     ScreenInputDevice::Gamepad, "Gamepad_FaceButton_Right", SandboxPadEastSvg},
    {"/Game/Ui/Icons/T_PadStart", AssetId{Guid{SandboxIconIdHigh, 5}}, "PadStart.png",
     ScreenInputDevice::Gamepad, SandboxPauseKey, SandboxPadStartSvg},
    {"/Game/Ui/Icons/T_KeyI", AssetId{Guid{SandboxIconIdHigh, 6}}, "KeyI.png",
     ScreenInputDevice::KeyboardMouse, "I", SandboxKeyISvg},
    {"/Game/Ui/Icons/T_KeyEnter", AssetId{Guid{SandboxIconIdHigh, 7}}, "KeyEnter.png",
     ScreenInputDevice::KeyboardMouse, "Enter", SandboxEnterSvg},
    {"/Game/Ui/Icons/T_KeyTab", AssetId{Guid{SandboxIconIdHigh, 8}}, "KeyTab.png",
     ScreenInputDevice::KeyboardMouse, "Tab", SandboxTabSvg},
    {"/Game/Ui/Icons/T_PadView", AssetId{Guid{SandboxIconIdHigh, 9}}, "PadView.png",
     ScreenInputDevice::Gamepad, "Gamepad_Special_Left", SandboxPadViewSvg},
    {"/Game/Ui/Icons/T_PadLeftShoulder", AssetId{Guid{SandboxIconIdHigh, 10}},
     "PadLeftShoulder.png", ScreenInputDevice::Gamepad, "Gamepad_LeftShoulder",
     SandboxPadLeftShoulderSvg}};

} // namespace

Span<const SandboxIconImage> SandboxIconImages() noexcept {
    return Span<const SandboxIconImage>(SandboxIconTable, SandboxIconImageCount);
}

Result<void> EncodeSandboxIcon(Allocator& allocator, const SandboxIconImage& image,
                               Array<uint8>& png) noexcept {
    raster::RasterImage raster(allocator);
    raster.format = raster::PixelFormat::RGBA8;
    raster.width = SandboxIconPixels;
    raster.height = SandboxIconPixels;
    const Span<const uint8> svg(reinterpret_cast<const uint8*>(image.svg.Data()),
                                image.svg.ByteCount());
    if (auto drawn = RasterizeVectorImage(allocator, svg, SandboxIconPixels, raster.pixels);
        !drawn) {
        return drawn;
    }

    return raster::EncodePng(raster, allocator, png);
}

// asset(InputAction)에 Boolean 값과 고정 id 문구 description을 준다.
Result<void> BuildSandboxAction(ObjectRegistry& objects, ObjectHandle asset, Guid textId,
                                StringView displayName) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrow = objects.ResolveForWrite<input::InputAction>(access, asset);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto name = Text::Localized(textId, CodeTextSourceRevision(displayName), displayName);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    input::InputAction& action = *borrow.Value().Get().Value();
    action.settings.description = Move(name.Value());
    action.settings.valueType = input::InputValueType::Boolean;
    return Result<void>::Success();
}

Result<void> BuildSandboxJumpAction(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    return BuildSandboxAction(objects, asset, SandboxJumpTextId, SandboxJumpDisplayName);
}

Result<void> BuildSandboxPauseAction(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    return BuildSandboxAction(objects, asset, SandboxPauseTextId, SandboxPauseDisplayName);
}

Result<void> BuildSandboxInventoryAction(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    return BuildSandboxAction(objects, asset, SandboxInventoryTextId, SandboxInventoryDisplayName);
}

Result<void> BuildSandboxHudContext(ObjectRegistry& objects, ObjectHandle context,
                                    ObjectHandle jump, ObjectHandle pause,
                                    ObjectHandle inventory) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrow = objects.ResolveForWrite<input::InputContext>(access, context);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    input::InputContext& owner = *borrow.Value().Get().Value();
    for (const ObjectHandle action : {jump, pause, inventory}) {
        if (auto linked = objects.AddReference(access, context, owner.actions, action); !linked) {
            return linked;
        }
    }

    Allocator& allocator = objects.ObjectAllocator();
    const auto bind = [&](Guid action, StringView key) noexcept -> Result<void> {
        input::InputBinding binding(allocator);
        binding.action = action;
        if (auto assigned = binding.key.TryAssign(key); !assigned) {
            return assigned;
        }

        return owner.data.bindings.TryPushBack(Move(binding));
    };
    for (const StringView key : SandboxJumpKeys) {
        if (auto added = bind(SandboxJumpActionAssetId.value, key); !added) {
            return added;
        }
    }

    if (auto added = bind(SandboxPauseActionAssetId.value, SandboxPauseKey); !added) {
        return added;
    }

    for (const StringView key : SandboxInventoryKeys) {
        if (auto added = bind(SandboxInventoryActionAssetId.value, key); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> BuildSandboxIconSet(ObjectRegistry& objects, ObjectHandle set,
                                 ScreenInputDevice device,
                                 Span<const ObjectHandle> images) noexcept {
    if (images.Size() != SandboxIconImageCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrow = objects.ResolveForWrite<InputIconSet>(access, set);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    InputIconSet& icons = *borrow.Value().Get().Value();
    icons.device = device;
    if (device == ScreenInputDevice::Gamepad) {
        if (auto named = icons.gamepadName.TryAssign(SandboxGamepadName); !named) {
            return named;
        }
    }

    for (usize index = 0; index < SandboxIconImageCount; ++index) {
        const SandboxIconImage& image = SandboxIconTable[index];
        if (image.device != device) {
            continue;
        }

        if (images[index].IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto added = objects.AddElement(access, set, icons.keyIcons);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        InputKeyIcon& entry = icons.keyIcons[added.Value()];
        entry.icon.imageSize = Vec2{SandboxIconDrawSize, SandboxIconDrawSize};
        if (auto keyed = entry.key.TryAssign(image.key); !keyed) {
            return keyed;
        }

        if (auto linked = objects.SetElementReference(access, set, icons.keyIcons, added.Value(),
                                                      entry.icon.image, images[index]);
            !linked) {
            return linked;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
