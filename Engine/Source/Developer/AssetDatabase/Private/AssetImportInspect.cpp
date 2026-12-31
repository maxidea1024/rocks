#include "AssetImportInspect.h"
#include "AssetImportLog.h"
#include "AssetImportRoles.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Platform/File.h>

// 원본 미리 보기와 번호 붙은 파일 찾기다(Docs/Design/AssetSystem 7.1절 28 A2m 1·2항).
namespace rocks {

namespace {

constexpr uint32 FileNumberBase = 10;

// 파일 이름 하나를 줄기·끝 번호·확장자로 나눈 것이다.
struct NumberedName {
    StringView stem{};
    // 점을 뺀 확장자다(없으면 빈 값).
    StringView extension{};
    int32 number = 0;
    // 앞의 0까지 센 숫자 수다(0이면 번호 없는 이름).
    usize digits = 0;
};

bool IsFileNumberDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

NumberedName SplitNumberedName(StringView name) noexcept {
    NumberedName out;
    usize dot = name.ByteCount();
    for (usize at = name.ByteCount(); at != 0; --at) {
        if (name.Data()[at - 1] == '.') {
            dot = at - 1;
            break;
        }
    }

    out.stem = name.SliceBytes(0, dot);
    if (dot < name.ByteCount()) {
        out.extension = name.SliceBytes(dot + 1, name.ByteCount() - dot - 1);
    }

    usize first = dot;
    while (first != 0 && IsFileNumberDigit(name.Data()[first - 1])) {
        --first;
    }

    usize significant = first;
    while (significant < dot && name.Data()[significant] == '0') {
        ++significant;
    }

    if (first == dot || dot - significant > ImportNumberDigits) {
        return out;
    }

    uint32 number = 0;
    for (usize at = significant; at < dot; ++at) {
        number = number * FileNumberBase + static_cast<uint32>(name.Data()[at] - '0');
    }

    out.stem = name.SliceBytes(0, first);
    out.number = static_cast<int32>(number);
    out.digits = dot - first;
    return out;
}

// 폴더에서 찾은 파일 하나다.
struct NumberedCandidate {
    explicit NumberedCandidate(Allocator& allocator) noexcept : name(allocator) {
    }

    NumberedCandidate(NumberedCandidate&&) noexcept = default;
    NumberedCandidate& operator=(NumberedCandidate&&) noexcept = default;

