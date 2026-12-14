#pragma once

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Localization/CodeTextId.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>
#include <TextCatalog/CatalogFiles.h>

// TextCatalog 시험이 나눠 쓰는 도우미다(Docs/Design/Localization 7.2절, LZ3c1).
namespace rocks::textcatalogtest {

// 작업 폴더 아래 시험 전용 폴더다(소멸 때 지운다). 이름은 실행·시험마다 다르다.
struct CatalogScratchDirectory {
    CatalogScratchDirectory() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-textcatalog-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        created = static_cast<bool>(platform::PhysicalFileSystem().MakeDirectory(root, length));
    }

    ~CatalogScratchDirectory() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, length);
    }

    StringView View() const noexcept {
        return StringView(root, length);
    }

    // relative 경로의 폴더를 없는 부모까지 만든다(이미 있으면 성공).
    bool MakeFolders(StringView relative) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        if (!builder.TryAppendFormat("{}/{}", View(), relative)) {
            return false;
        }

        return static_cast<bool>(
            platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path, builder.ByteCount()));
    }

    // 폴더 안 relative 경로에 bytes를 쓴다(폴더는 MakeFolders로 먼저 만든다).
    bool Write(StringView relative, StringView bytes) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        if (!builder.TryAppendFormat("{}/{}", View(), relative)) {
            return false;
        }

        platform::File file;
        if (!file.Open(platform::PhysicalFileSystem(), path, builder.ByteCount(),
                       platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        const platform::FileTransfer written = file.WriteAll(bytes.Data(), bytes.ByteCount());
        return static_cast<bool>(written.status) && written.bytes == bytes.ByteCount() &&
               static_cast<bool>(file.Close());
    }

    char root[160]{};
    usize length = 0;
    bool created = false;
};

// 시험 폴더 아래 name 루트(Localization 폴더 자리)의 경로다.
inline String CatalogRootPath(const CatalogScratchDirectory& folder, StringView name) noexcept {
    String path(TextAllocator());
    if (!path.TryAssign(folder.View()) || !path.TryAppend("/") || !path.TryAppend(name)) {
        platform::Fatal("The test root path could not be built");
    }

    return path;
}

// roots에서 culture 언어 폴더를 읽는다. culture가 태그가 아니면 Fatal이다.
inline Result<TextCatalogReadResult> ReadCatalog(Span<const StringView> roots, StringView culture,
                                                 TextCatalogReadMode mode) noexcept {
    auto tag = CultureTag::Parse(culture);
    if (!tag) {
        platform::Fatal("The test culture tag is not valid");
    }

    return ReadCultureCatalog(platform::PhysicalFileSystem(), roots, tag.Value(), mode);
}

// 번역 파일 글자다: entries는 texts 객체 안 내용 그대로다.
inline void AppendCatalogFile(StringBuilderBase& out, StringView culture, StringView domain,
                              StringView entries) noexcept {
    out.Append("{\n  format: 1,\n  culture: \"")
        .Append(culture)
        .Append("\",\n  domain: \"")
        .Append(domain)
        .Append("\",\n  texts: {\n")
        .Append(entries)
        .Append("  },\n}\n");
}

// 확정한 언어 항목 한 줄이다(accepted = TextAcceptanceHash(text)).
inline void AppendAcceptedEntry(StringBuilderBase& out, StringView key, StringView text,
                                StringView translatedFrom) noexcept {
    out.Append("    \"")
        .Append(key)
        .Append("\": { text: \"")
        .Append(text)
        .Append("\", translatedFrom: \"")
        .Append(translatedFrom)
        .Append("\", state: \"translated\", accepted: \"")
        .Append(TextAcceptanceHash(text).View())
        .Append("\" },\n");
}

// key·source 코드 문구를 catalog 하나의 문맥으로 해석한다. 만들 수 없으면 Fatal이다.
inline ResolvedText ShowText(const CatalogSnapshot& catalog, StringView key,
                             StringView source) noexcept {
    auto text = Text::Localized(CodeKeyTextId(key), CodeTextSourceRevision(source), source);
    auto context = TextContextSnapshot::Create(CultureTag::Parse(catalog.Culture()).Value(),
                                               Span<const CatalogSnapshot>(&catalog, 1));
    if (!text || !context) {
        platform::Fatal("The test text or context could not be created");
    }

    auto shown = ResolveText(text.Value(), context.Value());
    if (!shown) {
        platform::Fatal("The test text could not be resolved");
    }

    return Move(shown.Value());
}

// severity이고 message에 needle이 있는 진단의 수다.
inline usize CountDiagnostics(const TextCatalogReadResult& result, TextCatalogSeverity severity,
                              StringView needle) noexcept {
    usize count = 0;
    for (const TextCatalogDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.severity == severity &&
            diagnostic.message.View().Contains(needle, StringComparison::CaseSensitive)) {
            ++count;
        }
    }

    return count;
}

// message에 needle이 있는 첫 진단이다. 없으면 nullptr다.
inline const TextCatalogDiagnostic* FindDiagnostic(const TextCatalogReadResult& result,
                                                   StringView needle) noexcept {
    for (const TextCatalogDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.message.View().Contains(needle, StringComparison::CaseSensitive)) {
            return &diagnostic;
        }
    }

    return nullptr;
}

} // namespace rocks::textcatalogtest
