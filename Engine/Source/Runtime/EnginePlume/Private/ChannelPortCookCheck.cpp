#include "ChannelPortCookCheck.h"

#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EnginePlume/ChannelReadPort.generated.h>
#include <EnginePlume/ChannelReadPort.h>
#include <EnginePlume/ChannelWritePort.generated.h>
#include <EnginePlume/ChannelWritePort.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeChannel.generated.h>
#include <Plume/PlumeChannel.h>
#include <Plume/PlumeChannelLayout.h>
#include <Plume/PlumeTypeRegistry.h>

#include "ChannelPortNames.h"

// 채널 포트 쿠킹 검사다(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md
// 12.15.9절 — PUD600). 문구는 UE NiagaraDataInterfaceDataChannelCommon.cpp의 feedback 그대로다.
namespace rocks {

namespace {

namespace names = channel_port;
namespace check = channel_port_check;

// 검사에 쓰는 포트 값의 사본이다(빌림을 풀고 찾기를 부르기 위해).
struct PortValues {
    explicit PortValues(Allocator& allocator) noexcept : channel(allocator) {
    }

    bool write = false;
    SoftObjectRef<Object> channel;
    PlumeChannelAllocationMode allocationMode = PlumeChannelAllocationMode::Static;
    uint32 allocationCount = 0;
    bool published = false;
    bool readCurrentFrame = false;
};

// 채널 자산의 검사 값이다.
struct ChannelValues {
    SharedPtr<const PlumeChannelLayout> layout;
    bool keepPrevious = true;
    bool enforce = false;
};

Result<void> AssignChannel(const SoftObjectRef<PlumeChannel>& from,
                           SoftObjectRef<Object>& to) noexcept {
    if (from.IsNull()) {
        return Result<void>::Success();
    }

    return to.TryAssign(from.asset, from.objectPath.View());
}

// port의 class를 보고 값을 복사한다. 채널 포트가 아니면 NotFound다.
Result<void> ReadPort(const PlumePortCookCheckContext& context, ObjectHandle port,
                      PortValues& values) noexcept {
    auto type = context.registry.AcquireType(context.access, port);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (type.Value().Id() == TypeIdOf<ChannelWritePort>()) {
        auto borrowed = context.registry.Resolve<ChannelWritePort>(context.access, port);
        auto value = borrowed ? borrowed.Value().Get()
                              : Result<ChannelWritePort*>::Failure(borrowed.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const ChannelWritePort& writer = *value.Value();
        values.write = true;
        values.allocationMode = writer.allocationMode;
        values.allocationCount = writer.allocationCount;
        values.published = writer.publishToGame || writer.publishToCpu || writer.publishToGpu;
        return AssignChannel(writer.channel, values.channel);
    }

    if (type.Value().Id() == TypeIdOf<ChannelReadPort>()) {
        auto borrowed = context.registry.Resolve<ChannelReadPort>(context.access, port);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<ChannelReadPort*>::Failure(borrowed.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const ChannelReadPort& reader = *value.Value();
        values.write = false;
        values.readCurrentFrame = reader.readCurrentFrame;
        return AssignChannel(reader.channel, values.channel);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

// 연 채널 자산의 layout과 값이다. 자산이 PlumeChannel이 아니면 NotFound, layout이 안 되면 그
// 오류(CorruptData — Make가 Error 로그를 남긴다)다.
Result<void> ReadChannel(const PlumePortCookCheckContext& context, Allocator& allocator,
                         ObjectHandle asset, AssetId id, ChannelValues& values) noexcept {
    NamePool* pool = context.registry.Names();
    if (pool == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto type = context.registry.AcquireType(context.access, asset);
    if (!type || type.Value().Id() != TypeIdOf<PlumeChannel>()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto borrowed = context.registry.Resolve<PlumeChannel>(context.access, asset);
    auto value =
        borrowed ? borrowed.Value().Get() : Result<PlumeChannel*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const PlumeChannel& channel = *value.Value();
    values.keepPrevious = channel.keepPreviousFrameData;
    values.enforce = channel.enforceTickGroupReadWriteOrder;
    auto layout = PlumeChannelLayout::Make(allocator, channel, id, *pool);
    if (!layout) {
        return Result<void>::Failure(layout.Error());
    }

    values.layout = Move(layout.Value());
    return Result<void>::Success();
}

template <typename... Args>
Result<void> Warn(Array<PlumePortCookWarning>& out, uint32 kind, StringView format,
                  const Args&... args) noexcept {
    PlumePortCookWarning warning(out.GetAllocator());
    warning.kind = kind;
    auto text = TryFormat(out.GetAllocator(), format, args...);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    warning.text = Move(text.Value());
    return out.TryPushBack(Move(warning));
}

bool IsWriteCall(StringView function) noexcept {
    return function == names::Write || function == names::Append;
}

// 가변 핀 가운데 채널에 없거나 타입이 다른 이름을 missing에 모으고(seen으로 겹침 없이) 로컬 공간
// position 핀이 있는지 local에 둔다.
Result<void> CheckPins(Span<const PlumeCompiledVariadicPin> pins, bool localSpace,
                       const PlumeChannelLayout& layout, Array<StringView>& seen, String& missing,
                       bool& local) noexcept {
    for (const PlumeCompiledVariadicPin& pin : pins) {
        auto type = PlumeTypeRegistry::Find(pin.type.View());
        if (type && localSpace && type.Value() == PlumeTypes::Position) {
            local = true;
        }

        if (type && layout.Find(pin.name.View(), type.Value())) {
            continue;
        }

        // 같은 이름을 두 번 적지 않는다(여러 호출이 같은 핀을 쓴다).
        bool already = false;
        for (const StringView name : seen) {
            already = already || name == pin.name.View();
        }

        if (already) {
            continue;
        }

        if (auto pushed = seen.TryPushBack(pin.name.View()); !pushed) {
            return pushed;
        }

        if (!missing.IsEmpty()) {
            if (auto appended = missing.TryAppend(", "); !appended) {
                return appended;
            }
        }

        if (auto appended = missing.TryAppend(pin.name.View()); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

// 같은 강제 채널을 쓰는 다른 근원의 쓰기 포트가 있는가다(읽기 포트 쪽에서만 본다 — 한 번).
Result<bool> HasEnforcedWriter(const PlumePortCookCheckContext& context, Allocator& allocator,
                               const SoftObjectRef<Object>& channel) noexcept {
    for (const ObjectHandle other : context.sources) {
        if (other.IsNull() || other == context.port) {
            continue;
        }

        PortValues values(allocator);
        auto read = ReadPort(context, other, values);
        if (!read) {
            if (read.Error() == ErrorCode::NotFound) {
                continue;
            }

            return Result<bool>::Failure(read.Error());
        }

        if (values.write && values.channel.asset == channel.asset) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

} // namespace

Result<void> ChannelPortCookCheck(const PlumePortCookCheckContext& context,
                                  Array<PlumePortCookWarning>& out) noexcept {
    PortValues port(out.GetAllocator());
    if (auto read = ReadPort(context, context.port, port); !read) {
        return read;
    }

    if (port.channel.IsNull()) {
        return Warn(out, check::NoChannel, "Plume port {} has no data channel", context.portName);
    }

    const ObjectHandle asset =
        context.find != nullptr ? context.find(context.findUser, port.channel) : ObjectHandle{};
    ChannelValues channel;
    if (asset.IsNull()) {
        return Warn(out, check::NotChannel, "Data channel {} does not exist", port.channel.asset);
    }

    if (auto made = ReadChannel(context, out.GetAllocator(), asset, port.channel.asset, channel);
        !made) {
        if (made.Error() == ErrorCode::NotFound) {
            return Warn(out, check::NotChannel, "Data channel {} does not exist",
                        port.channel.asset);
        }

        if (made.Error() != ErrorCode::CorruptData) {
            return made;
        }

        return Warn(out, check::InvalidChannel,
                    "Plume port {} uses data channel {} whose variables are invalid",
                    context.portName, port.channel.asset);
    }

    bool writes = false;
    bool local = false;
    String missing(out.GetAllocator());
    Array<StringView> seen(out.GetAllocator());
    for (const PlumePortCookCall& call : context.calls) {
        writes = writes || IsWriteCall(call.function);
        const Span<const PlumeCompiledVariadicPin> pins =
            port.write ? call.variadicInputs : call.variadicOutputs;
        if (auto checked = CheckPins(pins, call.localSpace, *channel.layout, seen, missing, local);
            !checked) {
            return checked;
        }
    }

    if (!missing.IsEmpty()) {
        if (auto warned = Warn(out, check::MissingVariables,
                               "Plume port {} accesses variables that do not exist in data "
                               "channel {}: {}",
                               context.portName, port.channel.asset, missing.View());
            !warned) {
            return warned;
        }
    }

    if (local) {
        if (auto warned = Warn(out, check::LocalSpacePosition,
                               "Plume port {} passes a position pin from a local space emitter; "
                               "data channel {} stores world positions",
                               context.portName, port.channel.asset);
            !warned) {
            return warned;
        }
    }

    if (port.write) {
        if (!writes) {
            return Result<void>::Success();
        }

        if (port.allocationMode == PlumeChannelAllocationMode::Dynamic) {
            if (auto warned = Warn(out, check::DynamicAllocation,
                                   "Plume port {} uses dynamic allocation, which is not supported "
                                   "yet; it writes nothing",
                                   context.portName);
                !warned) {
                return warned;
            }
        } else if (port.allocationCount == 0) {
            if (auto warned = Warn(out, check::ZeroAllocation,
                                   "Plume port {} writes to data channel {} with an allocation "
                                   "count of 0",
                                   context.portName, port.channel.asset);
                !warned) {
                return warned;
            }
        }

        if (!port.published) {
            return Warn(out, check::NotPublished,
                        "Plume port {} writes to data channel {} but publishes to nothing",
                        context.portName, port.channel.asset);
        }

        return Result<void>::Success();
    }

    if (!context.calls.IsEmpty() && !port.readCurrentFrame && !channel.keepPrevious) {
        if (auto warned = Warn(out, check::PreviousFrameNotKept,
                               "Plume port {} reads the previous frame of data channel {}, which "
                               "does not keep previous frame data",
                               context.portName, port.channel.asset);
            !warned) {
            return warned;
        }
    }

    if (channel.enforce) {
        auto writer = HasEnforcedWriter(context, out.GetAllocator(), port.channel);
        if (!writer) {
            return Result<void>::Failure(writer.Error());
        }

        if (writer.Value()) {
            return Warn(out, check::EnforcedReadWrite,
                        "Plume port {} reads data channel {}, which enforces tick group order, "
                        "and the same system writes it",
                        context.portName, port.channel.asset);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
