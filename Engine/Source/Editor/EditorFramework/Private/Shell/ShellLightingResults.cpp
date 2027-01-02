#include "ShellLightingResults.h"

#include <AssetDatabase/AssetIndex.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorBackend/WorldEditing/WorldSettingsActorCheck.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Ignis/BakeDiagnosticText.h>
#include <Ignis/LightBakeOutcome.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor {

namespace ShellLightingResults_cpp {

namespace {

constexpr TextLiteral NameText = Loc("Shell.MessageLog.Lighting", "Lighting Results");
constexpr TextLiteral BuildingText =
    Loc("Shell.MessageLog.LightingBuilding", "Building lighting...");
constexpr TextLiteral ShowText = Loc("Shell.MessageLog.LightingShow", "Go to Object or Asset");
constexpr TextLiteral StoppedText =
    Loc("Shell.Lighting.Stopped", "The lighting build stopped ({Error}). See the Output Log.");
constexpr TextLiteral UnreadableText =
    Loc("Shell.Lighting.Unreadable",
        "The edited level could not be read ({Error}). The build tries again by itself.");
constexpr TextLiteral StaleLevelText =
    Loc("Shell.Lighting.StaleLevel",
        "The baked lighting of this level does not match the current scene. Build it again.");
constexpr usize NameBytes = 128;

// 보이는 차례다.
constexpr IgnisDiagnosticSeverity SeverityOrder[] = {IgnisDiagnosticSeverity::Error,
                                                     IgnisDiagnosticSeverity::Warning,
                                                     IgnisDiagnosticSeverity::Info};

MessageLogSeverity SeverityOf(IgnisDiagnosticSeverity severity) noexcept {
    switch (severity) {
    case IgnisDiagnosticSeverity::Info:
        return MessageLogSeverity::Info;
    case IgnisDiagnosticSeverity::Warning:
        return MessageLogSeverity::Warning;
    case IgnisDiagnosticSeverity::Error:
        return MessageLogSeverity::Error;
    }

    return MessageLogSeverity::Error;
}

TextContextSnapshot TextContext() noexcept {
    const TextContextProvider* provider = DefaultTextContextProvider();
    return provider != nullptr ? provider->Acquire() : TextContextSnapshot::Source();
}

} // namespace

} // namespace ShellLightingResults_cpp

bool ShellLightingResults::Message::operator==(const Message& other) const noexcept {
    return severity == other.severity && code.View() == other.code.View() &&
           text.View() == other.text.View() && location.View() == other.location.View() &&
           entity == other.entity && asset == other.asset &&
           isWorldSettings == other.isWorldSettings;
}

ShellLightingResults::ShellLightingResults(Allocator& allocator, EditorLevelSession& levels,
                                           EditorAssetSession& assets,
                                           AssetKindRegistry& kinds) noexcept
    : allocator_(allocator), levels_(levels), assets_(assets), kinds_(kinds), messages_(allocator) {
}

Text ShellLightingResults::DisplayName() noexcept {
    return Text(ShellLightingResults_cpp::NameText);
}

void ShellLightingResults::Start() noexcept {
    messages_.Clear();
    problems_ = 0;
    isBuilding_ = true;
    ++version_;
}

void ShellLightingResults::Clear() noexcept {
    messages_.Clear();
    problems_ = 0;
    ++version_;
}

void ShellLightingResults::ShowBlocked(Span<const BakeDiagnostic> diagnostics,
                                       ErrorCode error) noexcept {
    Array<Message> shown(Move(messages_));
    const uint32 shownProblems = problems_;
    messages_ = Array<Message>(allocator_);
    problems_ = 0;
    if (auto added = AddBlocked(diagnostics, error); !added) {
        ReportIncomplete(added.Error());
    }

    // 고치지 않아도 풀릴 수 있는 까닭은 조금 뒤에 다시 온다. 그때마다 고른 줄을 잃지 않게 한다.
    bool isSame = shown.Size() == messages_.Size();
    for (usize index = 0; index < shown.Size() && isSame; ++index) {
        isSame = shown[index] == messages_[index];
    }

    if (isSame) {
        // Version이 그대로면 앞에 준 글의 view도 그대로여야 한다(MessageLogListing).
        messages_ = Move(shown);
        problems_ = shownProblems;
        return;
    }

    ++version_;
}

void ShellLightingResults::Finish(const LightBakeOutcome& outcome) noexcept {
    messages_.Clear();
    problems_ = 0;
    isBuilding_ = false;
    if (auto added = AddOutcome(outcome); !added) {
        ReportIncomplete(added.Error());
    }

    ++version_;
}

