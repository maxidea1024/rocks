#include "AssistantAttachments.h"

#include "AgentChatPath.h"
#include "AgentObjectText.h"
#include "AgentPicture.h"
#include "AgentTypes.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Diagnostics/RingLogSink.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/ActorListing.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Shell/ElementHelpExtension.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <RasterCodec/RasterDecode.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

namespace rocks::editor {

namespace {

constexpr StringView PathSeparator = "/";
constexpr uint64 MaxPictureFileBytes = uint64{256} << 20;

bool IsSame(const AgentChatAttachment& left, const AgentChatAttachment& right) noexcept {
    if (left.object != 0 || right.object != 0) {
        return left.object == right.object;
    }

    return left.kind == right.kind && left.detail.View() == right.detail.View() &&
           (left.kind == AgentChatAttachmentKind::Actor ||
            left.kind == AgentChatAttachmentKind::Asset ||
            left.kind == AgentChatAttachmentKind::File);
}

bool Finish(AgentChatAttachment&& made, const StringBuilderBase& name,
            const StringBuilderBase& detail, Array<AgentChatAttachment>& out) noexcept {
    if (!name.Status() || !detail.Status() || !made.name.TryAssign(name.View()) ||
        !made.detail.TryAssign(detail.View())) {
        return false;
    }

    for (AgentChatAttachment& before : out) {
        if (IsSame(before, made)) {
            before = Move(made);
            return true;
        }
    }

    return static_cast<bool>(out.TryPushBack(Move(made)));
}

void AppendLogName(usize count, StringBuilderBase& out) noexcept {
    out.AppendFormat("{} log {}", count, count == 1 ? "line" : "lines");
}

// 화면의 글이다. 여러 줄이면 한 줄로 잇는다. 레벨과 에셋의 이름이 들어 있을 수 있다.
void AppendLine(StringView text, StringBuilderBase& out) noexcept {
    WriteAgentWord(text, out, AssistantAttachments::MaxLineBytes);
}

bool Fits(StringView name, StringView text, bool starts) noexcept {
    // 앞에서 이미 찾은 것은 두 번째에서 뺀다.
    return starts ? name.StartsWith(text) : !name.StartsWith(text) && name.Contains(text);
}

} // namespace

AssistantAttachments::AssistantAttachments(Allocator& allocator, AgentObjectIds& ids,
                                           EditorLevelSession* levels, EditorAssetSession* assets,
                                           TypeRegistry* types) noexcept
    : allocator_(allocator), ids_(ids), levels_(levels), assets_(assets), types_(types) {
}

uint64 AssistantAttachments::SelectionSerial() const noexcept {
    return levels_ != nullptr && levels_->IsOpen() ? levels_->Document()->Selection().Serial() : 0;
}

void AssistantAttachments::AddSelection(Array<AgentChatAttachment>& out) noexcept {
    if (levels_ == nullptr || !levels_->IsOpen()) {
        return;
    }

    World& world = *levels_->GetWorld();
    const Span<const ObjectHandle> selected = levels_->Document()->Selection().Elements();
    const auto describe = [&](ObjectHandle object, StringBuilderBase& detail) noexcept {
        const bool actor = static_cast<bool>(world.With<Actor>(object, [](Actor&) noexcept {}));
        const uint32 id = actor ? AgentActorId(world, ids_, object) : ids_.IdOf(object);
        detail.AppendFormat("selected #{} ", id);
        WriteAgentName(world, object, detail);
        return id;
    };
    if (selected.Size() <= MaxSelectionChips) {
        for (const ObjectHandle object : selected) {
            AgentChatAttachment made(allocator_);
            StringBuilder<128> name(allocator_);
            StringBuilder<256> detail(allocator_);
            WriteAgentLabel(world, object, name);
            made.object = describe(object, detail);
            static_cast<void>(Finish(Move(made), name, detail, out));
        }

        return;
    }

    AgentChatAttachment made(allocator_);
    StringBuilder<128> name(allocator_);
    StringBuilder<1024> detail(allocator_);
    name.AppendFormat("{} selected", selected.Size());
    for (usize index = 0; index < selected.Size() && index < MaxListedSelection; ++index) {
        detail.Append(index == 0 ? "" : "\n");
        static_cast<void>(describe(selected[index], detail));
    }

    if (selected.Size() > MaxListedSelection) {
        detail.AppendFormat("\nand {} more selected", selected.Size() - MaxListedSelection);
    }

    static_cast<void>(Finish(Move(made), name, detail, out));
}

void AssistantAttachments::DropRepeated(Array<AgentChatAttachment>& selection,
                                        Span<const AgentChatAttachment> attached,
                                        Array<AgentChatAttachment>* dropped) noexcept {
    for (usize index = selection.Size(); index > 0; --index) {
        for (const AgentChatAttachment& kept : attached) {
            if (IsSame(selection[index - 1], kept)) {
                if (dropped != nullptr) {
                    // 메모리가 없으면 다음에 고를 때 다시 붙는다.
                    static_cast<void>(dropped->TryPushBack(Move(selection[index - 1])));
                }

                static_cast<void>(selection.TryRemoveAt(index - 1));
                break;
            }
        }
    }
}

bool AssistantAttachments::AddActor(ObjectHandle actor, Array<AgentChatAttachment>& out) noexcept {
    if (levels_ == nullptr || !levels_->IsOpen()) {
        return false;
    }

    World& world = *levels_->GetWorld();
    if (!world.With<Actor>(actor, [](Actor&) noexcept {})) {
        return false;
    }

    AgentChatAttachment made(allocator_);
    StringBuilder<128> name(allocator_);
    StringBuilder<256> detail(allocator_);
    WriteAgentLabel(world, actor, name);
    made.object = AgentActorId(world, ids_, actor);
    detail.Append("actor ");
    WriteAgentActorLine(world, ids_, actor, detail);
    return Finish(Move(made), name, detail, out);
}

bool AssistantAttachments::AddAsset(AssetId asset, Array<AgentChatAttachment>& out) noexcept {
    if (assets_ == nullptr || !assets_->IsOpen()) {
        return false;
    }

    const auto entry = assets_->Service().Index().FindById(asset);
    return entry && AddAsset(entry.Value()->path.View(), out);
}

bool AssistantAttachments::AddAsset(StringView path, Array<AgentChatAttachment>& out) noexcept {
    if (assets_ == nullptr || !assets_->IsOpen() || types_ == nullptr) {
        return false;
    }

    const AssetIndex& index = assets_->Service().Index();
    const auto parsed = ParseLogicalPath(allocator_, path);
    if (!parsed) {
        return false;
    }

    const auto entry = index.FindByPath(parsed.Value());
    if (!entry) {
        return false;
    }

    AgentChatAttachment made(allocator_);
    made.kind = AgentChatAttachmentKind::Asset;
    StringBuilder<128> name(allocator_);
    StringBuilder<256> detail(allocator_);
    name.Append(AgentPathName(path));
    const auto type = types_->Acquire(entry.Value()->type);
    detail.AppendFormat("asset {} {}", path, type ? AgentTypeName(type.Value()) : StringView("?"));
    return Finish(Move(made), name, detail, out);
}

bool AssistantAttachments::AddFile(StringView path, bool takesPictures,
                                   Array<AgentChatAttachment>& out) noexcept {
    if (path.IsEmpty()) {
        return false;
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    Array<uint8> bytes(allocator_);
    bool exists = false;
    const bool isPicture = IsAgentPicturePath(path);
    if (isPicture && takesPictures && HasPictureRoom(out.View()) &&
        ReadWholeFile(files, path, MaxPictureFileBytes, bytes, exists) && exists &&
        AddPicture(bytes.View(), path, out)) {
        return true;
    }

    AgentChatAttachment made(allocator_);
    made.kind = AgentChatAttachmentKind::File;
    StringBuilder<128> name(allocator_);
    StringBuilder<512> detail(allocator_);
    name.Append(AgentPathName(path));
    detail.Append("file ").Append(path);
    const bool isInside = assets_ != nullptr && assets_->IsOpen() &&
                          IsAgentPathInside(path, assets_->Layout().Root());
    if (!isPicture && !isInside && ReadWholeFile(files, path, MaxContentBytes, bytes, exists) &&
        exists) {
        const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
        // 글이 아니면 경로만 보낸다.
        if (text.ValidateUtf8() && !text.Contains(StringView("\0", 1)) &&
            !made.content.TryAssign(text)) {
            return false;
        }
    }

    return Finish(Move(made), name, detail, out);
}

bool AssistantAttachments::HasPictureRoom(Span<const AgentChatAttachment> attached) noexcept {
    usize pictures = 0;
    for (const AgentChatAttachment& attachment : attached) {
        pictures += attachment.kind == AgentChatAttachmentKind::Image ? 1 : 0;
    }

    return pictures < MaxPictures;
}

bool AssistantAttachments::AddPicture(Span<const uint8> file, StringView path,
                                      Array<AgentChatAttachment>& out) noexcept {
    raster::RasterImage image(allocator_);
    if (!ReadAgentPicture(allocator_, file, path, image)) {
        return false;
    }

    StringBuilder<128> name(allocator_);
    StringBuilder<512> detail(allocator_);
    detail.Append("picture ");
    if (path.IsEmpty()) {
        name.Append("Picture");
        detail.Append("from the clipboard");
    } else {
        name.Append(AgentPathName(path));
        detail.Append(path);
    }

    detail.AppendFormat(" ({} x {})", image.width, image.height);
    return FinishPicture(image, name, detail, out);
}

bool AssistantAttachments::AddScreen(const raster::RasterImage& image, StringView name,
                                     StringView detail, Array<AgentChatAttachment>& out) noexcept {
    StringBuilder<128> title(allocator_);
    StringBuilder<512> line(allocator_);
    title.Append(name);
    line.Append(detail);
    return FinishPicture(image, title, line, out);
}

bool AssistantAttachments::FinishPicture(const raster::RasterImage& image,
                                         const StringBuilderBase& name,
                                         const StringBuilderBase& detail,
                                         Array<AgentChatAttachment>& out) noexcept {
    AgentChatAttachment made(allocator_);
    made.kind = AgentChatAttachmentKind::Image;
    return HasPictureRoom(out.View()) &&
           WriteAgentPicture(allocator_, image, AgentPictureMaxSide, made.image) &&
           Finish(Move(made), name, detail, out);
}

bool AssistantAttachments::AddElement(const ElementHelpSubject& subject,
                                      Array<AgentChatAttachment>& out) noexcept {
    if (subject.name.IsEmpty() && subject.toolTip.IsEmpty()) {
        return false;
    }

    AgentChatAttachment made(allocator_);
    made.kind = AgentChatAttachmentKind::Element;
    StringBuilder<128> name(allocator_);
    StringBuilder<512> detail(allocator_);
    AppendLine(subject.name.IsEmpty() ? subject.toolTip : subject.name, name);
    detail.Append("editor UI element");
    if (!subject.name.IsEmpty()) {
        detail.Append(" \"");
        AppendLine(subject.name, detail);
        detail.Append("\"");
    }

    if (!subject.toolTip.IsEmpty()) {
        detail.Append(", tooltip \"");
        AppendLine(subject.toolTip, detail);
        detail.Append("\"");
    }

    for (const StringView owner : subject.owners) {
        detail.Append(", in \"");
        AppendLine(owner, detail);
        detail.Append("\"");
    }

    if (!subject.window.IsEmpty()) {
        detail.Append(", window \"");
        AppendLine(subject.window, detail);
        detail.Append("\"");
    }

    return Finish(Move(made), name, detail, out);
}

bool AssistantAttachments::AddLog(RingLogSink& log, Array<AgentChatAttachment>& out) noexcept {
    Array<RingLogEntry> entries(allocator_);
    uint64 epoch = 0;
    if (!log.ReadSince(0, epoch, entries)) {
        return false;
    }

    // 뒤에서부터 세어 마지막 것들만 남긴다.
    usize first = entries.Size();
    usize count = 0;
    while (first > 0 && count < MaxLogLines) {
        --first;
        count += entries[first].level >= LogLevel::Warning ? 1 : 0;
    }

    if (count == 0) {
        return false;
    }

    AgentChatAttachment made(allocator_);
    made.kind = AgentChatAttachmentKind::Log;
    StringBuilder<128> name(allocator_);
    StringBuilder<2048> detail(allocator_);
    AppendLogName(count, name);
    detail.Append("output log:");
    for (usize index = first; index < entries.Size(); ++index) {
        const RingLogEntry& entry = entries[index];
        if (entry.level >= LogLevel::Warning) {
            detail.Append(entry.level >= LogLevel::Error ? "\nerror " : "\nwarning ")
                .Append(entry.category.View())
                .Append(": ");
            WriteAgentWord(entry.message.View(), detail, MaxLineBytes);
        }
    }

    return Finish(Move(made), name, detail, out);
}

bool AssistantAttachments::AddLogLines(StringView lines, Array<AgentChatAttachment>& out) noexcept {
    if (lines.IsEmpty()) {
        return false;
    }

    // 뒤에서부터 센다. first는 남길 첫 줄의 시작이다.
    usize first = lines.ByteCount();
    usize count = 1;
    for (; first > 0; --first) {
        if (lines.Data()[first - 1] == '\n') {
            if (count == MaxPickedLogLines) {
                break;
            }

            ++count;
        }
    }

    AgentChatAttachment made(allocator_);
    made.kind = AgentChatAttachmentKind::Log;
    StringBuilder<128> name(allocator_);
    StringBuilder<2048> detail(allocator_);
    AppendLogName(count, name);
    detail.Append("output log lines the user picked:");
    StringView rest = lines.SliceBytes(first, lines.ByteCount() - first);
    while (!rest.IsEmpty()) {
        const usize newline = rest.Find("\n");
        const bool last = newline == IndexNone;
        const StringView line = last ? rest : rest.SliceBytes(0, newline);
        rest = last ? StringView() : rest.SliceBytes(newline + 1, rest.ByteCount() - newline - 1);
        if (!line.IsEmpty()) {
            detail.Append("\n");
            WriteAgentWord(line, detail, MaxLineBytes);
        }
    }

    return Finish(Move(made), name, detail, out);
}

void AssistantAttachments::SearchActors(StringView text, bool starts, usize limit,
                                        Array<AssistantMention>& out) noexcept {
    if (levels_ == nullptr || !levels_->IsOpen()) {
        return;
    }

    World& world = *levels_->GetWorld();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (out.Size() >= limit) {
            return;
        }

        const auto listed = IsListedInEditor(world, actor);
        AssistantMention mention(allocator_);
        const auto fits = world.With<Actor>(actor, [&](Actor& value) noexcept {
            return Fits(value.Label(), text, starts) && mention.name.TryAssign(value.Label());
        });
        if (!listed || !listed.Value() || !fits || !fits.Value()) {
            return;
        }

        StringBuilder<128> type(allocator_);
        WriteAgentTypeName(world, actor, type);
        mention.actor = actor;
        if (mention.note.TryAssign(type.View())) {
            static_cast<void>(out.TryPushBack(Move(mention)));
        }
    });
}

