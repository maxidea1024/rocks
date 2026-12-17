#include <UiSampleContent/UiSampleContentCommandlet.h>

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Text/StringBuilder.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputContext.generated.h>
#include <Platform/File.h>
#include <ReflectionText/TextAssignments.h>
#include <UiSampleContent/SandboxHud.h>
#include <UiSampleContent/SandboxInputSample.h>
#include <UiScreens/InputIconSet.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>

// ui-sample-content 구현이다(Docs/Design/UiToolkit/51-Ut5Completion/51.05-Ug1Design.ko.md 51.5절
// "Sandbox HUD", 51.07-Ug3Design.ko.md "UG3c 구현 세부" 8항 UG3c4b). 패키지 만들기·임포트·저장은
// 에셋 서비스가 맡고 여기서는 인수·잠금·트리와 자료 짓기·휴지통과 되돌리기·출력만 다룬다.
namespace rocks::commandlet_host {

namespace {

constexpr StringView UiSampleContentName = "ui-sample-content";

constexpr StringView UiSampleContentUsage =
    "usage: ui-sample-content [--project=<dir>] [--replace] [--wait=<seconds>]\n"
    "  Take the project write lock and write the Sandbox HUD sample assets with their\n"
    "  fixed AssetIds through the asset service: five icon textures under\n"
    "  /Game/Ui/Icons (drawn to PNG sources under Sources/Ui/Icons and imported), the\n"
    "  jump and pause input actions and the HUD input context under /Game/Input, the\n"
    "  keyboard\n"
    "  and gamepad icon sets under /Game/Ui/Icons and the HUD widget asset\n"
    "  /Game/Ui/W_SandboxHud. Prints '<path> <AssetId>' per asset in writing order.\n"
    "  If any of the paths has a package the command fails with DuplicatePath and\n"
    "  writes nothing; --replace moves the existing packages to\n"
    "  Saved/UiSampleContent/Trash (also while other packages reference them - the ids\n"
    "  stay the same), writes them again and deletes the trash files. If writing\n"
    "  fails the packages written so far are deleted and the originals are restored.\n"
    "  Aliases that point to the paths are removed by the move and are not restored.\n"
    "  A file with a fixed id at another path fails with DuplicateAssetId; move or\n"
    "  delete it first.\n";

// --replace가 원본을 옮기는 휴지통 디렉터리다(프로젝트 Saved 아래 — 같은 볼륨이어야 옮길 수 있다).
constexpr StringView UiSampleContentTrash = "/UiSampleContent/Trash";

// 아이콘 텍스처 설정이다(UE UI 텍스처 — UserInterface2D 압축, UI 그룹, mip 없음).
constexpr reflection_text::TextAssignment SandboxIconTextureSettings[] = {
    {reflection_text::AssignmentKind::Set, "compressionSettings", "EditorIcon", 0},
    {reflection_text::AssignmentKind::Set, "lodGroup", "UI", 0},
    {reflection_text::AssignmentKind::Set, "mipGenSettings", "NoMipmaps", 0}};
// 아이콘 텍스처 임포터 이름이다(TextureTools TextureImporterNames[Texture2D]).
constexpr StringView SandboxIconImporter = "texture";

// ui-sample-content 인수다.
struct UiSampleContentArgs {
    StringView project;
    StringView wait;
    bool replace = false;
    bool help = false;
};

// 생성 에셋 종류다(쓰는 순서 — 참조되는 것이 먼저).
enum class SampleAssetKind : uint8 {
    IconImage,
    JumpAction,
    PauseAction,
    HudContext,
    KeyboardIcons,
    GamepadIcons,
    Hud,
};

// 생성 에셋 하나다. image는 IconImage의 SandboxIconImages() 번호다.
struct SampleAsset {
    StringView path;
    AssetId id;
    SampleAssetKind kind = SampleAssetKind::Hud;
    usize image = 0;
};

// 생성 에셋 수다(그림, 액션 둘, context, 아이콘 자료 둘, HUD).
constexpr usize SampleAssetCount = ui::SandboxIconImageCount + 6;

// 휴지통으로 옮긴 원본 하나다.
struct TrashedPackage {
    explicit TrashedPackage(Allocator& allocator) noexcept : file(allocator) {
    }

