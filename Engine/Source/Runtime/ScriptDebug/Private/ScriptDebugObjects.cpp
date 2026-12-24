#include "ScriptDebugFields.h"

#include <Core/Text/Json.h>
#include <Engine/Engine.h>
#include <Localization/TextContext.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <Object/ValueText.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ReflectionText/TextVisit.h>
#include <ScriptDebug/ScriptDebugObjects.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <Tags/Tag.generated.h>
#include <Tags/TagDictionary.h>
#include <World/World.h>

namespace rocks {

using reflection_text::AssignmentTarget;
using reflection_text::TextAssignment;
using reflection_text::TextCodecOptions;

namespace {

// 객체가 아닌 host 값(ScriptHostValueKind 순)의 표기다.
constexpr StringView HostValueNames[] = {"",           "InputAction", "CVarRef",
                                         "Asset",      "LoadRequest", "InputContext",
                                         "LoopHandle", "SaveRequest"};
static_assert(sizeof(HostValueNames) / sizeof(HostValueNames[0]) ==
              static_cast<usize>(ScriptHostValueKind::Count));

StringView ToView(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

// 스크립트가 보는 case 번호는 숨김을 뺀 순번이다.
bool IsHiddenCase(const EnumeratorSchema& entry) noexcept {
    return (entry.flags & static_cast<uint32>(EnumeratorFlags::Hidden)) != 0;
}

// 타입 표기에서 모듈 접두와 `?`를 뺀 이름이다.
StringView PlainTypeName(StringView type) noexcept {
    usize end = type.ByteCount();
    if (end != 0 && type.Data()[end - 1] == '?') {
        --end;
    }

    usize start = end;
    while (start != 0 && type.Data()[start - 1] != ':') {
        --start;
    }

    return type.SliceBytes(start, end - start);
}

// 멈춰 있는 VM의 엔진 struct 버퍼를 그 C++ 값으로 만든 것이다. 소멸 때 놓는다.
class EngineStructValue {
public:
    explicit EngineStructValue(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    ~EngineStructValue() noexcept {
        if (storage_ != nullptr) {
            lease_.StructOps().destroy(storage_);
            static_cast<void>(allocator_.Deallocate(storage_));
        }
    }

    EngineStructValue(const EngineStructValue&) = delete;
    EngineStructValue& operator=(const EngineStructValue&) = delete;

    Result<void> Read(ScriptHost& host, const sparks::VmValueView& value) noexcept {
        const StringView name = PlainTypeName(value.type);
        auto lease = host.Registry().Types().AcquireByToolName(
            Span<const char>(name.Data(), name.ByteCount()));
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (lease.Value().Kind() != TypeKind::Struct) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        lease_ = Move(lease.Value());
        auto layout = host.StructLayoutIndex(lease_.Id());
        if (!layout) {
            return Result<void>::Failure(layout.Error());
        }

        const RuntimeStructOps& ops = lease_.StructOps();
        auto storage = allocator_.Allocate(ops.size, ops.alignment);
        if (!storage) {
            return Result<void>::Failure(storage.Error());
        }

        if (auto made = detail::ConstructValue(ops, storage.Value(), allocator_); !made) {
            static_cast<void>(allocator_.Deallocate(storage.Value()));
            return made;
        }

        storage_ = storage.Value();
        const PathTarget target = PathTarget::Value(lease_, lease_.Struct(), storage_, allocator_)
                                      .AcceptingReadOnlyWrites();
        return host.WriteStructValue(target, layout.Value(), *value.Buffer());
    }

    AssignmentTarget Target(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept {
        return AssignmentTarget::Value(registry, access, lease_, storage_, allocator_);
    }

private:
    Allocator& allocator_;
    TypeLease lease_;
    void* storage_ = nullptr;
};

} // namespace

ScriptDebugObjects::ScriptDebugObjects(Allocator& allocator, Engine& engine,
                                       ScriptSession& session) noexcept
    : allocator_(allocator), engine_(engine), session_(session) {
}

ScriptRuntime* ScriptDebugObjects::Bound() const noexcept {
    ScriptRuntime* const runtime = session_.Runtime();
    return runtime != nullptr && runtime->Host().Bound() ? runtime : nullptr;
}

void ScriptDebugObjects::AppendObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle object, StringBuilderBase& out) const noexcept {
    auto type = registry.AcquireType(access, object);
    if (!type) {
        out.Append("<destroyed>");
        return;
    }

    const TypeSchema& schema = type.Value().Schema();
    out.Append(ToView(schema.toolName.Size() != 0 ? schema.toolName : schema.name));
    StringBuilder<128> name(allocator_);
    if (registry.GetName(access, object, name) && !name.IsEmpty()) {
        out.Append(" ");
        sparks::VmAppendQuoted(name.View(), out);
    }
}

bool ScriptDebugObjects::AppendReference(StringView, uint64 handle,
                                         StringBuilderBase& out) noexcept {
    ScriptRuntime* const runtime = Bound();
    if (runtime == nullptr) {
        return false;
    }

    ScriptHost& host = runtime->Host();
    if (IsScriptHostValue(handle)) {
        const ScriptHostValueKind kind = ScriptHostValueKindOf(handle);
        out.AppendFormat("{} #{}", HostValueNames[static_cast<usize>(kind)],
                         ScriptHostValueIndexOf(handle));
        return true;
    }

    AppendObject(host.Registry(), host.Access(), host.FromVm(handle), out);
    return true;
}

bool ScriptDebugObjects::AppendName(StringView, uint64 value, StringBuilderBase& out) noexcept {
    ScriptRuntime* const runtime = Bound();
    if (runtime == nullptr) {
        return false;
    }

    if (value == 0) {
        out.Append("None");
        return true;
    }

    return runtime->Host().AppendName(value, out);
}

bool ScriptDebugObjects::AppendAsset(uint64 low, uint64 high, StringBuilderBase& out) noexcept {
    // Sparks는 [low, high] 순으로 놓는다(ScriptSoftSlots).
    out.AppendFormat("{}", Guid{high, low});
    return true;
}

bool ScriptDebugObjects::AppendText(uint64 value, StringBuilderBase& out) noexcept {
    const Text* const text = reinterpret_cast<const Text*>(static_cast<usize>(value));
    if (text == nullptr || !text->IsValid()) {
        return text != nullptr;
    }

    const TextContextProvider* const provider = DefaultTextContextProvider();
    auto shown = ResolveText(*text, provider != nullptr ? provider->Acquire()
                                                        : TextContextSnapshot::Source());
    out.Append(shown ? shown.Value().value.View() : text->SourcePattern());
    return true;
}

bool ScriptDebugObjects::AppendEnumCase(StringView type, uint64 value,
                                        StringBuilderBase& out) noexcept {
    ScriptRuntime* const runtime = Bound();
    if (runtime == nullptr) {
        return false;
    }

    const StringView name = PlainTypeName(type);
    auto lease = runtime->Host().Registry().Types().AcquireEnumByName(
        Span<const char>(name.Data(), name.ByteCount()));
    if (!lease) {
        return false;
    }

    uint64 index = 0;
    for (const EnumeratorSchema& entry : lease.Value().Enum().values) {
        if (IsHiddenCase(entry)) {
            continue;
        }

        if (index++ == value) {
            out.Append(ToView(entry.toolName.IsEmpty() ? entry.name : entry.toolName));
            return true;
        }
    }

    return false;
}

bool ScriptDebugObjects::FindEnumCase(StringView type, StringView name, uint64& value) noexcept {
    ScriptRuntime* const runtime = Bound();
    if (runtime == nullptr) {
        return false;
    }

    const StringView plain = PlainTypeName(type);
    auto lease = runtime->Host().Registry().Types().AcquireEnumByName(
        Span<const char>(plain.Data(), plain.ByteCount()));
    if (!lease) {
        return false;
    }

    uint64 index = 0;
    for (const EnumeratorSchema& entry : lease.Value().Enum().values) {
        if (IsHiddenCase(entry)) {
            continue;
        }

        if (ToView(entry.toolName.IsEmpty() ? entry.name : entry.toolName) == name) {
            value = index;
            return true;
        }

        ++index;
    }

    return false;
}

Result<void> ScriptDebugObjects::Fields(const sparks::VmValueView& owner, StringView within,
                                        uint32 first, uint32 count,
                                        Array<ScriptDebugField>& out) noexcept {
    out.Clear();
    ScriptRuntime* const runtime = Bound();
    if (runtime == nullptr || count == 0 ||
        (owner.bank == sparks::BytecodeBank::Ref && IsScriptHostValue(owner.slots[0]))) {
        return Result<void>::Success();
    }

    ScriptHost& host = runtime->Host();
    ObjectRegistry& registry = host.Registry();
    const ObjectAccessContext access = host.Access();
    ObjectAccessScope scope(access);
    TextCodecOptions options;
    options.use = reflection_text::TextUse::Report;
    options.names = registry.Names();
    options.skipFieldsWithoutText = true;
    options.includeTransient = true;
    script_debug_detail::FieldCollector collector(*this, *runtime, options, within, first, count,
                                                  out);
    Result<void> read = Result<void>::Success();
    if (owner.bank == sparks::BytecodeBank::Ref) {
        const ObjectHandle object = host.FromVm(owner.slots[0]);
        auto type = registry.AcquireType(access, object);
        if (!type) {
            return Result<void>::Success(); // 이미 사라졌다(값에 `<destroyed>`라고 적혀 있다)
        }

        // 붙은 instance가 있으면 객체 밖 필드는 스크립트 클래스의 것이고 VM이 이미 보였다.
        if (runtime->Session().Find(owner.slots[0]) != sparks::NoBytecodeIndex) {
            collector.HideExternalFields(type.Value());
        }

        read = VisitValues(AssignmentTarget::Live(registry, access, object), collector, options);
    } else {
        EngineStructValue value(allocator_);
        read = value.Read(host, owner);
        if (read) {
            read = VisitValues(value.Target(registry, access), collector, options);
        }
    }

    return collector.Finish(read);
}

bool ScriptDebugObjects::SetField(uint64 object, StringView path, StringView text,
                                  StringBuilderBase& reason) noexcept {
    ScriptRuntime* const runtime = Bound();
    if (runtime == nullptr || IsScriptHostValue(object)) {
        reason.Append("The fields of this value cannot be changed");
        return false;
    }

    ScriptHost& host = runtime->Host();
    ObjectRegistry& registry = host.Registry();
    const ObjectAccessContext access = host.Access();
    ObjectAccessScope scope(access);
    const ObjectHandle target = host.FromVm(object);
    TextAssignment assignment;
    assignment.path = path;
    assignment.value = text;
    // 사람은 스크립트처럼 적는다: 문자열은 따옴표로, 없는 값은 null로, enum은 `Mode.Hard`로.
    StringBuilder<256> content(allocator_);
    StringBuilder<256> tagPath(allocator_);
    PropertyPathBuffer parsed;
    PathFieldChain chain;
    if (ParsePropertyPath(registry, access, target, path, parsed) &&
        ResolvePathFields(registry, access, target, parsed.View(), chain) && chain.count != 0) {
        const FieldSchema& field = *chain.fields[chain.count - 1];
        const bool optional = field.value.kind == ValueKind::Optional;
        const bool element =
            parsed.steps[parsed.count - 1].selector != PathSelector::None || optional;
        const ValueKind kind = element ? field.element.kind : field.value.kind;
        const TypeId type = element ? field.element.type : field.value.type;
        if (kind == ValueKind::Struct && type == TypeIdOf<tags::Tag>()) {
            const tags::TagDictionary* const tags = host.TagDictionary();
            const tags::TagId tag = tags != nullptr ? tags->Find(text) : tags::TagId{};
            const bool none = text == "None" || text == "null";
            if (!tag.IsValid() && !none) {
                reason.AppendFormat("There is no tag named {}", text);
                return false;
            }

            tagPath.Append(path);
            tagPath.Append(".id");
            assignment.path = tagPath.View();
            content.AppendFormat("{}", none ? Guid{} : tags->IdOf(tag));
            assignment.value = content.View();
        } else if (text == "null") {
            assignment.kind = optional ? reflection_text::AssignmentKind::Unset
                                       : reflection_text::AssignmentKind::Set;
            assignment.value = optional ? StringView() : StringView("none");
        } else if (kind == ValueKind::Utf8String || kind == ValueKind::Name) {
            if (!sparks::VmParseText(text, content)) {
                reason.Append("The text has a wrong escape or an open quote");
                return false;
            }

            assignment.value = content.View();
        } else if (kind == ValueKind::Enum) {
            for (usize at = text.ByteCount(); at-- != 0;) {
                if (text.Data()[at] == '.') {
                    assignment.value = text.SliceBytes(at + 1, text.ByteCount() - at - 1);
                    break;
                }
            }
        }
    }

    TextCodecOptions options;
    options.names = registry.Names();
    options.includeTransient = true;
    reflection_text::TextDiagnostics diagnostics(allocator_);
    auto prepared = reflection_text::PrepareAssignments(
        AssignmentTarget::Live(registry, access, target),
        Span<const TextAssignment>(&assignment, 1), options, diagnostics);
    ErrorCode error = prepared ? ErrorCode::None : prepared.Error();
    if (prepared) {
        const auto published = prepared.Value().Publish();
        error = published ? ErrorCode::None : published.Error();
    }

    if (error == ErrorCode::None) {
        return true;
    }

    if (diagnostics.Count() != 0) {
        reason.Append(diagnostics.Get(0).message);
    } else {
        reason.AppendFormat("The field could not be changed ({})", ErrorCodeName(error));
    }

    return false;
}

void ScriptDebugObjects::DescribeWorld(JsonWriter& writer) noexcept {
    const World* const world = session_.BoundWorld();
    if (world == nullptr) {
        return;
    }

    static_cast<void>(writer.Key("name"));
    static_cast<void>(writer.String(world->Name()));
    static_cast<void>(writer.Key("kind"));
    static_cast<void>(writer.String(StringView(WorldKindName(world->Kind()))));
    static_cast<void>(writer.Key("frame"));
    static_cast<void>(writer.UInt64(engine_.Time().frameIndex));
}

void ScriptDebugObjects::OnResumed(uint64 stoppedNanoseconds) noexcept {
    engine_.ResumeAfterStop(stoppedNanoseconds);
}

} // namespace rocks
