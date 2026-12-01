#include "DemoColorThemes.h"
#include "DemoLog.h"

#include <AssetDatabase/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>

namespace rocks::ui {

namespace {

constexpr StringView ThemeDirectory = "Saved/UiDemo";
constexpr StringView ThemeFile = "ColorThemes.json";
constexpr StringView CorruptThemeFile = "ColorThemes.corrupt.json";
constexpr uint64 ThemeFileLimit = 4 * 1024 * 1024;

Span<const uint8> AsBytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

} // namespace

DemoColorThemes::DemoColorThemes(Allocator& allocator) noexcept
    : allocator_(allocator), store_(allocator), original_(allocator) {
}

DemoColorThemes::~DemoColorThemes() noexcept {
    if (saving_) {
        store_.RemoveOnChanged(subscription_);
    }
}

ColorThemeStore& DemoColorThemes::Store() noexcept {
    return store_;
}

void DemoColorThemes::Load() noexcept {
    StringBuilder<> path(allocator_);
    if (!path.TryAppend(ThemeDirectory) || !path.TryAppend("/") || !path.TryAppend(ThemeFile)) {
        unreadable_ = true;
        Log::Error(LogUiDemo, "The color theme path could not be built; color theme changes are "
                              "not saved");
        return;
    }

    bool exists = false;
    auto read = ReadWholeFile(platform::PhysicalFileSystem(), path.View(), ThemeFileLimit,
                              original_, exists);
    if (!read) {
        // 읽지 못한 파일(크기 초과·공유 위반·권한)은 덮어쓰지 않는다 — 저장을 막는다(25.7절).
        unreadable_ = true;
        Log::Error(LogUiDemo,
                   "Color themes could not be read from '{Path}' ({Error}); starting with the "
                   "default themes and not saving over that file",
                   path.View(), ErrorCodeName(read.Error()));
        original_.Clear();
        return;
    }

    if (!exists) {
        return;
    }

    const StringView text(reinterpret_cast<const char*>(original_.Data()), original_.Size());
    // 손상이면 저장소가 경고를 남기고 기본 상태로 시작한다. 원본은 첫 저장 전에 남긴다.
    if (store_.Deserialize(text)) {
        original_.Clear();
    }
}

Result<void> DemoColorThemes::EnableSaving() noexcept {
    if (saving_) {
        return Result<void>::Success();
    }

    auto subscribed =
        store_.AddOnChanged(Delegate<void()>::CreateLambda([this]() noexcept { Save(); }));
    if (!subscribed) {
        return Result<void>::Failure(subscribed.Error());
    }

    subscription_ = subscribed.Value();
    saving_ = true;
    return Result<void>::Success();
}

void DemoColorThemes::Save() noexcept {
    if (unreadable_) {
        if (!unreadableReported_) {
            unreadableReported_ = true;
            Log::Error(LogUiDemo,
                       "Color theme changes are not saved: the existing file '{File}' "
                       "could not be read at startup",
                       ThemeFile);
        }

        return;
    }

    auto& files = platform::PhysicalFileSystem();
    if (store_.HasUnsavedCorruptSource()) {
        auto kept = WriteFileAtomically(files, allocator_, ThemeDirectory, CorruptThemeFile,
                                        Span<const uint8>(original_.Data(), original_.Size()));
        if (!kept) {
            Log::Error(LogUiDemo,
                       "The corrupt color theme file could not be preserved as '{File}' ({Error}); "
                       "color theme changes are not saved",
                       CorruptThemeFile, ErrorCodeName(kept.Error()));
            return;
        }

        Log::Warning(LogUiDemo, "The corrupt color theme file was preserved as '{File}'",
                     CorruptThemeFile);
        store_.ClearCorruptSource();
        original_.Clear();
    }

    String text(allocator_);
    auto serialized = store_.Serialize(text);
    if (!serialized) {
        Log::Error(LogUiDemo, "Color themes could not be serialized ({Error})",
                   ErrorCodeName(serialized.Error()));
        return;
    }

    auto written =
        WriteFileAtomically(files, allocator_, ThemeDirectory, ThemeFile, AsBytes(text.View()));
    if (!written) {
        Log::Error(LogUiDemo, "Color themes could not be saved to '{Directory}/{File}' ({Error})",
                   ThemeDirectory, ThemeFile, ErrorCodeName(written.Error()));
    }
}

} // namespace rocks::ui
