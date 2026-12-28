#include <AssetRuntime/PerPlatformBool.generated.h>
#include <AssetRuntime/PerPlatformFloat.generated.h>
#include <AssetRuntime/PerPlatformInt32.generated.h>
#include <AssetRuntime/PerPlatformResolver.h>
#include <Base/Compiler.h>
#include <Core/Text/NamePool.h>

// 쿠킹이 저장하는 플랫폼별 값을 푸는 곳이다(Docs/Design/VirtualTexture 5.4절).
namespace rocks {

bool IsPerPlatformType(TypeId type) noexcept {
    return type == GeneratedType<PerPlatformBool>::Id() ||
           type == GeneratedType<PerPlatformFloat>::Id() ||
           type == GeneratedType<PerPlatformInt32>::Id();
}

#if ROCKS_WITH_EDITOR_DATA
namespace {

PerPlatformFields FieldsOfSchema(const TypeSchema& schema) noexcept {
    PerPlatformFields found;
    for (const FieldSchema& field : schema.fields) {
        const StringView name(field.name.Data(), field.name.Size());
        if (name == "defaultValue") {
            found.defaultValue = field.id;
        } else if (name == "perPlatform") {
            found.perPlatform = field.id;
        }
    }

    return found;
}

} // namespace

PerPlatformFields PerPlatformFieldsOf(TypeId type) noexcept {
    if (type == GeneratedType<PerPlatformBool>::Id()) {
        return FieldsOfSchema(GeneratedType<PerPlatformBool>::Schema());
    }

    if (type == GeneratedType<PerPlatformFloat>::Id()) {
        return FieldsOfSchema(GeneratedType<PerPlatformFloat>::Schema());
    }

    if (type == GeneratedType<PerPlatformInt32>::Id()) {
        return FieldsOfSchema(GeneratedType<PerPlatformInt32>::Schema());
    }

    return PerPlatformFields{};
}
#endif

PerPlatformResolver::PerPlatformResolver(Allocator& allocator) noexcept
    : boolean_(allocator), number_(allocator), integer_(allocator) {
}

Result<void> PerPlatformResolver::Begin(const NamePool* names, StringView profileId) noexcept {
    active_ = false;
    profile_ = Name{};
    if (profileId.IsEmpty()) {
        return Result<void>::Success();
    }

    if (names != nullptr) {
        auto found = names->TryFind(profileId);
        if (found) {
            profile_ = found.Value();
        } else if (found.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(found.Error());
        }
    }

    active_ = true;
    return Result<void>::Success();
}

const void* PerPlatformResolver::Substitute(TypeId type, const void* in) noexcept {
    if (!active_) {
        return in;
    }

    if (type == GeneratedType<PerPlatformBool>::Id()) {
        boolean_.defaultValue = static_cast<const PerPlatformBool*>(in)->Resolve(profile_);
        return &boolean_;
    }

    if (type == GeneratedType<PerPlatformFloat>::Id()) {
        number_.defaultValue = static_cast<const PerPlatformFloat*>(in)->Resolve(profile_);
        return &number_;
    }

    if (type == GeneratedType<PerPlatformInt32>::Id()) {
        integer_.defaultValue = static_cast<const PerPlatformInt32*>(in)->Resolve(profile_);
        return &integer_;
    }

    return in;
}

} // namespace rocks
