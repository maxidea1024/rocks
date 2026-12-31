#include "AnimationEventText.h"

#include "../EditorAnimationLog.h"

#include <Animation/AnimationClip.generated.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ReflectionText/TextJson.h>
#include <ToolElements/Editing/JsonMarker.h>

// {"rocksAnimationEvents":1,"source":"…","events":[{"time":1.5,"name":"Hit","settings":{…},…}]}
namespace rocks::editor {

namespace animation_event_text {

constexpr StringView MarkerKey = "rocksAnimationEvents";
constexpr StringView SourceKey = "source";
constexpr StringView EventsKey = "events";
constexpr int64 TextVersion = 1;

Result<void> Corrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

bool IsUsable(const ClipEvent& event) noexcept {
    // 비교 방향 덕분에 NaN도 걸린다.
    return math::IsFinite(event.time) && event.time >= 0.0f && math::IsFinite(event.duration) &&
           event.duration >= 0.0f && math::IsFinite(event.triggerChance) &&
           math::IsFinite(event.triggerWeightThreshold);
}

// 이벤트 하나를 리플렉션 글로 쓰고 읽는 데 드는 것이다.
class EventCodec final {
public:
    EventCodec(EditorPackageSet& packages, Allocator& allocator) noexcept
        : registry_(packages.Registry()), access_(packages.Access()), allocator_(allocator),
          type_(registry_.Types().AcquireStructByNative(NativeTypeKey<ClipEvent>())) {
        options_.use = reflection_text::TextUse::Copy;
        options_.names = registry_.Names();
    }

    Result<void> Write(ClipEvent& event, JsonWriter& writer) noexcept {
        return type_ ? reflection_text::ExportJson(Target(event), writer, options_)
                     : Result<void>::Failure(type_.Error());
    }

    Result<void> Read(JsonValue value, ClipEvent& out) noexcept {
        if (!type_) {
            return Result<void>::Failure(type_.Error());
        }

        reflection_text::TextDiagnostics diagnostics(allocator_);
        auto prepared = reflection_text::ImportJson(value, Target(out), options_, diagnostics);
        Result<void> done = Result<void>::Success();
        if (!prepared) {
            done = Result<void>::Failure(prepared.Error());
        } else if (auto published = prepared.Value().Publish(); !published) {
            done = Result<void>::Failure(published.Error());
        }

        if (diagnostics.Count() != 0) {
            const reflection_text::TextDiagnostic first = diagnostics.Get(0);
            Log::Warning(LogEditorAnimation,
                         "A copied event is not valid: {Problem} at \"{Path}\": {Message}",
                         reflection_text::TextDiagnosticCodeName(first.code), first.path,
                         first.message);
        }

        const bool isOutOfMemory = !done && done.Error() == ErrorCode::OutOfMemory;
        return done || isOutOfMemory ? Move(done) : Corrupt();
    }

private:
    reflection_text::AssignmentTarget Target(ClipEvent& event) noexcept {
        return reflection_text::AssignmentTarget::Value(registry_, access_, type_.Value(), &event,
                                                        allocator_);
    }

    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    Allocator& allocator_;
    Result<TypeLease> type_;
    reflection_text::TextCodecOptions options_{};
};

Result<void> Read(EditorPackageSet& packages, const JsonValue& root,
                  AnimationCopiedEvents& out) noexcept {
    const JsonValue version = root.IsObject() ? root.Find(MarkerKey) : JsonValue();
    if (!version.IsNumber()) {
        return Corrupt();
    }

    if (const auto number = version.TryGetInt64(); !number || number.Value() != TextVersion) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const JsonValue source = root.Find(SourceKey);
    const JsonValue events = root.Find(EventsKey);
    if (!source.IsString() || !events.IsArray() || events.Size() == 0 ||
        events.Size() > MaxCopiedAnimationEvents) {
        return Corrupt();
    }

    const auto id = AssetId::TryParse(source.GetString());
    if (!id) {
        return Corrupt();
    }

    out.source = id.Value();
    EventCodec codec(packages, out.events.GetAllocator());
    for (usize index = 0; index < events.Size(); ++index) {
        ClipEvent event;
        if (!events.At(index).IsObject()) {
            return Corrupt();
        }

        if (auto read = codec.Read(events.At(index), event); !read) {
            return read;
        }

        if (!IsUsable(event)) {
            return Corrupt();
        }

        if (auto added = out.events.TryPushBack(Move(event)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace animation_event_text

Result<void> WriteAnimationEventText(EditorPackageSet& packages, AnimationCopiedEvents& copied,
                                     StringBuilderBase& out) noexcept {
    using namespace animation_event_text;
    bool isWritable = !copied.events.IsEmpty() && copied.events.Size() <= MaxCopiedAnimationEvents;
    for (const ClipEvent& event : copied.events) {
        isWritable = isWritable && IsUsable(event);
    }

    if (!isWritable) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StringBuilder<> source(copied.events.GetAllocator());
    if (auto written = source.TryAppendFormat("{}", copied.source); !written) {
        return written;
    }

    // 여기서 버린 쓰기 오류는 writer가 기억하고 Finish가 준다.
    JsonWriterOptions options;
    options.compact = true;
    JsonWriter writer(out, options);
    (void)writer.BeginObject();
    (void)writer.Key(MarkerKey);
    (void)writer.Int64(TextVersion);
    (void)writer.Key(SourceKey);
    (void)writer.String(source.View());
    (void)writer.Key(EventsKey);
    (void)writer.BeginArray();
    EventCodec codec(packages, copied.events.GetAllocator());
    for (ClipEvent& event : copied.events) {
        if (auto written = codec.Write(event, writer); !written) {
            return written;
        }
    }

    (void)writer.EndArray();
    (void)writer.EndObject();
    return writer.Finish();
}

bool IsAnimationEventText(StringView text) noexcept {
    return ui::StartsWithJsonKey(text, animation_event_text::MarkerKey);
}

Result<void> ReadAnimationEventText(EditorPackageSet& packages, StringView text,
                                    AnimationCopiedEvents& out) noexcept {
    out.source = {};
    out.events.Clear();
    JsonDocument document(out.events.GetAllocator());
    if (const JsonError error = document.Parse(text); !error.Succeeded()) {
        return Result<void>::Failure(error.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    auto read = animation_event_text::Read(packages, document.Root(), out);
    if (!read) {
        out.source = {};
        out.events.Clear();
    }

    return read;
}

} // namespace rocks::editor
