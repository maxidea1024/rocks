#include "SocketFields.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <UiFramework/Controls/RotatorInputBox.h>

namespace rocks::editor {

namespace socket_fields_file {

namespace {

// 성분이 있는 자리다(Tag는 null).
template <class Socket>
auto* ComponentOf(Socket& socket, SocketField field, uint32 component) noexcept {
    using Number = decltype(&socket.relativeLocation.x);
    const auto axisOf = [component](auto& vector) noexcept -> Number {
        return component == 0 ? &vector.x : component == 1 ? &vector.y : &vector.z;
    };
    switch (field) {
    case SocketField::Location:
        return axisOf(socket.relativeLocation);
    case SocketField::Scale:
        return axisOf(socket.relativeScale);
    case SocketField::Rotation: {
        auto& rotation = socket.relativeRotation;
        return static_cast<Number>(component == ui::RotatorRollComponent    ? &rotation.roll
                                   : component == ui::RotatorPitchComponent ? &rotation.pitch
                                                                            : &rotation.yaw);
    }
    case SocketField::Tag:
        break;
    }

    return static_cast<Number>(nullptr);
}

double DefaultComponent(SocketField field) noexcept {
    return field == SocketField::Scale ? 1.0 : 0.0;
}

template <class Socket>
double ReadComponent(const Socket& socket, SocketField field, uint32 component) noexcept {
    const double* const value = ComponentOf(socket, field, component);
    return value != nullptr ? *value : 0.0;
}

template <class Socket>
bool WriteComponent(Socket& socket, SocketField field, uint32 component, double value) noexcept {
    double* const target = ComponentOf(socket, field, component);
    if (target == nullptr || *target == value) {
        return false;
    }

    *target = value;
    return true;
}

template <class Socket>
bool HasDefaultComponents(const Socket& socket, SocketField field) noexcept {
    for (uint32 component = 0; component < SocketComponentCount; ++component) {
        if (ReadComponent(socket, field, component) != DefaultComponent(field)) {
            return false;
        }
    }

    return true;
}

template <class Socket>
void ResetComponents(Socket& socket, SocketField field) noexcept {
    for (uint32 component = 0; component < SocketComponentCount; ++component) {
        (void)WriteComponent(socket, field, component, DefaultComponent(field));
    }
}

} // namespace

} // namespace socket_fields_file

using namespace socket_fields_file;

StringView SocketFieldName(SocketField field) noexcept {
    switch (field) {
    case SocketField::Location:
        return "relativeLocation";
    case SocketField::Rotation:
        return "relativeRotation";
    case SocketField::Scale:
        return "relativeScale";
    case SocketField::Tag:
        break;
    }

    return "tag";
}

Optional<SocketField> FindSocketField(StringView toolName) noexcept {
    for (const SocketField field :
         {SocketField::Location, SocketField::Rotation, SocketField::Scale, SocketField::Tag}) {
        if (SocketFieldName(field) == toolName) {
            return field;
        }
    }

    return {};
}

double SocketComponent(const MeshSocket& socket, SocketField field, uint32 component) noexcept {
    return ReadComponent(socket, field, component);
}

double SocketComponent(const BoneSocket& socket, SocketField field, uint32 component) noexcept {
    return ReadComponent(socket, field, component);
}

bool SetSocketComponent(MeshSocket& socket, SocketField field, uint32 component,
                        double value) noexcept {
    return WriteComponent(socket, field, component, value);
}

bool SetSocketComponent(BoneSocket& socket, SocketField field, uint32 component,
                        double value) noexcept {
    return WriteComponent(socket, field, component, value);
}

bool IsSocketFieldDefault(const MeshSocket& socket, SocketField field) noexcept {
    return field == SocketField::Tag ? socket.tag.IsEmpty() : HasDefaultComponents(socket, field);
}

bool IsSocketFieldDefault(const BoneSocket& socket, SocketField field) noexcept {
    return field == SocketField::Tag || HasDefaultComponents(socket, field);
}

void ResetSocketField(MeshSocket& socket, SocketField field) noexcept {
    if (field == SocketField::Tag) {
        socket.tag.Clear();
    } else {
        ResetComponents(socket, field);
    }
}

void ResetSocketField(BoneSocket& socket, SocketField field) noexcept {
    ResetComponents(socket, field);
}

Result<void> CopySocket(const MeshSocket& from, MeshSocket& to) noexcept {
    if (auto copied = to.tag.TryAssign(from.tag.View()); !copied) {
        return copied;
    }

    to.name = from.name;
    to.relativeLocation = from.relativeLocation;
    to.relativeRotation = from.relativeRotation;
    to.relativeScale = from.relativeScale;
#if ROCKS_WITH_EDITOR_DATA
    to.createdAtImport = from.createdAtImport;
#endif
    return Result<void>::Success();
}

} // namespace rocks::editor
