#include "DemoEditorSettings.h"
#include "DemoLog.h"

#include <AssetDatabase/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <ToolElements/Inputs/TransformRowValue.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::ui {

namespace {

constexpr StringView SettingsDirectory = "Saved/UiDemo";
constexpr StringView BindingsFileName = "KeyBindings.json5";
constexpr StringView CorruptBindingsFileName = "KeyBindings.corrupt.json5";
constexpr StringView SettingsFileName = "EditorSettings.json5";
constexpr StringView CorruptSettingsFileName = "EditorSettings.corrupt.json5";
// 배율 잠금 설정 키다(UE SelectionDetails.PreserveScaleRatio — Docs/Design/UiToolkit 34.3절).
constexpr StringView PreserveScaleRatioKey = "TransformInput.PreserveScaleRatio";
constexpr uint64 SettingsFileLimit = 4 * 1024 * 1024;

Span<const uint8> AsBytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

} // namespace

DemoEditorSettings::DemoEditorSettings(Allocator& allocator, BindingManager& bindings,
                                       TransformRowValue* scale) noexcept
    : allocator_(allocator), bindings_(bindings), scale_(scale),
      bindingsFile_{BindingsFileName, CorruptBindingsFileName, Array<uint8>(allocator)},
      settingsFile_{SettingsFileName, CorruptSettingsFileName, Array<uint8>(allocator)} {
}

DemoEditorSettings::~DemoEditorSettings() noexcept {
    if (saving_) {
        bindings_.RemoveOnChanged(subscription_);
        if (scale_) {
            scale_->SetOnPreserveScaleRatioChanged({});
        }
    }
}

bool DemoEditorSettings::Read(SettingsFile& file, bool& exists) noexcept {
    StringBuilder<> path(allocator_);
    exists = false;
    if (!path.TryAppend(SettingsDirectory) || !path.TryAppend("/") || !path.TryAppend(file.name)) {
        file.unreadable = true;
        Log::Error(LogUiDemo, "The path of '{File}' could not be built; its changes are not saved",
                   file.name);
        return false;
    }

    auto read = ReadWholeFile(platform::PhysicalFileSystem(), path.View(), SettingsFileLimit,
                              file.original, exists);
    if (!read) {
        // 읽지 못한 파일(크기 초과·공유 위반·권한)은 덮어쓰지 않는다 — 저장을 막는다.
        file.unreadable = true;
        Log::Error(LogUiDemo,
                   "'{Path}' could not be read ({Error}); starting with defaults and not saving "
                   "over that file",
                   path.View(), ErrorCodeName(read.Error()));
        file.original.Clear();
        return false;
    }

    return true;
}

void DemoEditorSettings::Load() noexcept {
    bool exists = false;
    if (Read(bindingsFile_, exists) && exists) {
        const StringView text(reinterpret_cast<const char*>(bindingsFile_.original.Data()),
                              bindingsFile_.original.Size());
        // 손상이면 BindingManager가 경고를 남기고 기본 단축키로 시작한다. 원본은 첫 저장 전에
        // 남긴다.
        if (bindings_.Deserialize(text)) {
            bindingsFile_.original.Clear();
        } else {
            bindingsFile_.corrupt = true;
        }
    }

    LoadSettings();
}

