#include <ScriptRuntime/ScriptValueNames.h>

#include <Core/Guid.h>
#include <Localization/TextContext.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptHost.h>
#include <SparksVm/Vm.h>

// VM 값의 표기에 쓰는 엔진 이름이다(Docs/Design/SparksDebugger.ko.md 4.5절).
namespace rocks {

namespace {

// 객체가 아닌 host 값(ScriptHostValueKind 순)의 표기다.
constexpr StringView HostValueNames[] = {
    "",           "InputAction", "CVarRef",     "Asset",         "LoadRequest",  "InputContext",
    "LoopHandle", "SaveRequest", "LoadRequest", "StreamingHold", "RenderTarget", "DynamicMaterial"};
static_assert(sizeof(HostValueNames) / sizeof(HostValueNames[0]) ==
              static_cast<usize>(ScriptHostValueKind::Count));

StringView ToView(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

// 스크립트가 보는 case 번호는 숨김을 뺀 순번이다.
bool IsHiddenCase(const EnumeratorSchema& entry) noexcept {
    return (entry.flags & static_cast<uint32>(EnumeratorFlags::Hidden)) != 0;
}

// Sparks의 `Error`는 VM이 정한 형식이라 엔진 enum이 없다.
constexpr StringView ErrorTypeName = "Error";

} // namespace

StringView ScriptValueNames::PlainTypeName(StringView type) noexcept {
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

void ScriptValueNames::AppendObject(ObjectHandle object, StringBuilderBase& out) const noexcept {
    ObjectRegistry& registry = host_.Registry();
    const ObjectAccessContext& access = host_.Access();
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

bool ScriptValueNames::AppendReference(StringView, uint64 handle, StringBuilderBase& out) noexcept {
    if (IsScriptHostValue(handle)) {
        const ScriptHostValueKind kind = ScriptHostValueKindOf(handle);
        out.AppendFormat("{} #{}", HostValueNames[static_cast<usize>(kind)],
                         ScriptHostValueIndexOf(handle));
        return true;
    }

    AppendObject(host_.FromVm(handle), out);
    return true;
}

bool ScriptValueNames::AppendName(StringView, uint64 value, StringBuilderBase& out) noexcept {
    if (value == 0) {
        out.Append("None");
        return true;
    }

    return host_.AppendName(value, out);
}

bool ScriptValueNames::AppendAsset(uint64 low, uint64 high, StringBuilderBase& out) noexcept {
    // Sparks는 [low, high] 순으로 놓는다(ScriptSoftSlots).
    out.AppendFormat("{}", Guid{high, low});
    return true;
}

bool ScriptValueNames::AppendText(uint64 value, StringBuilderBase& out) noexcept {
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

bool ScriptValueNames::AppendEnumCase(StringView type, uint64 value,
                                      StringBuilderBase& out) noexcept {
    const StringView name = PlainTypeName(type);
    if (name == ErrorTypeName) {
        const StringView shown =
            sparks::VmScriptErrorName(static_cast<sparks::VmScriptError>(value));
        out.Append(shown);
        return !shown.IsEmpty();
    }

    auto lease =
        host_.Registry().Types().AcquireEnumByName(Span<const char>(name.Data(), name.ByteCount()));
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

bool ScriptValueNames::FindEnumCase(StringView type, StringView name, uint64& value) noexcept {
    const StringView plain = PlainTypeName(type);
    if (plain == ErrorTypeName) {
        for (value = 0;; ++value) {
            const StringView shown =
                sparks::VmScriptErrorName(static_cast<sparks::VmScriptError>(value));
            if (shown.IsEmpty() || shown == name) {
                return !shown.IsEmpty();
            }
        }
    }

    auto lease = host_.Registry().Types().AcquireEnumByName(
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

} // namespace rocks
