#include <Base/Compiler.h>

#include <Core/Memory/SystemAllocator.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumePortDefaultObjects.generated.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumePortDefaults.h>

// 그래프 주인 portDefaults 검사와 기본값 객체 만들기다(Docs/Design/Plume/09-DataPorts/
// 09.7-Pu8aPortFoundation.ko.md 9.7.4절, 09.9-Pu8cPortCook.ko.md 9.9.5절).
namespace rocks {

namespace plume_port_defaults {

namespace {

// owner 아래 holder다. 없거나, 살아 있지 않거나(파괴 요청 뒤 — 이름은 남음), class가
// PlumePortDefaultObjects가 아니면 null이다.
Result<ObjectHandle> FindHolder(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle owner) noexcept {
    auto found = registry.FindChild(access, owner, PlumePortDefaultHolderName);
    if (!found) {
        if (found.Error() == ErrorCode::NotFound) {
            return Result<ObjectHandle>::Success(ObjectHandle{});
        }

        return Result<ObjectHandle>::Failure(found.Error());
    }

    auto type = registry.AcquireType(access, found.Value());
    if (!type) {
        const ErrorCode error = type.Error();
        if (error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed) {
            return Result<ObjectHandle>::Success(ObjectHandle{});
        }

        return Result<ObjectHandle>::Failure(error);
    }

    return Result<ObjectHandle>::Success(
        type.Value().Id() == TypeIdOf<PlumePortDefaultObjects>() ? found.Value() : ObjectHandle{});
}

const nodegraph::GraphNode* FindNode(const nodegraph::GraphDocument& document, Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return &node;
            }
        }
    }

    return nullptr;
}

// Input 노드 타입의 포트 서술이다(포트 타입이 아니면 null).
Result<const PlumePortClassDesc*> InputPortDesc(const nodegraph::GraphNode& node) noexcept {
    SystemAllocator scratch;
    auto reader = nodegraph::NodePropertyReader::Open(
        scratch, node.properties.bytes.View(), GeneratedType<PlumeInputNodeProperties>::Schema());
    if (!reader) {
        return Result<const PlumePortClassDesc*>::Failure(reader.Error());
    }

    auto typeText = reader.Value().ReadText("type");
    if (!typeText) {
        return Result<const PlumePortClassDesc*>::Failure(typeText.Error());
    }

    auto type = PlumeTypeRegistry::Find(typeText.Value());
    return Result<const PlumePortClassDesc*>::Success(type ? PlumePortRegistry::Find(type.Value())
                                                           : nullptr);
}

// 원소 하나의 첫 문제다. 문제가 없으면 거짓이다.
Result<bool> CheckEntry(const nodegraph::GraphDocument& document,
                        const StructRefArray<PlumeGraphPortDefault>& defaults, usize index,
                        ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle holder, Name inputType,
                        PlumePortDefaultIssueKind& kind) noexcept {
    const PlumeGraphPortDefault& entry = defaults[index];
    for (usize earlier = 0; earlier < index; ++earlier) {
        if (defaults[earlier].node == entry.node) {
            kind = PlumePortDefaultIssueKind::Duplicate;
            return Result<bool>::Success(true);
        }
    }

    const nodegraph::GraphNode* node = FindNode(document, entry.node);
    if (node == nullptr) {
        kind = PlumePortDefaultIssueKind::NodeMissing;
        return Result<bool>::Success(true);
    }

    if (inputType.IsNone() || node->type != inputType) {
        kind = PlumePortDefaultIssueKind::NotInput;
        return Result<bool>::Success(true);
    }

    auto desc = InputPortDesc(*node);
    if (!desc) {
        return Result<bool>::Failure(desc.Error());
    }

    if (desc.Value() == nullptr) {
        kind = PlumePortDefaultIssueKind::NotPortType;
        return Result<bool>::Success(true);
    }

    const ObjectHandle port = entry.port.Handle();
    if (port.IsNull()) {
        kind = PlumePortDefaultIssueKind::Null;
        return Result<bool>::Success(true);
    }

    auto type = registry.AcquireType(access, port);
    if (!type) {
        // 살아 있지 않은 대상만 진단이다. 그 밖(스레드·문맥·종료·할당)은 부르는 쪽 오류다.
        const ErrorCode error = type.Error();
        if (error != ErrorCode::StaleHandle && error != ErrorCode::Destroyed &&
            error != ErrorCode::NotFound) {
            return Result<bool>::Failure(error);
        }

        kind = PlumePortDefaultIssueKind::Null;
        return Result<bool>::Success(true);
    }

    if (type.Value().Id() != desc.Value()->objectType) {
        kind = PlumePortDefaultIssueKind::ClassMismatch;
        return Result<bool>::Success(true);
    }

    auto outer = registry.GetOuter(access, port);
    if (!outer) {
        return Result<bool>::Failure(outer.Error());
    }

    if (holder.IsNull() || outer.Value() != holder) {
        kind = PlumePortDefaultIssueKind::OutsideHolder;
        return Result<bool>::Success(true);
    }

    return Result<bool>::Success(false);
}

