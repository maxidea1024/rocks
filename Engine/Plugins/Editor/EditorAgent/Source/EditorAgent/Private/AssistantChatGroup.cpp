#include "AssistantChatGroup.h"

#include <Core/Time/TimeSpan.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr int64 WeekDays = 7;
constexpr int64 MonthDays = 30;

// 이 PC의 날짜를 센 수다. 시간대를 모르면 UTC로 센다.
int64 LocalDay(DateTime utc) noexcept {
    const auto local = utc.TryToLocal();
    return (local ? local.Value() : utc).Ticks() / TimeSpan::TicksPerDay;
}

} // namespace

AssistantChatGroup AssistantChatGroupOf(const AgentChatRecord& record, DateTime now) noexcept {
    if (record.pinned) {
        return AssistantChatGroup::Pinned;
    }

    const int64 days = LocalDay(now) - LocalDay(record.used);
    if (days <= 0) {
        return AssistantChatGroup::Today;
    }

    if (days == 1) {
        return AssistantChatGroup::Yesterday;
    }

    return days <= WeekDays    ? AssistantChatGroup::Week
           : days <= MonthDays ? AssistantChatGroup::Month
                               : AssistantChatGroup::Older;
}

Text AssistantChatGroupName(AssistantChatGroup group) noexcept {
    switch (group) {
    case AssistantChatGroup::Pinned:
        return Loc("EditorAgent.Chats.Pinned", "PINNED");
    case AssistantChatGroup::Today:
        return Loc("EditorAgent.Chats.Today", "TODAY");
    case AssistantChatGroup::Yesterday:
        return Loc("EditorAgent.Chats.Yesterday", "YESTERDAY");
    case AssistantChatGroup::Week:
        return Loc("EditorAgent.Chats.Week", "PREVIOUS 7 DAYS");
    case AssistantChatGroup::Month:
        return Loc("EditorAgent.Chats.Month", "PREVIOUS 30 DAYS");
    case AssistantChatGroup::Older:
        break;
    }

    return Loc("EditorAgent.Chats.Older", "OLDER");
}

} // namespace rocks::editor
