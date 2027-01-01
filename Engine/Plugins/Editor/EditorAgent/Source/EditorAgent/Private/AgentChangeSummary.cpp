#include "AgentChangeSummary.h"

#include <Core/Move.h>

namespace rocks::editor {

namespace {

bool IsSameField(const AgentLevelChange& left, const AgentLevelChange& right) noexcept {
    return left.kind == right.kind && left.object == right.object &&
           EqualsIgnoringAsciiCase(left.field.View(), right.field.View());
}

} // namespace

AgentChangeGroup* AgentChangeSummary::Group(uint32 actor) noexcept {
    for (AgentChangeGroup& group : groups_) {
        if (group.actor == actor) {
            return &group;
        }
    }

    return nullptr;
}

Result<void> AgentChangeSummary::Build(Span<const AgentLevelEditRecord> edits) noexcept {
    groups_.Clear();
    more_ = 0;
    // Actor를 만들었는지 지웠는지를 먼저 안다. 그러면 그 안의 다른 줄은 필요 없다.
    for (const AgentLevelEditRecord& edit : edits) {
        more_ += edit.more;
        for (const AgentLevelChange& change : edit.changes) {
            AgentChangeGroup* group = Group(change.actor);
            if (group == nullptr) {
                AgentChangeGroup fresh(allocator_);
                fresh.actor = change.actor;
                fresh.named = &change;
                if (auto added = groups_.TryPushBack(Move(fresh)); !added) {
                    return added;
                }

                group = &groups_.Last();
            }

            if (change.object == change.actor && (change.kind == AgentLevelChangeKind::Created ||
                                                  change.kind == AgentLevelChangeKind::Deleted)) {
                group->kind = change.kind;
            }
        }
    }

    for (const AgentLevelEditRecord& edit : edits) {
        for (const AgentLevelChange& change : edit.changes) {
            AgentChangeGroup& group = *Group(change.actor);
            if (group.IsWhole() && (change.object != change.actor || change.kind != group.kind)) {
                continue;
            }

            AgentChangeLine* line = nullptr;
            for (AgentChangeLine& known : group.lines) {
                if (IsSameField(*known.last, change)) {
                    line = &known;
                    break;
                }
            }

            if (line != nullptr) {
                line->last = &change;
            } else if (auto added = group.lines.TryPushBack(
                           AgentChangeLine{.first = &change, .last = &change});
                       !added) {
                return added;
            }
        }
    }

    // 고쳤다가 처음 값으로 돌려놓은 것은 바뀐 것이 아니다.
    for (usize at = groups_.Size(); at > 0; --at) {
        Array<AgentChangeLine>& lines = groups_[at - 1].lines;
        for (usize index = lines.Size(); index > 0; --index) {
            const AgentChangeLine& line = lines[index - 1];
            if (line.first != line.last && line.last->kind == AgentLevelChangeKind::Edited &&
                line.first->before.View() == line.last->after.View()) {
                static_cast<void>(lines.TryRemoveAt(index - 1, 1));
            }
        }

        if (lines.IsEmpty()) {
            static_cast<void>(groups_.TryRemoveAt(at - 1, 1));
        }
    }

    return Result<void>::Success();
}

void AgentChangeSummary::Mark(const AgentChangeKey& key, AgentChangeState state) noexcept {
    for (AgentChangeGroup& group : groups_) {
        for (AgentChangeLine& line : group.lines) {
            if (line.state == AgentChangeState::Unknown && line.Key() == key) {
                line.state = state;
            }
        }
    }
}

usize AgentChangeSummary::LineCount() const noexcept {
    usize count = 0;
    for (const AgentChangeGroup& group : groups_) {
        count += group.lines.Size();
    }

    return count;
}

usize AgentChangeSummary::FieldCount() const noexcept {
    usize count = 0;
    for (const AgentChangeGroup& group : groups_) {
        for (const AgentChangeLine& line : group.lines) {
            count += line.last->kind == AgentLevelChangeKind::Edited ? 1 : 0;
        }
    }

    return count;
}

usize AgentChangeSummary::Count(AgentChangeState state) const noexcept {
    usize count = 0;
    for (const AgentChangeGroup& group : groups_) {
        for (const AgentChangeLine& line : group.lines) {
            count += line.state == state ? 1 : 0;
        }
    }

    return count;
}

} // namespace rocks::editor
