#include "NetHostShared.h"

#include "NetGameLog.h"

#include <Base/Compiler.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/DateTime.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <NetGame/NetGameSettings.h>

namespace rocks::net {

void NetHostShared::SetRole(config::NetworkRole role) noexcept {
    if (settings != nullptr) {
        if (auto set = settings->SetNetworkRole(role); !set) {
            Log::Warning(LogNetGame, "Cannot change the network role of the settings: {Error}",
                         ErrorCodeName(set.Error()));
        }
    }
}

bool NetHostShared::AllowsUnverifiedPlayers() const noexcept {
    return settings != nullptr ? NetAllowUnverifiedPlayersSetting() : ROCKS_BUILD_RELEASE == 0;
}

bool NetHostShared::TrustsAnyKey() const noexcept {
    return settings != nullptr ? NetTrustAnyKeySetting() : ROCKS_BUILD_RELEASE == 0;
}

bool NetHostShared::SkipsContentCheck() const noexcept {
    return settings != nullptr && NetSkipContentCheckSetting();
}

NetSessionHash NetHostShared::ContentHash() const noexcept {
    static_assert(NetSessionHashBytes == rocks::ContentHash::Bytes);
    NetSessionHash hash = desc.contentHash;
    if (!(hash == NetSessionHash{})) {
        return hash;
    }

    if (const auto* assets = engine->GetSubsystem<EngineAssetsSubsystem>(); assets != nullptr) {
        const rocks::ContentHash& cooked = assets->Manifest().contentHash;
        for (usize index = 0; index < NetSessionHashBytes; ++index) {
            hash.bytes[index] = cooked.bytes[index];
        }
    }

    return hash;
}

NetReplicationSettings NetHostShared::Replication() const noexcept {
    return settings != nullptr ? NetReplicationSetting() : desc.replication;
}

uint32 NetHostShared::StartTimeoutMs() const noexcept {
    return settings != nullptr ? NetStartTimeoutSetting() : desc.startTimeoutMs;
}

uint32 NetHostShared::ServerStartTimeoutMs() const noexcept {
    const uint32 wanted =
        settings != nullptr ? NetServerStartTimeoutSetting() : desc.serverStartTimeoutMs;
    // 멈춘 클라이언트가 자리와 Pawn을 끝없이 쥐게 두지 않는다.
    return wanted == 0 && ROCKS_BUILD_RELEASE != 0 ? NetDefaultServerStartTimeoutMs : wanted;
}

Result<void> NetHostShared::TryWriteStateFile(StringView kind, StringView content,
                                              String& path) noexcept {
    const DateTime now = DateTime::UtcNow();
    int32 year = 0;
    int32 month = 0;
    int32 day = 0;
    now.GetDate(year, month, day);
    // 같은 때에 여럿을 써도 겹치지 않게 순번을 붙인다.
    StringBuilder<> name(NetAllocator());
    name.AppendFormat("{:04}{:02}{:02}-{:02}{:02}{:02}-{:03}-{}-{}.txt", year, month, day,
                      now.Hour(), now.Minute(), now.Second(), now.Millisecond(), ++stateDumps,
                      kind);
    StringBuilder<> whole(NetAllocator());
    whole.AppendFormat("{}/{}", desc.stateDirectory, name.View());
    if (auto named = whole.Status(); !named) {
        return named;
    }

    if (auto kept = path.TryAssign(whole.View()); !kept) {
        return kept;
    }

    if (auto named = name.Status(); !named) {
        return named;
    }

    auto written = WriteFileAtomically(
        platform::PhysicalFileSystem(), NetAllocator(), desc.stateDirectory, name.View(),
        Span<const uint8>(reinterpret_cast<const uint8*>(content.Data()), content.ByteCount()));
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

} // namespace rocks::net
