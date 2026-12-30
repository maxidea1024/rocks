#pragma once

#include "TextCatalogTestSupport.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <TextCatalog/TextService.h>
#include <string.h>

// TextService·처음 언어 고르기 시험이 나눠 쓰는 도우미다(Docs/Design/Localization 8.2·8.3절).
namespace rocks::textcatalogtest {

// 로그 기록을 (무게, 템플릿)마다 센다. 서로 다른 (무게, 템플릿)은 MaxTemplates까지 담고, 넘으면
// 시험이 바로 알 수 있게 overflowed를 세운다.
class ServiceLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxTemplates = 64;
    static constexpr usize TextBytes = 160;

    // 렌더한 메시지에 text(정적 수명)가 든 기록을 세기 시작한다(MaxWatched까지 — 넘으면 Fatal).
    void Watch(const char* text) noexcept {
        if (watchedCount == MaxWatched) {
            platform::Fatal("Too many watched log texts");
        }

        watched[watchedCount++] = text;
    }

    // Watch한 text가 든 기록 수다(Watch하지 않았으면 0).
    uint32 Containing(const char* text) const noexcept {
        for (uint32 index = 0; index < watchedCount; ++index) {
            if (strcmp(watched[index], text) == 0) {
                return watchedRecords[index];
            }
        }

        return 0;
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        for (uint32 index = 0; index < watchedCount; ++index) {
            if (event.message.Contains(StringView(watched[index]),
                                       StringComparison::CaseSensitive)) {
                ++watchedRecords[index];
            }
        }

        const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                ? event.messageTemplate.ByteCount()
                                : TextBytes - 1;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == event.level && strlen(templates[index]) == bytes &&
                memcmp(templates[index], event.messageTemplate.Data(), bytes) == 0) {
                ++records[index];
                return Result<void>::Success();
            }
        }

        if (count == MaxTemplates) {
            overflowed = true;
            return Result<void>::Success();
        }

        levels[count] = event.level;
        memcpy(templates[count], event.messageTemplate.Data(), bytes);
        templates[count][bytes] = 0;
        records[count] = 1;
        ++count;
        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && strcmp(templates[index], text) == 0) {
                return records[index];
            }
        }

        return 0;
    }

    LogLevel levels[MaxTemplates]{};
    char templates[MaxTemplates][TextBytes]{};
    uint32 records[MaxTemplates]{};
    uint32 count = 0;
    bool overflowed = false;
    static constexpr uint32 MaxWatched = 4;
    const char* watched[MaxWatched]{};
    uint32 watchedRecords[MaxWatched]{};
    uint32 watchedCount = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙인다. 앞 시험이 설치 밖에서 버린 기록의 알림은 버리는
// 설치 하나로 먼저 소비한다.
struct ServiceLogs {
    ServiceLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    ServiceLogCapture capture;
    LogSystem logs;
};

// root 아래 folderName 폴더에 domain 번역 파일을 쓴다(culture는 파일 머리 값).
inline bool WriteCatalog(const CatalogScratchDirectory& folder, StringView root,
                         StringView folderName, StringView culture, StringView domain,
                         StringView entries) noexcept {
    SystemAllocator allocator;
    StringBuilder<256> directory(allocator);
    StringBuilder<256> path(allocator);
    directory.Append(root).Append("/").Append(folderName);
    path.Append(directory.View()).Append("/").Append(domain).Append(".json5");
    StringBuilder<2048> file(allocator);
    AppendCatalogFile(file, culture, domain, entries);
    return folder.MakeFolders(directory.View()) && folder.Write(path.View(), file.View());
}

// key·source 코드 문구를 context로 푼 글자다. 풀 수 없으면 Fatal이다.
inline String ShowWith(const TextContextSnapshot& context, StringView key,
                       StringView source) noexcept {
    auto text = Text::Localized(CodeKeyTextId(key), CodeTextSourceRevision(source), source);
    if (!text) {
        platform::Fatal("The test text could not be created");
    }

    auto shown = ResolveText(text.Value(), context);
    if (!shown) {
        platform::Fatal("The test text could not be resolved");
    }

    return Move(shown.Value().value);
}

// 원문 파일(Edit.Copy·Edit.Paste)과 ko 번역을 Engine 루트에 쓴다.
inline bool WriteKorean(const CatalogScratchDirectory& folder) noexcept {
    SystemAllocator allocator;
    StringBuilder<1024> entries(allocator);
    AppendAcceptedEntry(entries, "Edit.Copy", "복사", "Copy");
    AppendAcceptedEntry(entries, "Edit.Paste", "붙여넣기", "Paste");
    return WriteCatalog(folder, "Engine", "en", "en", "Edit",
                        "    \"Edit.Copy\": { source: \"Copy\" },\n"
                        "    \"Edit.Paste\": { source: \"Paste\" },\n") &&
           WriteCatalog(folder, "Engine", "ko", "ko", "Edit", entries.View());
}

// 루트 기준 경로의 변경 하나다. path·oldPath는 정적 수명 글자다.
inline platform::DirectoryChange MakeChange(platform::DirectoryChangeKind kind, StringView path,
                                            StringView oldPath = {}) noexcept {
    platform::DirectoryChange change;
    change.kind = kind;
    change.path = path.Data();
    change.pathBytes = path.ByteCount();
    change.oldPath = oldPath.IsEmpty() ? "" : oldPath.Data();
    change.oldPathBytes = oldPath.ByteCount();
    return change;
}

// 코드 문구 등록부에서 key의 지금 원문이다(없으면 "<missing>").
inline String RegisteredSource(StringView key) noexcept {
    String value(TextAllocator());
    auto found = Text::FindCodeText(key);
    if (!found) {
        (void)value.TryAssign("<missing>");
        return value;
    }

    auto shown = ResolveText(found.Value(), TextContextSnapshot::Source());
    if (!shown) {
        platform::Fatal("The registered test text could not be resolved");
    }

    return Move(shown.Value().value);
}

// roots로 서비스를 만든다. 만들 수 없으면 Fatal이다.
inline UniquePtr<TextService> MakeService(Span<const StringView> roots) noexcept {
    TextServiceDesc desc;
    desc.roots = roots;
    auto created = TextService::Create(desc);
    if (!created) {
        platform::Fatal("The test text service could not be created");
    }

    return Move(created.Value());
}

} // namespace rocks::textcatalogtest
