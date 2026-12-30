#include "DemoEditorSettings.h"
#include "DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <ToolElements/Inputs/TransformRowValue.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::ui {

namespace {

constexpr StringView BindingsFileName = "KeyBindings.json5";
constexpr StringView CorruptBindingsFileName = "KeyBindings.corrupt.json5";
constexpr StringView SettingsFileName = "EditorSettings.json5";
constexpr StringView CorruptSettingsFileName = "EditorSettings.corrupt.json5";
// 배율 잠금 설정 키다(UE SelectionDetails.PreserveScaleRatio — Docs/Design/UiToolkit 34.3절).
constexpr StringView PreserveScaleRatioKey = "TransformInput.PreserveScaleRatio";

} // namespace

DemoEditorSettings::DemoEditorSettings(Allocator& allocator, BindingManager& bindings,
                                       TransformRowValue* scale) noexcept
    : allocator_(allocator), bindings_(bindings), scale_(scale),
      bindingsFile_(allocator, BindingsFileName, CorruptBindingsFileName),
      settingsFile_(allocator, SettingsFileName, CorruptSettingsFileName) {
}

DemoEditorSettings::~DemoEditorSettings() noexcept {
    if (saving_) {
        bindings_.RemoveOnChanged(subscription_);
        if (scale_) {
            scale_->SetOnPreserveScaleRatioChanged({});
        }
    }
}

void DemoEditorSettings::Load() noexcept {
    bool exists = false;
    // 손상이면 BindingManager가 경고를 남기고 기본 단축키로 시작한다(원본은 첫 저장 전에 남긴다).
    if (bindingsFile_.Read(exists) && exists && !bindings_.Deserialize(bindingsFile_.Text())) {
        bindingsFile_.MarkCorrupt();
    }

    LoadSettings();
}

void DemoEditorSettings::LoadSettings() noexcept {
    bool exists = false;
    if (!settingsFile_.Read(exists) || !exists) {
        return;
    }

    JsonDocument document(allocator_);
    JsonReadOptions options;
    options.syntax = JsonSyntax::Json5;
    const JsonError error = document.Parse(settingsFile_.Text(), options);
    const JsonValue root = document.Root();
    const bool object = error.code == JsonErrorCode::None && root.IsValid() && root.IsObject();
    const JsonValue preserve = object ? root.Find(PreserveScaleRatioKey) : JsonValue();
    if (!object || (preserve.IsValid() && !preserve.IsBool())) {
        settingsFile_.MarkCorrupt();
        Log::Warning(LogUiDemo,
                     "'{File}' is not a JSON5 object with a bool '{Key}'; using the defaults",
                     settingsFile_.Name(), PreserveScaleRatioKey);
        return;
    }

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

void DemoEditorSettings::SaveBindings() noexcept {
    String text(allocator_);
    if (auto serialized = bindings_.Serialize(text); !serialized) {
        Log::Error(LogUiDemo, "Key bindings could not be serialized ({Error})",
                   ErrorCodeName(serialized.Error()));
        return;
    }

    // 쓰기 실패는 DemoSettingsFile이 원인을 남긴다.
    (void)bindingsFile_.Write(text.View());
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

    // 쓰기 실패는 DemoSettingsFile이 원인을 남긴다.
    (void)settingsFile_.Write(text.View());
}

} // namespace rocks::ui
