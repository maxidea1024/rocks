#include <NetDiagnostics/NetOverlay.h>

namespace rocks::net {

Result<void> AppendNetOverlay(StringBuilderBase& out, const NetOverlay& overlay) noexcept {
    return out.TryAppendFormat("ping {:.0f} ms loss {:.1f}% in {:.0f} kbps out {:.0f} kbps {}{}{}",
                               overlay.rttMs, overlay.lossPercent,
                               overlay.receivedKilobitsPerSecond, overlay.sentKilobitsPerSecond,
                               NetPathKindName(overlay.path), overlay.isUnstable ? " UNSTABLE" : "",
                               overlay.isSendLimited ? " SEND LIMITED" : "");
}

} // namespace rocks::net
