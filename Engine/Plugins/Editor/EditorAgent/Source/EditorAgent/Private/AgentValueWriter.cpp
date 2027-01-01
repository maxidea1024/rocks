#include "AgentValueWriter.h"

#include "AgentFieldNames.h"
#include "AgentStructMembers.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <ReflectionText/TextJson.h>

namespace rocks::editor {

using reflection_text::AssignmentTarget;
using reflection_text::TextCodecContext;
using reflection_text::TextCodecOptions;
using reflection_text::TextDiagnostics;
using reflection_text::TextPath;
using reflection_text::TextSource;

namespace {

constexpr usize RotationAngles = 3;
constexpr usize RotationMembers = 4;

// 단일 값이 아니라 필드를 통째로 바꿔야 하는 종류인지다. Optional은 아니다 — 담긴 값의 종류대로
// 쓰고, 적지 않은 멤버는 그대로 둔다.
bool IsWholeValue(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Array:
    case ValueKind::StaticArray:
    case ValueKind::Map:
    case ValueKind::Set:
        return true;
    default:
        return false;
    }
}

// 첫 진단을 까닭으로 쓴다.
void WriteDiagnostic(const TextDiagnostics& diagnostics, StringView path, ErrorCode error,
                     StringBuilderBase& why) noexcept {
    if (diagnostics.Count() == 0) {
        static_cast<void>(why.TryAppendFormat("{}: {}", path, ErrorCodeName(error)));
        return;
    }

    const reflection_text::TextDiagnostic first = diagnostics.Get(0);
    static_cast<void>(why.TryAppendFormat(
        "{}: {} {}", path, reflection_text::TextDiagnosticCodeName(first.code), first.message));
}

} // namespace

void WriteAgentCommandFailure(const CommandResult& result, StringBuilderBase& out) noexcept {
    static_cast<void>(out.TryAppend(CommandStatusName(result.status)));
    if (result.issue != CommandIssue::None) {
        static_cast<void>(out.TryAppendFormat(" {}", CommandIssueName(result.issue)));
    }

    if (result.error != ErrorCode::None) {
        static_cast<void>(out.TryAppendFormat(" {}", ErrorCodeName(result.error)));
    }
}

TextCodecOptions AgentValueWriter::Options() noexcept {
    TextCodecOptions options;
    options.resolver = &references_;
    options.names = world_.Objects().Names();
    return options;
}

bool AgentValueWriter::HasPath(ObjectHandle object, StringView path) noexcept {
    PropertyPathBuffer parsed;
    return static_cast<bool>(
        ParsePropertyPath(world_.Objects(), world_.Access(), object, path, parsed));
}

bool AgentValueWriter::Write(ObjectHandle object, StringView path, JsonValue value,
                             StringBuilderBase& why) noexcept {
    const auto type = world_.Objects().AcquireType(world_.Access(), object);
    if (!type) {
        static_cast<void>(why.TryAppend("the object no longer exists"));
        return false;
    }

    return WriteAt(Target{.object = object, .type = &type.Value(), .path = path}, value, why);
}

bool AgentValueWriter::WriteAt(const Target& target, JsonValue value,
                               StringBuilderBase& why) noexcept {
    const TextCodecOptions options = Options();
    TextDiagnostics diagnostics(allocator_);
    TextCodecContext context(world_.Objects().Types(), options, diagnostics, allocator_);
    TextPath path;
    const auto resolved = reflection_text::ResolveTextPath(context, *target.type, target.path,
                                                           TextSource::Assignment(0), path);
    if (!resolved || !resolved.Value()) {
        if (diagnostics.Count() != 0 &&
            diagnostics.Get(0).code == reflection_text::TextDiagnosticCode::UnknownProperty) {
            static_cast<void>(why.TryAppendFormat("{}: no such field. ", target.path));
            AgentFieldNames(allocator_, world_).Explain(target.object, target.path, why);
            return false;
        }

        WriteDiagnostic(diagnostics, target.path,
                        resolved ? ErrorCode::InvalidArgument : resolved.Error(), why);
        return false;
    }

    // SlotValueType은 목록 필드에서도 원소의 형식을 주므로, 목록 전체인지는 필드의 종류로 본다.
    const reflection_text::TextSlot& slot = path.slot;
    const ValueKind fieldKind = slot.field && slot.part == reflection_text::TextSlotPart::Field
                                    ? slot.field->value.kind
                                    : ValueKind::Opaque;
    const ValueKind kind =
        IsWholeValue(fieldKind) ? fieldKind : reflection_text::SlotValueType(slot).type.kind;
    if (fieldKind == ValueKind::Optional) {
        if (value.IsNull()) {
            return SetOptional(target, path, false, why);
        }

        // 꺼진 struct는 켠 뒤에 멤버를 쓴다. 켜진 것을 다시 켜면 기본값으로 덮는다.
        if (kind == ValueKind::Struct && !TurnOnOptional(target, path, why)) {
            return false;
        }
    }

    if (kind == ValueKind::Struct) {
        if (value.IsObject()) {
            StringBuilder<256> member(allocator_);
            for (usize index = 0; index < value.Size(); ++index) {
                member.Clear();
                member.AppendFormat("{}.{}", target.path, value.KeyAt(index));
                const Target inner{target.object, target.type, member.View()};
                if (!WriteAt(inner, value.ValueAt(index), why)) {
                    return false;
                }
            }

            return true;
        }

        return value.IsArray() ? WriteMembers(target, path.slot.structView, value, why)
                               : WriteEntity(target, path, value, why);
    }

    // Flags enum은 이름 배열로 보인다.
    if (IsWholeValue(kind) || value.IsArray() || value.IsObject()) {
        return WriteWhole(target, path, value, why);
    }

    if (kind == ValueKind::Text) {
        const TextEditRequest request{.form = TextEditForm::Asset,
                                      .source = value.IsString() ? value.GetString() : StringView(),
                                      .key = {}};
        return Check(target,
                     commands_.SetText(header_, Span<const ObjectHandle>(&target.object, 1),
                                       path.path.View(), Span<const TextEditRequest>(&request, 1)),
                     why);
    }

    const StringView text = value.IsString() ? value.GetString()
                            : value.IsBool() ? (value.GetBool() ? StringView("true") : "false")
                            : value.IsNull() ? StringView("None")
                                             : value.RawNumber();
    return WriteScalar(target, path, text, why);
}