    String name;
    int32 number = 0;
    usize digits = 0;
};

struct NumberedCollect {
    StringView mainName;
    NumberedName main;
    Array<NumberedCandidate>* found;
    // 주 원본의 이름이 그대로 있었는지다. 없으면 대소문자만 다른 이름이 주 원본이다(대소문자를
    // 가리지 않는 파일 시스템에서 다르게 적은 경로).
    bool exact = false;
    ErrorCode error = ErrorCode::None;
};

bool CollectNumberedFile(const platform::DirectoryEntry& entry, void* raw) noexcept {
    auto& context = *static_cast<NumberedCollect*>(raw);
    const StringView name(entry.name, entry.nameBytes);
    if (entry.info.type == platform::FileType::Directory || !name.IsValidUtf8()) {
        return true;
    }

    const NumberedName split = SplitNumberedName(name);
    if (split.digits == 0 || !EqualsIgnoringAsciiCase(split.stem, context.main.stem) ||
        !EqualsIgnoringAsciiCase(split.extension, context.main.extension)) {
        return true;
    }

    context.exact = context.exact || name == context.mainName;
    NumberedCandidate candidate(context.found->GetAllocator());
    Result<void> step = candidate.name.TryAssign(name);
    if (step) {
        candidate.number = split.number;
        candidate.digits = split.digits;
        step = context.found->TryPushBack(Move(candidate));
    }

    context.error = step ? ErrorCode::None : step.Error();
    return static_cast<bool>(step);
}

Result<void> AddNumbered(Array<AssetImportNumberedFile>& out, int32 number,
                         StringView path) noexcept {
    AssetImportNumberedFile file(out.GetAllocator());
    file.number = number;
    if (auto assigned = file.path.TryAssign(path); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(file));
}

} // namespace

namespace asset_database_detail {

StringView NumberedFileStem(StringView name) noexcept {
    return SplitNumberedName(name).stem;
}

Result<int32> FindNumberedFiles(platform::FileSystem& files, StringView path,
                                Array<AssetImportNumberedFile>& out) noexcept {
    using Out = Result<int32>;
    Allocator& allocator = out.GetAllocator();
    out.Clear();
    auto folder = Path::Parent(path);
    auto fileName = Path::FileName(path);
    if (!folder || !fileName) {
        return Out::Failure(!folder ? folder.Error() : fileName.Error());
    }

    Array<NumberedCandidate> found(allocator);
    NumberedCollect context{fileName.Value(), SplitNumberedName(fileName.Value()), &found};
    if (context.main.digits == 0) {
        auto added = AddNumbered(out, 0, path);
        return added ? Out::Success(0) : Out::Failure(added.Error());
    }

    if (auto listed = files.EnumerateDirectory(folder.Value().Data(), folder.Value().ByteCount(),
                                               &CollectNumberedFile, &context);
        !listed) {
        return Out::Failure(FileErrorCode(listed));
    }

    if (context.error != ErrorCode::None) {
        return Out::Failure(context.error);
    }

    // 폴더에 적힌 주 원본의 이름이다. 줄기는 그 이름과 byte가 같아야 한다.
    StringView mainName = context.mainName;
    for (const NumberedCandidate& one : found) {
        if (!context.exact && EqualsIgnoringAsciiCase(one.name.View(), context.mainName)) {
            mainName = one.name.View();
        }
    }

    const StringView stem = SplitNumberedName(mainName).stem;
    Array<const NumberedCandidate*> sorted(allocator);
    if (auto reserved = sorted.TryReserve(found.Size()); !reserved) {
        return Out::Failure(reserved.Error());
    }

    for (const NumberedCandidate& one : found) {
        if (one.name.View().StartsWith(stem, StringComparison::CaseSensitive)) {
            (void)sorted.TryPushBack(&one);
        }
    }

    // 같은 번호는 주 원본 → 주 원본과 자릿수가 같은 것 → 이름 byte 순이고 첫째만 쓴다.
    const usize digits = context.main.digits;
    auto rank = [&](const NumberedCandidate& one) noexcept {
        return one.name.View() == mainName ? 0 : one.digits == digits ? 1 : 2;
    };
    algo::Sort(sorted.View(),
               [&](const NumberedCandidate* left, const NumberedCandidate* right) noexcept {
                   if (left->number != right->number) {
                       return left->number < right->number;
                   }

                   return rank(*left) != rank(*right)
                              ? rank(*left) < rank(*right)
                              : StringView::CompareBytes(left->name.View(), right->name.View()) < 0;
               });
    usize kept = 0;
    Array<const NumberedCandidate*> dropped(allocator);
    for (const NumberedCandidate* one : sorted) {
        if (kept != 0 && sorted[kept - 1]->number == one->number) {
            if (auto pushed = dropped.TryPushBack(one); !pushed) {
                return Out::Failure(pushed.Error());
            }

            continue;
        }

        sorted[kept++] = one;
    }

    // 주 원본을 품는 빈틈없는 구간이다. 폴더에 주 원본이 없으면(없는 파일) 그 하나만이다.
    const int32 mainNumber = context.main.number;
    usize at = 0;
    while (at < kept && sorted[at]->number != mainNumber) {
        ++at;
    }

    if (at == kept || sorted[at]->name.View() != mainName) {
        auto added = AddNumbered(out, mainNumber, path);
        return added ? Out::Success(mainNumber) : Out::Failure(added.Error());
    }

    usize first = at;
    while (first != 0 && sorted[first - 1]->number == sorted[first]->number - 1) {
        --first;
    }

    usize end = at + 1;
    while (end < kept && sorted[end]->number == sorted[end - 1]->number + 1) {
        ++end;
    }

    usize repeated = 0;
    const NumberedCandidate* ignored = nullptr;
    for (const NumberedCandidate* one : dropped) {
        if (one->number >= sorted[first]->number && one->number <= sorted[end - 1]->number) {
            ignored = ignored == nullptr ? one : ignored;
            ++repeated;
        }
    }

    if (ignored != nullptr) {
        Log::Warning(LogAssetImport,
                     "The files numbered like '{Source}' repeat a number; '{Ignored}' is not used "
                     "({Count} such files)",
                     path, ignored->name.View(), repeated);
    }

    for (usize index = first; index < end; ++index) {
        const NumberedCandidate& one = *sorted[index];
        Result<void> added = Result<void>::Success();
        if (index == at) {
            added = AddNumbered(out, one.number, path);
        } else {
            auto joined = Path::Combine(allocator, folder.Value(), one.name.View());
            added = joined ? AddNumbered(out, one.number, joined.Value().View())
                           : Result<void>::Failure(joined.Error());
        }

        if (!added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(mainNumber);
}

Result<int32> InspectImportSource(platform::FileSystem& files, AssetImporter& importer,
                                  StringView path, Span<const uint8> bytes, bool canChooseImporter,
                                  AssetImportInspection& out, AssetDiagnosticCode& code) noexcept {
    using Out = Result<int32>;
    const AssetImporterInfo& info = importer.Info();
    code = AssetDiagnosticCode::InvalidSource;
    out.canChooseImporter = canChooseImporter;
    int32 number = NoImportSourceNumber;
    if (info.findsNumberedFiles) {
        auto found = FindNumberedFiles(files, path, out.numberedFiles);
        if (!found) {
            Log::Error(LogAssetImport,
                       "The folder of '{Source}' could not be read to find its numbered files "
                       "({Error})",
                       path, ErrorCodeName(found.Error()));
            code = found.Error() == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
            return found;
        }

        number = found.Value();
    }

    AssetImportSource source;
    source.role = FixedRoleOf(info);
    source.path = path;
    source.bytes = bytes;
    source.number = number;
    if (auto inspected = importer.Inspect(source, out); !inspected) {
        const ErrorCode error = inspected.Error();
        code = error == ErrorCode::OutOfMemory   ? AssetDiagnosticCode::None
               : error == ErrorCode::Unsupported ? AssetDiagnosticCode::UnsupportedSourceFormat
                                                 : AssetDiagnosticCode::InvalidSource;
        return Out::Failure(error);
    }

    const auto roleAt = [&](usize at) noexcept { return out.sources[at].role.View(); };
    ImportRoleOrder order(out.sources.GetAllocator());
    if (auto built = order.Build(out.sources.Size(), roleAt); !built) {
        code = AssetDiagnosticCode::None;
        return Out::Failure(built.Error());
    }

    const Span<const usize> sorted = order.Sorted();
    for (usize at = 1; at < sorted.Size(); ++at) {
        if (roleAt(sorted[at - 1]) == roleAt(sorted[at])) {
            Log::Error(LogAssetImport, "The importer {Importer} gave two sources the role '{Role}'",
                       info.name, roleAt(sorted[at]));
            return Out::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Out::Success(number);
}

} // namespace asset_database_detail

} // namespace rocks
