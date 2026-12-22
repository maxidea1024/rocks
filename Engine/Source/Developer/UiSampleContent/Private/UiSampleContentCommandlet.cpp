#include <UiSampleContent/UiSampleContentCommandlet.h>

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetService.h>
#include <Core/AtomicFileWrite.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputContext.generated.h>
#include <Platform/File.h>
#include <ReflectionText/TextAssignments.h>
#include <UiSampleContent/SampleContentWriter.h>
#include <UiSampleContent/SandboxHud.h>
#include <UiSampleContent/SandboxInputSample.h>
#include <UiScreens/InputIconSet.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>

// ui-sample-content 구현이다(Docs/Design/UiToolkit/51-Ut5Completion/51.05-Ug1Design.ko.md 51.5절
// "Sandbox HUD", 51.07-Ug3Design.ko.md "UG3c 구현 세부" 8항 UG3c4b). 패키지 만들기·임포트·저장은
// 에셋 서비스가, 인수·잠금·휴지통·되돌리기·출력은 SampleContentWriter가 맡고 여기서는 에셋 표와
// 자료 짓기만 다룬다.
namespace rocks::commandlet_host {

namespace {

constexpr StringView UiSampleContentName = "ui-sample-content";

constexpr StringView UiSampleContentUsage =
    "usage: ui-sample-content [--project=<dir>] [--replace] [--wait=<seconds>]\n"
    "  Take the project write lock and write the Sandbox HUD sample assets with their\n"
    "  fixed AssetIds through the asset service: five icon textures under\n"
    "  /Game/Ui/Icons (drawn to PNG sources under Sources/Ui/Icons and imported), the\n"
    "  jump, pause and inventory input actions and the HUD input context under\n"
    "  /Game/Input, the keyboard and gamepad icon sets under /Game/Ui/Icons and the\n"
    "  HUD widget asset /Game/Ui/W_SandboxHud. Prints '<path> <AssetId>' per asset in\n"
    "  writing order.\n"
    "  If any of the paths has a package the command fails with DuplicatePath and\n"
    "  writes nothing; --replace moves the existing packages to\n"
    "  Saved/UiSampleContent/Trash (also while other packages reference them - the ids\n"
    "  stay the same), writes them again and deletes the trash files. If writing\n"
    "  fails the packages written so far are deleted and the originals are restored.\n"
    "  Aliases that point to the paths are removed by the move and are not restored.\n"
    "  A file with a fixed id at another path fails with DuplicateAssetId; move or\n"
    "  delete it first.\n";

// --replace가 원본을 옮기는 휴지통 폴더다(프로젝트 Saved 아래 — 같은 볼륨이어야 옮길 수 있다).
constexpr StringView UiSampleContentTrash = "/UiSampleContent/Trash";

// 아이콘 텍스처 설정이다(UE UI 텍스처 — UserInterface2D 압축, UI 그룹, mip 없음).
constexpr reflection_text::TextAssignment SandboxIconTextureSettings[] = {
    {reflection_text::AssignmentKind::Set, "compressionSettings", "EditorIcon", 0},
    {reflection_text::AssignmentKind::Set, "lodGroup", "UI", 0},
    {reflection_text::AssignmentKind::Set, "mipGenSettings", "NoMipmaps", 0}};
// 아이콘 텍스처 임포터 이름이다(TextureTools TextureImporterNames[Texture2D]).
constexpr StringView SandboxIconImporter = "texture";

// 아이콘 그림 하나를 PNG 원본으로 그려 쓰고 Texture2D로 임포트한다(저장까지 — 임포트가 연
// 패키지는 임포트가 닫는다). 실패하면 줄을 쓰고 1이다.
Result<int32> WriteIconImage(SampleContentWriter& writer,
                             const SampleContentAsset& asset) noexcept {
    const ui::SandboxIconImage& image = *static_cast<const ui::SandboxIconImage*>(asset.data);
    CommandletOutput& output = writer.Output();
    Allocator& allocator = writer.WorkAllocator();
    EditSession& session = writer.Session();
    Array<uint8> png(allocator);
    if (auto encoded = ui::EncodeSandboxIcon(allocator, image, png); !encoded) {
        if (encoded.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(encoded.Error());
        }

        return Fail(output, allocator, UiSampleContentName, 1, "{}: {}: failed to draw the icon",
                    ErrorCodeName(encoded.Error()), image.path);
    }

    String directory(allocator);
    auto joined = directory.TryAppend(session.layout.Root());
    if (joined) {
        joined = directory.TryAppend("/");
    }

    if (joined) {
        joined = directory.TryAppend(ui::SandboxIconSourceDirectory);
    }

    if (!joined) {
        return Result<int32>::Failure(joined.Error());
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    const platform::FileStatus made =
        platform::MakeDirectoryTree(files, directory.View().Data(), directory.ByteCount());
    if (!made) {
        return Fail(output, allocator, UiSampleContentName, 1,
                    "{}: the icon source directory {} could not be made (file code {}, native {})",
                    image.path, directory.View(), static_cast<uint32>(made.code), made.nativeError);
    }

    auto stored = WriteFileAtomically(files, allocator, directory.View(), image.sourceFile,
                                      Span<const uint8>(png.Data(), png.Size()));
    if (!stored) {
        if (stored.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(stored.Error());
        }

        return Fail(output, allocator, UiSampleContentName, 1,
                    "{}: {}: the icon source {}/{} could not be written",
                    ErrorCodeName(stored.Error()), image.path, directory.View(), image.sourceFile);
    }

    String source(allocator);
    auto named = source.TryAppend(directory.View());
    if (named) {
        named = source.TryAppend("/");
    }

    if (named) {
        named = source.TryAppend(image.sourceFile);
    }

    if (!named) {
        return Result<int32>::Failure(named.Error());
    }

    const AssetImportSourceInput sources[] = {{DefaultImportSourceRole, source.View()}};
    AssetImportResult result(allocator);
    AssetDiagnostic diagnostic;
    auto imported = session.service->Import(
        session.lock, image.path, sources, SandboxIconImporter, SandboxIconTextureSettings,
        session.diagnostics, result, &session.warnings, &diagnostic, AssetImportIds{image.id, {}});
    if (auto warned = writer.FlushWarnings(); !warned) {
        return warned;
    }

    if (!imported) {
        return WriteFailure(output, allocator, UiSampleContentName, image.path, session.diagnostics,
                            diagnostic, imported.Error());
    }

    return Result<int32>::Success(0);
}

// HUD 짓기 함수를 표의 data로 넘기는 칸이다.
struct HudBuild {
    SandboxHudBuildFunction build = nullptr;
};

// 액션 짓기 함수를 표의 data로 넘기는 칸이다.
struct ActionBuild {
    Result<void> (*build)(ObjectRegistry& objects, ObjectHandle asset) noexcept = nullptr;
};

constexpr ActionBuild JumpActionBuild{&ui::BuildSandboxJumpAction};
constexpr ActionBuild PauseActionBuild{&ui::BuildSandboxPauseAction};
constexpr ActionBuild InventoryActionBuild{&ui::BuildSandboxInventoryAction};

// 입력 액션 하나를 쓴다(data는 ActionBuild).
Result<int32> WriteAction(SampleContentWriter& writer, const SampleContentAsset& asset) noexcept {
    const ActionBuild& action = *static_cast<const ActionBuild*>(asset.data);
    return writer.WritePackage(
        asset, GeneratedType<input::InputAction>::Id(), "input action",
        [&](ObjectHandle object) noexcept { return action.build(writer.Objects(), object); });
}

// HUD 입력 context를 쓴다(이미 쓴 액션 셋을 잇는다).
Result<int32> WriteHudContext(SampleContentWriter& writer,
                              const SampleContentAsset& asset) noexcept {
    return writer.WritePackage(
        asset, GeneratedType<input::InputContext>::Id(), "input context",
        [&writer](ObjectHandle object) noexcept -> Result<void> {
            auto jump = writer.OpenAsset(ui::SandboxJumpActionAssetId);
            if (!jump) {
                return Result<void>::Failure(jump.Error());
            }

            auto pause = writer.OpenAsset(ui::SandboxPauseActionAssetId);
            if (!pause) {
                return Result<void>::Failure(pause.Error());
            }

            auto inventory = writer.OpenAsset(ui::SandboxInventoryActionAssetId);
            if (!inventory) {
                return Result<void>::Failure(inventory.Error());
            }

            return ui::BuildSandboxHudContext(writer.Objects(), object, jump.Value(), pause.Value(),
                                              inventory.Value());
        });
}

// 아이콘 자료 하나를 쓴다(data는 장치 — 그 장치의 그림을 연다, 이미 쓴 텍스처다).
constexpr ui::ScreenInputDevice KeyboardIconDevice = ui::ScreenInputDevice::KeyboardMouse;
constexpr ui::ScreenInputDevice GamepadIconDevice = ui::ScreenInputDevice::Gamepad;

Result<int32> WriteIconSet(SampleContentWriter& writer, const SampleContentAsset& asset) noexcept {
    const ui::ScreenInputDevice device = *static_cast<const ui::ScreenInputDevice*>(asset.data);
    return writer.WritePackage(
        asset, GeneratedType<ui::InputIconSet>::Id(), "icon set",
        [&writer, device](ObjectHandle object) noexcept -> Result<void> {
            const Span<const ui::SandboxIconImage> images = ui::SandboxIconImages();
            ObjectHandle handles[ui::SandboxIconImageCount] = {};
            for (usize index = 0; index < images.Size(); ++index) {
                if (images[index].device != device) {
                    continue;
                }

                auto image = writer.OpenAsset(images[index].id);
                if (!image) {
                    return Result<void>::Failure(image.Error());
                }

                handles[index] = image.Value();
            }

            return ui::BuildSandboxIconSet(
                writer.Objects(), object, device,
                Span<const ObjectHandle>(handles, ui::SandboxIconImageCount));
        });
}

// HUD Widget 에셋을 쓴다(data는 HudBuild).
Result<int32> WriteHud(SampleContentWriter& writer, const SampleContentAsset& asset) noexcept {
    const HudBuild& hud = *static_cast<const HudBuild*>(asset.data);
    return writer.WritePackage(
        asset, GeneratedType<ui::WidgetAsset>::Id(), "HUD",
        [&](ObjectHandle object) noexcept { return hud.build(writer.Objects(), object); });
}

// 생성 에셋 수다(그림, 액션 셋, context, 아이콘 자료 둘, HUD).
constexpr usize SampleAssetCount = ui::SandboxIconImageCount + 7;

// 쓰는 순서 표를 채운다(참조되는 것이 먼저).
void FillSampleAssets(SampleContentAsset (&out)[SampleAssetCount], const HudBuild& hud) noexcept {
    usize next = 0;
    for (const ui::SandboxIconImage& image : ui::SandboxIconImages()) {
        out[next++] = {image.path, image.id, &WriteIconImage, &image};
    }

    out[next++] = {ui::SandboxJumpActionPath, ui::SandboxJumpActionAssetId, &WriteAction,
                   &JumpActionBuild};
    out[next++] = {ui::SandboxPauseActionPath, ui::SandboxPauseActionAssetId, &WriteAction,
                   &PauseActionBuild};
    out[next++] = {ui::SandboxInventoryActionPath, ui::SandboxInventoryActionAssetId, &WriteAction,
                   &InventoryActionBuild};
    out[next++] = {ui::SandboxHudContextPath, ui::SandboxHudContextAssetId, &WriteHudContext};
    out[next++] = {ui::SandboxKeyboardIconsPath, ui::SandboxKeyboardIconsAssetId, &WriteIconSet,
                   &KeyboardIconDevice};
    out[next++] = {ui::SandboxGamepadIconsPath, ui::SandboxGamepadIconsAssetId, &WriteIconSet,
                   &GamepadIconDevice};
    out[next++] = {ui::SandboxHudPath, ui::SandboxHudAssetId, &WriteHud, &hud};
}

} // namespace

Result<int32> RunUiSampleContentCommand(void* context, Span<const StringView> args,
                                        CommandletOutput& output) noexcept {
    return RunUiSampleContentCommandWith(context, args, output, &ui::BuildSandboxHud);
}

Result<int32> RunUiSampleContentCommandWith(void* context, Span<const StringView> args,
                                            CommandletOutput& output,
                                            SandboxHudBuildFunction build) noexcept {
    if (build == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    const HudBuild hud{build};
    SampleContentAsset assets[SampleAssetCount];
    FillSampleAssets(assets, hud);
    return RunSampleContentCommand(
        {UiSampleContentName, UiSampleContentUsage, UiSampleContentTrash, assets}, context, args,
        output);
}

} // namespace rocks::commandlet_host
