#include "LevelScriptReferences.h"

#include "../Outliner/OutlinerActions.h"
#include "LevelScriptActorName.h"
#include "LevelScriptEditSender.h"
#include "LevelScriptFields.h"
#include "LevelScriptNames.h"
#include "LevelScriptNotice.h"
#include "LevelScriptSources.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorFramework/Shell/SparksProject.h>
#include <EditorFramework/SourceCode/SourceCodeAccess.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <PlatformWindow/Clipboard.h>
#include <SparksTools/LevelScriptWorkspace.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor {

namespace level_script_references_file {

namespace {

using sparks::tools::LevelScriptClass;
using sparks::tools::LevelScriptEdit;
using sparks::tools::LevelScriptEditRequest;
using sparks::tools::LevelScriptReference;
using sparks::tools::LevelScriptReferenceEvent;
using sparks::tools::LevelScriptReferenceType;
using sparks::tools::LevelScriptWorkspace;

constexpr TextLiteral CannotAddText =
    Loc("LevelEditor.LevelScript.CannotAddReference", "Could not edit the level script");
constexpr TextLiteral NoLevelText =
    Loc("LevelEditor.LevelScript.AddReference.NoLevel", "Select an actor of the open level.");
constexpr TextLiteral NoScriptText =
    Loc("LevelEditor.LevelScript.AddReference.NoScript",
        "The level has no level script. Create one with Open Level Script in the Sparks menu.");
constexpr TextLiteral NativeScriptText =
    Loc("LevelEditor.LevelScript.AddReference.NativeScript",
        "The level script is a C++ class. Only Sparks level scripts can be edited here.");
constexpr TextLiteral ReadOnlyText =
    Loc("LevelEditor.LevelScript.AddReference.ReadOnly", "The level is read-only.");
constexpr TextLiteral TryoutText =
    Loc("LevelEditor.LevelScript.AddReference.Tryout", "Stop the Tryout to edit the level script.");
constexpr TextLiteral NoFileText = Loc("LevelEditor.LevelScript.AddReference.NoFile",
                                       "The project has no Sparks file for the class {Class}.");
constexpr TextLiteral NoTypeText =
    Loc("LevelEditor.LevelScript.AddReference.NoType",
        "The level script can't use the class of {Actor} or any of its base classes.");
constexpr TextLiteral NoEventsText =
    Loc("LevelEditor.LevelScript.AddEvent.NoEvents", "The actor has no events.");
constexpr TextLiteral LevelChangedText =
    Loc("LevelEditor.LevelScript.AddReference.LevelChanged",
        "The level or the actor changed while the dialog was open. Try again.");
constexpr TextLiteral CannotWaitText =
    Loc("LevelEditor.LevelScript.AddReference.CannotWait",
        "The level script field {Field} was added, but the editor can't set it. Set it in Details "
        "after the script compiles.");
constexpr TextLiteral ReviewNameNote =
    Loc("LevelEditor.LevelScript.AddReference.ReviewName",
        "The actor's name has characters a field name can't use. Check the name.");

// actor의 클래스부터 기반까지의 도구 이름이다. leases가 글자를 살려 둔다.
Result<void> ListClasses(World& world, ObjectHandle actor, Array<TypeLease>& leases,
                         Array<StringView>& out) noexcept {
    auto lease = world.Objects().AcquireType(world.Access(), actor);
    while (lease) {
        const TypeId base = lease.Value().Schema().baseType;
        auto kept = leases.TryPushBack(Move(lease.Value()));
        if (kept) {
            kept = out.TryPushBack(LevelScriptTypeName(leases[leases.Size() - 1].Schema()));
        }

        if (!kept || base == TypeId{}) {
            return kept;
        }

        lease = world.Objects().Types().Acquire(base);
    }

    return Result<void>::Failure(lease.Error());
}

// actor의 클래스에서 가장 가까운, package의 원문에 쓸 수 있는 타입이다.
Result<bool> FindActorType(const LevelScriptWorkspace& scripts, usize package, World& world,
                           ObjectHandle actor, LevelScriptReferenceType& out) noexcept {
    Allocator& allocator = out.events.GetAllocator();
    Array<TypeLease> leases(allocator);
    Array<StringView> classes(allocator);
    if (auto listed = ListClasses(world, actor, leases, classes); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    return scripts.FindReferenceType(package, classes.View(), out);
}

bool HasEvent(const LevelScriptReferenceType& type, StringView event) noexcept {
    for (const LevelScriptReferenceEvent& known : type.events) {
        if (known.name == event) {
            return true;
        }
    }

    return false;
}

} // namespace

} // namespace level_script_references_file

using namespace level_script_references_file;

struct LevelScriptReferences::Sources {
    explicit Sources(Allocator& allocator) noexcept
        : folders(allocator), scripts(allocator), className(allocator) {
    }

