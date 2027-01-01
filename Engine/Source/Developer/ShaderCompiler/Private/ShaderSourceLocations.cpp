#include <ShaderCompiler/ShaderSourceLocations.h>

#include "ShaderPreprocessorRun.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Text/StringBuilder.h>

// 진단 위치 되돌리기(Docs/Design/ShaderSystem 16.10절 SSD125)다. 규칙은 공개 헤더 주석을 따른다.
namespace rocks::shader {

namespace source_locations_detail {

using preprocess_detail::Context;
using preprocess_detail::OutputPosition;

// 줄·열 숫자의 최대 자리 수다(넘으면 위치가 아니다).
constexpr usize MaxPositionDigits = 9;
// 되돌린 위치 하나의 글 버퍼다(경로와 "(줄,열-열)").
constexpr usize LocationTextBytes = MaxShaderVirtualPathBytes + 64;

constexpr StringView ChangedSourceNote =
    "note: the shader source could not be preprocessed again; locations in "
    "/Engine/Generated/CompactSource.rsh refer to the compiled text\n";
constexpr StringView UnknownPositionNote =
    "note: some locations in /Engine/Generated/CompactSource.rsh could not be restored\n";

struct Place {
    StringView path;
    uint32 line = 0;
    uint32 column = 0;
};

// 두 꼴의 위치 표다. 색인이 같으면 같은 토큰이다.
struct Table {
    explicit Table(Allocator& allocator) noexcept : compact(allocator), original(allocator) {
    }

    // 글 (line, column)의 원래 자리다. column이 0이면 그 줄의 첫 토큰이다. 표 밖이면 false다.
    bool Find(uint32 line, uint32 column, Place& out) const noexcept {
        if (compact.IsEmpty() || line == 0) {
            return false;
        }

        const OutputPosition& last = compact[compact.Size() - 1];
        if (line > last.line) {
            // 컴파일러가 뜻밖의 파일 끝을 알리는 자리는 마지막 줄의 다음 줄이다.
            if (line != last.line + 1) {
                return false;
            }

            out.path = original[original.Size() - 1].path;
            out.line = original[original.Size() - 1].line + 1;
            out.column = column == 0 ? 0 : 1;
            return true;
        }

        // (line, column)보다 뒤에서 시작하는 첫 토큰을 찾는다.
        usize low = 0;
        usize high = compact.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            const OutputPosition& at = compact[middle];
            if (at.line < line || (at.line == line && at.column <= column)) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        const bool insideLine = low > 0 && compact[low - 1].line == line;
        if (!insideLine) {
            // 줄의 첫 토큰보다 앞이거나 열이 없다.
            if (low >= compact.Size() || compact[low].line != line) {
                return false;
            }

            out = Place{original[low].path, original[low].line,
                        column == 0 ? 0 : original[low].column};
            return true;
        }

        const OutputPosition& token = compact[low - 1];
        out = Place{original[low - 1].path, original[low - 1].line,
                    original[low - 1].column + (column - token.column)};
        return true;
    }

