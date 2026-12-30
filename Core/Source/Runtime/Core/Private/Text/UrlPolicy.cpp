#include <Core/Text/UrlPolicy.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/Uri.h>

namespace rocks {

namespace {

constexpr LogCategory LogUrlPolicy{"Core.UrlPolicy"};
// 생성 때 다는 허용 스킴이다.
constexpr StringView DefaultUrlSchemes[] = {"http", "https", "mailto"};

// 스킴 이름이 RFC 3986 문법(콜론 없이)이고 두 글자 이상인지다. "x:"로 문법을 검사한다.
bool IsAllowableScheme(StringView scheme) noexcept {
    if (scheme.ByteCount() < 2) {
        return false;
    }

    for (usize i = 0; i < scheme.ByteCount(); ++i) {
        const char c = scheme.Data()[i];
        const bool alpha = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        const bool digit = c >= '0' && c <= '9';
        if (!alpha && (i == 0 || (!digit && c != '+' && c != '-' && c != '.'))) {
            return false;
        }
    }

    return true;
}

} // namespace

const char* UrlVerdictName(UrlVerdict verdict) noexcept {
    switch (verdict) {
    case UrlVerdict::Allowed:
        return "Allowed";
    case UrlVerdict::Empty:
        return "Empty";
    case UrlVerdict::TooLong:
        return "TooLong";
    case UrlVerdict::Malformed:
        return "Malformed";
    case UrlVerdict::NoScheme:
        return "NoScheme";
    case UrlVerdict::DriveLetter:
        return "DriveLetter";
    case UrlVerdict::SchemeNotAllowed:
        return "SchemeNotAllowed";
    }

    return "Unknown";
}

UrlPolicy::UrlPolicy(Allocator& allocator) noexcept : schemes_(allocator) {
    for (const StringView scheme : DefaultUrlSchemes) {
        if (auto added = AllowScheme(scheme); !added) {
            Log::Warning(LogUrlPolicy,
                         "The default URL scheme {Scheme} could not be stored ({Error}); URLs "
                         "with it are refused",
                         scheme, ErrorCodeName(added.Error()));
        }
    }
}

UrlVerdict UrlPolicy::Check(StringView url) const noexcept {
    if (url.IsEmpty()) {
        return UrlVerdict::Empty;
    }

    if (url.ByteCount() > MaxUrlBytes) {
        return UrlVerdict::TooLong;
    }

    // 문법은 Core URI 파서가 본다(공백·제어 문자·큰따옴표·비ASCII·잘못된 %HH).
    const Result<UriView> parsed = TryParseUri(url);
    if (!parsed) {
        return UrlVerdict::Malformed;
    }

    const StringView scheme = parsed.Value().scheme;
    if (scheme.IsEmpty()) {
        return UrlVerdict::NoScheme;
    }

    if (scheme.ByteCount() == 1) {
        return UrlVerdict::DriveLetter;
    }

    return IsSchemeAllowed(scheme) ? UrlVerdict::Allowed : UrlVerdict::SchemeNotAllowed;
}

Result<void> UrlPolicy::AllowScheme(StringView scheme) noexcept {
    if (!IsAllowableScheme(scheme)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (IsSchemeAllowed(scheme)) {
        return Result<void>::Success();
    }

    String copy(schemes_.GetAllocator());
    if (auto assigned = copy.TryAssign(scheme); !assigned) {
        return assigned;
    }

    return schemes_.TryPushBack(Move(copy));
}

bool UrlPolicy::DisallowScheme(StringView scheme) noexcept {
    for (usize i = 0; i < schemes_.Size(); ++i) {
        if (EqualsIgnoringAsciiCase(schemes_[i].View(), scheme)) {
            return static_cast<bool>(schemes_.TryRemoveAt(i));
        }
    }

    return false;
}

bool UrlPolicy::IsSchemeAllowed(StringView scheme) const noexcept {
    for (const String& allowed : schemes_) {
        if (EqualsIgnoringAsciiCase(allowed.View(), scheme)) {
            return true;
        }
    }

    return false;
}

usize UrlPolicy::SchemeCount() const noexcept {
    return schemes_.Size();
}

} // namespace rocks