    // 원문의 편집을 계산한다. 파일은 쓰지 않는다.
    Result<bool> Edit(const LevelScriptEditRequest& request, LevelScriptEdit& out) const noexcept {
        return sparks::tools::EditLevelScript(className.GetAllocator(),
                                              platform::PhysicalFileSystem(), folders.Packages(),
                                              folders.Schemas(), script.file, request, out);
    }

    LevelScriptSources folders;
    LevelScriptWorkspace scripts;
    LevelScriptClass script;
    // 레벨 스크립트의 클래스의 도구 이름이다.
    String className;
};

LevelScriptReferences::LevelScriptReferences(Allocator& allocator) noexcept
    : allocator_(allocator), pending_(allocator), askedEvent_(allocator) {
}

LevelScriptReferences::~LevelScriptReferences() noexcept {
    Detach();
}

Text LevelScriptReferences::WhyNot(const LevelEditorMenuContext& context,
                                   ObjectHandle actor) noexcept {
    if (!HasLevelScriptServices(context) || !context.levels->IsOpen() ||
        context.levels->GetWorld() == nullptr) {
        return Text(NoLevelText);
    }

    // Tryout 중에는 actor가 다른 World의 것일 수 있다.
    if (context.tryout != nullptr && context.tryout->IsTryoutInProgress()) {
        return Text(TryoutText);
    }

    World& world = *context.levels->GetWorld();
    const ObjectHandle level = context.levels->Level();
    if (!OutlinerActions::IsLevelActor(world, level, actor)) {
        return Text(NoLevelText);
    }

    const ObjectHandle script = world.GetLevelScript(level);
    if (script.IsNull()) {
        return Text(NoScriptText);
    }

    auto lease = world.Objects().AcquireType(world.Access(), script);
    if (!lease || !IsSparksClassName(LevelScriptTypeName(lease.Value().Schema()))) {
        return Text(NativeScriptText);
    }

    return context.levels->IsReadOnly() ? Text(ReadOnlyText) : Text();
}

Result<bool> LevelScriptReferences::Load(const LevelEditorMenuContext& context, Sources& sources,
                                         Text& problem) const noexcept {
    World& world = *context.levels->GetWorld();
    auto lease =
        world.Objects().AcquireType(world.Access(), world.GetLevelScript(context.levels->Level()));
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    auto named = sources.className.TryAssign(LevelScriptTypeName(lease.Value().Schema()));
    if (!named) {
        return Result<bool>::Failure(named.Error());
    }

    // 저장 컴파일이 꺼져 있으면 schema를 찾을 수 없어 편집도 검사할 수 없다.
    if (!context.sparks->IsCompileEnabled()) {
        problem = context.sparks->CompileOffReason();
        return Result<bool>::Success(false);
    }

    auto loaded = sources.folders.Load(context, true, sources.scripts, problem);
    if (!loaded || !loaded.Value()) {
        return loaded;
    }

    if (!sources.scripts.FindClass(sources.className.View(), sources.script)) {
        problem = Text::Format(NoFileText, {{"Class", Text::FromValue(sources.className.View())}});
        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(true);
}

Result<bool> LevelScriptReferences::ListEvents(const LevelEditorMenuContext& context,
                                               ObjectHandle actor,
                                               Array<LevelScriptActorEvent>& out,
                                               Text& problem) const noexcept {
    out.Clear();
    problem = WhyNot(context, actor);
    if (!problem.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    Sources sources(allocator_);
    LevelScriptReferenceType type(allocator_);
    auto found = Load(context, sources, problem);
    if (!found || !found.Value()) {
        return found;
    }

    found = FindActorType(sources.scripts, sources.script.package, *context.levels->GetWorld(),
                          actor, type);
    if (!found) {
        return found;
    }

    for (const LevelScriptReferenceEvent& event : type.events) {
        LevelScriptActorEvent copy(out.GetAllocator());
        auto kept = copy.name.TryAssign(event.name);
        if (kept) {
            kept = copy.owner.TryAssign(event.owner);
        }

        if (kept) {
            kept = out.TryPushBack(Move(copy));
        }

        if (!kept) {
            out.Clear();
            return Result<bool>::Failure(kept.Error());
        }
    }

    if (out.IsEmpty()) {
        problem = Text(NoEventsText);
    }

    return Result<bool>::Success(!out.IsEmpty());
}

void LevelScriptReferences::Add(const LevelEditorMenuContext& context, const ui::Element& anchor,
                                ObjectHandle actor, StringView event) noexcept {
    if (dialog_ || !WhyNot(context, actor).IsEmpty()) {
        return;
    }

    Text problem;
    Report(context, Run(context, anchor, actor, event, problem), problem);
}

Result<bool> LevelScriptReferences::Run(const LevelEditorMenuContext& context,
                                        const ui::Element& anchor, ObjectHandle actor,
                                        StringView event, Text& problem) noexcept {
    RemoveFinished();
    Sources sources(allocator_);
    auto ready = Load(context, sources, problem);
    if (!ready || !ready.Value()) {
        return ready;
    }

    bool used = false;
    ready = UseField(context, sources, actor, event, used, problem);
    if (!ready || !ready.Value() || used) {
        return ready;
    }

    String label(allocator_);
    LevelScriptNameDraft draft(allocator_);
    auto named = ReadActorName(*context.levels->GetWorld(), actor, label);
    if (named) {
        named = MakeLevelScriptName(label.View(), LevelScriptFieldPrefix, draft);
    }

    if (!named) {
        return Result<bool>::Failure(named.Error());
    }

    return draft.needsReview ? AskName(context, anchor, actor, event, draft.text.View())
                             : AddField(context, sources, actor, event, draft.text.View(), problem);
}

Result<bool> LevelScriptReferences::UseField(const LevelEditorMenuContext& context,
                                             const Sources& sources, ObjectHandle actor,
                                             StringView event, bool& used, Text& problem) noexcept {
    World& world = *context.levels->GetWorld();
    const ObjectHandle level = context.levels->Level();
    LevelScriptEditRequest request;
    request.className = sources.script.name;
    request.event = event;
    used = false;
    for (const UniquePtr<PendingField>& field : pending_) {
        if (!field->wait->IsWaitingFor(context.levels->LevelId()) ||
            !field->task->IsFor(world, level, actor)) {
            continue;
        }

        used = true;
        request.reference = {.name = field->task->Field(),
                             .type = field->type.View(),
                             .module = field->module.View()};
        request.field = event.IsEmpty() ? StringView() : field->task->Field();
        return Send(context, sources, request, problem);
    }

    Array<LevelScriptField> fields(allocator_);
    if (auto found = FindLevelScriptFieldsOf(world, world.GetLevelScript(level), actor, fields);
        !found) {
        return Result<bool>::Failure(found.Error());
    }

    LevelScriptReferenceType type(allocator_);
    for (const LevelScriptField& field : fields) {
        const StringView classes[] = {field.type.View()};
        auto found = sources.scripts.FindReferenceType(sources.script.package, classes, type);
        if (!found) {
            return found;
        }

        // 필드의 타입이 그 이벤트를 모르면 새 필드가 필요하다.
        if (!found.Value() || (!event.IsEmpty() && !HasEvent(type, event))) {
            continue;
        }

        request.reference = {
            .name = field.name.View(), .type = type.type, .module = type.module.View()};
        if (field.isNative) {
            // Sparks가 모르는 C++ 필드면 원문에 같은 이름을 새로 넣게 된다. 그런 필드는 쓰지
            // 않는다.
            LevelScriptEditRequest asked;
            asked.className = request.className;
            asked.reference = request.reference;
            LevelScriptEdit edit(allocator_);
            auto known = sources.Edit(asked, edit);
            if (!known) {
                return known;
            }

            if (!known.Value() || !edit.insertions.IsEmpty()) {
                continue;
            }
        }

        used = true;
        request.field = event.IsEmpty() ? StringView() : field.name.View();
        return Send(context, sources, request, problem);
    }

    return Result<bool>::Success(true);
}

Result<bool> LevelScriptReferences::AskName(const LevelEditorMenuContext& context,
                                            const ui::Element& anchor, ObjectHandle actor,
                                            StringView event, StringView name) noexcept {
    if (auto kept = askedEvent_.TryAssign(event); !kept) {
        return Result<bool>::Failure(kept.Error());
    }

    auto dialog = UniquePtr<LevelScriptNameDialog>::TryMake(allocator_, allocator_);
    if (!dialog) {
        return Result<bool>::Failure(dialog.Error());
    }

    auto shown =
        dialog.Value()->Show({.from = anchor,
                              .shaper = context.shaper,
                              .platform = {.readClipboardText = &platform::ReadClipboardText,
                                           .writeClipboardText = &platform::WriteClipboardText},
                              .kind = LevelScriptNameKind::Field,
                              .note = Text(ReviewNameNote),
                              .name = name,
                              .reply = LevelScriptNameDialog::Reply::CreateRaw(
                                  this, &LevelScriptReferences::HandleName)});
    if (!shown) {
        return Result<bool>::Failure(shown.Error());
    }

    dialog_ = Move(dialog.Value());
    asked_ = context;
    askedLevel_ = context.levels->LevelId();
    askedActor_ = actor;
    return Result<bool>::Success(true);
}

void LevelScriptReferences::HandleName(bool confirmed, StringView name, usize) noexcept {
    const UniquePtr<LevelScriptNameDialog> answered = Move(dialog_);
    if (confirmed) {
        Text problem;
        Report(asked_, AddNamed(name, problem), problem);
    }

    asked_ = {};
    askedLevel_ = {};
    askedActor_ = {};
    askedEvent_.Clear();
}

Result<bool> LevelScriptReferences::AddNamed(StringView name, Text& problem) noexcept {
    // 창이 떠 있는 동안 레벨이나 Actor가 바뀌었을 수 있다.
    if (asked_.levels->LevelId() != askedLevel_ || !WhyNot(asked_, askedActor_).IsEmpty()) {
        problem = Text(LevelChangedText);
        return Result<bool>::Success(false);
    }

    Sources sources(allocator_);
    auto ready = Load(asked_, sources, problem);
    return ready && ready.Value()
               ? AddField(asked_, sources, askedActor_, askedEvent_.View(), name, problem)
               : Move(ready);
}

Result<bool> LevelScriptReferences::AddField(const LevelEditorMenuContext& context,
                                             const Sources& sources, ObjectHandle actor,
                                             StringView event, StringView name,
                                             Text& problem) noexcept {
    World& world = *context.levels->GetWorld();
    LevelScriptReferenceType type(allocator_);
    auto found = FindActorType(sources.scripts, sources.script.package, world, actor, type);
    if (!found) {
        return found;
    }

    if (!found.Value()) {
        String label(allocator_);
        (void)ReadActorName(world, actor, label);
        problem = Text::Format(NoTypeText, {{"Actor", Text::FromValue(label.View())}});
        return Result<bool>::Success(false);
    }

    LevelScriptEditRequest request;
    request.className = sources.script.name;
    request.reference = {.name = {}, .type = type.type, .module = type.module.View()};
    String field(allocator_);
    auto picked = PickField(context, sources, request.reference, name, field, problem);
    if (!picked || !picked.Value()) {
        return picked;
    }

    request.reference.name = field.View();
    request.event = event;
    request.field = event.IsEmpty() ? StringView() : field.View();
    auto sent = Send(context, sources, request, problem);
    if (!sent || !sent.Value()) {
        return sent;
    }

    // 원문은 이미 편집기로 갔다. 기다리지 못한 것을 편집의 실패로 알리지 않는다.
    ShowLevelScriptProblem(allocator_, *context.notifications,
                           Text::Format(CannotWaitText, {{"Field", Text::FromValue(field.View())}}),
                           StartWait(context, sources, actor, request.reference), {});
    return Result<bool>::Success(true);
}

Result<bool> LevelScriptReferences::PickField(const LevelEditorMenuContext& context,
                                              const Sources& sources,
                                              const LevelScriptReference& reference,
                                              StringView name, String& out,
                                              Text& problem) noexcept {
    // 마지막으로 물은 이름의 답이다. 이름 말고 다른 까닭으로 안 되면 고르기를 끝내고 그 답을 쓴다.
    Result<bool> answer = Result<bool>::Success(false);
    World& world = *context.levels->GetWorld();
    const ObjectHandle script = world.GetLevelScript(context.levels->Level());
    auto taken = [&](StringView candidate) noexcept {
        if (IsPendingName(sources.className.View(), candidate)) {
            return true;
        }

        auto native = HasNativeLevelScriptField(world, script, candidate);
        if (!native) {
            answer = Move(native);
            return false;
        }

        if (native.Value()) {
            return true;
        }

        LevelScriptEditRequest request;
        request.className = sources.script.name;
        request.reference = reference;
        request.reference.name = candidate;
        LevelScriptEdit edit(allocator_);
        answer = sources.Edit(request, edit);
        if (!answer || answer.Value()) {
            // 넣을 것이 없으면 이름과 타입이 같은 필드가 원문에 있다.
            return static_cast<bool>(answer) && edit.insertions.IsEmpty();
        }

        problem = Text::FromValue(edit.problem.View());
        return edit.nameTaken;
    };
    auto query = LevelScriptNameQuery::TryCreateLambda(allocator_, taken);
    if (!query) {
        return Result<bool>::Failure(query.Error());
    }

    auto picked = PickLevelScriptName(name, query.Value(), out);
    return picked ? Move(answer) : Result<bool>::Failure(picked.Error());
}

Result<bool> LevelScriptReferences::Send(const LevelEditorMenuContext& context,
                                         const Sources& sources,
                                         const LevelScriptEditRequest& request,
                                         Text& problem) noexcept {
    LevelScriptEdit edit(allocator_);
    auto planned = sources.Edit(request, edit);
    if (!planned) {
        return planned;
    }

    if (!planned.Value()) {
        problem = Text::FromValue(edit.problem.View());
        return planned;
    }

    problem = {};
    return SendLevelScriptEdit(
        *context.sourceCode, platform::PhysicalFileSystem(),
        {.path = sources.script.file, .folder = context.assets->Layout().Root()}, request, edit);
}

Result<bool> LevelScriptReferences::StartWait(const LevelEditorMenuContext& context,
                                              const Sources& sources, ObjectHandle actor,
                                              const LevelScriptReference& reference) noexcept {
    World& world = *context.levels->GetWorld();
    auto field = UniquePtr<PendingField>::TryMake(allocator_, allocator_);
    auto wait = UniquePtr<LevelScriptWait>::TryMake(allocator_, allocator_);
    auto task = UniquePtr<LevelScriptFieldTask>::TryMake(allocator_, allocator_);
    if (!field || !wait || !task) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    PendingField& pending = *field.Value();
    String label(allocator_);
    auto ready = ReadActorName(world, actor, label);
    if (ready) {
        ready = task.Value()->Initialize({.world = world,
                                          .level = context.levels->Level(),
                                          .actor = actor,
                                          .className = sources.className.View(),
                                          .field = reference.name,
                                          .actorName = label.View()});
    }

    if (ready) {
        ready = pending.type.TryAssign(reference.type);
    }

    if (ready) {
        ready = pending.module.TryAssign(reference.module);
    }

    if (ready) {
        pending.task = task.Value().Get();
        pending.wait = Move(wait.Value());
        ready = pending_.TryPushBack(Move(field.Value()));
    }

    if (ready) {
        ready = pending.wait->Start(context, Move(task.Value()), sources.script.file);
        RemoveFinished();
    }

    return ready ? Result<bool>::Success(true) : Result<bool>::Failure(ready.Error());
}

bool LevelScriptReferences::IsPendingName(StringView className, StringView name) const noexcept {
    for (const UniquePtr<PendingField>& field : pending_) {
        if (field->wait->IsWaiting() && field->task->ClassName() == className &&
            EqualsIgnoringAsciiCase(field->task->Field(), name)) {
            return true;
        }
    }

    return false;
}

void LevelScriptReferences::RemoveFinished() noexcept {
    for (usize index = pending_.Size(); index-- > 0;) {
        if (!pending_[index]->wait->IsWaiting()) {
            (void)pending_.TryRemoveAt(index);
        }
    }
}

void LevelScriptReferences::Update() noexcept {
    for (const UniquePtr<PendingField>& field : pending_) {
        field->wait->Update();
    }

    RemoveFinished();
}

bool LevelScriptReferences::NeedsFrames() const noexcept {
    for (const UniquePtr<PendingField>& field : pending_) {
        if (field->wait->NeedsFrames()) {
            return true;
        }
    }

    return false;
}

void LevelScriptReferences::Detach() noexcept {
    for (const UniquePtr<PendingField>& field : pending_) {
        field->wait->End();
    }

    pending_.Clear();
    dialog_.Reset();
    asked_ = {};
    askedLevel_ = {};
    askedActor_ = {};
    askedEvent_.Clear();
}

void LevelScriptReferences::Report(const LevelEditorMenuContext& context,
                                   const Result<bool>& result, const Text& problem) const noexcept {
    // 편집기를 열지 못한 것은 SourceCodeAccess가 이미 알렸다.
    if (!result || !problem.IsEmpty()) {
        ShowLevelScriptProblem(allocator_, *context.notifications, Text(CannotAddText), result,
                               problem);
    }
}

} // namespace rocks::editor
