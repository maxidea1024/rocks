#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Projects/DescriptorValueSet.h>
#include <Projects/ModuleDescriptor.h>
#include <Projects/PluginReference.h>

// 프로젝트·플러그인 기술자의 엄격한 읽기 도우미다(C# Rocks.Build DescriptorReader와 같은 규칙·문장
// — Docs/Design/RocksStrata 30.4절 5). 공개 API가 아니다. 실패는 "<경로>: <영어 문장>"을 error
// 칸에 NUL로 끝내 쓰고 false를 돌려준다(코드는 Code()). 스레드: 한 읽기 동안 한 스레드가 쓴다.
namespace rocks::detail {

// 기술자 파일 크기 한도다(C# MaximumBytes와 같다).
inline constexpr uint64 MaxDescriptorFileBytes = 1024 * 1024;

// 기술자 이름 규칙이다(C# `^[A-Za-z][A-Za-z0-9_]{0,63}$`).
bool IsDescriptorIdentifier(StringView name) noexcept;

// 빈 값이거나 공백(C# char.IsWhiteSpace)만 있는가다. text는 올바른 UTF-8이다.
bool IsBlankText(StringView text) noexcept;

// names를 ", "로 이어 out에 쓴다(오류 문장의 값 목록). 넘치면 자른다.
StringView JoinNames(Span<const StringView> names, Span<char> out) noexcept;

// set에 든 값의 이름을 enum 순서로 ", "로 이어 out에 쓴다.
StringView JoinSetNames(DescriptorValueSet set, Span<const StringView> names,
                        Span<char> out) noexcept;

class DescriptorReader final {
public:
    // path는 읽는 기술자 경로(오류 문장의 머리)이고 error는 문장을 쓸 칸(NUL 포함)이다. 둘 다 이
    // 객체보다 오래 산다.
    DescriptorReader(StringView path, Span<char> error) noexcept;

    // 마지막 실패의 코드다(실패가 없으면 None).
    ErrorCode Code() const noexcept {
        return code_;
    }

    // "<경로>: <format>"을 쓰고 false다.
    template <typename... Args>
    bool Fail(ErrorCode code, StringView format, const Args&... args) noexcept {
        FixedStringBuilder message{Span<char>(error_.Data(), error_.Size() - 1)};
        (void)message.TryAppendFormat("{}: ", path_);
        (void)message.TryAppendFormat(format, args...);
        error_[message.ByteCount()] = '\0';
        code_ = code;
        return false;
    }

    // 모양·내용 위반(CorruptData)이다.
    template <typename... Args>
    bool Corrupt(StringView format, const Args&... args) noexcept {
        return Fail(ErrorCode::CorruptData, format, args...);
    }

    // 경로의 파일 이름이 extension(대소문자 구분)으로 끝나고 이름이 식별자인지 본다. name은
    // 확장자를 뺀 파일 이름, folder는 바로 위 폴더 이름이다(없으면 빈 값). 둘 다 path 안을
    // 가리킨다.
    bool ReadName(StringView extension, StringView& name, StringView& folder) noexcept;

    // 파일을 읽어 document에 엄격한 JSON(주석·끝 쉼표·중복 키 없음, 1 MiB, 깊이 16)으로 해석하고
    // 최상위가 객체인지 본다. 없으면 NotFound, 크면 CapacityExceeded, 읽기 실패는 그 오류.
    bool Parse(JsonDocument& document) noexcept;

    // object의 키가 모두 allowed 안인지 본다(what은 문장의 주어 — "project", "module").
    bool RequireKeys(JsonValue object, StringView what, Span<const StringView> allowed) noexcept;

    // 필수 fileVersion이 DescriptorFileVersion인지 본다.
    bool ReadFileVersion(JsonValue root) noexcept;

    // owner의 key 문자열이다. 없으면 present = false.
    bool OptionalString(JsonValue owner, StringView key, StringView& out, bool& present) noexcept;

    // 비지 않은(공백만도 아닌) 필수 문자열이다.
    bool RequiredString(JsonValue owner, StringView key, StringView& out) noexcept;

    // 필수 식별자다.
    bool RequiredIdentifier(JsonValue owner, StringView key, StringView& out) noexcept;

    // 필수 32비트 정수다(JSON 정수만).
    bool RequiredInt(JsonValue owner, StringView key, int64& out) noexcept;

    // 선택 bool이다. 없으면 present = false.
    bool OptionalBool(JsonValue owner, StringView key, bool& out, bool& present) noexcept;

    // 필수 enum 이름이다(names의 index를 out에).
    bool RequiredEnum(JsonValue owner, StringView key, Span<const StringView> names,
                      uint32& out) noexcept;

    // enum 이름 목록이다(빈 목록·중복·모르는 이름 오류). what은 문장의 대상이다.
    bool ReadValueSet(JsonValue value, StringView what, Span<const StringView> names,
                      DescriptorValueSet& out) noexcept;

    // owner의 선택 목록 key다(없으면 listed == false). what은 "plugin reference 'X'"처럼 주인이다.
    bool OptionalValueSet(JsonValue owner, StringView key, StringView what,
                          Span<const StringView> names, DescriptorValueSet& out) noexcept;

    // root의 modules다(없으면 빈 목록).
    bool ReadModules(JsonValue root, Array<ModuleDescriptor>& out) noexcept;

    // root의 plugins다(없으면 빈 목록). dependencies면 플러그인 기술자의 의존 참조(조건 키 없음,
    // enabled는 참만)다.
    bool ReadReferences(JsonValue root, bool dependencies, Array<PluginReference>& out) noexcept;

private:
    bool OutOfMemory() noexcept;

    StringView path_;
    Span<char> error_;
    ErrorCode code_ = ErrorCode::None;
};

} // namespace rocks::detail
