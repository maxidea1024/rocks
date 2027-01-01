#include "AgentChatSay.h"

#include "AgentChatJson.h"

#include <Core/Encoding/Base64.h>

namespace rocks::editor {

namespace {

constexpr StringView PngType = "image/png";

void WriteText(StringView text, JsonWriter& json) noexcept {
    static_cast<void>(json.BeginObject());
    AgentChatPut(json, "type", "text");
    AgentChatPut(json, "text", text);
    static_cast<void>(json.EndObject());
}

Result<void> WriteImage(Span<const uint8> png, AgentChatImageForm form, Allocator& scratch,
                        JsonWriter& json) noexcept {
    const auto size = Base64EncodedSize(png.Size());
    Array<char> encoded(scratch);
    Result<void> made =
        size ? encoded.TryResize(size.Value()) : Result<void>::Failure(size.Error());
    if (!made) {
        return made;
    }

    if (auto written = TryBase64Encode(png, encoded.View()); !written) {
        return Result<void>::Failure(written.Error());
    }

    const StringView data(encoded.Data(), encoded.Size());
    static_cast<void>(json.BeginObject());
    AgentChatPut(json, "type", "image");
    if (form == AgentChatImageForm::Acp) {
        AgentChatPut(json, "mimeType", PngType);
        AgentChatPut(json, "data", data);
    } else {
        AgentChatOpenObject(json, "source");
        AgentChatPut(json, "type", "base64");
        AgentChatPut(json, "media_type", PngType);
        AgentChatPut(json, "data", data);
        static_cast<void>(json.EndObject());
    }

    return json.EndObject();
}

} // namespace

Result<void> AgentChatWriteSay(const AgentChatSay& say, AgentChatImageForm form, Allocator& scratch,
                               JsonWriter& json) noexcept {
    static_cast<void>(json.BeginArray());
    if (!say.context.IsEmpty()) {
        WriteText(say.context, json);
    }

    for (const AgentChatAttachment& attachment : say.attachments) {
        if (attachment.kind == AgentChatAttachmentKind::Image && !attachment.image.IsEmpty()) {
            if (auto written = WriteImage(attachment.image.View(), form, scratch, json); !written) {
                return written;
            }
        }
    }

    if (!say.text.IsEmpty()) {
        WriteText(say.text, json);
    }

    return json.EndArray();
}

} // namespace rocks::editor