void DemoEditorSettings::LoadSettings() noexcept {
    bool exists = false;
    if (!Read(settingsFile_, exists) || !exists) {
        return;
    }

    const StringView text(reinterpret_cast<const char*>(settingsFile_.original.Data()),
                          settingsFile_.original.Size());
    JsonDocument document(allocator_);
    JsonReadOptions options;
    options.syntax = JsonSyntax::Json5;
    const JsonError error = document.Parse(text, options);
    const JsonValue root = document.Root();
    const JsonValue preserve =
        error.code == JsonErrorCode::None && root.IsValid() && root.IsObject()
            ? root.Find(PreserveScaleRatioKey)
            : JsonValue();
    const bool shaped = error.code == JsonErrorCode::None && root.IsValid() && root.IsObject() &&
                        (!preserve.IsValid() || preserve.IsBool());
    if (!shaped) {
        settingsFile_.corrupt = true;
        Log::Warning(LogUiDemo,
                     "'{File}' is not a JSON5 object with a bool '{Key}'; using the defaults",
                     settingsFile_.name, PreserveScaleRatioKey);
        return;
    }

    settingsFile_.original.Clear();
    if (preserve.IsValid() && scale_) {
        if (auto set = scale_->SetPreserveScaleRatio(preserve.GetBool()); !set) {
            Log::Warning(LogUiDemo, "The saved scale lock could not be applied ({Error})",
                         ErrorCodeName(set.Error()));
        }
    }
}

Result<void> DemoEditorSettings::EnableSaving() noexcept {
    if (saving_) {
        return Result<void>::Success();
    }

    auto subscribed = bindings_.AddOnChanged(
        BindingManager::ChangedHandler::CreateLambda([this]() noexcept { SaveBindings(); }));
    if (!subscribed) {
        return Result<void>::Failure(subscribed.Error());
    }

    subscription_ = subscribed.Value();
    if (scale_) {
        scale_->SetOnPreserveScaleRatioChanged(
            Delegate<void(bool)>::CreateLambda([this](bool) noexcept { SaveSettings(); }));
    }

    saving_ = true;
    return Result<void>::Success();
}

void DemoEditorSettings::Write(SettingsFile& file, StringView text) noexcept {
    if (file.unreadable) {
        if (!file.unreadableReported) {
            file.unreadableReported = true;
            Log::Error(LogUiDemo,
                       "Changes are not saved: the existing file '{File}' could not be read at "
                       "startup",
                       file.name);
        }

        return;
    }

    auto& files = platform::PhysicalFileSystem();
    if (file.corrupt) {
        auto kept =
            WriteFileAtomically(files, allocator_, SettingsDirectory, file.corruptName,
                                Span<const uint8>(file.original.Data(), file.original.Size()));
        if (!kept) {
            Log::Error(LogUiDemo,
                       "The corrupt file could not be preserved as '{File}' ({Error}); changes "
                       "are not saved",
                       file.corruptName, ErrorCodeName(kept.Error()));
            return;
        }

        Log::Warning(LogUiDemo, "The corrupt file was preserved as '{File}'", file.corruptName);
        file.corrupt = false;
        file.original.Clear();
    }

    auto written =
        WriteFileAtomically(files, allocator_, SettingsDirectory, file.name, AsBytes(text));
    if (!written) {
        Log::Error(LogUiDemo, "'{Directory}/{File}' could not be saved ({Error})",
                   SettingsDirectory, file.name, ErrorCodeName(written.Error()));
    }
}

void DemoEditorSettings::SaveBindings() noexcept {
    String text(allocator_);
    if (auto serialized = bindings_.Serialize(text); !serialized) {
        Log::Error(LogUiDemo, "Key bindings could not be serialized ({Error})",
                   ErrorCodeName(serialized.Error()));
        return;
    }

    Write(bindingsFile_, text.View());
}

void DemoEditorSettings::SaveSettings() noexcept {
    StringBuilder<> text(allocator_);
    JsonWriter writer(text, {});
    auto written = writer.BeginObject();
    if (written) {
        written = writer.Key(PreserveScaleRatioKey);
    }

    if (written) {
        written = writer.Bool(scale_ && scale_->IsPreserveScaleRatio());
    }

    if (written) {
        written = writer.EndObject();
    }

    if (!written) {
        Log::Error(LogUiDemo, "Editor settings could not be serialized ({Error})",
                   ErrorCodeName(written.Error()));
        return;
    }

    Write(settingsFile_, text.View());
}

} // namespace rocks::ui
