#include <Animation/AnimationClip.h>
#include <Animation/ClipEventSettingsRule.h>
#include <Platform/Sync.h>

// 이벤트 설정의 규칙 표다(Docs/Design/AnimationComposition 8.8절).
namespace rocks {
namespace clip_event_settings_rules {

struct RuleEntry {
    TypeId type;
    ClipEventSettingsRule rule = nullptr;
};

struct RuleTable {
    platform::Mutex lock;
    RuleEntry entries[MaxClipEventSettingsRules];
    usize count = 0;
};

RuleTable& Rules() noexcept {
    static RuleTable table;
    return table;
}

} // namespace clip_event_settings_rules

Result<void> RegisterClipEventSettingsRule(TypeId type, ClipEventSettingsRule rule) noexcept {
    if (type == TypeId{} || rule == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    clip_event_settings_rules::RuleTable& table = clip_event_settings_rules::Rules();
    platform::LockGuard guard(table.lock);
    for (usize index = 0; index < table.count; ++index) {
        if (table.entries[index].type == type) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (table.count == MaxClipEventSettingsRules) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    table.entries[table.count].type = type;
    table.entries[table.count].rule = rule;
    ++table.count;
    return Result<void>::Success();
}

Result<void> UnregisterClipEventSettingsRule(TypeId type) noexcept {
    clip_event_settings_rules::RuleTable& table = clip_event_settings_rules::Rules();
    platform::LockGuard guard(table.lock);
    for (usize index = 0; index < table.count; ++index) {
        if (table.entries[index].type == type) {
            // 등록한 차례가 어긴 규칙을 알리는 차례이므로 지킨다.
            for (usize next = index + 1; next < table.count; ++next) {
                table.entries[next - 1] = table.entries[next];
            }

            --table.count;
            table.entries[table.count] = clip_event_settings_rules::RuleEntry{};
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

const char* FindClipEventSettingsIssue(const ClipEvent& event, const Skeleton* skeleton) noexcept {
    if (event.settings.IsEmpty()) {
        return nullptr;
    }

    // 규칙을 부르는 동안 잠근다. 그래야 모듈이 규칙을 뺀 뒤에 그 함수가 불리지 않는다.
    clip_event_settings_rules::RuleTable& table = clip_event_settings_rules::Rules();
    platform::LockGuard guard(table.lock);
    for (usize index = 0; index < table.count; ++index) {
        const clip_event_settings_rules::RuleEntry& entry = table.entries[index];
        if (!event.settings.Type().IsA(entry.type)) {
            continue;
        }

        if (const char* issue = entry.rule(event, skeleton)) {
            return issue;
        }
    }

    return nullptr;
}

} // namespace rocks
