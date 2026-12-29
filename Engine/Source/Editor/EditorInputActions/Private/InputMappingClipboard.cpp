#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorInputActionsLog.h"
#include "InputMappingClipboard.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <InputActions/InputBinding.generated.h>
#include <Object/TypeRegistry.h>
#include <ReflectionText/TextJson.h>

namespace rocks::editor {

namespace {

constexpr StringView MappingsKey = "inputMappings";
constexpr StringView CurvesKey = "curveAssets";
constexpr usize GuidInlineBytes = 40;

reflection_text::TextCodecOptions CopyOptions(ObjectRegistry& registry) noexcept {
    reflection_text::TextCodecOptions options;
    options.use = reflection_text::TextUse::Copy;
    options.names = registry.Names();
    return options;
}

Result<TypeLease> BindingType(ObjectRegistry& registry) noexcept {
    return registry.Types().AcquireValueType(TypeIdOf<input::InputBinding>(), TypeKind::Struct);
}

Result<void> WriteBindings(ObjectRegistry& registry, const ObjectAccessContext& access,
                           Span<const input::InputBinding> bindings, JsonWriter& writer) noexcept {
    const Result<TypeLease> type = BindingType(registry);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    auto written = writer.BeginArray();
    for (usize index = 0; written && index < bindings.Size(); ++index) {
        // 대상 값은 읽기만 한다(ExportJson).
        auto* value = const_cast<input::InputBinding*>(&bindings[index]);
        written = reflection_text::ExportJson(
            reflection_text::AssignmentTarget::Value(registry, access, type.Value(), value,
                                                     registry.ObjectAllocator()),
            writer, CopyOptions(registry));
    }

    return written ? writer.EndArray() : Move(written);
}

Result<void> WriteCurves(Span<const AssetId> curves, JsonWriter& writer) noexcept {
    SystemAllocator scratch;
    auto written = writer.BeginArray();
    for (usize index = 0; written && index < curves.Size(); ++index) {
        StringBuilder<GuidInlineBytes> text(scratch);
        written = text.TryAppendFormat("{}", curves[index].value);
        if (written) {
            written = writer.String(text.View());
        }
    }

    return written ? writer.EndArray() : Move(written);
}

Result<void> ReadBinding(ObjectRegistry& registry, const ObjectAccessContext& access,
                         const TypeLease& type, JsonValue value,
                         Array<input::InputBinding>& out) noexcept {
    SystemAllocator scratch;
    input::InputBinding binding(out.GetAllocator());
    reflection_text::TextDiagnostics diagnostics(scratch);
    auto prepared =
        reflection_text::ImportJson(value,
                                    reflection_text::AssignmentTarget::Value(
                                        registry, access, type, &binding, out.GetAllocator()),
                                    CopyOptions(registry), diagnostics);
    if (!prepared) {
        if (diagnostics.Count() > 0) {
            const reflection_text::TextDiagnostic first = diagnostics.Get(0);
            Log::Warning(LogEditorInputActions,
                         "The copied input mapping has a wrong value at '{Path}' ({Code}): "
                         "{Message}",
                         first.path, reflection_text::TextDiagnosticCodeName(first.code),
                         first.message);
        }

        return Result<void>::Failure(prepared.Error());
    }

    auto published = prepared.Value().Publish();
    return published ? out.TryPushBack(Move(binding)) : Result<void>::Failure(published.Error());
}

Result<void> ReadCurves(JsonValue values, Array<AssetId>& out) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        const JsonValue value = values.At(index);
        const Result<Guid> id = value.IsString()
                                    ? TryParseGuid(value.GetString())
                                    : Result<Guid>::Failure(ErrorCode::InvalidArgument);
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (auto added = out.TryPushBack(AssetId{id.Value()}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool HasMappings(JsonValue root) noexcept {
    return root.IsObject() && root.Find(MappingsKey).IsArray() && root.Find(CurvesKey).IsArray();
}

} // namespace

Result<void> WriteInputMappings(ObjectRegistry& registry, const ObjectAccessContext& access,
                                Span<const input::InputBinding> bindings,
                                Span<const AssetId> curves, StringBuilderBase& out) noexcept {
    JsonWriter writer(out);
    auto written = writer.BeginObject();
    if (written) {
        written = writer.Key(MappingsKey);
    }

    if (written) {
        written = WriteBindings(registry, access, bindings, writer);
    }

    if (written) {
        written = writer.Key(CurvesKey);
    }

    if (written) {
        written = WriteCurves(curves, writer);
    }

    if (written) {
        written = writer.EndObject();
    }

    return written ? writer.Finish() : Move(written);
}

bool IsInputMappingsText(StringView text) noexcept {
    // 클립보드의 글은 대개 남의 것이다. 모양이 다르면 읽어 보지 않는다.
    if (!text.Contains(MappingsKey, StringComparison::CaseSensitive)) {
        return false;
    }

    SystemAllocator scratch;
    JsonDocument document(scratch);
    return document.Parse(text).Succeeded() && HasMappings(document.Root());
}

Result<void> ReadInputMappings(ObjectRegistry& registry, const ObjectAccessContext& access,
                               StringView text, CopiedInputMappings& out) noexcept {
    SystemAllocator scratch;
    JsonDocument document(scratch);
    if (!document.Parse(text).Succeeded() || !HasMappings(document.Root())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Result<TypeLease> type = BindingType(registry);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    CopiedInputMappings read(out.curves.GetAllocator(), out.bindings.GetAllocator());
    const JsonValue bindings = document.Root().Find(MappingsKey);
    for (usize index = 0; index < bindings.Size(); ++index) {
        if (auto added =
                ReadBinding(registry, access, type.Value(), bindings.At(index), read.bindings);
            !added) {
            return added;
        }
    }

    if (auto curves = ReadCurves(document.Root().Find(CurvesKey), read.curves); !curves) {
        return curves;
    }

    out.bindings = Move(read.bindings);
    out.curves = Move(read.curves);
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
