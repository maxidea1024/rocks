#include "AssetImportCompanionPath.h"

#include <AssetDatabase/DuplicateNameSequence.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/String.h>

namespace rocks::asset_database_detail {

namespace {

// 이름이 찼을 때 붙는 번호(MaxDuplicateNameAttempts까지)와 숫자뿐인 이름에 붙는 `_`의 자리다.
constexpr usize NumberRoomBytes = 8;

// name을 limit byte 안에서 code point 경계로 줄인다.
StringView ShortenName(StringView name, usize limit) noexcept {
    if (name.ByteCount() <= limit) {
        return name;
    }

    constexpr uint8 ContinuationMask = 0xC0;
    constexpr uint8 ContinuationBits = 0x80;
    usize end = limit;
    while (end > 0 &&
           (static_cast<uint8>(name.Data()[end]) & ContinuationMask) == ContinuationBits) {
        --end;
    }

    return name.SliceBytes(0, end);
}

Result<void> Join(String& out, StringView first, StringView second) noexcept {
    out.Clear();
    auto joined = out.TryAppend(first);
    return joined ? out.TryAppend(second) : Move(joined);
}

} // namespace

Result<Optional<LogicalPath>> FindCompanionPath(Allocator& allocator, StringView mainPath,
                                                const CompanionPathOptions& options,
                                                AssetDiagnostic& failure) noexcept {
    using Found = Result<Optional<LogicalPath>>;
    const auto refuse = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        failure = AssetDiagnostic{};
        failure.code = code;
        failure.error = error;
        return Found::Failure(error);
    };
    auto main = ParseLogicalPath(allocator, mainPath);
    if (!main) {
        return refuse(AssetDiagnosticCode::None, main.Error());
    }

    const StringView directory = main.Value().Directory();
    // 폴더와 `/` 뒤에 남는 자리다.
    const usize left = directory.ByteCount() + 1 < MaxLogicalPathBytes
                           ? MaxLogicalPathBytes - directory.ByteCount() - 1
                           : 0;
    const usize limit = left < MaxNameComponentBytes ? left : MaxNameComponentBytes;
    if (limit <= options.suffix.ByteCount()) {
        return refuse(AssetDiagnosticCode::InvalidPath, ErrorCode::InvalidArgument);
    }

    const usize firstRoom = limit - options.suffix.ByteCount();
    // 번호를 붙일 자리가 없으면 첫 이름만 쓸 수 있다.
    const usize numberedRoom = firstRoom > NumberRoomBytes ? firstRoom - NumberRoomBytes : 0;
    String numbered(allocator);
    if (auto joined =
            Join(numbered, ShortenName(main.Value().Name(), numberedRoom), options.suffix);
        !joined) {
        return refuse(AssetDiagnosticCode::None, joined.Error());
    }

    DuplicateNameSequence names(numbered.View());
    String name(allocator);
    String text(allocator);
    // 번호 없는 이름은 번호 자리를 남기지 않고 먼저 본다. 그래서 차례의 첫 이름(번호 없음)은
    // 버린다.
    Result<void> named = names.Next(name);
    if (named) {
        named = Join(name, ShortenName(main.Value().Name(), firstRoom), options.suffix);
    }

    for (uint32 attempt = 0; attempt <= MaxDuplicateNameAttempts; ++attempt) {
        if (attempt != 0 && numberedRoom == 0) {
            return refuse(AssetDiagnosticCode::InvalidPath, ErrorCode::InvalidArgument);
        }

        if (named && attempt != 0) {
            named = names.Next(name);
        }

        if (named) {
            named = Join(text, directory, "/");
        }

        if (named) {
            named = text.TryAppend(name.View());
        }

        if (!named) {
            return refuse(AssetDiagnosticCode::None, named.Error());
        }

        auto candidate = ParseLogicalPath(allocator, text.View());
        if (!candidate) {
            return refuse(candidate.Error() == ErrorCode::InvalidArgument
                              ? AssetDiagnosticCode::InvalidPath
                              : AssetDiagnosticCode::None,
                          candidate.Error());
        }

        bool taken = false;
        for (const StringView key : options.reservedKeys) {
            taken = taken || key == candidate.Value().Key();
        }

        if (!taken) {
            auto free = options.check.isFree(options.check.state, candidate.Value(), &failure);
            if (free) {
                failure = AssetDiagnostic{};
                return Found::Success(Optional<LogicalPath>(Move(candidate.Value())));
            }

            if (free.Error() != ErrorCode::AlreadyExists) {
                return Found::Failure(free.Error());
            }
        }

        if (!options.unique) {
            failure = AssetDiagnostic{};
            return Found::Success(Optional<LogicalPath>());
        }
    }

    return refuse(AssetDiagnosticCode::DuplicatePath, ErrorCode::AlreadyExists);
}

} // namespace rocks::asset_database_detail
