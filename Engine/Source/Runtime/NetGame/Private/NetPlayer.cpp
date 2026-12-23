#include <NetGame/NetPlayer.generated.h>
#include <NetGame/NetPlayer.h>

namespace rocks::net {

NetPlayer::NetPlayer(Allocator& allocator) noexcept : Player(allocator) {
}

NetPlayer::~NetPlayer() noexcept = default;

} // namespace rocks::net
