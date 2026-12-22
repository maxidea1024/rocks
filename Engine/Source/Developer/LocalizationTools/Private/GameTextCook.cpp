#include <LocalizationTools/GameTextCook.h>

#include "TextToolCommand.h"

#include <Localization/CultureTag.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/TextCook.h>
#include <TextCatalog/CatalogFiles.h>

// 쿠킹 루트에 실을 게임 문구 구현이다(Docs/Design/Localization 7.6절 "LZ5b2c 구현 규칙").
namespace rocks {

namespace {

// desc의 언어를 읽는다. 오류: 정규화한 번역 언어 태그가 아님 InvalidArgument, 할당 실패.
Result<void> GameTextCookRequested(Span<const String> names, Array<CultureTag>& out) noexcept {
    for (const String& name : names) {
        auto tag = CultureTag::Parse(name.View());
        if (!tag || tag.Value().View() != name.View() || name.View() == SourceCultureFolder ||
            IsPseudoCulture(tag.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = out.TryPushBack(tag.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// folders에서 언어 사슬과 대조할 수 없는 폴더(CLDR 표에 없음, 대조 형태가 태그 상한을 넘음)를 뺀다.
// 실행 중에도 읽지 않는 폴더다(TextService도 경고 뒤 건너뛴다). 뺀 폴더마다 경고한다.
Result<void> GameTextCookDropUnmatched(TextToolCommand& tool, StringView command,
                                       Array<CultureTag>& folders) noexcept {
    for (usize index = folders.Size(); index > 0; --index) {
        const CultureTag folder = folders[index - 1];
        auto form = CultureMatchForm(folder);
        if (form) {
            continue;
        }

        const Result<void> printed =
            form.Error() == ErrorCode::Unsupported
                ? tool.Print(CommandletStream::Error,
                             "{}: warning: the translation folder '{}' names a culture outside "
                             "the CLDR tables; it is not cooked\n",
                             command, folder.View())
                : tool.Print(CommandletStream::Error,
                             "{}: warning: the translation folder '{}' could not be matched ({}); "
                             "it is not cooked\n",
                             command, folder.View(), StringView(ErrorCodeName(form.Error())));
        if (!printed) {
            return printed;
        }

        if (auto removed = folders.TryRemoveAt(index - 1); !removed) {
            return removed;
        }
    }

    return Result<void>::Success();
}

// 요청한 언어마다 언어 사슬이 고르는 폴더를 out에 한 번씩 담는다. 고른 폴더가 없는 언어는 경고한다.
// 고를 수 없는 언어(사슬 상한을 넘는 폴더 등)는 까닭을 쓰고 종료 코드 1이다.
Result<int32> GameTextCookChoose(TextToolCommand& tool, StringView command,
                                 Span<const CultureTag> requested, Span<const CultureTag> folders,
                                 Array<CultureTag>& out) noexcept {
    for (const CultureTag& culture : requested) {
        auto chosen = SelectCultureFolders(culture, folders);
        if (!chosen) {
            return tool.Finish(CommandletStream::Error,
                               "{}: the translation folders of the culture '{}' could not be "
                               "chosen ({}); nothing is published\n",
                               command, culture.View(), StringView(ErrorCodeName(chosen.Error())));
        }

        if (chosen.Value().count == 0) {
            if (auto printed = tool.Print(CommandletStream::Error,
                                          "{}: warning: the culture '{}' is listed in "
                                          "CookSettings.json5 but has no translation files\n",
                                          command, culture.View());
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        for (usize index = 0; index < chosen.Value().count; ++index) {
            const CultureTag& folder = folders[chosen.Value().folders[index]];
            bool known = false;
            for (const CultureTag& existing : out) {
                known = known || existing == folder;
            }

            if (known) {
                continue;
            }

            if (auto pushed = out.TryPushBack(folder); !pushed) {
                return Result<int32>::Failure(pushed.Error());
            }
        }
    }

    return Result<int32>::Success(TextToolExitSuccess);
}

} // namespace

Result<int32> PrepareGameTexts(const GameTextCookDesc& desc, PreparedTextCatalogs& prepared,
                               CommandletOutput& output) noexcept {
    prepared.files.Clear();
    if (output.write == nullptr || desc.commandName.IsEmpty() || desc.engineDirectory.IsEmpty()) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    platform::FileSystem& files =
        desc.files != nullptr ? *desc.files : platform::PhysicalFileSystem();
    // 사용법 줄은 쓰지 않는다(인자는 부르는 명령이 읽었다).
    TextToolCommand tool(desc.commandName, StringView(), output, files);
    Array<CultureTag> requested(tool.TextMemory());
    if (auto read = GameTextCookRequested(desc.cultures, requested); !read) {
        return Result<int32>::Failure(read.Error());
    }

    if (auto given = tool.UseDirectories(desc.engineDirectory, desc.projectDirectory); !given) {
        return tool.Failed(given.Error());
    }

    if (auto collected = tool.CollectRoots(); !collected) {
        return tool.Failed(collected.Error());
    }

    // 루트를 다 찾지 못했으면(오류 줄은 이미 냈다) 문구가 빠진 catalog를 쓰지 않는다.
    if (tool.ScanErrors() != 0) {
        return Result<int32>::Success(TextToolExitFailed);
    }

    Array<CultureTag> cultures(tool.TextMemory());
    // 언어를 고르지 않는 쿠킹은 폴더를 보지 않는다(원문 언어만 — 폴더 경고가 뜻이 없다).
    if (!requested.IsEmpty()) {
        Array<CultureTag> folders(tool.TextMemory());
        Array<String> skipped(tool.TextMemory());
        Array<String> pseudoFolders(tool.TextMemory());
        usize warnings = 0;
        if (auto listed = tool.ListCultures(folders, skipped, pseudoFolders); !listed) {
            return tool.Failed(listed.Error());
        }

        if (auto warned = tool.WarnUncookedFolders(skipped, pseudoFolders, warnings); !warned) {
            return Result<int32>::Failure(warned.Error());
        }

        if (auto dropped = GameTextCookDropUnmatched(tool, desc.commandName, folders); !dropped) {
            return Result<int32>::Failure(dropped.Error());
        }

        if (auto chosen = GameTextCookChoose(tool, desc.commandName, requested.View(),
                                             folders.View(), cultures);
            !chosen || chosen.Value() != TextToolExitSuccess) {
            return chosen;
        }
    }

    Array<StringView> roots(tool.TextMemory());
    if (auto listed = tool.LocalizationFolders(roots); !listed) {
        return tool.Failed(listed.Error());
    }

    TextCookDesc cook;
    cook.files = &files;
    cook.roots = roots.View();
    cook.cultures = cultures.View();
    TextCookResult result;
    if (auto made = PrepareTextCatalogs(cook, prepared, result); !made) {
        return tool.Failed(made.Error());
    }

    for (const TextCatalogDiagnostic& diagnostic : result.diagnostics) {
        if (auto printed = tool.PrintDiagnostic(diagnostic.severity == TextCatalogSeverity::Error,
                                                diagnostic.file.View(), diagnostic.line,
                                                diagnostic.column, diagnostic.message.View());
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }
    }

    if (result.omittedDiagnostics != 0) {
        if (auto printed = tool.Print(CommandletStream::Error,
                                      "{}: {} more translation diagnostics are not shown\n",
                                      desc.commandName, result.omittedDiagnostics);
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }
    }

    if (result.errorCount == 0) {
        return Result<int32>::Success(TextToolExitSuccess);
    }

    return tool.Finish(CommandletStream::Error, "{}: {} translation errors; nothing is published\n",
                       desc.commandName, result.errorCount);
}

Result<int32> WriteGameTexts(StringView commandName, platform::FileSystem& files,
                             const PreparedTextCatalogs& prepared, StringView folder,
                             CommandletOutput& output) noexcept {
    if (output.write == nullptr || commandName.IsEmpty() || folder.IsEmpty() ||
        prepared.files.IsEmpty()) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    TextToolCommand tool(commandName, StringView(), output, files);
    TextCookResult result;
    if (auto written = WriteTextCatalogs(files, prepared, folder, result); !written) {
        return tool.Finish(CommandletStream::Error,
                           "{}: {}: {}: cannot write the cooked texts; cook again\n", commandName,
                           StringView(ErrorCodeName(written.Error())), folder);
    }

    for (const String& path : result.notDurable) {
        if (auto printed = tool.PrintDiagnostic(
                false, path.View(), 0, 0,
                "the file was replaced but the folder update could not be confirmed as durable");
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }
    }

    return Result<int32>::Success(TextToolExitSuccess);
}

} // namespace rocks
