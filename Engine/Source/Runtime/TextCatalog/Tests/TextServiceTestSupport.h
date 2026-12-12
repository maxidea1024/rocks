#pragma once

#include "TextCatalogTestSupport.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <TextCatalog/TextService.h>
#include <string.h>

// TextService·처음 언어 고르기 시험이 나눠 쓰는 도우미다(Docs/Design/Localization 8.2·8.3절).
namespace rocks::textcatalogtest {

// 로그 기록의 무게와 템플릿을 모은다.
class ServiceLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 160;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && strcmp(templates[index], text) == 0) {
                ++matches;
            }
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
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
