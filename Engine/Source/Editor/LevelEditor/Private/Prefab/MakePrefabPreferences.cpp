#include "MakePrefabPreferences.h"

#include "../LevelEditorLog.h"

#include <Config/ConfigContext.h>
#include <EditorBackend/WorldEditing/MakePrefabUserSettings.generated.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>

namespace rocks::editor {

namespace make_prefab_preferences_file {

namespace {

constexpr StringView AlwaysShowTarget = "Editor.MakePrefab.alwaysShowDialog";
constexpr StringView PivotTarget = "Editor.MakePrefab.pivot";

// 설정 파일에 쓰는 이름이다(PrefabPivotKind의 열거자 이름).
StringView PivotToken(PrefabPivotKind pivot) noexcept {
    switch (pivot) {
    case PrefabPivotKind::BottomCenter:
        return "BottomCenter";
    case PrefabPivotKind::Center:
        return "Center";
    case PrefabPivotKind::Actor:
        return "Actor";
    case PrefabPivotKind::WorldOrigin:
        return "WorldOrigin";
    }

    return "BottomCenter";
}

} // namespace

} // namespace make_prefab_preferences_file

using namespace make_prefab_preferences_file;

MakePrefabOptions ReadMakePrefabOptions(const config::ConfigContext* settings) noexcept {
    MakePrefabOptions options;
    const void* found = settings == nullptr
                            ? nullptr
                            : settings->FindSettings(GeneratedType<MakePrefabUserSettings>::Id());
    if (found != nullptr) {
        const auto& values = *static_cast<const MakePrefabUserSettings*>(found);
        options.pivot = values.pivot;
        options.alwaysShowDialog = values.alwaysShowDialog;
    }

    return options;
}

void WriteMakePrefabOptions(config::ConfigContext* settings, platform::FileSystem& files,
                            const MakePrefabOptions& options) noexcept {
    if (settings == nullptr) {
        return;
    }

    const MakePrefabOptions before = ReadMakePrefabOptions(settings);
    if (before.pivot == options.pivot && before.alwaysShowDialog == options.alwaysShowDialog) {
        return;
    }

    UserSettingsWriter writer(LogLevelEditor, "create prefab");
    if (!writer.Attach(*settings, files, GeneratedType<MakePrefabUserSettings>::Id())) {
        return;
    }

    const UserSettingValue values[] = {
        {PivotTarget, PivotToken(options.pivot)},
        {AlwaysShowTarget, options.alwaysShowDialog ? StringView("true") : StringView("false")}};
    (void)writer.Write(values);
    writer.Detach();
}

} // namespace rocks::editor
