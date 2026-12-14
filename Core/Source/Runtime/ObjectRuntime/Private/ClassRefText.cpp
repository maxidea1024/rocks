#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Object/ClassRef.h>
#include <Object/ValueText.h>

namespace rocks {

namespace {

// rocksids 표기의 TypeId 텍스트 길이다(하이픈 없는 32자 소문자 16진).
constexpr usize CompactTypeIdTextBytes = 32;

// TypeId 텍스트(36자 소문자 하이픈 — Guid 표기, 또는 32자 소문자 16진)인지 보고 읽는다.
bool ParseClassTypeIdText(StringView text, TypeId& out) noexcept {
    const usize size = text.ByteCount();
    if (size != detail::GuidTextBytes && size != CompactTypeIdTextBytes) {
        return false;
    }

    for (usize index = 0; index < size; ++index) {
        const char c = text.Data()[index];
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!hex && !(c == '-' && size == detail::GuidTextBytes)) {
            return false;
        }
    }

    auto parsed = TryParseGuid(text);
    if (!parsed) {
        return false;
    }

    out = parsed.Value();
    return true;
}

Result<TypeId> FailClassText(ClassReferenceTextFailure* failure, ClassReferenceTextFailure why,
                             ErrorCode error) noexcept {
    if (failure != nullptr) {
        *failure = why;
    }

    return Result<TypeId>::Failure(error);
}

} // namespace

Result<TypeId> ParseClassReferenceText(TypeRegistry& types, StringView text, TypeId base,
                                       ClassReferenceTextFailure* failure) noexcept {
    if (failure != nullptr) {
        *failure = ClassReferenceTextFailure::None;
    }

    if (EqualsIgnoringAsciiCase(text, StringView("none"))) {
        return Result<TypeId>::Success(TypeId{});
    }

    TypeId id{};
    if (!ParseClassTypeIdText(text, id)) {
        const Span<const char> name(text.Data(), text.ByteCount());
        if (!IsTypeToolName(name)) {
            return FailClassText(failure, ClassReferenceTextFailure::NotATypeName,
                                 ErrorCode::InvalidArgument);
        }

        auto named = types.AcquireByToolName(name);
        if (!named) {
            if (named.Error() == ErrorCode::NotFound) {
                return FailClassText(failure, ClassReferenceTextFailure::UnknownClass,
                                     ErrorCode::NotFound);
            }

            return Result<TypeId>::Failure(named.Error());
        }

        id = named.Value().Schema().id;
    }

    auto acquired = types.Acquire(id);
    if (!acquired) {
        switch (acquired.Error()) {
        case ErrorCode::NotFound:
            return FailClassText(failure, ClassReferenceTextFailure::UnknownClass,
                                 ErrorCode::NotFound);
        case ErrorCode::TypeMismatch:
            return FailClassText(failure, ClassReferenceTextFailure::NotAClass,
                                 ErrorCode::InvalidArgument);
        default:
            return Result<TypeId>::Failure(acquired.Error());
        }
    }

    auto checked = detail::CheckClassReferenceLease(Move(acquired), base, nullptr);
    if (!checked) {
        if (checked.Error() == ErrorCode::InvalidArgument) {
            return FailClassText(failure, ClassReferenceTextFailure::NotDerived,
                                 ErrorCode::InvalidArgument);
        }

        return Result<TypeId>::Failure(checked.Error());
    }

    return Result<TypeId>::Success(id);
}

} // namespace rocks
