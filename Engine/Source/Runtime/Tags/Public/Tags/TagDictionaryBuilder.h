#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Tags/TagDictionary.h>

namespace rocks {
class JsonValue;
} // namespace rocks

namespace rocks::platform {
class FileSystem;
} // namespace rocks::platform

namespace rocks::tags {

// 원천 파일 하나의 byte 상한이다(TryAddDirectory — 넘으면 원천 오류).
inline constexpr uint64 MaxTagSourceFileBytes = 16ull << 20;

// 태그 원천을 모아 TagDictionary를 만든다(Docs/Design/TagDictionary.ko.md 4절, UE
// ConstructGameplayTagTree 대응).
//
// 원천:
// - JSON5 글자(TryAddText — 설정 파일 `Config/Tags/*.json5`):
//     { tags: [ { name: "Damage.Fire", id: "...", comment: "..." } ],
//       redirects: [ { from: "Damage.Burn", to: "Damage.Fire" } ] }
//   `tags`·`redirects`는 둘 다 생략할 수 있다. 모르는 키는 오류다. id는 Guid 글자(36자 또는
//   32자 16진수)이고 생략하면 이름에서 유도한다(DeriveTagGuid).
// - C++ 선언(TryAddNative, 등록 목록 전체는 TryAddRegisteredNatives — NativeTag.h).
//
// 규칙(3절): 선언하지 않은 부모는 자동으로 생긴다. 같은 이름의 여러 선언은 하나로 합친다 — id를
// 적은 선언끼리 id가 다르면 오류이고, id를 적은 선언이 하나라도 있으면 그 id를 쓴다. 다른 이름이
// 같은 id면 오류, 대소문자만 다른 두 이름도 오류다. redirect의 옛 이름은 태그가 아니어야 하고
// 대상(사슬 허용)은 태그여야 한다.
//
// 원천 오류는 첫 오류에서 멈추지 않고 모두 모은다. 각 줄은 "원천:줄:칸: 내용"(C++ 선언은
// "C++ tag in module 'X': 내용")이다. TryBuild가 오류 목록을 돌려준다.
//
// 사용 예:
//   TagDictionaryBuilder builder(allocator);
//   if (auto added = builder.TryAddText(fileText, "Config/Tags/Game.json5"); !added) { ... }
//   TagDictionary dictionary(allocator);
//   StringBuilder<512> report(allocator);
//   if (auto built = builder.TryBuild(dictionary, report); !built) { Log::Error(...,
//   report.View()); }
//
// 한 builder를 여러 스레드가 함께 쓰지 않는다. TryBuild는 builder를 바꾸지 않는다(여러 번 불러도
// 같은 결과).
class ROCKS_TAGS_API TagDictionaryBuilder {
public:
    explicit TagDictionaryBuilder(Allocator& allocator) noexcept;
    TagDictionaryBuilder(const TagDictionaryBuilder&) = delete;
    TagDictionaryBuilder& operator=(const TagDictionaryBuilder&) = delete;
    ~TagDictionaryBuilder() = default;

    // JSON5 원천 글자 하나를 더한다. origin은 오류 위치 앞에 붙는 이름(보통 파일 경로)이다. 원천
    // 오류(문법·모양·이름 규칙)는 모아 두고 성공을 돌려준다.
    // 오류: 할당 실패(OutOfMemory) — 이때 builder는 그 원천 일부만 담았을 수 있으니 버린다.
    Result<void> TryAddText(StringView text, StringView origin) noexcept;

    // C++ 선언 하나를 더한다(id는 이름에서 유도). origin은 오류 줄 앞에 그대로 붙는다. 이름 규칙
    // 위반은 원천 오류로 모은다. 오류: 할당 실패.
    Result<void> TryAddNative(StringView name, StringView origin) noexcept;

    // 지금 등록된 모든 NativeTag(ROCKS_DEFINE_TAG)를 더한다. 오류: 할당 실패.
    Result<void> TryAddRegisteredNatives() noexcept;

    // directory 폴더의 `*.json5` 파일을 이름 순(byte)으로 읽어 TryAddText한다(origin은 파일 경로 —
    // directory와 이름을 '/'로 잇는다). 하위 폴더는 보지 않는다(UE Config/Tags와 같다). 폴더가
    // 없으면 아무것도 더하지 않고 성공한다. 폴더 확인·열거·파일 읽기 실패와 MaxTagSourceFileBytes
    // 초과는 원천 오류다. filesAdded가 null이 아니면 읽은 파일 수를 쓴다. 오류: 할당
    // 실패(OutOfMemory).
    //
    // 사용 예:
    //   uint32 files = 0;
    //   if (auto added = builder.TryAddDirectory(platform::PhysicalFileSystem(), "Config/Tags",
    //   &files);
    //       !added) { ... }
    Result<void> TryAddDirectory(platform::FileSystem& files, StringView directory,
                                 uint32* filesAdded = nullptr) noexcept;

    // 지금까지 모은 원천 오류 수다(TryBuild가 찾는 오류는 빼고).
    uint32 ErrorCount() const noexcept {
        return errorCount_;
    }

    // 모은 원천으로 사전을 만들어 out에 넣는다.
    // 오류: 원천 오류가 하나라도 있으면 InvalidArgument(report에 오류마다 한 줄), 할당 실패는
    // OutOfMemory. 실패하면 out은 바뀌지 않는다. 성공하면 report에 아무것도 붙이지 않는다.
    Result<void> TryBuild(TagDictionary& out, StringBuilderBase& report) const noexcept;

private:
    struct TextRange {
        uint32 offset = 0;
        uint32 bytes = 0;
    };

    struct Declaration {
        TextRange name;
        TextRange origin;
        TextRange comment;
        Guid id;
        bool hasId = false;
    };

    struct RedirectDeclaration {
        TextRange from;
        TextRange to;
        TextRange origin;
    };

    Result<TextRange> TryStore(StringView text) noexcept;
    Result<TextRange> TryStoreLocation(StringView origin, const JsonValue& at) noexcept;
    Result<void> TryReadTags(const JsonValue& tags, StringView origin) noexcept;
    Result<void> TryReadRedirects(const JsonValue& redirects, StringView origin) noexcept;
    StringView View(TextRange range) const noexcept;

    template <typename... Args>
    void Report(StringView origin, const JsonValue& at, StringView format,
                const Args&... args) noexcept;

    Allocator* allocator_;
    Array<Declaration> declarations_;
    Array<RedirectDeclaration> redirects_;
    String text_;
    StringBuilder<256> errors_;
    uint32 errorCount_ = 0;
};

} // namespace rocks::tags