Result<void> ShellLightingResults::AddOutcome(const LightBakeOutcome& outcome) noexcept {
    using namespace ShellLightingResults_cpp;
    // 취소는 사람이 한 일이라 줄로 적지 않는다.
    if (outcome.error != ErrorCode::None && outcome.error != ErrorCode::Cancelled) {
        Message message(allocator_);
        message.severity = MessageLogSeverity::Error;
        const Text text =
            Text::Format(StoppedText, {{"Error", Text::FromValue(ErrorCodeName(outcome.error))}});
        if (auto added = Add(Move(message), text); !added) {
            return added;
        }
    }

    for (const IgnisDiagnosticSeverity severity : SeverityOrder) {
        if (auto added = AddDiagnostics(outcome.diagnostics.View(), severity); !added) {
            return added;
        }

        if (severity != IgnisDiagnosticSeverity::Warning) {
            continue;
        }

        for (const AssetId& level : outcome.staleLevels) {
            if (auto added = AddStaleLevel(level); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ShellLightingResults::AddBlocked(Span<const BakeDiagnostic> diagnostics,
                                              ErrorCode error) noexcept {
    using namespace ShellLightingResults_cpp;
    if (error != ErrorCode::None) {
        Message message(allocator_);
        message.severity = MessageLogSeverity::Error;
        const Text text =
            Text::Format(UnreadableText, {{"Error", Text::FromValue(ErrorCodeName(error))}});
        if (auto added = Add(Move(message), text); !added) {
            return added;
        }
    }

    for (const IgnisDiagnosticSeverity severity : SeverityOrder) {
        if (auto added = AddDiagnostics(diagnostics, severity); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ShellLightingResults::AddDiagnostics(Span<const BakeDiagnostic> diagnostics,
                                                  IgnisDiagnosticSeverity severity) noexcept {
    for (const BakeDiagnostic& diagnostic : diagnostics) {
        if (diagnostic.severity != severity) {
            continue;
        }

        if (auto added = AddDiagnostic(diagnostic); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ShellLightingResults::AddDiagnostic(const BakeDiagnostic& diagnostic) noexcept {
    using namespace ShellLightingResults_cpp;
    Message message(allocator_);
    message.severity = SeverityOf(diagnostic.severity);
    message.entity = diagnostic.object.entity;
    message.asset = diagnostic.asset;
    message.isWorldSettings = IsWorldSettings(message.entity);
    StringBuilder<NameBytes> code(allocator_);
    Result<void> made = code.TryAppendFormat("IGN{:03}", static_cast<uint32>(diagnostic.code));
    if (made) {
        made = message.code.TryAssign(code.View());
    }

    if (made) {
        made = message.entity != Guid{}
                   ? NameObject(message.entity, diagnostic.object.subPath.View(), message.location)
                   : NameAsset(message.asset, message.location);
    }

    return made ? Add(Move(message), FormatBakeDiagnostic(diagnostic)) : Move(made);
}

Result<void> ShellLightingResults::AddStaleLevel(AssetId level) noexcept {
    Message message(allocator_);
    message.severity = MessageLogSeverity::Warning;
    message.asset = level;
    if (auto named = NameAsset(level, message.location); !named) {
        return named;
    }

    return Add(Move(message), Text(ShellLightingResults_cpp::StaleLevelText));
}

Result<void> ShellLightingResults::Add(Message&& message, const Text& text) noexcept {
    auto shown = ResolveText(text, ShellLightingResults_cpp::TextContext());
    if (!shown) {
        return Result<void>::Failure(shown.Error());
    }

    if (auto assigned = message.text.TryAssign(shown.Value().value.View()); !assigned) {
        return assigned;
    }

    const bool isProblem = message.severity != MessageLogSeverity::Info;
    if (auto pushed = messages_.TryPushBack(Move(message)); !pushed) {
        return pushed;
    }

    problems_ += isProblem ? 1 : 0;
    return Result<void>::Success();
}

Result<void> ShellLightingResults::NameObject(const Guid& entity, StringView subPath,
                                              String& out) const noexcept {
    using namespace ShellLightingResults_cpp;
    StringBuilder<NameBytes> name(allocator_);
    Result<void> made = Result<void>::Success();
    if (World* world = levels_.GetWorld(); world != nullptr) {
        (void)world->With<Actor>(world->FindActorByEntityId(entity), [&](Actor& actor) noexcept {
            made = name.TryAppend(actor.Label());
        });
    }

    if (made && name.View().IsEmpty()) {
        made = name.TryAppendFormat("{}", entity);
    }

    if (made && !subPath.IsEmpty()) {
        made = name.TryAppendFormat(" ({})", subPath);
    }

    return made ? out.TryAssign(name.View()) : Move(made);
}

Result<void> ShellLightingResults::NameAsset(AssetId asset, String& out) const noexcept {
    using namespace ShellLightingResults_cpp;
    if (asset.IsNull()) {
        return Result<void>::Success();
    }

    if (auto entry = assets_.Service().Index().FindById(asset)) {
        return out.TryAssign(entry.Value()->path.View());
    }

    StringBuilder<NameBytes> name(allocator_);
    auto made = name.TryAppendFormat("{}", asset);
    return made ? out.TryAssign(name.View()) : Move(made);
}

MessageLogMessageView ShellLightingResults::At(usize index) const noexcept {
    const Message& message = messages_[index];
    return {.severity = message.severity,
            .code = message.code.View(),
            .text = message.text.View(),
            .location = {.path = message.location.View()}};
}

Result<void> ShellLightingResults::AppendCopyText(usize index,
                                                  StringBuilderBase& out) const noexcept {
    const Message& message = messages_[index];
    const String* const parts[] = {&message.code, &message.location};
    for (const String* part : parts) {
        if (part->IsEmpty()) {
            continue;
        }

        if (auto added = out.TryAppendFormat("{}: ", part->View()); !added) {
            return added;
        }
    }

    return out.TryAppend(message.text.View());
}

Text ShellLightingResults::StatusText() const noexcept {
    return isBuilding_ ? Text(ShellLightingResults_cpp::BuildingText) : Text();
}

bool ShellLightingResults::CanOpen(usize index) const noexcept {
    const Message& message = messages_[index];
    if (message.isWorldSettings) {
        return worldSettingsOpener_.IsBound();
    }

    return message.entity != Guid{} || !message.asset.IsNull();
}

void ShellLightingResults::Open(usize index) noexcept {
    const Message& message = messages_[index];
    if (message.isWorldSettings) {
        worldSettingsOpener_.ExecuteIfBound();
    } else if (message.entity != Guid{}) {
        OpenObject(message);
    } else if (!message.asset.IsNull()) {
        OpenAsset(message);
    }
}

Text ShellLightingResults::OpenLabel(usize index) const noexcept {
    (void)index;
    return Text(ShellLightingResults_cpp::ShowText);
}

bool ShellLightingResults::IsWorldSettings(const Guid& entity) const noexcept {
    World* world = levels_.GetWorld();
    if (world == nullptr || entity == Guid{}) {
        return false;
    }

    const ObjectHandle actor = world->FindActorByEntityId(entity);
    if (actor == ObjectHandle{}) {
        return false;
    }

    const auto found = IsWorldSettingsActor(*world, actor);
    return found && found.Value();
}

void ShellLightingResults::OpenObject(const Message& message) noexcept {
    World* world = levels_.GetWorld();
    const ObjectHandle actor =
        world != nullptr ? world->FindActorByEntityId(message.entity) : ObjectHandle{};
    if (actor == ObjectHandle{}) {
        Log::Info(LogEditorFramework, "{Name} is not in the open level any more",
                  message.location.View());
        return;
    }

    CommandHeader header;
    header.document = levels_.Document()->Id();
    const Span<const ObjectHandle> picked(&actor, 1);
    const CommandResult selected =
        levels_.Commands().Select(header, {.mode = SelectionMode::Replace, .handles = picked});
    if (selected.status != CommandStatus::Success) {
        Log::Warning(LogEditorFramework, "{Name} could not be selected ({Error})",
                     message.location.View(), ErrorCodeName(selected.error));
        return;
    }

    levels_.RequestFrame(picked);
}

void ShellLightingResults::OpenAsset(const Message& message) noexcept {
    auto entry = assets_.Service().Index().FindById(message.asset);
    Result<void> opened = entry ? kinds_.Open(entry.Value()->type, message.asset)
                                : Result<void>::Failure(entry.Error());
    if (!opened) {
        Log::Warning(LogEditorFramework, "{Name} could not be opened ({Error})",
                     message.location.View(), ErrorCodeName(opened.Error()));
    }
}

void ShellLightingResults::ReportIncomplete(ErrorCode error) noexcept {
    Log::Warning(LogEditorFramework, "Some lighting results could not be listed ({Error})",
                 ErrorCodeName(error));
}

} // namespace rocks::editor