    TrashedPackage(TrashedPackage&&) noexcept = default;
    TrashedPackage& operator=(TrashedPackage&&) noexcept = default;

    usize asset = 0;
    String file;
    usize aliases = 0;
};

// 한 실행의 상태다: 쓰는 순서 표, 앞에서부터 저장한 수, 휴지통으로 옮긴 원본.
struct SampleRunState {
    explicit SampleRunState(Allocator& allocator) noexcept : trashed(allocator) {
    }

    SampleAsset assets[SampleAssetCount];
    usize written = 0;
    Array<TrashedPackage> trashed;
};

// 쓰는 순서 표를 채운다.
void FillSampleAssets(SampleAsset (&out)[SampleAssetCount]) noexcept {
    const Span<const ui::SandboxIconImage> images = ui::SandboxIconImages();
    usize next = 0;
    for (usize index = 0; index < images.Size(); ++index) {
        out[next++] = {images[index].path, images[index].id, SampleAssetKind::IconImage, index};
    }

    out[next++] = {ui::SandboxJumpActionPath, ui::SandboxJumpActionAssetId,
                   SampleAssetKind::JumpAction};
    out[next++] = {ui::SandboxPauseActionPath, ui::SandboxPauseActionAssetId,
                   SampleAssetKind::PauseAction};
    out[next++] = {ui::SandboxHudContextPath, ui::SandboxHudContextAssetId,
                   SampleAssetKind::HudContext};
    out[next++] = {ui::SandboxKeyboardIconsPath, ui::SandboxKeyboardIconsAssetId,
                   SampleAssetKind::KeyboardIcons};
    out[next++] = {ui::SandboxGamepadIconsPath, ui::SandboxGamepadIconsAssetId,
                   SampleAssetKind::GamepadIcons};
    out[next++] = {ui::SandboxHudPath, ui::SandboxHudAssetId, SampleAssetKind::Hud};
}

// 인수를 읽는다(사용법 위반은 false — 모르는 인수·같은 옵션 둘·잘못된 --wait=).
bool ParseUiSampleContent(Span<const StringView> args, UiSampleContentArgs& out) noexcept {
    if (args.Size() == 1 && args[0] == "--help") {
        out.help = true;
        return true;
    }

    bool projectSeen = false;
    bool waitSeen = false;
    for (StringView argument : args) {
        if (argument == "--replace") {
            if (out.replace) {
                return false;
            }

            out.replace = true;
            continue;
        }

        struct Option {
            StringView prefix;
            StringView* slot;
            bool* seen;
        };

        const Option options[] = {{"--project=", &out.project, &projectSeen},
                                  {"--wait=", &out.wait, &waitSeen}};
        bool matched = false;
        for (const Option& option : options) {
            if (!argument.StartsWith(option.prefix, StringComparison::CaseSensitive)) {
                continue;
            }

            const StringView value(argument.Data() + option.prefix.ByteCount(),
                                   argument.ByteCount() - option.prefix.ByteCount());
            if (*option.seen || value.IsEmpty()) {
                return false;
            }

            *option.slot = value;
            *option.seen = true;
            matched = true;
            break;
        }

        if (!matched) {
            return false;
        }
    }

    uint32 milliseconds = 0;
    return out.wait.IsEmpty() || ParseWaitMilliseconds(out.wait, milliseconds);
}

// 경로에 패키지가 있는지다(경로 읽기·색인 조회 실패는 그 오류).
Result<bool> HasPackage(Allocator& allocator, EditSession& session, StringView path) noexcept {
    auto parsed = ParseLogicalPath(allocator, path);
    if (!parsed) {
        return Result<bool>::Failure(parsed.Error());
    }

    // 같은 경로 둘(AlreadyExists)도 있는 것이다(옮기기·만들기가 그 진단을 낸다).
    auto found = session.service->Index().FindByPath(parsed.Value());
    if (!found && found.Error() != ErrorCode::NotFound &&
        found.Error() != ErrorCode::AlreadyExists) {
        return Result<bool>::Failure(found.Error());
    }

    return Result<bool>::Success(found || found.Error() == ErrorCode::AlreadyExists);
}

// --replace가 아닐 때: 생성 경로 중 하나라도 패키지가 있으면 첫 경로로 DuplicatePath 줄을 쓰고
// false다(아무것도 쓰지 않는다).
bool CheckPathsFree(CommandletOutput& output, Allocator& allocator, EditSession& session,
                    const SampleRunState& state, Result<int32>& failure) noexcept {
    for (const SampleAsset& asset : state.assets) {
        auto exists = HasPackage(allocator, session, asset.path);
        if (!exists) {
            failure = Result<int32>::Failure(exists.Error());
            return false;
        }

        if (exists.Value()) {
            failure =
                Fail(output, allocator, UiSampleContentName, 1,
                     "DuplicatePath: {}: a package exists at the path (use --replace)", asset.path);
            return false;
        }
    }

    return true;
}

// --replace: asset 경로에 패키지가 있으면 휴지통으로 옮겨 state.trashed에 더한다(없으면 그대로
// 성공). 참조자가 있어도 옮긴다(force) — 같은 고정 id로 다시 쓰므로 참조가 그대로 이어진다. 이
// 경로를 가리키는 별칭은 지워진다(경고 줄은 여기서 쓴다). 실패하면 줄을 쓰고 failure에 종료 코드를
// 둔다.
bool MoveToTrash(CommandletOutput& output, Allocator& allocator, EditSession& session,
                 SampleRunState& state, usize index, Result<int32>& failure) noexcept {
    const SampleAsset& asset = state.assets[index];
    auto exists = HasPackage(allocator, session, asset.path);
    if (!exists || !exists.Value()) {
        if (!exists) {
            failure = Result<int32>::Failure(exists.Error());
        }

        return static_cast<bool>(exists);
    }

    String trash(allocator);
    if (auto appended = trash.TryAppend(session.layout.SavedDirectory()); !appended) {
        failure = Result<int32>::Failure(appended.Error());
        return false;
    }

    if (auto appended = trash.TryAppend(UiSampleContentTrash); !appended) {
        failure = Result<int32>::Failure(appended.Error());
        return false;
    }

    AssetDiagnostic diagnostic;
    AssetDeleteResult result(allocator);
    auto moved = session.service->DeleteToTrash(session.lock, asset.path, true, trash.View(),
                                                result, &session.warnings, &diagnostic);
    // 옮기기 경고(지운 별칭 등)는 여기서 쓰고 비운다(저장 경고와 섞지 않는다).
    if (auto warned = WriteWarnings(output, allocator, UiSampleContentName, session.warnings);
        !warned) {
        failure = Move(warned);
        return false;
    }

    session.warnings.Clear();
    if (!moved) {
        failure = WriteFailure(output, allocator, UiSampleContentName, asset.path,
                               session.diagnostics, diagnostic, moved.Error());
        return false;
    }

    // 디스크에 파일이 없던 항목은 옮길 것이 없다(되살릴 것도 없다).
    if (result.trashFile.IsEmpty()) {
        return true;
    }

    TrashedPackage trashed(allocator);
    trashed.asset = index;
    trashed.file = Move(result.trashFile);
    trashed.aliases = result.aliases;
    if (auto kept = state.trashed.TryPushBack(Move(trashed)); !kept) {
        failure = Result<int32>::Failure(kept.Error());
        return false;
    }

    return true;
}

// 아이콘 그림 하나를 PNG 원본으로 그려 쓰고 Texture2D로 임포트한다(저장까지 — 임포트가 연
// 패키지는 임포트가 닫는다). 실패하면 줄을 쓰고 1이다.
Result<int32> WriteIconImage(CommandletOutput& output, Allocator& allocator, EditSession& session,
                             const ui::SandboxIconImage& image) noexcept {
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
    if (auto warned = WriteWarnings(output, allocator, UiSampleContentName, session.warnings);
        !warned) {
        return warned;
    }

    session.warnings.Clear();
    if (!imported) {
        return WriteFailure(output, allocator, UiSampleContentName, image.path, session.diagnostics,
                            diagnostic, imported.Error());
    }

    return Result<int32>::Success(0);
}

// 이미 쓴(열려 있거나 색인에 있는) id 패키지의 대표 에셋이다.
Result<ObjectHandle> OpenAssetObject(EditorPackageSet& set, AssetId id) noexcept {
    auto package = set.Open(id);
    if (!package) {
        return Result<ObjectHandle>::Failure(package.Error());
    }

    return set.Registry().FindChild(set.Access(), package.Value(), StringView());
}

// asset의 새 패키지(type)를 만들고 build(objects, 대표 에셋)로 채워 저장한다. 실패하면 줄을 쓰고
// 1이다. 저장 전에 실패하면 파일은 생기지 않는다(파일은 첫 Save가 만든다) — 저장하지 않은 새
// 패키지만 집합에 남는다(되돌리기가 닫는다).
template <class Build>
Result<int32> WritePackage(CommandletOutput& output, Allocator& allocator, EditSession& session,
                           const SampleAsset& asset, TypeId type, StringView what,
                           Build&& build) noexcept {
    auto path = ParseLogicalPath(allocator, asset.path);
    if (!path) {
        return Result<int32>::Failure(path.Error());
    }

    EditorPackageSet& set = session.service->Packages();
    AssetDiagnostic diagnostic;
    auto package = set.Create(path.Value(), type, asset.id, &diagnostic);
    if (!package) {
        return WriteFailure(output, allocator, UiSampleContentName, asset.path, session.diagnostics,
                            diagnostic, package.Error());
    }

    // 대표 에셋은 패키지의 이름 없는 자식이다(EditorPackageSet::Create). 새 패키지는 이미 dirty다.
    auto object = set.Registry().FindChild(set.Access(), package.Value(), StringView());
    if (!object) {
        return Fail(output, allocator, UiSampleContentName, 1, "{}: {}: no {} asset",
                    ErrorCodeName(object.Error()), asset.path, what);
    }

    if (Result<void> built = build(set, object.Value()); !built) {
        if (built.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(built.Error());
        }

        return Fail(output, allocator, UiSampleContentName, 1, "{}: {}: failed to build the {}",
                    ErrorCodeName(built.Error()), asset.path, what);
    }

    auto saved =
        set.Save(asset.id, session.lock, EditorSaveOptions{}, &session.warnings, &diagnostic);
    if (auto warned = WriteWarnings(output, allocator, UiSampleContentName, session.warnings);
        !warned) {
        return warned;
    }

    session.warnings.Clear();
    if (!saved) {
        return WriteFailure(output, allocator, UiSampleContentName, asset.path, session.diagnostics,
                            diagnostic, saved.Error());
    }

    return Result<int32>::Success(0);
}

// 아이콘 자료 하나를 쓴다(device의 그림을 연다 — 이미 쓴 텍스처다).
Result<int32> WriteIconSet(CommandletOutput& output, Allocator& allocator, EditSession& session,
                           const SampleAsset& asset, ui::ScreenInputDevice device) noexcept {
    return WritePackage(
        output, allocator, session, asset, GeneratedType<ui::InputIconSet>::Id(), "icon set",
        [device](EditorPackageSet& set, ObjectHandle object) noexcept -> Result<void> {
            const Span<const ui::SandboxIconImage> images = ui::SandboxIconImages();
            ObjectHandle handles[ui::SandboxIconImageCount] = {};
            for (usize index = 0; index < images.Size(); ++index) {
                if (images[index].device != device) {
                    continue;
                }

                auto image = OpenAssetObject(set, images[index].id);
                if (!image) {
                    return Result<void>::Failure(image.Error());
                }

                handles[index] = image.Value();
            }

            return ui::BuildSandboxIconSet(
                set.Registry(), object, device,
                Span<const ObjectHandle>(handles, ui::SandboxIconImageCount));
        });
}

// 표의 index 에셋을 쓴다. 실패하면 줄을 쓰고 1이다.
Result<int32> WriteSampleAsset(CommandletOutput& output, Allocator& allocator, EditSession& session,
                               const SampleAsset& asset, SandboxHudBuildFunction build) noexcept {
    switch (asset.kind) {
    case SampleAssetKind::IconImage:
        return WriteIconImage(output, allocator, session, ui::SandboxIconImages()[asset.image]);
    case SampleAssetKind::JumpAction:
        return WritePackage(output, allocator, session, asset,
                            GeneratedType<input::InputAction>::Id(), "input action",
                            [](EditorPackageSet& set, ObjectHandle object) noexcept {
                                return ui::BuildSandboxJumpAction(set.Registry(), object);
                            });
    case SampleAssetKind::PauseAction:
        return WritePackage(output, allocator, session, asset,
                            GeneratedType<input::InputAction>::Id(), "input action",
                            [](EditorPackageSet& set, ObjectHandle object) noexcept {
                                return ui::BuildSandboxPauseAction(set.Registry(), object);
                            });
    case SampleAssetKind::HudContext:
        return WritePackage(
            output, allocator, session, asset, GeneratedType<input::InputContext>::Id(),
            "input context",
            [](EditorPackageSet& set, ObjectHandle object) noexcept -> Result<void> {
                auto jump = OpenAssetObject(set, ui::SandboxJumpActionAssetId);
                if (!jump) {
                    return Result<void>::Failure(jump.Error());
                }

                auto pause = OpenAssetObject(set, ui::SandboxPauseActionAssetId);
                if (!pause) {
                    return Result<void>::Failure(pause.Error());
                }

                return ui::BuildSandboxHudContext(set.Registry(), object, jump.Value(),
                                                  pause.Value());
            });
    case SampleAssetKind::KeyboardIcons:
        return WriteIconSet(output, allocator, session, asset,
                            ui::ScreenInputDevice::KeyboardMouse);
    case SampleAssetKind::GamepadIcons:
        return WriteIconSet(output, allocator, session, asset, ui::ScreenInputDevice::Gamepad);
    case SampleAssetKind::Hud:
        return WritePackage(output, allocator, session, asset, GeneratedType<ui::WidgetAsset>::Id(),
                            "HUD", [build](EditorPackageSet& set, ObjectHandle object) noexcept {
                                return build(set.Registry(), object);
                            });
    }

    return Result<int32>::Failure(ErrorCode::InvalidArgument);
}

// 쓰다가 실패한 뒤 되돌린다: 실패한 에셋(저장하지 않은 새 패키지가 남았으면 닫는다 — 없으면
// NotFound)과 이번에 쓴 것을 거꾸로 지우고(참조하는 쪽이 먼저 닫혀 Busy가 없다), 휴지통의 원본을
// 모두 제자리로 되살린다. 되살린 것마다 줄을 쓰고(옮길 때 지운 별칭 aliases개는 되살리지 않는다 —
// AssetService::Restore 규칙), 되살리지 못한 것은 진단 줄과 휴지통 파일 경로를 쓴다. 모두
// 되살렸으면 written(실패 코드·오류)을 그대로, 하나라도 못 되살렸으면 1이다.
Result<int32> RollBack(CommandletOutput& output, Allocator& allocator, EditSession& session,
                       SampleRunState& state, usize failed, Result<int32> written) noexcept {
    bool kept = true;
    for (usize step = 0; step <= state.written; ++step) {
        // 실패한 에셋(failed — 표 밖이면 없음)이 먼저, 그다음 쓴 것을 거꾸로.
        const usize index = step == 0 ? failed : state.written - step;
        if (index >= SampleAssetCount) {
            continue;
        }

        const StringView path = state.assets[index].path;
        AssetDeleteResult closed(allocator);
        auto removed = session.service->Delete(session.lock, path, true, closed, nullptr, nullptr);
        if (!removed && removed.Error() != ErrorCode::NotFound) {
            kept = false;
            auto line = Fail(output, allocator, UiSampleContentName, 1,
                             "{}: {}: the new package could not be removed",
                             ErrorCodeName(removed.Error()), path);
            if (!line) {
                return line;
            }
        }
    }

    for (const TrashedPackage& trashed : state.trashed) {
        const StringView path = state.assets[trashed.asset].path;
        AssetDiagnostic diagnostic;
        AssetRestoreResult restored(allocator);
        auto restore = session.service->Restore(session.lock, trashed.file.View(), path, restored,
                                                &diagnostic);
        if (!restore) {
            kept = false;
            // 앞선 대입 진단(session.diagnostics)이 되돌리기 원인을 가리지 않게 빈 진단을 넘긴다
            // (WriteFailure는 대입 진단이 있으면 그것만 쓴다).
            const reflection_text::TextDiagnostics none(allocator);
            if (auto reported = WriteFailure(output, allocator, UiSampleContentName, path, none,
                                             diagnostic, restore.Error());
                !reported) {
                return reported;
            }

            if (auto line = Fail(output, allocator, UiSampleContentName, 1,
                                 "{}: the original package could not be restored; it is at {}",
                                 path, trashed.file.View());
                !line) {
                return line;
            }

            continue;
        }

        auto line = trashed.aliases == 0
                        ? Fail(output, allocator, UiSampleContentName, 0,
                               "{}: restored the original package", path)
                        : Fail(output, allocator, UiSampleContentName, 0,
                               "{}: restored the original package ({} removed aliases are not "
                               "restored)",
                               path, trashed.aliases);
        if (!line) {
            return line;
        }
    }

    return kept ? Move(written) : Result<int32>::Success(1);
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

    const AssetCommandContext& command = *static_cast<const AssetCommandContext*>(context);
    Allocator& allocator = *command.allocator;
    UiSampleContentArgs parsed;
    if (!ParseUiSampleContent(args, parsed)) {
        return Write(output, CommandletStream::Error, UiSampleContentUsage, 2);
    }

    if (parsed.help) {
        return Write(output, CommandletStream::Output, UiSampleContentUsage, 0);
    }

    EditSession session(command);
    Result<int32> failure = Result<int32>::Success(1);
    if (!OpenSession(output, allocator, UiSampleContentName, parsed.project,
                     command.engineDirectory, parsed.wait, true, session, failure)) {
        return failure;
    }

    SampleRunState state(allocator);
    FillSampleAssets(state.assets);
    if (!parsed.replace) {
        if (!CheckPathsFree(output, allocator, session, state, failure)) {
            return failure;
        }
    } else {
        // 참조하는 쪽부터(HUD → 그림) 옮긴다. 도중에 실패하면 옮긴 것을 되살린다.
        for (usize step = 0; step < SampleAssetCount; ++step) {
            if (!MoveToTrash(output, allocator, session, state, SampleAssetCount - 1 - step,
                             failure)) {
                return state.trashed.IsEmpty() ? Move(failure)
                                               : RollBack(output, allocator, session, state,
                                                          SampleAssetCount, Move(failure));
            }
        }
    }

    for (usize index = 0; index < SampleAssetCount; ++index) {
        auto written = WriteSampleAsset(output, allocator, session, state.assets[index], build);
        if (!written || written.Value() != 0) {
            return RollBack(output, allocator, session, state, index, Move(written));
        }

        state.written = index + 1;
    }

    // 다시 쓰기가 끝났으니 휴지통 원본을 지운다. 남으면 다음 --replace가 같은 이름 때문에
    // 실패하므로 경고 줄로 알린다(새 패키지는 이미 저장됐다).
    for (const TrashedPackage& trashed : state.trashed) {
        const platform::FileStatus removed = platform::PhysicalFileSystem().Delete(
            trashed.file.View().Data(), trashed.file.ByteCount());
        if (!removed) {
            if (auto line =
                    Fail(output, allocator, UiSampleContentName, 0,
                         "warning: {}: the replaced package stays at {} (file code {}, native {})",
                         state.assets[trashed.asset].path, trashed.file.View(),
                         static_cast<uint32>(removed.code), removed.nativeError);
                !line) {
                return line;
            }
        }
    }

    StringBuilder<LineBytes> line(allocator);
    for (const SampleAsset& asset : state.assets) {
        if (auto formatted = line.TryAppendFormat("{} {}\n", asset.path, asset.id); !formatted) {
            return Result<int32>::Failure(formatted.Error());
        }
    }

    if (auto lineWritten = Write(output, CommandletStream::Output, line.View(), 0); !lineWritten) {
        return lineWritten;
    }

    return FlushCache(output, allocator, UiSampleContentName, session);
}

} // namespace rocks::commandlet_host
