#include <NetLoad/NetLoadActors.generated.h>
#include <NetLoad/NetLoadActors.h>

namespace rocks::net {

void NetLoadActor::SetStart(float newEnergy, int32 newMode, Name newTitle) noexcept {
    energy = newEnergy;
    ROCKS_NET_DIRTY(energy);
    mode = newMode;
    ROCKS_NET_DIRTY(mode);
    title = newTitle;
    ROCKS_NET_DIRTY(title);
}

void NetLoadActor::SetHealth(float value) noexcept {
    health = value;
    ROCKS_NET_DIRTY(health);
}

} // namespace rocks::net
