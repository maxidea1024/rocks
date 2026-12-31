#include "AgentValueReader.h"

#include "AgentStructMembers.h"

#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ReflectionText/TextJson.h>
#include <ReflectionText/TextValue.h>

namespace rocks::editor {

using reflection_text::AssignmentTarget;
using reflection_text::TextCodecContext;
using reflection_text::TextCodecOptions;
using reflection_text::TextDiagnostics;

namespace {

constexpr usize RotationMembers = 4;
// 회전 각도는 0.001도까지만 쓴다.
constexpr double AngleSteps = 1000.0;

// 다른 줄이 이미 말하는 필드다(이름과 부모는 객체 줄, component는 저마다의 줄). GUID는 번호가
// 대신한다.
constexpr StringView FieldsShownElsewhere[] = {"label",      "components", "rootComponent",
                                               "entityGuid", "folderId",   "attachParent"};

bool IsShownElsewhere(StringView path) noexcept {
    for (const StringView field : FieldsShownElsewhere) {
        if (path == field) {
            return true;
        }
    }

    return false;
}

// 숫자만 든 작은 객체인지다.
bool IsNumberGroup(JsonValue value) noexcept {
    if (!value.IsObject() || value.Size() < 2 || value.Size() > AgentStructMembers::MaxMembers) {
        return false;
    }

    for (usize index = 0; index < value.Size(); ++index) {
        if (!value.ValueAt(index).IsNumber()) {
            return false;
        }
    }

    return true;
}

// 값을 double로 읽는다(앞에서 숫자인 것을 봤다).
double NumberOf(JsonValue value) noexcept {
    const auto read = value.TryGetDouble();
    return read ? read.Value() : 0.0;
}

double ShortAngle(double degrees) noexcept {
    const double rounded = math::Round(degrees * AngleSteps) / AngleSteps;
    return rounded == 0.0 ? 0.0 : rounded;
}

// x·y·z·w가 단위 길이면 회전으로 보고 [pitch,yaw,roll]로 쓴다. 회전이 아니면 거짓이다.
bool WriteRotation(StringView path, JsonValue value, StringBuilderBase& out) noexcept {
    const JsonValue x = value.Find("x");
    const JsonValue y = value.Find("y");
    const JsonValue z = value.Find("z");
    const JsonValue w = value.Find("w");
    if (value.Size() != RotationMembers || !path.EndsWith("rotation") || !x.IsValid() ||
        !y.IsValid() || !z.IsValid() || !w.IsValid()) {
        return false;
    }

    const Quatd rotation(NumberOf(x), NumberOf(y), NumberOf(z), NumberOf(w));
    const auto angles = Rotator<double>::TryFromQuaternion(rotation);
    if (!angles) {
        return false;
    }

    const Rotator<double>& turn = angles.Value();
    static_cast<void>(out.TryAppendFormat("[{},{},{}]", ShortAngle(turn.pitch),
                                          ShortAngle(turn.yaw), ShortAngle(turn.roll)));
    return true;
}

// 마지막 단계를 뺀 앞 경로다. 한 단계뿐이면 빈 글이다.
StringView ParentPath(StringView path) noexcept {
    for (usize index = path.ByteCount(); index > 0; --index) {
        if (path.Data()[index - 1] == '.') {
            return StringView(path.Data(), index - 1);
        }
    }

    return {};
}

// 필드 이름만 든 경로를 따라간다. 없으면 무효 값이다.
JsonValue FollowPath(JsonValue root, StringView path) noexcept {
    JsonValue value = root;
    usize begin = 0;
    for (usize index = 0; index <= path.ByteCount() && value.IsValid(); ++index) {
        if (index != path.ByteCount() && path.Data()[index] != '.') {
            continue;
        }

        value = value.Find(path.SliceBytes(begin, index - begin));
        begin = index + 1;
    }

    return value;
}

} // namespace

bool AgentValueReader::Export(ObjectHandle object, JsonDocument& json) noexcept {
    StringBuilder<1024> text(allocator_);
    JsonWriter writer(text, JsonWriterOptions{.compact = true});
    TextCodecOptions options;
    options.resolver = &references_;
    options.names = world_.Objects().Names();
    const auto target = AssignmentTarget::Live(world_.Objects(), world_.Access(), object);
    return reflection_text::ExportJson(target, writer, options) && writer.Finish() &&
           json.Parse(text.View()).Succeeded();
}

bool AgentValueReader::WriteNumbers(ObjectHandle object, StringView path, JsonValue value,
                                    StringBuilderBase& out) noexcept {
    ObjectRegistry& registry = world_.Objects();
    const auto type = registry.AcquireType(world_.Access(), object);
    PropertyPathBuffer parsed;
    reflection_text::TextSlot slot;
    if (!type || !ParsePropertyPath(registry, world_.Access(), object, path, parsed) ||
        !reflection_text::DescribeTextPath(type.Value(), parsed.View(), slot)) {
        return false;
    }

    // JSON의 키는 필드 ID 순이다. 배열은 이름이 없으므로 선언 순서로 쓴다.
    const AgentStructMembers members(slot.structView);
    if (members.Count() != value.Size()) {
        return false;
    }

    StringBuilder<128> numbers(allocator_);
    for (usize index = 0; index < members.Count(); ++index) {
        const JsonValue number = value.Find(members.Name(index));
        if (!number.IsValid()) {
            return false;
        }

        numbers.Append(index == 0 ? "[" : ",");
        numbers.Append(number.RawNumber());
    }

    numbers.Append("]");
    static_cast<void>(out.TryAppend(numbers.View()));
    return true;
}

void AgentValueReader::WriteLine(ObjectHandle object, StringView path, JsonValue value,
                                 StringBuilderBase& out) noexcept {
    static_cast<void>(out.TryAppendFormat(" {} ", path));
    if (IsNumberGroup(value) &&
        (WriteRotation(path, value, out) || WriteNumbers(object, path, value, out))) {
        static_cast<void>(out.TryAppend("\n"));
        return;
    }

    if (value.IsString()) {
        // 한 줄 안에 있도록 이스케이프한 글을 쓴다.
        JsonWriter writer(out, JsonWriterOptions{.compact = true});
        static_cast<void>(writer.String(value.GetString()));
    } else {
        JsonWriter writer(out, JsonWriterOptions{.compact = true});
        static_cast<void>(writer.Value(value));
    }

    static_cast<void>(out.TryAppend("\n"));
}

void AgentValueReader::WriteScalar(ObjectHandle object, const TypeLease& type, PropertyPath path,
                                   StringView text, StringBuilderBase& out) noexcept {
    static_cast<void>(out.TryAppendFormat(" {} ", text));
    reflection_text::TextSlot slot;
    FieldValue value(allocator_);
    TextCodecOptions options;
    options.resolver = &references_;
    options.names = world_.Objects().Names();
    TextDiagnostics diagnostics(allocator_);
    TextCodecContext context(world_.Objects().Types(), options, diagnostics, allocator_);
    if (!reflection_text::DescribeTextPath(type, path, slot) ||
        !PathRead(world_.Objects(), world_.Access(), object, path, value) ||
        !reflection_text::FormatTextScalar(context, reflection_text::SlotValueType(slot), value,
                                           out)) {
        static_cast<void>(out.TryAppend("(not readable as text)"));
    }

    static_cast<void>(out.TryAppend("\n"));
}

void AgentValueReader::WriteChanged(ObjectHandle object, StringBuilderBase& out) noexcept {
    ObjectRegistry& registry = world_.Objects();
    const ObjectAccessContext access = world_.Access();
    const auto type = registry.AcquireType(access, object);
    const auto baseline = AcquireObjectBaseline(registry, access, object,
                                                ClassDefaultsConfiguration::Editor, allocator_);
    if (!type || !baseline || !baseline.Value().baseline.present) {
        // 견줄 기본값이 없는 타입이다.
        WriteAll(object, out);
        return;
    }

    Array<PropertyPathBuffer> changed(allocator_);
    if (!FindChangedFields(registry, access, object, baseline.Value().baseline, allocator_,
                           changed)) {
        WriteAll(object, out);
        return;
    }

    JsonDocument json(allocator_);
    const bool readable = !changed.IsEmpty() && Export(object, json);
    const usize start = out.ByteCount();
    String path(allocator_);
    String last(allocator_);
    for (const PropertyPathBuffer& entry : changed) {
        if (out.ByteCount() - start > MaxObjectBytes) {
            static_cast<void>(out.TryAppend(" ... more values; use paths\n"));
            return;
        }

        if (!FormatPropertyPath(registry, access, object, entry.View(), path) ||
            IsShownElsewhere(path.View())) {
            continue;
        }

        if (!readable) {
            WriteScalar(object, type.Value(), entry.View(), path.View(), out);
            continue;
        }

        // 벡터의 한 축만 달라도 세 축을 한 줄로 쓴다. 축은 스키마 순서로 이어서 온다.
        StringView shown = path.View();
        const StringView parent = ParentPath(shown);
        if (!parent.IsEmpty() && IsNumberGroup(FollowPath(json.Root(), parent))) {
            shown = parent;
        }

        if (shown == last.View()) {
            continue;
        }

        const JsonValue value = FollowPath(json.Root(), shown);
        // 저장하지 않는 필드는 JSON에 없다.
        if (value.IsValid()) {
            WriteLine(object, shown, value, out);
        }

        static_cast<void>(last.TryAssign(shown));
    }
}

void AgentValueReader::WriteAll(ObjectHandle object, StringBuilderBase& out) noexcept {
    JsonDocument json(allocator_);
    if (!Export(object, json)) {
        static_cast<void>(out.TryAppend(" (some values have no text form; ask for paths)\n"));
        return;
    }

    const usize start = out.ByteCount();
    const JsonValue root = json.Root();
    StringBuilder<128> path(allocator_);
    for (usize index = 0; index < root.Size(); ++index) {
        if (out.ByteCount() - start > MaxObjectBytes) {
            static_cast<void>(out.TryAppend(" ... more values; use paths\n"));
            return;
        }

        const JsonValue value = root.ValueAt(index);
        if (IsShownElsewhere(root.KeyAt(index))) {
            continue;
        }

        if (!value.IsObject() || IsNumberGroup(value)) {
            WriteLine(object, root.KeyAt(index), value, out);
            continue;
        }

        // struct는 한 단계 풀어 쓴다. 안쪽 벡터도 배열로 줄어든다.
        for (usize member = 0; member < value.Size(); ++member) {
            path.Clear();
            path.AppendFormat("{}.{}", root.KeyAt(index), value.KeyAt(member));
            WriteLine(object, path.View(), value.ValueAt(member), out);
        }
    }
}

bool AgentValueReader::WritePath(ObjectHandle object, StringView path,
                                 StringBuilderBase& out) noexcept {
    ObjectRegistry& registry = world_.Objects();
    PropertyPathBuffer parsed;
    String shown(allocator_); // 스키마에 적힌 대소문자의 경로다
    if (!ParsePropertyPath(registry, world_.Access(), object, path, parsed) ||
        !FormatPropertyPath(registry, world_.Access(), object, parsed.View(), shown)) {
        return false;
    }

    JsonDocument json(allocator_);
    if (Export(object, json)) {
        const JsonValue value = FollowPath(json.Root(), shown.View());
        if (value.IsValid()) {
            WriteLine(object, shown.View(), value, out);
            return true;
        }
    }

    // 원소 경로(`points[0]`)이거나 JSON에 없는 값이다.
    const auto type = registry.AcquireType(world_.Access(), object);
    if (!type) {
        return false;
    }

    WriteScalar(object, type.Value(), parsed.View(), shown.View(), out);
    return true;
}

} // namespace rocks::editor