#if ROCKS_WITH_EDITOR_DATA
// 기본값 객체 이름 "Port_" + Guid 32자리 hex다.
constexpr usize PortNamePrefixLength = 5;
constexpr usize GuidHexDigits = 32;
constexpr usize PortNameLength = PortNamePrefixLength + GuidHexDigits;
constexpr usize HexDigitsPerHalf = 16;
constexpr uint32 BitsPerHexDigit = 4;
constexpr uint64 HexDigitMask = 0xF;

bool IsGraphOwner(TypeId type) noexcept {
    return type == TypeIdOf<PlumeSystem>() || type == TypeIdOf<PlumeEmitterVersion>() ||
           type == TypeIdOf<PlumeScriptVersion>();
}

// "Port_" + node Guid 32자리 hex 소문자(high 다음 low)를 buffer에 쓴다(끝 0 없음).
void WritePortName(Guid node, char (&buffer)[PortNameLength]) noexcept {
    static constexpr char Prefix[] = "Port_";
    static constexpr char Digits[] = "0123456789abcdef";
    for (usize index = 0; index < PortNamePrefixLength; ++index) {
        buffer[index] = Prefix[index];
    }

    const uint64 halves[2] = {node.high, node.low};
    for (usize digit = 0; digit < GuidHexDigits; ++digit) {
        const uint64 half = halves[digit / HexDigitsPerHalf];
        const uint32 shift =
            static_cast<uint32>(HexDigitsPerHalf - 1 - digit % HexDigitsPerHalf) * BitsPerHexDigit;
        buffer[PortNamePrefixLength + digit] = Digits[(half >> shift) & HexDigitMask];
    }
}
#endif

} // namespace

} // namespace plume_port_defaults

Result<void> PlumeCheckPortDefaults(const nodegraph::GraphDocument& document,
                                    const StructRefArray<PlumeGraphPortDefault>& defaults,
                                    ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle owner,
                                    Array<PlumePortDefaultIssue>& out) noexcept {
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (owner.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto holder = plume_port_defaults::FindHolder(registry, access, owner);
    if (!holder) {
        return Result<void>::Failure(holder.Error());
    }

    Name inputType;
    auto found = names->TryFind(PlumeNodeTypeName(PlumeNodeKind::Input));
    if (found) {
        inputType = found.Value();
    } else if (found.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(found.Error());
    }

    for (usize index = 0; index < defaults.Size(); ++index) {
        PlumePortDefaultIssueKind kind = PlumePortDefaultIssueKind::NodeMissing;
        auto checked = plume_port_defaults::CheckEntry(document, defaults, index, registry, access,
                                                       holder.Value(), inputType, kind);
        if (!checked) {
            return Result<void>::Failure(checked.Error());
        }

        if (!checked.Value()) {
            continue;
        }

        PlumePortDefaultIssue issue;
        issue.index = index;
        issue.node = defaults[index].node;
        issue.kind = kind;
        if (auto pushed = out.TryPushBack(issue); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA
Result<RootRef<PlumeDataPort>> PlumeNewPortDefault(ObjectRegistry& registry,
                                                   const ObjectAccessContext& access,
                                                   ObjectHandle owner, Guid node,
                                                   TypeId portClass) noexcept {
    using Made = Result<RootRef<PlumeDataPort>>;
    if (!PlumePortRegistry::FindByObjectType(portClass)) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto ownerType = registry.AcquireType(access, owner);
    if (!ownerType) {
        return Made::Failure(ownerType.Error());
    }

    if (!plume_port_defaults::IsGraphOwner(ownerType.Value().Id())) {
        return Made::Failure(ErrorCode::TypeMismatch);
    }

    ObjectHandle holder;
    auto found = registry.FindChild(access, owner, PlumePortDefaultHolderName);
    if (found) {
        auto holderType = registry.AcquireType(access, found.Value());
        if (!holderType) {
            // 파괴 요청 뒤 객체가 이름을 쥐고 있으면 새 holder를 같은 이름으로 만들 수 없다.
            const ErrorCode error = holderType.Error();
            const bool dying = error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed;
            return Made::Failure(dying ? ErrorCode::AlreadyExists : error);
        }

        if (holderType.Value().Id() != TypeIdOf<PlumePortDefaultObjects>()) {
            return Made::Failure(ErrorCode::AlreadyExists);
        }

        holder = found.Value();
    } else if (found.Error() == ErrorCode::NotFound) {
        auto made = registry.NewObject<PlumePortDefaultObjects>(
            access, TypeIdOf<PlumePortDefaultObjects>(), owner, PlumePortDefaultHolderName);
        if (!made) {
            return Made::Failure(made.Error());
        }

        holder = made.Value().Handle();
    } else {
        return Made::Failure(found.Error());
    }

    char name[plume_port_defaults::PortNameLength];
    plume_port_defaults::WritePortName(node, name);
    return registry.NewObject<PlumeDataPort>(access, portClass, holder,
                                             StringView(name, plume_port_defaults::PortNameLength));
}
#endif

} // namespace rocks
