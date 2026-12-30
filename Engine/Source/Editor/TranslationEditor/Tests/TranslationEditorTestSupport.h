#pragma once

#include "../../../Developer/LocalizationTools/Tests/TextToolTestSupport.h"

#include "../Private/TranslationEditing.h"

#include <Core/Memory/SystemAllocator.h>
#include <TextCatalog/CatalogFiles.h>

// 번역 패널 시험이 나눠 쓰는 저장소다(Docs/Design/Localization 7.10절 "LZ18b 구현 규칙").
namespace rocks::translation_editor_test {

inline constexpr StringView AlphaKoreanFile = "Engine/Content/Localization/ko/Alpha.json5";

// scratch 아래 path의 상대 경로다.
inline StringView RelativeTo(const texttooltest::CommandScratch& scratch, StringView path) {
    const usize skipped = scratch.View().ByteCount() + 1;
    return path.SliceBytes(skipped, path.ByteCount() - skipped);
}

// 원문 언어 파일이나 언어 파일 하나를 쓴다. entries는 texts 안의 줄이다.
inline void WriteTexts(const texttooltest::CommandScratch& scratch, StringView culture,
                       StringView domain, StringView entries) {
    StringBuilder<256> path(TextAllocator());
    path.Append("Engine/Content/Localization/")
        .Append(culture)
        .Append("/")
        .Append(domain)
        .Append(".json5");
    StringBuilder<2048> file(TextAllocator());
    file.Append("{\n  format: 1,\n  culture: \"")
        .Append(culture)
        .Append("\",\n  domain: \"")
        .Append(domain)
        .Append("\",\n  texts: {\n")
        .Append(entries)
        .Append("  },\n}\n");
    CHECK(path.Status());
    CHECK(file.Status());
    scratch.Write(path.View(), file.View());
}

// 확정한 번역 항목 한 줄이다.
inline void AppendEntry(StringBuilderBase& out, StringView key, StringView text, StringView from,
                        StringView state) {
    out.Append("    \"")
        .Append(key)
        .Append("\": { text: \"")
        .Append(text)
        .Append("\", translatedFrom: \"")
        .Append(from)
        .Append("\", state: \"")
        .Append(state)
        .Append("\", accepted: \"")
        .Append(TextAcceptanceHash(text).View())
        .Append("\" },\n");
}

// 원문 여섯(Alpha 넷, Beta 둘)과 ko 번역이 있는 저장소다. 상태는 Alpha.Close 번역함,
// Alpha.Open 낡음, Alpha.Save 검수함, 나머지는 새 문구다. fr 폴더는 비어 있다.
inline void MakeTranslationRepository(const texttooltest::CommandScratch& scratch) {
    WriteTexts(scratch, "en", "Alpha",
               "    \"Alpha.Close\": { source: \"Close\" },\n"
               "    \"Alpha.Hello\": { source: \"Hello {Name}\", note: \"Shown at startup\" },\n"
               "    \"Alpha.Open\": { source: \"Open File\" },\n"
               "    \"Alpha.Save\": { source: \"Save\" },\n");
    WriteTexts(scratch, "en", "Beta",
               "    \"Beta.Apple\": { source: \"apple\" },\n"
               "    \"Beta.Zebra\": { source: \"Zebra\" },\n");
    StringBuilder<1024> korean(TextAllocator());
    AppendEntry(korean, "Alpha.Close", "닫기", "Close", "translated");
    AppendEntry(korean, "Alpha.Open", "열기", "Open", "translated");
    AppendEntry(korean, "Alpha.Save", "저장", "Save", "reviewed");
    WriteTexts(scratch, "ko", "Alpha", korean.View());
    scratch.MakeFolder("Engine/Content/Localization/fr");
}

// 그 저장소를 연 편집 상태다.
struct EditingScene {
    explicit EditingScene(platform::FileSystem& files = platform::PhysicalFileSystem()) noexcept
        : editing(allocator, files) {
        MakeTranslationRepository(scratch);
    }

    bool Start(StringView culture = "ko") {
        const String engine = scratch.Path("Engine");
        return static_cast<bool>(editing.Start(engine.View(), StringView(), culture));
    }

    usize Row(StringView key) const noexcept {
        return editing.Workspace().Find(key);
    }

    // 보이는 행의 키를 쉼표로 이은 것이다.
    String ShownKeys() const {
        String keys(TextAllocator());
        for (const usize row : editing.Shown()) {
            CHECK(keys.TryAppend(keys.IsEmpty() ? "" : ","));
            CHECK(keys.TryAppend(editing.Workspace().Inspection().sources[row].key));
        }

        return keys;
    }

    texttooltest::CommandScratch scratch;
    SystemAllocator allocator;
    editor::TranslationEditing editing;
};

} // namespace rocks::translation_editor_test
