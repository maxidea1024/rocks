#include "LanguageNames.h"

#include <SparksCompiler/LanguageCatalog.h>

namespace rocks::sparks::detail {

namespace {

using K = LanguageNameKind;

constexpr LanguageName Names[] = {
    {"bool", K::BuiltinType, 0, ""},
    {"int", K::BuiltinType, 0, ""},
    {"float", K::BuiltinType, 0, ""},
    {"int8", K::BuiltinType, 0, ""},
    {"int16", K::BuiltinType, 0, ""},
    {"int32", K::BuiltinType, 0, ""},
    {"int64", K::BuiltinType, 0, "int"},
    {"uint8", K::BuiltinType, 0, ""},
    {"uint16", K::BuiltinType, 0, ""},
    {"uint32", K::BuiltinType, 0, ""},
    {"uint64", K::BuiltinType, 0, ""},
    {"float32", K::BuiltinType, 0, ""},
    {"float64", K::BuiltinType, 0, "float"},
    {"string", K::BuiltinType, 0, ""},
    {"vec2", K::BuiltinType, 0, ""},
    {"vec3", K::BuiltinType, 0, ""},
    {"vec4", K::BuiltinType, 0, ""},
    {"quat", K::BuiltinType, 0, ""},
    {"mat4", K::BuiltinType, 0, ""},
    {"void", K::BuiltinType, 0, ""},
    {"Array", K::PreludeType, 1, ""},
    {"Set", K::PreludeType, 1, ""},
    {"Map", K::PreludeType, 2, ""},
    {"NetArray", K::PreludeType, 1, ""},
    {"NetList", K::PreludeType, 1, ""},
    {"NetMap", K::PreludeType, 2, ""},
    {"NetSet", K::PreludeType, 1, ""},
    {"Result", K::PreludeType, 1, ""},
    {"Soft", K::PreludeType, 1, ""},
    {"Row", K::TypeLiteral, 1, ""},
    {"Class", K::PreludeType, 1, ""},
    {"CVarRef", K::PreludeType, 1, ""},
    {"LoadRequest", K::PreludeType, 1, ""},
    {"Text", K::PreludeType, 0, ""},
    {"Tag", K::TypeLiteral, 0, ""},
    {"TagSet", K::PreludeType, 0, ""},
    {"InputAction", K::PreludeType, 0, ""},
    {"Rotator", K::PreludeType, 0, ""},
    {"Transform", K::PreludeType, 0, ""},
    {"Color", K::PreludeType, 0, ""},
    {"Clock", K::PreludeType, 0, ""},
    {"Object", K::PreludeType, 0, ""},
    {"WorldPosition", K::ReservedType, 0, ""},
    {"NetTimer", K::ReservedType, 0, ""},
    {"NetStopwatch", K::ReservedType, 0, ""},
    {"Log", K::PreludeValue, 0, ""},
    {"Assert", K::PreludeValue, 0, ""},
    {"Math", K::PreludeValue, 0, ""},
    {"Random", K::PreludeValue, 0, ""},
    {"Format", K::PreludeValue, 0, ""},
    {"Parse", K::PreludeValue, 0, ""},
    {"Delay", K::PreludeValue, 0, ""},
    {"NextTick", K::PreludeValue, 0, ""},
    {"NextFixedTick", K::PreludeValue, 0, ""},
    {"All", K::PreludeValue, 0, ""},
    {"Race", K::PreludeValue, 0, ""},
    {"Launch", K::PreludeValue, 0, ""},
    {"Assets", K::PreludeValue, 0, ""},
    {"Saves", K::PreludeValue, 0, ""},
    {"CVars", K::PreludeValue, 0, ""},
    {"Settings", K::PreludeValue, 0, ""},
    {"Action", K::Literal, 0, ""},
    {"Asset", K::Literal, 0, ""},
    {"Loc", K::Literal, 0, ""},
    {"CVar", K::Literal, 0, ""},
};

// schema가 제공하는 예약 이름(핵심 엔진 타입과 엔진 쪽 prelude 타입, 부록 A)이다.
constexpr StringView EngineReservedNames[] = {"Actor",
                                              "Pawn",
                                              "Component",
                                              "SceneComponent",
                                              "ScriptableComponent",
                                              "LevelScript",
                                              "WorldService",
                                              "WidgetController",
                                              "Widget",
                                              "DataAsset",
                                              "PrimitiveComponent",
                                              "World",
                                              "SessionPlayer",
                                              "PlaySession",
                                              "HitResult",
                                              "Error"};

constexpr StringView OnPrefix = "On";

} // namespace

Span<const LanguageName> LanguageNames() noexcept {
    return Span<const LanguageName>(Names, sizeof(Names) / sizeof(Names[0]));
}

CollectionInfo CollectionOfName(StringView name) noexcept {
    struct Entry {
        StringView name;
        CollectionInfo info;
    };
    constexpr Entry Entries[] = {
        {"Array", {CollectionKind::List, false, "Array"}},
        {"Map", {CollectionKind::Map, false, "Map"}},
        {"Set", {CollectionKind::Set, false, "Set"}},
        {"NetArray", {CollectionKind::List, true, "Array"}},
        {"NetList", {CollectionKind::List, true, "Array"}},
        {"NetMap", {CollectionKind::Map, true, "Map"}},
        {"NetSet", {CollectionKind::Set, true, "Set"}},
    };
    for (const Entry& entry : Entries) {
        if (entry.name == name) {
            return entry.info;
        }
    }

    return CollectionInfo{};
}

bool HasElementEvent(const CollectionInfo& collection, BytecodeElementEvent event) noexcept {
    return collection.net && event != BytecodeElementEvent::None &&
           (collection.kind != CollectionKind::Set || event != BytecodeElementEvent::Changed);
}

bool IsLanguageOwnedName(StringView name) noexcept {
    for (const LanguageName& entry : Names) {
        if (entry.name == name) {
            return true;
        }
    }

    return false;
}

bool IsReservedName(StringView name) noexcept {
    if (IsLanguageOwnedName(name) || name == ChangedEventName) {
        return true;
    }

    for (const StringView reserved : EngineReservedNames) {
        if (reserved == name) {
            return true;
        }
    }

    for (const StringView reserved : ContextNames) {
        if (reserved == name) {
            return true;
        }
    }

    for (const StringView reserved : RpcPrefixes) {
        if (reserved == name) {
            return true;
        }
    }

    return false;
}

namespace {

// 언어 소유 이름 밖의 예약 이름 목록을 차례로 훑는다(앞에서 나온 철자는 건너뛴다). visit가 거짓을
// 돌려주면 멈춘다.
template <class Visit>
void VisitReservedNames(Visit&& visit) noexcept {
    StringView seen[sizeof(EngineReservedNames) / sizeof(EngineReservedNames[0]) +
                    sizeof(ContextNames) / sizeof(ContextNames[0]) +
                    sizeof(RpcPrefixes) / sizeof(RpcPrefixes[0]) + 1];
    usize count = 0;
    auto offer = [&](StringView name) noexcept {
        for (usize at = 0; at < count; ++at) {
            if (seen[at] == name) {
                return true;
            }
        }

        seen[count++] = name;
        return visit(name);
    };
    for (const StringView name : EngineReservedNames) {
        if (!offer(name)) {
            return;
        }
    }

    for (const StringView name : ContextNames) {
        if (!offer(name)) {
            return;
        }
    }

    for (const StringView name : RpcPrefixes) {
        if (!offer(name)) {
            return;
        }
    }

    offer(ChangedEventName);
}

} // namespace

uint32 ReservedNameCount() noexcept {
    uint32 count = 0;
    VisitReservedNames([&](StringView) noexcept {
        ++count;
        return true;
    });
    return count;
}

StringView ReservedNameAt(uint32 index) noexcept {
    StringView found;
    uint32 at = 0;
    VisitReservedNames([&](StringView name) noexcept {
        if (at++ == index) {
            found = name;
            return false;
        }

        return true;
    });
    return found;
}

StringView HookForMemberName(StringView name) noexcept {
    for (const LanguageHook& entry : LanguageHooks()) {
        const StringView hook = entry.name;
        if (hook == name) {
            return hook;
        }

        if (name.ByteCount() == OnPrefix.ByteCount() + hook.ByteCount() &&
            StringView(name.Data(), OnPrefix.ByteCount()) == OnPrefix &&
            StringView(name.Data() + OnPrefix.ByteCount(), hook.ByteCount()) == hook) {
            return hook;
        }
    }

    for (const UnityAlias& unity : UnityAliases()) {
        if (unity.hook && unity.unity == name) {
            return unity.rocks;
        }
    }

    return StringView();
}

} // namespace rocks::sparks::detail