void AssistantAttachments::SearchAssets(StringView text, bool starts, usize limit,
                                        Array<AssistantMention>& out) noexcept {
    if (assets_ == nullptr || !assets_->IsOpen() || types_ == nullptr) {
        return;
    }

    const AssetIndex& index = assets_->Service().Index();
    for (usize position = 0; position < index.Count() && out.Size() < limit; ++position) {
        const AssetIndexEntry& entry = index.At(position);
        const StringView name = AgentPathName(entry.path.View());
        // 글에 /가 있으면 경로에서 찾는다.
        const StringView where = text.Contains(PathSeparator) ? entry.path.View() : name;
        if (!Fits(where, text, starts)) {
            continue;
        }

        AssistantMention mention(allocator_);
        mention.kind = AgentChatAttachmentKind::Asset;
        const auto type = types_->Acquire(entry.type);
        if (mention.name.TryAssign(name) && mention.path.TryAssign(entry.path.View()) &&
            mention.note.TryAssign(type ? AgentTypeName(type.Value()) : StringView())) {
            static_cast<void>(out.TryPushBack(Move(mention)));
        }
    }
}

void AssistantAttachments::Search(StringView text, usize limit,
                                  Array<AssistantMention>& out) noexcept {
    // 에셋이 많은 이름에도 Actor가 나오고, Actor가 많은 이름에도 에셋이 나오게 절반씩 준다.
    const usize actors = out.Size() + (limit + 1) / 2;
    SearchActors(text, true, actors, out);
    SearchActors(text, false, actors, out);
    SearchAssets(text, true, limit, out);
    SearchAssets(text, false, limit, out);
}

} // namespace rocks::editor
