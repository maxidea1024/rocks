// 프로젝트 navigation 설정의 agent별 빌드 지문(Docs/Design/Navigation 5.6절 NV5b2).
#include <Navigation/NavSettingsFingerprint.h>

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAgentConfig.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavigationSettings.h>
#include <string.h>

namespace rocks {

Result<void> NavSettingsFingerprints(const NavigationSettings* settings, NamePool& names,
                                     Array<NavAgentFingerprint>& out) noexcept {
    const Span<const NavAreaDefinition> areas =
        settings != nullptr ? settings->areas.View() : Span<const NavAreaDefinition>();
    Result<NavAreaTable> table = NavAreaTable::Create(&names, areas);
    if (!table) {
        return Result<void>::Failure(table.Error());
    }

    // 설정 agent가 비면 기본 agent 하나다(subsystem Initialize와 같다).
    const NavAgentConfig defaultAgent{};
    const Span<const NavAgentConfig> agents =
        settings != nullptr && !settings->supportedAgents.IsEmpty()
            ? settings->supportedAgents.View()
            : Span<const NavAgentConfig>(&defaultAgent, 1);
    if (!out.TryReserve(out.Size() + agents.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const NavAgentConfig& agent : agents) {
        Result<ContentHash> fingerprint =
            NavBuildFingerprint(agent.agent, agent.generation, table.Value(), &names);
        if (!fingerprint) {
            return Result<void>::Failure(fingerprint.Error());
        }

        NavAgentFingerprint row(out.GetAllocator());
        row.fingerprint = fingerprint.Value();
        if (!agent.name.IsNone()) {
            Result<NameLease> lease = names.Acquire(agent.name);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            if (Result<void> assigned = row.name.TryAssign(lease.Value().View()); !assigned) {
                return assigned;
            }
        }

        (void)out.TryPushBack(Move(row));
    }

    return Result<void>::Success();
}

Result<void> FindUnusableLevelAgents(Span<const uint8> data,
                                     Span<const NavAgentFingerprint> expected,
                                     Array<NavUnusableLevelAgent>& out) noexcept {
    Result<NavLevelData> opened = NavLevelData::Open(data);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    for (const NavLevelAgent& agent : opened.Value().Agents()) {
        const NavAgentFingerprint* match = nullptr;
        for (const NavAgentFingerprint& row : expected) {
            const StringView name = row.name.View();
            if (name.ByteCount() == agent.name.ByteCount() &&
                memcmp(name.Data(), agent.name.Data(), name.ByteCount()) == 0) {
                match = &row;
                break;
            }
        }

        if (match != nullptr && match->fingerprint == agent.fingerprint) {
            continue;
        }

        NavUnusableLevelAgent dropped(out.GetAllocator());
        dropped.reason = match == nullptr ? ErrorCode::NotFound : ErrorCode::Unsupported;
        if (Result<void> named = dropped.name.TryAssign(agent.name); !named) {
            return named;
        }

        if (!out.TryPushBack(Move(dropped))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
