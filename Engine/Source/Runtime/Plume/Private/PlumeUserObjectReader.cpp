#include <Plume/PlumeUserObjectReader.h>

#include <Core/Diagnostics/Log.h>
#include <Platform/Fatal.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeTypeRegistry.h>

#include "PlumeLog.h"

namespace rocks {

namespace {

// 이름(ASCII 대소문자 무시)이 같은 User 선언이다(없으면 nullptr).
const PlumeSimUserParameter* UserObjectFind(Span<const PlumeSimUserParameter> users,
                                            StringView name) noexcept {
    for (const PlumeSimUserParameter& user : users) {
        if (EqualsIgnoringAsciiCase(user.name, name)) {
            return &user;
        }
    }

    return nullptr;
}

} // namespace

PlumeUserObjectReader::PlumeUserObjectReader(Allocator& allocator) noexcept
    : names_(allocator), types_(allocator) {
}

Result<void> PlumeUserObjectReader::Build(Span<const PlumeUserObjectBinding> bindings,
                                          Span<const PlumeSimUserParameter> users,
                                          StringView label) noexcept {
    names_.Clear();
    types_.Clear();
    auto fail = [this](ErrorCode error) noexcept {
        names_.Clear();
        types_.Clear();
        return Result<void>::Failure(error);
    };

    if (auto reserved = names_.TryReserve(bindings.Size()); !reserved) {
        return fail(reserved.Error());
    }

    if (auto reserved = types_.TryReserve(bindings.Size()); !reserved) {
        return fail(reserved.Error());
    }

    for (const PlumeUserObjectBinding& binding : bindings) {
        (void)types_.TryPushBack(binding.type);
        auto added = names_.TryEmplaceBack(names_.GetAllocator());
        if (!added) {
            return fail(added.Error());
        }

        if (binding.name.IsEmpty()) {
            continue;
        }

        const PlumeSimUserParameter* user = UserObjectFind(users, binding.name);
        if (user == nullptr || user->type != binding.type) {
            Log::Warning(LogPlume,
                         "Plume user parameter {Name} of type {Type} used by {Label} is not "
                         "exposed by the system; the binding is ignored",
                         binding.name, PlumeTypeRegistry::Name(binding.type), label);
            continue;
        }

        if (auto assigned = added.Value()->TryAssign(user->name); !assigned) {
            return fail(assigned.Error());
        }
    }

    return Result<void>::Success();
}

void PlumeUserObjectReader::ResolveUsers(const PlumeParameterStore& users,
                                         Span<int32> indices) const noexcept {
    if (indices.Size() != types_.Size()) {
        platform::Fatal("Plume user object index span differs from the binding count");
    }

    for (usize element = 0; element < types_.Size(); ++element) {
        indices[element] = -1;
        if (names_[element].IsEmpty()) {
            continue;
        }

        auto found = users.FindIndex(names_[element].View());
        if (found && users.TypeAt(found.Value()) == types_[element]) {
            indices[element] = found.Value();
        }
    }
}

ObjectHandle PlumeUserObjectReader::Read(const PlumeParameterStore* users,
                                         Span<const int32> indices, usize element) const noexcept {
    if (indices.Size() != types_.Size() || element >= types_.Size()) {
        platform::Fatal("Plume user object read is outside the binding count");
    }

    const int32 index = indices[element];
    if (users == nullptr || index < 0 || index >= users->Count() ||
        users->TypeAt(index) != types_[element]) {
        return ObjectHandle{};
    }

    return users->ObjectAt(index);
}

StringView PlumeUserObjectReader::NameAt(usize element) const noexcept {
    if (element >= names_.Size()) {
        platform::Fatal("Plume user object name is outside the binding count");
    }

    return names_[element].View();
}

} // namespace rocks
