#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnWatcher.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <FoliageTools/Spawn/FoliageSpawnProgress.h>
#include <Localization/Text.h>

namespace rocks {

namespace ui {

class NotificationItem;

} // namespace ui

namespace editor {

class EditorNotifications;
struct PanelServices;

} // namespace editor

// 볼륨을 다시 뿌리는 일을 셸 알림 하나로 보인다(Docs/Design/Foliage 13.9절). 도는 동안 Cancel
// 단추가 있고, 물을 때는 Continue도 있다. 끝나면 같은 알림에 결과를 적고 사라지게 한다. 셸이
// 없으면 아무것도 보이지 않는다.
//
// 수명: 없앨 때 떠 있는 알림의 단추를 끊는다. 스레드: UI 스레드 전용이다.
class FoliageSpawnNotifier final : public FoliageSpawnWatcher {
public:
    // 단추의 차례다(ui::NotificationItem::ButtonAt).
    static constexpr usize ContinueButton = 0;
    static constexpr usize CancelButton = 1;
    // 결과를 읽을 동안(초) 보인다.
    static constexpr float ResultSeconds = 5.0f;

    struct Parts {
        // 셸의 재료다. null을 주어도 된다.
        Delegate<const editor::PanelServices*()> shell;
        // 단추를 눌렀다.
        Delegate<void()> cancelled;
        Delegate<void()> continued;
    };

    explicit FoliageSpawnNotifier(Parts&& parts) noexcept;
    ~FoliageSpawnNotifier() override;

    FoliageSpawnNotifier(const FoliageSpawnNotifier&) = delete;
    FoliageSpawnNotifier& operator=(const FoliageSpawnNotifier&) = delete;

    void OnSpawnProgress(const FoliageSpawnProgress& progress) noexcept override;
    void OnSpawnQuestion(usize count) noexcept override;
    void OnSpawnEnded(const FoliageSpawnReport& report) noexcept override;

private:
    editor::EditorNotifications* Notifications() const noexcept;
    // 도는 동안의 알림이다. 없으면 띄운다. 띄우지 못하면 null이다.
    SharedPtr<ui::NotificationItem> Running() noexcept;
    void SetAsking(ui::NotificationItem& item, bool isAsking) noexcept;

    Parts parts_;
    WeakPtr<ui::NotificationItem> item_;
    // 알림에 적은 진행이다. 같으면 다시 적지 않는다.
    FoliageSpawnProgress shown_;
    bool isAsking_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