bool AgentValueWriter::SetOptional(const Target& target, const TextPath& path, bool set,
                                   StringBuilderBase& why) noexcept {
    return Check(target,
                 commands_.SetOptional(header_, Span<const ObjectHandle>(&target.object, 1),
                                       path.path.View(), set),
                 why);
}

bool AgentValueWriter::TurnOnOptional(const Target& target, const TextPath& path,
                                      StringBuilderBase& why) noexcept {
    const auto set =
        PathIsOptionalSet(world_.Objects(), world_.Access(), target.object, path.path.View());
    if (!set) {
        static_cast<void>(why.TryAppendFormat("{}: {}", target.path, ErrorCodeName(set.Error())));
        return false;
    }

    return set.Value() || SetOptional(target, path, true, why);
}

bool AgentValueWriter::WriteMembers(const Target& target, StructView view, JsonValue list,
                                    StringBuilderBase& why) noexcept {
    const AgentStructMembers members(view);
    if (members.Count() == 0) {
        static_cast<void>(why.TryAppendFormat("{}: expected an object of members", target.path));
        return false;
    }

    // 회전은 사람이 읽는 각도로 받는다(AgentValueReader와 짝이다).
    const bool angles = members.Count() == RotationMembers && list.Size() == RotationAngles &&
                        target.path.EndsWith("rotation");
    double turned[RotationMembers] = {};
    if (angles) {
        double given[RotationAngles] = {};
        for (usize index = 0; index < RotationAngles; ++index) {
            const JsonValue angle = list.At(index);
            const auto number = angle.IsNumber() ? angle.TryGetDouble()
                                                 : Result<double>::Failure(ErrorCode::TypeMismatch);
            if (!number) {
                static_cast<void>(
                    why.TryAppendFormat("{}: expected [pitch,yaw,roll] in degrees", target.path));
                return false;
            }

            given[index] = number.Value();
        }

        const Quatd rotation = Rotator<double>(given[0], given[1], given[2]).ToQuaternion();
        turned[0] = rotation.x;
        turned[1] = rotation.y;
        turned[2] = rotation.z;
        turned[3] = rotation.w;
    } else if (list.Size() != members.Count()) {
        static_cast<void>(why.TryAppendFormat("{}: expected {} numbers but got {}", target.path,
                                              members.Count(), list.Size()));
        return false;
    }

    const TextCodecOptions options = Options();
    TextDiagnostics diagnostics(allocator_);
    TextCodecContext context(world_.Objects().Types(), options, diagnostics, allocator_);
    StringBuilder<256> member(allocator_);
    StringBuilder<64> number(allocator_);
    for (usize index = 0; index < members.Count(); ++index) {
        member.Clear();
        member.AppendFormat("{}.{}", target.path, members.Name(index));
        const Target inner{target.object, target.type, member.View()};
        if (!angles) {
            if (!WriteAt(inner, list.At(index), why)) {
                return false;
            }

            continue;
        }

        number.Clear();
        number.AppendFormat("{}", turned[index]);
        TextPath path;
        const auto resolved = reflection_text::ResolveTextPath(context, *target.type, member.View(),
                                                               TextSource::Assignment(0), path);
        if (!resolved || !resolved.Value()) {
            WriteDiagnostic(diagnostics, member.View(), ErrorCode::InvalidArgument, why);
            return false;
        }

        if (!WriteScalar(inner, path, number.View(), why)) {
            return false;
        }
    }

    return true;
}