    Array<OutputPosition> compact;
    Array<OutputPosition> original;
};

bool IsDigit(char value) noexcept {
    return value >= '0' && value <= '9';
}

// 진단에서 읽은 위치 하나다.
struct Location {
    uint32 line = 0;
    // 0이면 열이 없다.
    uint32 column = 0;
    // 0이면 끝 열이 없다.
    uint32 endColumn = 0;
    // '(' 꼴인가(아니면 ':' 꼴).
    bool parenthesis = false;
    // 위치 글의 끝 자리다.
    usize end = 0;
};

// text[at]부터 숫자를 읽는다. 읽은 뒤 자리를 at에 둔다.
bool ReadNumber(StringView text, usize& at, uint32& value) noexcept {
    const usize start = at;
    uint32 parsed = 0;
    while (at < text.ByteCount() && IsDigit(text.Data()[at])) {
        if (at - start == MaxPositionDigits) {
            return false;
        }

        parsed = parsed * 10 + static_cast<uint32>(text.Data()[at] - '0');
        ++at;
    }

    value = parsed;
    return at != start;
}

bool At(StringView text, usize at, char value) noexcept {
    return at < text.ByteCount() && text.Data()[at] == value;
}

// 경로 바로 뒤(at)의 줄·열을 읽는다. 위치가 아니면 false다.
bool ReadLocation(StringView text, usize at, Location& out) noexcept {
    out = Location{};
    if (At(text, at, '(')) {
        out.parenthesis = true;
        ++at;
        if (!ReadNumber(text, at, out.line)) {
            return false;
        }

        if (At(text, at, ',')) {
            ++at;
            if (!ReadNumber(text, at, out.column)) {
                return false;
            }

            if (At(text, at, '-')) {
                ++at;
                if (!ReadNumber(text, at, out.endColumn)) {
                    return false;
                }
            }
        }

        out.end = at + 1;
        return At(text, at, ')');
    }

    if (!At(text, at, ':')) {
        return false;
    }

    ++at;
    if (!ReadNumber(text, at, out.line)) {
        return false;
    }

    usize column = at + 1;
    if (At(text, at, ':') && ReadNumber(text, column, out.column)) {
        at = column;
    }

    out.end = at;
    return true;
}

// 되돌린 위치를 원래 꼴로 쓴다. place는 location의 시작 자리다.
bool WriteLocation(const Table& table, const Location& location, const Place& place,
                   String& out) noexcept {
    char buffer[LocationTextBytes];
    FixedStringBuilder text{Span<char>(buffer)};
    Place end;
    bool written = false;
    if (!location.parenthesis) {
        written = location.column == 0
                      ? static_cast<bool>(text.TryAppendFormat("{}:{}", place.path, place.line))
                      : static_cast<bool>(
                            text.TryAppendFormat("{}:{}:{}", place.path, place.line, place.column));
    } else if (location.column == 0) {
        written = static_cast<bool>(text.TryAppendFormat("{}({})", place.path, place.line));
    } else if (location.endColumn != 0 && table.Find(location.line, location.endColumn, end) &&
               end.path == place.path && end.line == place.line && end.column >= place.column) {
        written = static_cast<bool>(
            text.TryAppendFormat("{}({},{}-{})", place.path, place.line, place.column, end.column));
    } else {
        // 끝 열이 다른 줄로 가면(매크로 호출이 여러 줄에 걸친 곳) 시작만 남긴다.
        written = static_cast<bool>(
            text.TryAppendFormat("{}({},{})", place.path, place.line, place.column));
    }

    return written && out.TryAppend(text.View());
}

bool AppendNote(StringView note, String& out) noexcept {
    const usize bytes = out.ByteCount();
    return (bytes == 0 || out.View().Data()[bytes - 1] == '\n' || out.TryAppend("\n")) &&
           out.TryAppend(note);
}

// 두 꼴을 다시 만들어 표를 채운다. 글이 컴파일한 것과 다르거나 전처리가 실패하면 usable이 false다.
Result<void> BuildTable(const ShaderLocationSource& source, ShaderSourceCache& cache,
                        Context& compactContext, Context& originalContext, Table& table,
                        bool& usable) noexcept {
    usable = false;
    Allocator& allocator = compactContext.allocator;
    compactContext.generated = source.generated;
    originalContext.generated = source.generated;
    PreprocessedShader compact(allocator);
    PreprocessedShader original(allocator);
    const bool ran = cache.IsValid() &&
                     RunPreprocessor(compactContext, source.entryPath, source.defines,
                                     ShaderSourceLayout::Compact, compact, &table.compact) &&
                     RunPreprocessor(originalContext, source.entryPath, source.defines,
                                     ShaderSourceLayout::SourceLines, original, &table.original);
    if (!cache.IsValid() || compactContext.status.code == ShaderSourceError::OutOfMemory ||
        originalContext.status.code == ShaderSourceError::OutOfMemory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!ran) {
        return Result<void>::Success();
    }

    const ContentHash hash = ContentHasher::Hash(Span<const uint8>(
        reinterpret_cast<const uint8*>(compact.text.Data()), compact.text.ByteCount()));
    usable = hash == source.textHash && table.compact.Size() == table.original.Size();
    return Result<void>::Success();
}

} // namespace source_locations_detail

bool HasCompactShaderLocations(StringView diagnostics) noexcept {
    return diagnostics.Find(StringView(CompactShaderSourcePath), StringComparison::CaseSensitive) !=
           StringView::NotFound;
}

Result<void> RestoreShaderLocations(const ShaderLocationSource& source,
                                    String& diagnostics) noexcept {
    using namespace source_locations_detail;
    if (source.tree == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!HasCompactShaderLocations(diagnostics.View())) {
        return Result<void>::Success();
    }

    Allocator& allocator = diagnostics.GetAllocator();
    if (source.cache == nullptr) {
        ShaderSourceCache own(*source.tree, allocator, source.limits.fileBytes);
        ShaderLocationSource withCache = source;
        withCache.cache = &own;
        return RestoreShaderLocations(withCache, diagnostics);
    }

    if (!source.cache->IsValid()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 표의 경로는 두 문맥의 arena를 빌린다.
    Context compactContext(allocator, *source.cache, source.limits);
    Context originalContext(allocator, *source.cache, source.limits);
    Table table(allocator);
    bool usable = false;
    if (auto built =
            BuildTable(source, *source.cache, compactContext, originalContext, table, usable);
        !built) {
        return built;
    }

    String restored(allocator);
    const StringView text = diagnostics.View();
    const StringView name(CompactShaderSourcePath);
    bool unknown = false;
    usize cursor = 0;
    while (usable) {
        const usize found = text.Find(name, StringComparison::CaseSensitive,
                                      StringSearchDirection::FromStart, cursor);
        if (found == StringView::NotFound) {
            break;
        }

        const usize after = found + name.ByteCount();
        if (!restored.TryAppend(StringView(text.Data() + cursor, found - cursor))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Location location;
        Place place;
        if (ReadLocation(text, after, location) &&
            table.Find(location.line, location.column, place)) {
            if (!WriteLocation(table, location, place, restored)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            cursor = location.end;
            continue;
        }

        unknown = true;
        if (!restored.TryAppend(name)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        cursor = after;
    }

    if (!restored.TryAppend(StringView(text.Data() + cursor, text.ByteCount() - cursor)) ||
        (!usable && !AppendNote(ChangedSourceNote, restored)) ||
        (unknown && !AppendNote(UnknownPositionNote, restored))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    diagnostics.Swap(restored);
    return Result<void>::Success();
}

} // namespace rocks::shader
