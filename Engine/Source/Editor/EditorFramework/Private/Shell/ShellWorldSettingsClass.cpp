#include "ShellWorldSettingsClass.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <World/WorldClassesSettings.generated.h>
#include <World/WorldClassesSettings.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <World/WorldSettingsClassResolve.h>

namespace rocks::editor {

namespace {

// 클래스 해석 실패 알림 글이다(41.2절 D3 — 셸은 WorldSettings로 계속한다).
constexpr TextLiteral WorldSettingsClassFailedText =
    Loc("Shell.WorldSettingsClass.ResolveFailed",
        "Project WorldSettings class ''{Name}'' could not be resolved. Levels use WorldSettings "
        "until it is fixed in Project Settings.");
// 이름을 담지 못했을 때(할당 실패)의 알림 글이다 — 빈 이름은 Text::Format 인자가 될 수 없다.
constexpr TextLiteral WorldSettingsClassFailedUnnamedText =
    Loc("Shell.WorldSettingsClass.ResolveFailedUnnamed",
        "The project WorldSettings class could not be resolved. Levels use WorldSettings until "
        "it is fixed in Project Settings.");
// 실패 알림이 남는 시간(초)이다(태그 사전 실패 알림과 같다).
constexpr float WorldSettingsClassFailedExpire = 6.0f;

} // namespace

ShellWorldSettingsClass::ShellWorldSettingsClass(Allocator& allocator) noexcept
    : allocator_(allocator), type_(ObjectTypeIdOf<WorldSettings>()), name_(allocator) {
}

void ShellWorldSettingsClass::Resolve(TypeRegistry& types,
                                      const config::ConfigContext* settings) noexcept {
    type_ = ObjectTypeIdOf<WorldSettings>();
    failure_ = ErrorCode::None;
    notified_ = false;
    name_.Clear();
    // 절이 없으면 World 모듈 설정을 등록하지 않은 호스트다(값을 둘 자리가 없어 대신할 값도 없다).
    const auto* classes = settings == nullptr
                              ? nullptr
                              : static_cast<const WorldClassesSettings*>(settings->FindSettings(
                                    GeneratedType<WorldClassesSettings>::Id()));
    if (classes == nullptr) {
        return;
    }

    const StringView name = classes->worldSettingsClass.View();
    WorldSettingsClassFailure why{};
    auto resolved = ResolveWorldSettingsClass(types, name, &why);
    if (resolved) {
        type_ = resolved.Value();
        return;
    }

    failure_ = resolved.Error();
    if (auto kept = name_.TryAssign(name); !kept) {
        // 알림은 이름 없는 글로 뜬다(원인은 아래 Error 로그에 있다).
        name_.Clear();
        Log::Warning(LogEditorFramework,
                     "The WorldSettings class failure notification omits the class name ({Error})",
                     ErrorCodeName(kept.Error()));
    }

    Log::Error(LogEditorFramework,
               "The WorldSettings class '{Name}' could not be resolved: {Reason} ({Error}); new "
               "and repaired levels use WorldSettings",
               name, WorldSettingsClassFailureReason(why), ErrorCodeName(resolved.Error()));
}

void ShellWorldSettingsClass::NotifyIfFailed(EditorNotifications& notifications) noexcept {
    if (failure_ == ErrorCode::None || notified_) {
        return;
    }

    notified_ = true;
    ui::NotificationInfo info(allocator_);
    info.text = name_.IsEmpty() ? Text(WorldSettingsClassFailedUnnamedText)
                                : Text::Format(WorldSettingsClassFailedText,
                                               {{"Name", Text::FromValue(name_.View())}});
    info.subText = Text::FromValue(ErrorCodeName(failure_));
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = WorldSettingsClassFailedExpire;
    (void)notifications.AddShowLogLink(info);
    // 띄우지 못하면 Add가 원인 Warning을 남긴다.
    (void)notifications.Add(Move(info));
}

} // namespace rocks::editor