bool AgentValueWriter::WriteScalar(const Target& target, const TextPath& path, StringView text,
                                   StringBuilderBase& why) noexcept {
    const TextCodecOptions options = Options();
    TextDiagnostics diagnostics(allocator_);
    TextCodecContext context(world_.Objects().Types(), options, diagnostics, allocator_);
    FieldValue value(allocator_);
    const auto parsed =
        reflection_text::ParseTextScalar(context, reflection_text::SlotValueType(path.slot), text,
                                         TextSource::Assignment(0), target.path, value);
    if (!parsed || !parsed.Value()) {
        WriteDiagnostic(diagnostics, target.path,
                        parsed ? ErrorCode::InvalidArgument : parsed.Error(), why);
        return false;
    }

    return Check(target,
                 commands_.SetProperty(header_, Span<const ObjectHandle>(&target.object, 1),
                                       path.path.View(), value),
                 why);
}

bool AgentValueWriter::WriteEntity(const Target& target, const TextPath& path, JsonValue value,
                                   StringBuilderBase& why) noexcept {
    ObjectHandle object;
    if (!value.IsNull()) {
        object = value.IsString() ? references_.ObjectOf(value.GetString()) : ObjectHandle{};
        if (object.IsNull()) {
            static_cast<void>(why.TryAppendFormat(
                "{}: expected an object of members, a number list or an object ID", target.path));
            return false;
        }
    }

    return Check(target,
                 commands_.SetEntityReference(header_, Span<const ObjectHandle>(&target.object, 1),
                                              path.path.View(), object),
                 why);
}

bool AgentValueWriter::WriteWhole(const Target& target, const TextPath& path, JsonValue value,
                                  StringBuilderBase& why) noexcept {
    for (usize index = 0; index < path.path.count; ++index) {
        if (path.path.steps[index].selector != PathSelector::None) {
            static_cast<void>(why.TryAppendFormat(
                "{}: set the outermost list instead of a list inside an element", target.path));
            return false;
        }
    }

    // 경로를 객체로 감싼다: `a.b`에 v를 쓰면 {"a":{"b":v}}다. 적지 않은 멤버는 그대로 남는다.
    StringBuilder<1024> text(allocator_);
    usize depth = 0;
    {
        JsonWriter writer(text, JsonWriterOptions{.compact = true});
        StringView rest = target.path;
        StringView name;
        StringView tail;
        while (rest.Split(".", name, tail)) {
            static_cast<void>(writer.BeginObject());
            static_cast<void>(writer.Key(name));
            rest = tail;
            ++depth;
        }

        static_cast<void>(writer.BeginObject());
        static_cast<void>(writer.Key(rest));
        static_cast<void>(writer.Value(value));
        for (usize index = 0; index <= depth; ++index) {
            static_cast<void>(writer.EndObject());
        }

        if (!writer.Finish()) {
            static_cast<void>(why.TryAppendFormat("{}: the value is too large", target.path));
            return false;
        }
    }

    JsonDocument document(allocator_);
    if (!document.Parse(text.View()).Succeeded()) {
        static_cast<void>(why.TryAppendFormat("{}: the value is too large", target.path));
        return false;
    }

    const TextCodecOptions options = Options();
    TextDiagnostics diagnostics(allocator_);
    ErrorCode failed = ErrorCode::None;
    const Guid fields[] = {path.path.steps[0].fieldId};
    const CommandResult result = commands_.EditFields(
        header_, Span<const ObjectHandle>(&target.object, 1), fields,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&](ObjectHandle object, uint32) noexcept -> Result<bool> {
                auto prepared = reflection_text::ImportJson(
                    document.Root(),
                    AssignmentTarget::Live(world_.Objects(), world_.Access(), object), options,
                    diagnostics);
                if (!prepared) {
                    failed = prepared.Error();
                    return Result<bool>::Failure(prepared.Error());
                }

                if (auto published = prepared.Value().Publish(); !published) {
                    failed = published.Error();
                    return Result<bool>::Failure(published.Error());
                }

                return Result<bool>::Success(true);
            }));
    if (failed != ErrorCode::None) {
        WriteDiagnostic(diagnostics, target.path, failed, why);
        return false;
    }

    return Check(target, result, why);
}

bool AgentValueWriter::Check(const Target& target, const CommandResult& result,
                             StringBuilderBase& why) noexcept {
    if (result.IsSuccess()) {
        return true;
    }

    static_cast<void>(why.TryAppendFormat("{}: ", target.path));
    WriteAgentCommandFailure(result, why);
    return false;
}

} // namespace rocks::editor
