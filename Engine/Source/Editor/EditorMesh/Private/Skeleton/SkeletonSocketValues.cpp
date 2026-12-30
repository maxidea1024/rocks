#include "SkeletonSocketValues.h"

namespace rocks::editor {

namespace skeleton_socket_values_file {

namespace {

// 첫 값을 담고, 다른 값이 오면 비운다.
template <class T>
void Share(Optional<T>& shared, const T& value, bool first) noexcept {
    if (first) {
        shared = value;
    } else if (shared.HasValue() && shared.Value() != value) {
        shared = {};
    }
}

} // namespace

} // namespace skeleton_socket_values_file

using namespace skeleton_socket_values_file;

SharedBoneSocketValues ShareBoneSocketValues(Span<const BoneSocket> sockets) noexcept {
    SharedBoneSocketValues shared;
    for (usize index = 0; index < sockets.Size(); ++index) {
        const BoneSocket& socket = sockets[index];
        const bool first = index == 0;
        Share(shared.name, socket.name, first);
        Share(shared.bone, socket.boneName, first);
        Share(shared.alwaysAnimated, socket.forceAlwaysAnimated, first);
        shared.alwaysAnimatedChanged =
            shared.alwaysAnimatedChanged ||
            socket.forceAlwaysAnimated != BoneSocket{}.forceAlwaysAnimated;
        for (uint32 slot = 0; slot < SocketFieldCount; ++slot) {
            const auto field = static_cast<SocketField>(slot);
            shared.changed[slot] = shared.changed[slot] || !IsSocketFieldDefault(socket, field);
            for (uint32 component = 0; component < SocketComponentCount; ++component) {
                Share(shared.components[slot][component], SocketComponent(socket, field, component),
                      first);
            }
        }
    }

    return shared;
}

} // namespace rocks::editor
