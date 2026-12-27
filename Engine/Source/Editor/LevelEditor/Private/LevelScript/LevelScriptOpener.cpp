#include "LevelScriptOpener.h"

#include "../LevelEditorLog.h"
#include "LevelScriptDefaultClass.h"
#include "LevelScriptFilePlan.h"
#include "LevelScriptNames.h"
#include "LevelScriptSource.h"

#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorFramework/Shell/SparksProject.h>
#include <EditorFramework/SourceCode/SourceCodeAccess.h>
#include <Localization/Loc.h>
#include <Object/ClassRef.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <PlatformWindow/Clipboard.h>
#include <SparksTools/LevelScriptWorkspace.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <World/LevelScript.h>
#include <World/World.h>

namespace rocks::editor {

namespace level_script_opener_file {

namespace {

using sparks::tools::LevelScriptClass;
using sparks::tools::LevelScriptWorkspace;

constexpr usize ScriptNameBytes = 512;
// 까닭을 읽을 시간(초)이다.
constexpr float ProblemNoticeSeconds = 8.0f;

constexpr TextLiteral CannotOpenText =
    Loc("LevelEditor.LevelScript.CannotOpen", "Could not open the level script");
constexpr TextLiteral ErrorText =
    Loc("LevelEditor.LevelScript.Error", "An error occurred ({Error}).");
constexpr TextLiteral NoProjectText =
    Loc("LevelEditor.LevelScript.NoProject", "No project is open.");
constexpr TextLiteral NoFileText =
    Loc("LevelEditor.LevelScript.NoFile",
        "The project has no Sparks file for the class {Class}. A C++ class is edited in its own "
        "project.");
constexpr TextLiteral LevelChangedText =
    Loc("LevelEditor.LevelScript.LevelChanged",
        "The level changed while the dialog was open. Open the level script again.");
constexpr TextLiteral PackageMadeText = Loc("LevelEditor.LevelScript.PackageMade",
                                            "{Problem} The new Sparks package {Folder} was kept.");
constexpr TextLiteral BadBaseText =
    Loc("LevelEditor.LevelScript.BadBase",
        "The Default Level Script Class in the project settings can't be used: {Reason}.");
constexpr TextLiteral NoPackageText =
    Loc("LevelEditor.LevelScript.NoPackage",
        "The level belongs to {Folder}, which has no Sparks package. Add a SparksPackage.json5 "
        "there first.");
constexpr TextLiteral WriteFailedText =
    Loc("LevelEditor.LevelScript.WriteFailed", "{File} could not be written ({Error}).");
constexpr TextLiteral PackageGoneText =
    Loc("LevelEditor.LevelScript.PackageGone", "The Sparks package {Package} is no longer there.");

// 이름 창의 까닭이다.
constexpr TextLiteral ReviewNameNote =
    Loc("LevelEditor.LevelScript.Create.ReviewName",
        "The level's path has characters a script name can't use. Check the name.");
constexpr TextLiteral ChoosePackageNote =
    Loc("LevelEditor.LevelScript.Create.ChoosePackage",
        "The project has several Sparks packages. Choose where to create the script.");
constexpr TextLiteral NewPackageNote =
    Loc("LevelEditor.LevelScript.Create.NewPackage",
        "The project has no Sparks package. A new one is created in the Scripts folder.");
constexpr TextLiteral NewPackageReviewNameNote =
    Loc("LevelEditor.LevelScript.Create.NewPackageReviewName",
        "The project has no Sparks package. A new one is created in the Scripts folder. Check the "
        "name too. The level's path has characters a script name can't use.");

bool IsComplete(const LevelEditorMenuContext& context) noexcept {
    return context.levels != nullptr && context.types != nullptr && context.settings != nullptr &&
           context.assets != nullptr && context.sparks != nullptr &&
           context.sourceCode != nullptr && context.notifications != nullptr;
}

StringView ToolName(const TypeSchema& schema) noexcept {
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return StringView(name.Data(), name.Size());
}

// 읽지 못한 까닭(영어 한 문장)을 화면의 글로 바꾼다.
Result<bool> Refuse(const String& reason, Text& problem) noexcept {
    problem = Text::FromValue(reason.View());
    return Result<bool>::Success(false);
}

Result<void> ViewAll(const Array<String>& texts, Array<StringView>& out) noexcept {
    for (const String& text : texts) {
        if (auto added = out.TryPushBack(text.View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<bool> IsSameFolder(Allocator& allocator, StringView left, StringView right) noexcept {
    auto inside = Path::IsUnder(allocator, left, right);
    return inside && inside.Value() ? Path::IsUnder(allocator, right, left) : Move(inside);
}

// 새 레벨 스크립트의 기반 클래스의 도구 이름을 name에 둔다.
Result<bool> ReadBaseName(const LevelEditorMenuContext& context, String& name,
                          Text& problem) noexcept {
    ClassReferenceTextFailure failure{};
    auto type = ReadDefaultLevelScriptClass(*context.settings, *context.types, &failure);
    if (!type) {
        problem = Text::Format(
            BadBaseText, {{"Reason", Text::FromValue(ClassReferenceTextFailureReason(failure))}});
        return Result<bool>::Success(false);
    }

    auto lease = context.types->Acquire(type.Value());
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    auto named = name.TryAssign(ToolName(lease.Value().Schema()));
    return named ? Result<bool>::Success(true) : Result<bool>::Failure(named.Error());
}

} // namespace

} // namespace level_script_opener_file

using namespace level_script_opener_file;

struct LevelScriptOpener::Draft {
    explicit Draft(Allocator& allocator) noexcept : name(allocator), packages(allocator) {
    }

    // Levels 폴더 아래 경로의 초안이다.
    LevelScriptNameDraft name;
    // 둘 수 있는 패키지의 번호다. 비면 프로젝트에 새 패키지를 만든다.
    Array<usize> packages;
};

LevelScriptOpener::LevelScriptOpener(Allocator& allocator) noexcept
    : allocator_(allocator), wait_(allocator), askedPackages_(allocator) {
}

LevelScriptOpener::~LevelScriptOpener() noexcept {
    Detach();
}

bool LevelScriptOpener::CanOpen(const LevelEditorMenuContext& context) noexcept {
    if (!IsComplete(context) || !context.levels->IsOpen() ||
        context.levels->GetWorld() == nullptr) {
        return false;
    }

    World& world = *context.levels->GetWorld();
    const ObjectHandle level = context.levels->Level();
    if (!world.GetLevelScript(level).IsNull()) {
        return true;
    }

    return !context.levels->IsReadOnly() &&
           (context.tryout == nullptr || !context.tryout->IsTryoutInProgress()) &&
           world.CheckSetLevelScript(level, ClassRef<LevelScript>()).IsOk();
}

void LevelScriptOpener::Open(const LevelEditorMenuContext& context,
                             const ui::Element& anchor) noexcept {
    if (dialog_ || !CanOpen(context)) {
        return;
    }

    const ObjectHandle script = context.levels->GetWorld()->GetLevelScript(context.levels->Level());
    Text problem;
    if (!script.IsNull()) {
        Report(context, OpenExisting(context, script, problem), problem);
    } else if (wait_.IsWaitingFor(context.levels->LevelId())) {
        // 만든 파일의 컴파일을 이미 기다리고 있다. 열지 못한 까닭은 SourceCodeAccess가 알린다.
        (void)context.sourceCode->OpenFileAtLine(wait_.File(), 1, 1);
    } else {
        Report(context, Create(context, anchor, problem), problem);
    }
}

void LevelScriptOpener::Update() noexcept {
    wait_.Update();
}

bool LevelScriptOpener::NeedsFrames() const noexcept {
    return wait_.NeedsFrames();
}

void LevelScriptOpener::Detach() noexcept {
    wait_.End();
    dialog_.Reset();
    asked_ = {};
    askedLevel_ = {};
    askedPackages_.Clear();
}

Result<bool> LevelScriptOpener::LoadSources(const LevelEditorMenuContext& context, bool withSchemas,
                                            LevelScriptWorkspace& scripts,
                                            Text& problem) const noexcept {
    platform::FileSystem& files = platform::PhysicalFileSystem();
    Array<String> packages(allocator_);
    Array<String> schemas(allocator_);
    String reason(allocator_);
    auto found = context.sparks->FindPackageFolders(files, packages, reason);
    if (!found && found.Error() == ErrorCode::NotReady) {
        problem = Text(NoProjectText);
        return Result<bool>::Success(false);
    }

    if (found && found.Value() && withSchemas) {
        found = context.sparks->FindSchemaFolders(files, schemas, reason);
    }

    if (!found) {
        return found;
    }

    if (!found.Value()) {
        return Refuse(reason, problem);
    }

    Array<StringView> packageViews(allocator_);
    Array<StringView> schemaViews(allocator_);
    auto viewed = ViewAll(packages, packageViews);
    if (viewed) {
        viewed = ViewAll(schemas, schemaViews);
    }

    if (!viewed) {
        return Result<bool>::Failure(viewed.Error());
    }

    auto loaded = scripts.Load(files, packageViews.View(), schemaViews.View(), reason);
    if (loaded && !loaded.Value()) {
        return Refuse(reason, problem);
    }

    return loaded;
}

Result<bool> LevelScriptOpener::OpenExisting(const LevelEditorMenuContext& context,
                                             ObjectHandle script, Text& problem) noexcept {
    World& world = *context.levels->GetWorld();
    auto lease = world.Objects().AcquireType(world.Access(), script);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    const StringView toolName = ToolName(lease.Value().Schema());
    LevelScriptWorkspace scripts(allocator_);
    auto loaded = LoadSources(context, false, scripts, problem);
    if (!loaded || !loaded.Value()) {
        return loaded;
    }

    LevelScriptClass found;
    if (!scripts.FindClass(toolName, found)) {
        problem = Text::Format(NoFileText, {{"Class", Text::FromValue(toolName)}});
        return Result<bool>::Success(false);
    }

    (void)context.sourceCode->OpenFileAtLine(found.file, 1, 1);
    return Result<bool>::Success(true);
}

Result<bool> LevelScriptOpener::MakeDraft(const LevelEditorMenuContext& context,
                                          const LevelScriptWorkspace& scripts, Draft& out,
                                          Text& problem) const noexcept {
    String level(allocator_);
    if (!context.levels->LevelPath(level)) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    const ProjectLayout& layout = context.assets->Layout();
    auto path = layout.ParsePath(level.View());
    if (!path) {
        return Result<bool>::Failure(path.Error());
    }

    String file(allocator_);
    if (auto made = layout.TryMakeFilePath(path.Value(), file); !made) {
        return Result<bool>::Failure(made.Error());
    }

    auto folder = Path::Parent(file.View());
    if (!folder) {
        return Result<bool>::Failure(folder.Error());
    }

    if (auto named = MakeLevelScriptPath(path.Value().Relative(), out.name); !named) {
        return Result<bool>::Failure(named.Error());
    }

    Array<StringView> plugins(allocator_);
    for (usize index = 0; index < layout.MountCount(); ++index) {
        const StringView plugin = layout.PluginDirectory(static_cast<AssetMount>(index));
        if (plugin.IsEmpty()) {
            continue;
        }

        if (auto added = plugins.TryPushBack(plugin); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    const AssetMount mount = layout.MountOf(path.Value());
    const StringView plugin = layout.PluginDirectory(mount);
    const bool inProject = plugin.IsEmpty() && !layout.IsEngineOwned(mount);
    const StringView owner = inProject          ? layout.Root()
                             : plugin.IsEmpty() ? layout.EngineDirectory()
                                                : plugin;
    LevelScriptPlace place{
        .levelFolder = folder.Value(), .ownerFolder = owner, .pluginFolders = {}};
    if (inProject) {
        place.pluginFolders = plugins.View();
    }

    if (auto found = FindLevelScriptPackages(scripts, place, out.packages); !found) {
        return Result<bool>::Failure(found.Error());
    }

    if (out.packages.IsEmpty() && !inProject) {
        problem = Text::Format(NoPackageText, {{"Folder", Text::FromValue(owner)}});
        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(true);
}

Result<bool> LevelScriptOpener::Create(const LevelEditorMenuContext& context,
                                       const ui::Element& anchor, Text& problem) noexcept {
    if (!context.sparks->IsCompileEnabled()) {
        // 만들어도 클래스가 생기지 않는다.
        problem = context.sparks->CompileOffReason();
        return Result<bool>::Success(false);
    }

    // 이름을 묻기 전에 쓸 수 없는 기반을 알린다.
    String base(allocator_);
    auto ready = ReadBaseName(context, base, problem);
    if (!ready || !ready.Value()) {
        return ready;
    }

    LevelScriptWorkspace scripts(allocator_);
    ready = LoadSources(context, true, scripts, problem);
    if (!ready || !ready.Value()) {
        return ready;
    }

    Draft draft(allocator_);
    ready = MakeDraft(context, scripts, draft, problem);
    if (!ready || !ready.Value()) {
        return ready;
    }

    if (draft.packages.Size() == 1 && !draft.name.needsReview) {
        return CreateFile(context, scripts, draft.packages[0], draft.name.text.View(), problem);
    }

    if (draft.packages.IsEmpty()) {
        // 새 패키지에서 쓸 수 없는 기반이면 패키지를 만들기 전에 멈춘다.
        const LevelScriptTarget target{.className = draft.name.text.View(),
                                       .packageName = ProjectScriptsFolder,
                                       .fullProfile = false,
                                       .dependencies = {}};
        const LevelScriptBase resolved = ResolveLevelScriptBase(scripts, base.View());
        const LevelScriptBaseProblem unusable = CheckLevelScriptBase(target, resolved);
        if (unusable != LevelScriptBaseProblem::None) {
            problem = LevelScriptBaseProblemText(unusable, target, resolved);
            return Result<bool>::Success(false);
        }
    }

    auto asked = AskName(context, anchor, scripts, draft);
    return asked ? Result<bool>::Success(true) : Result<bool>::Failure(asked.Error());
}

Result<void> LevelScriptOpener::AskName(const LevelEditorMenuContext& context,
                                        const ui::Element& anchor,
                                        const LevelScriptWorkspace& scripts,
                                        const Draft& draft) noexcept {
    askedPackages_.Clear();
    Array<StringView> names(allocator_);
    for (const usize package : draft.packages) {
        const auto info = scripts.Package(package);
        String root(allocator_);
        auto kept = root.TryAssign(info.root);
        if (kept) {
            kept = askedPackages_.TryPushBack(Move(root));
        }

        if (kept) {
            kept = names.TryPushBack(info.name);
        }

        if (!kept) {
            return kept;
        }
    }

    Text note = draft.name.needsReview ? Text(ReviewNameNote) : Text(ChoosePackageNote);
    if (draft.packages.IsEmpty()) {
        note = draft.name.needsReview ? Text(NewPackageReviewNameNote) : Text(NewPackageNote);
        if (auto kept = names.TryPushBack(ProjectScriptsFolder); !kept) {
            return kept;
        }
    }

    auto dialog = UniquePtr<LevelScriptNameDialog>::TryMake(allocator_, allocator_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    auto shown = dialog.Value()->Show(
        {.from = anchor,
         .shaper = context.shaper,
         .platform = {.readClipboardText = &platform::ReadClipboardText,
                      .writeClipboardText = &platform::WriteClipboardText},
         .note = Move(note),
         .name = draft.name.text.View(),
         .packages = names.View(),
         .reply = LevelScriptNameDialog::Reply::CreateRaw(this, &LevelScriptOpener::HandleName)});
    if (!shown) {
        return shown;
    }

    dialog_ = Move(dialog.Value());
    asked_ = context;
    askedLevel_ = context.levels->LevelId();
    return shown;
}

void LevelScriptOpener::HandleName(bool created, StringView name, usize package) noexcept {
    const UniquePtr<LevelScriptNameDialog> answered = Move(dialog_);
    if (created) {
        Text problem;
        Report(asked_, CreateNamed(name, package, problem), problem);
    }

    asked_ = {};
    askedLevel_ = {};
    askedPackages_.Clear();
}

Result<bool> LevelScriptOpener::CreateNamed(StringView name, usize package,
                                            Text& problem) noexcept {
    // 창이 떠 있는 동안 레벨이 바뀌었으면 만들 자리가 없다.
    if (!CanOpen(asked_) || asked_.levels->LevelId() != askedLevel_) {
        problem = Text(LevelChangedText);
        return Result<bool>::Success(false);
    }

    String root(allocator_);
    const bool newPackage = askedPackages_.IsEmpty();
    if (newPackage) {
        auto made = CreateProjectScriptsPackage(platform::PhysicalFileSystem(),
                                                asked_.assets->Layout().Root(),
                                                asked_.sparks->Name(), root);
        if (!made) {
            problem = Text::Format(WriteFailedText,
                                   {{"File", Text::FromValue(ProjectScriptsFolder)},
                                    {"Error", Text::FromValue(ErrorCodeName(made.Error()))}});
            return Result<bool>::Success(false);
        }

        Log::Info(LogLevelEditor, "Created the Sparks package {Folder}", root.View());
    } else if (package < askedPackages_.Size()) {
        root = Move(askedPackages_[package]);
    }

    auto created = CreateInPackage(root.View(), name, problem);
    if (newPackage && created && !created.Value()) {
        // 패키지는 되돌리지 않으므로 남았다고 알린다.
        Text whole = Text::Format(PackageMadeText, {{"Problem", problem.Clone()},
                                                    {"Folder", Text::FromValue(root.View())}});
        problem = Move(whole);
    }

    return created;
}

Result<bool> LevelScriptOpener::CreateInPackage(StringView root, StringView name,
                                                Text& problem) noexcept {
    // 창이 떠 있는 동안 원문이 바뀌었을 수 있어 다시 읽는다.
    LevelScriptWorkspace scripts(allocator_);
    auto loaded = LoadSources(asked_, true, scripts, problem);
    if (!loaded || !loaded.Value()) {
        return loaded;
    }

    for (usize index = 0; index < scripts.PackageCount(); ++index) {
        auto same = IsSameFolder(allocator_, scripts.Package(index).root, root);
        if (!same) {
            return Result<bool>::Failure(same.Error());
        }

        if (same.Value()) {
            return CreateFile(asked_, scripts, index, name, problem);
        }
    }

    problem = Text::Format(PackageGoneText, {{"Package", Text::FromValue(root)}});
    return Result<bool>::Success(false);
}

Result<bool> LevelScriptOpener::CreateFile(const LevelEditorMenuContext& context,
                                           const LevelScriptWorkspace& scripts, usize package,
                                           StringView name, Text& problem) noexcept {
    String base(allocator_);
    auto ready = ReadBaseName(context, base, problem);
    if (!ready || !ready.Value()) {
        return ready;
    }

    StringBuilder<ScriptNameBytes> path(allocator_);
    path.AppendFormat("{}/{}", LevelScriptFolder, name);
    if (path.HasFailed()) {
        return Result<bool>::Failure(path.Status().Error());
    }

    LevelScriptFilePlan plan(allocator_);
    ready = PlanLevelScriptFile(scripts, package, path.View(),
                                ResolveLevelScriptBase(scripts, base.View()), plan, problem);
    if (!ready || !ready.Value()) {
        return ready;
    }

    if (!plan.exists) {
        if (auto written = WriteLevelScriptFile(platform::PhysicalFileSystem(), plan); !written) {
            problem = Text::Format(WriteFailedText,
                                   {{"File", Text::FromValue(plan.file.View())},
                                    {"Error", Text::FromValue(ErrorCodeName(written.Error()))}});
            return Result<bool>::Success(false);
        }

        Log::Info(LogLevelEditor, "Created the level script {File}", plan.file.View());
    }

    // 열지 못해도 파일은 있으므로 계속한다. 까닭은 SourceCodeAccess가 알린다.
    (void)context.sourceCode->OpenFileAtLine(plan.file.View(), 1, 1);
    auto started = wait_.Start(context, plan.toolName.View(), plan.file.View());
    return started ? Result<bool>::Success(true) : Result<bool>::Failure(started.Error());
}

void LevelScriptOpener::Report(const LevelEditorMenuContext& context, const Result<bool>& result,
                               const Text& problem) const noexcept {
    if (result && result.Value()) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(CannotOpenText);
    info.subText =
        result
            ? problem.Clone()
            : Text::Format(ErrorText, {{"Error", Text::FromValue(ErrorCodeName(result.Error()))}});
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = ProblemNoticeSeconds;
    // 띄우지 못하면 Add가 그 글을 로그에 남긴다.
    (void)context.notifications->Add(Move(info));
}

} // namespace rocks::editor
