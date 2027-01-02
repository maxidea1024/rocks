#include "NetLoadField.h"
#include "NetLoadServer.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <NetLoad/NetLoadServe.h>

namespace rocks::net {
namespace {

// 서버와 장면이다. 커서 스택에 두지 않는다.
struct LoadServing {
    explicit LoadServing(const NetLoadDesc& desc) noexcept : field(desc) {
    }

    // server가 가리킨다.
    NetLoadField field;
    NetLoadServer server;
};

} // namespace

Result<void> ServeNetLoad(ModuleLoader& modules, const NetLoadDesc& desc,
                          const NetLoadServeDesc& serve) noexcept {
    const bool hasConditions = desc.roundTripMs != 0 || desc.lossPercent != 0;
    if (!NetLoadField::IsValid(desc) || !IsServableScene(desc.scene) || !serve.address.IsIp() ||
        hasConditions) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SystemAllocator allocator;
    auto made = UniquePtr<LoadServing>::TryMake(allocator, desc);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    NetLoadField& field = made.Value()->field;
    NetLoadServer& server = made.Value()->server;
    if (auto started = server.TryStart(modules, desc, field, &serve); !started) {
        return started;
    }

    if (auto filled = field.TryFill(server); !filled) {
        return filled;
    }

    if (serve.onStarted != nullptr) {
        serve.onStarted(serve.context, server.Host(), server.CurrentWorld());
    }

    for (uint32 tick = 1; !server.GameEngine().IsExitRequested(); ++tick) {
        server.ForgetLostPawns();
        if (auto moved = field.Move(server, tick); !moved) {
            return moved;
        }

        if (auto ran = server.RunFrame(); !ran) {
            return ran;
        }
    }

    const ErrorCode failure = server.Host().ServerFailure();
    return failure == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failure);
}

} // namespace rocks::net
