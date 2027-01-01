#include "AssistantNavigator.h"

#include "AgentChatClock.h"
#include "AgentChatFilePolicy.h"
#include "AgentChatPath.h"
#include "AssistantLinkChip.h"
#include "EditorAgentLog.h"

#include <AssetDatabase/AssetIndex.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/LevelViewportKeys.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/SourceCode/SourceCodeAccess.h>
#include <EditorBackend/SourceCode/SourceCodeAccessSettings.h>
#include <Localization/Loc.h>
#include <Platform/RevealInFileManager.h>
#include <UiCore/Element.h>
#include <UiCore/LinkService.h>
#include <UiCore/UiHostServices.h>

namespace rocks::editor {

namespace {

// 두 번 누른 것으로 보는 사이다.
constexpr uint64 SecondPressMilliseconds = 500;
constexpr StringView FileScheme = "file://";

bool IsWebAddress(StringView href) noexcept {
    return href.StartsWith("https://") || href.StartsWith("http://");
}

// 끝의 ":12"나 "#L12"를 떼고 그 줄을 준다. 없으면 0이다.
uint32 TakeLine(StringView& path) noexcept {
    usize digits = path.ByteCount();
    while (digits > 0 && path.Data()[digits - 1] >= '0' && path.Data()[digits - 1] <= '9') {
        --digits;
    }

    const usize count = path.ByteCount() - digits;
    if (count == 0 || count > 7 || digits < 2) {
        return 0;
    }

    uint32 line = 0;
    for (usize index = digits; index < path.ByteCount(); ++index) {
        line = line * 10 + static_cast<uint32>(path.Data()[index] - '0');
    }

    const StringView before = path.SliceBytes(0, digits);
    if (before.EndsWith("#L")) {
        path = before.SliceBytes(0, digits - 2);
        return line;
    }

    if (before.EndsWith(":")) {
        path = before.SliceBytes(0, digits - 1);
        return line;
    }

    return 0;
}

} // namespace

AssistantNavigator::AssistantNavigator(const PanelContext& context, AgentObjectIds& ids,
                                       const ui::Element& owner) noexcept
    : allocator_(context.allocator), context_(context), ids_(ids), owner_(owner),
      pressed_(context.allocator) {
}

bool AssistantNavigator::IsSecondPress(StringView target) noexcept {
    const uint64 now = AgentChatClock::System().milliseconds();
    const bool second = pressed_.View() == target && now - pressedAt_ <= SecondPressMilliseconds;
    // 기억하지 못하면 다음 누름이 처음으로 보일 뿐이다.
    static_cast<void>(pressed_.TryAssign(second ? StringView() : target));
    pressedAt_ = now;
    return second;
}

void AssistantNavigator::Tell(Text&& text) noexcept {
    if (context_.notifications != nullptr) {
        ui::NotificationInfo info(allocator_);
        info.text = Move(text);
        info.useThrobber = false;
        static_cast<void>(context_.notifications->Add(Move(info)));
    }
}

ObjectHandle AssistantNavigator::ObjectOf(StringView href) const noexcept {
    const EditorLevelSession* const levels = context_.levels;
    return levels != nullptr && levels->IsOpen()
               ? ids_.ObjectOf(AssistantLinkChip::ObjectId(href), *levels->GetWorld())
               : ObjectHandle{};
}

const AssetIndexEntry* AssistantNavigator::AssetOf(StringView path) const noexcept {
    if (context_.assets == nullptr || !context_.assets->IsOpen()) {
        return nullptr;
    }

    const auto parsed = ParseLogicalPath(allocator_, path);
    if (!parsed) {
        return nullptr;
    }

    const auto entry = context_.assets->Service().Index().FindByPath(parsed.Value());
    return entry ? entry.Value() : nullptr;
}

bool AssistantNavigator::Select(Span<const ObjectHandle> objects) noexcept {
    CommandHeader header;
    header.document = context_.levels->Document()->Id();
    const CommandResult selected = context_.levels->Commands().Select(
        header, {.mode = SelectionMode::Replace, .handles = objects});
    return selected.IsSuccess() && selected.selection.skipped == 0;
}

void AssistantNavigator::ShowObject(uint32 id) noexcept {
    StringBuilder<32> target(allocator_);
    target.AppendFormat("rocks:{}", id);
    if (SelectObject(target.View())) {
        FocusSelection();
    }
}

bool AssistantNavigator::SelectObject(StringView href) noexcept {
    const ObjectHandle object = ObjectOf(href);
    if (object.IsNull() || !Select(Span<const ObjectHandle>(&object, 1))) {
        Tell(Loc("EditorAgent.Link.NoObject", "That object is no longer in the open level."));
        return false;
    }

    return true;
}

void AssistantNavigator::FocusSelection() noexcept {
    if (context_.levelKeys != nullptr) {
        static_cast<void>(context_.levelKeys->Process({.key = input::Key::F}, false));
    }
}

bool AssistantNavigator::Exists(StringView href) const noexcept {
    if (AssistantLinkChip::IsObjectLink(href)) {
        return !ObjectOf(href).IsNull();
    }

    return !AssistantLinkChip::IsEditorLink(href) || AssetOf(href) != nullptr;
}

void AssistantNavigator::SelectAll(Span<const StringView> hrefs) noexcept {
    Array<ObjectHandle> objects(allocator_);
    Array<AssetId> assets(allocator_);
    Result<void> kept = Result<void>::Success();
    for (const StringView href : hrefs) {
        if (const ObjectHandle object = ObjectOf(href); kept && !object.IsNull()) {
            kept = objects.TryPushBack(object);
        } else if (const AssetIndexEntry* const asset = AssetOf(href); kept && asset != nullptr) {
            kept = assets.TryPushBack(asset->id);
        }
    }

    if (objects.IsEmpty() && assets.IsEmpty()) {
        Tell(Loc("EditorAgent.Link.NoneLeft",
                 "None of these are in the open level or the project anymore."));
        return;
    }

    const bool selected = objects.IsEmpty() || Select(objects.View());
    if (kept && !assets.IsEmpty() && context_.assetBrowsing != nullptr) {
        kept = context_.assetBrowsing->ShowAssets(assets.View());
    }

    if (!kept || !selected) {
        Log::Warning(LogEditorAgent, "Not everything in the table could be selected ({Error})",
                     ErrorCodeName(kept ? ErrorCode::StaleHandle : kept.Error()));
    }
}

bool AssistantNavigator::ShowAsset(StringView path, bool opens) noexcept {
    const AssetIndexEntry* const entry = AssetOf(path);
    if (entry == nullptr) {
        return false;
    }

    const AssetId id = entry->id;
    const TypeId type = entry->type;
    Result<void> shown = Result<void>::Success();
    if (opens && context_.kinds != nullptr && context_.kinds->CanOpen(type)) {
        shown = context_.kinds->Open(type, id);
    } else if (!opens && context_.assetBrowsing != nullptr) {
        shown = context_.assetBrowsing->ShowAsset(id);
    }

    if (!shown) {
        Log::Warning(LogEditorAgent, "The asset {Path} could not be shown ({Error})", path,
                     ErrorCodeName(shown.Error()));
    }

    return true;
}

void AssistantNavigator::OpenSite(StringView url) noexcept {
    const ui::UiHostServices* const host = owner_.FindUiHostServices();
    ui::LinkService* const service = host != nullptr ? host->Link().Get() : nullptr;
    const Result<void> opened =
        service != nullptr ? service->OpenLink(url) : Result<void>::Failure(ErrorCode::NotFound);
    if (!opened) {
        Log::Warning(LogEditorAgent, "The link {Url} could not be opened ({Error})", url,
                     ErrorCodeName(opened.Error()));
    }
}

void AssistantNavigator::OpenLink(StringView href) noexcept {
    if (AssistantLinkChip::IsObjectLink(href)) {
        // 사이에 다른 것을 골랐을 수 있으므로 두 번째에도 다시 고른다.
        const bool focuses = IsSecondPress(href);
        if (SelectObject(href) && focuses) {
            FocusSelection();
        }

        return;
    }

    if (IsWebAddress(href)) {
        OpenSite(href);
        return;
    }

    if (AssistantLinkChip::IsEditorLink(href) && ShowAsset(href, IsSecondPress(href))) {
        return;
    }

    // 다른 /는 macOS와 Linux의 파일 경로일 수 있다.
    if (href.StartsWith("/Game/") || href.StartsWith("/Engine/")) {
        Tell(Text::Format(Loc("EditorAgent.Link.NoAsset", "There is no asset at {Path}."),
                          {{"Path", Text::FromValue(href)}}));
        return;
    }

    StringView path = href;
    if (path.StartsWith(FileScheme)) {
        path = path.SliceBytes(FileScheme.ByteCount(), path.ByteCount() - FileScheme.ByteCount());
        // file:///C:/…의 앞 /를 뺀다.
        if (path.ByteCount() > 2 && path.Data()[2] == ':') {
            path = path.SliceBytes(1, path.ByteCount() - 1);
        }
    }

    OpenFile(path);
}

void AssistantNavigator::OpenFile(StringView path) noexcept {
    const uint32 line = TakeLine(path);
    const StringView project = context_.assets != nullptr && context_.assets->IsOpen()
                                   ? context_.assets->Layout().Root()
                                   : StringView();
    StringBuilder<512> full(allocator_);
    if (!IsAgentPathAbsolute(path) && !project.IsEmpty()) {
        full.Append(project).Append("/");
    }

    full.Append(path);
    if (path.IsEmpty() || !full.Status() || !IsAgentPathAbsolute(full.View())) {
        return;
    }

    // System Default는 스크립트를 실행할 수 있으므로 쓰지 않는다.
    if (AgentChatMayEditFile(full.View(), project) && context_.sourceCode != nullptr &&
        context_.sourceCode->Editor() != SourceCodeEditor::SystemDefault) {
        // 실패는 서비스가 알린다.
        static_cast<void>(context_.sourceCode->OpenFileAtLine(full.View(), line, 0));
        return;
    }

    const StringView shown = full.View();
    if (const auto status = platform::RevealInFileManager(shown.Data(), shown.ByteCount());
        !status) {
        Tell(Text::Format(Loc("EditorAgent.Link.NoFile", "{Path} could not be shown."),
                          {{"Path", Text::FromValue(shown)}}));
    }
}

} // namespace rocks::editor
