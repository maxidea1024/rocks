#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <InputActions/ActionNameDictionary.h>

namespace rocks {
class JsonValue;
} // namespace rocks

namespace rocks::platform {
class FileSystem;
} // namespace rocks::platform

namespace rocks::input {

// 원천 파일 하나의 byte 상한이다(TryAddDirectory — 넘으면 원천 오류).
inline constexpr uint64 MaxActionNameSourceFileBytes = 16ull << 20;

// 액션 이름 원천을 모아 ActionNameDictionary를 만든다(Docs/Design/InputActions 8.2·8.3절, IA10).
//
// 원천:
// - JSON5 글자(TryAddText — 설정 파일 `Config/InputActions/*.json5`):
//     { actions: [ { name: "Gameplay.Jump", id: "...", comment: "..." } ] }
//   `actions`는 생략할 수 있고 모르는 키는 오류다. id는 필수(Guid 글자 — 36자 또는 32자 16진수,
//   0 Guid는 오류)이고 액션 에셋의 실효 id다.
// - 코드(TryAdd — 시험·C++).
//
// 규칙: 이름은 태그 이름 문법(tags::IsValidTagName)이고 계층 뜻은 없다. 같은 이름은 id가 같으면
// 합치고 다르면 오류, 다른 이름이 같은 id면 오류, 대소문자만 다른 두 이름도 오류다.
//
// 원천 오류는 첫 오류에서 멈추지 않고 모두 모은다. 줄마다 "원천:줄:칸: 내용"(코드 원천은
// "origin: 내용")이다.
//
// 사용 예:
//   ActionNameDictionaryBuilder builder(allocator);
//   if (auto added = builder.TryAddText(text, "Config/InputActions/Game.json5"); !added) { ... }
//   ActionNameDictionary dictionary(allocator);
//   StringBuilder<512> report(allocator);
//   if (auto built = builder.TryBuild(dictionary, report); !built) { /* report를 로그로 */ }
//
// 한 builder를 여러 스레드가 함께 쓰지 않는다. TryBuild는 builder를 바꾸지 않는다.
class ROCKS_INPUTACTIONS_API ActionNameDictionaryBuilder {
public:
    explicit ActionNameDictionaryBuilder(Allocator& allocator) noexcept;
    ActionNameDictionaryBuilder(const ActionNameDictionaryBuilder&) = delete;
    ActionNameDictionaryBuilder& operator=(const ActionNameDictionaryBuilder&) = delete;
    ~ActionNameDictionaryBuilder() = default;

    // JSON5 원천 글자 하나를 더한다. origin은 오류 위치 앞에 붙는 이름(보통 파일 경로)이다. 원천
    // 오류(문법·모양·이름 규칙)는 모아 두고 성공을 돌려준다.
    // 오류: 할당 실패(OutOfMemory) — 이때 builder는 그 원천 일부만 담았을 수 있으니 버린다.
    Result<void> TryAddText(StringView text, StringView origin) noexcept;

    // 코드 선언 하나를 더한다. origin은 오류 줄 앞에 그대로 붙는다. 이름 규칙 위반·0 id는 원천
    // 오류로 모은다. 오류: 할당 실패.
    Result<void> TryAdd(StringView name, const Guid& id, StringView origin) noexcept;

    // directory 폴더 바로 아래 `*.json5` 파일을 이름 byte 순으로 읽어 TryAddText한다(origin은 파일
    // 경로). 폴더가 없으면 아무것도 더하지 않고 성공한다. 폴더 목록·파일 읽기 실패와
    // MaxActionNameSourceFileBytes 초과는 원천 오류다. filesAdded가 null이 아니면 읽은 파일 수를
    // 쓴다. 오류: 할당 실패(OutOfMemory).
    Result<void> TryAddDirectory(platform::FileSystem& files, StringView directory,
                                 uint32* filesAdded = nullptr) noexcept;

    // 지금까지 모은 원천 오류 수다(TryBuild가 찾는 충돌은 빼고).
    uint32 ErrorCount() const noexcept {
        return errorCount_;
    }

    // 모은 원천으로 사전을 만들어 out에 넣는다.
    // 오류: 원천 오류·충돌이 하나라도 있으면 InvalidArgument(report에 오류마다 한 줄), 할당 실패는
    // OutOfMemory. 실패하면 out은 바뀌지 않는다. 성공하면 report에 아무것도 붙이지 않는다.
    Result<void> TryBuild(ActionNameDictionary& out, StringBuilderBase& report) const noexcept;

private:
    struct TextRange {
        uint32 offset = 0;
        uint32 bytes = 0;
    };

    struct Declaration {
        TextRange name;
        TextRange origin;
        Guid id;
    };

    Result<TextRange> TryStore(StringView text) noexcept;
    Result<void> TryDeclare(StringView name, const Guid& id, StringView location) noexcept;
    Result<void> TryReadActions(const JsonValue& actions, StringView origin) noexcept;
    StringView View(TextRange range) const noexcept;

    template <typename... Args>
    void Report(StringView origin, const JsonValue& at, StringView format,
                const Args&... args) noexcept;

    Allocator* allocator_;
    Array<Declaration> declarations_;
    String text_;
    StringBuilder<256> errors_;
    uint32 errorCount_ = 0;
};

} // namespace rocks::input
