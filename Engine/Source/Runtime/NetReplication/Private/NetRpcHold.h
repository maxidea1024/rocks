#pragma once

#include "NetRpcArguments.h"
#include "NetRpcReferences.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <NetBase/NetWatchedTime.h>
#include <NetReplication/NetTypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks::net {

// 아직 보낼 수 없어 쥔 호출 하나다. 인자는 부른 때의 값이다.
struct NetHeldRpc {
    explicit NetHeldRpc(NetRpcArguments&& arguments, NetRpcLiterals&& others) noexcept;

    const NetRpcSchema& Schema() const noexcept {
        return type->Rpcs()[number];
    }

    ObjectHandle object;
    SharedPtr<const NetTypeSchema> type;
    uint32 number = 0;
    // NetRpcOutbox::CallTime의 둘이다.
    uint64 calledNs = 0;
    NetWatchedTime calledAt;
    usize bytes = 0;
    bool large = false;  // 메시지로 갈 크기다
    bool waited = false; // 송신 패스 하나를 지났다
    NetRpcArguments values;
    NetRpcLiterals literals;
};

// 루트마다 하나인, 쥔 호출의 줄이다(Docs/Design/GameNetworking 8.11절의 "쥐기"). 담아 두기만 한다.
// 언제 내보낼지는 NetRpcOutbox가 정한다.
class NetRpcHold {
public:
    struct Line {
        explicit Line(ObjectHandle object) noexcept;

        ObjectHandle root;
        Array<UniquePtr<NetHeldRpc>> calls; // 부른 순서다
        usize bytes = 0;
        usize largeBytes = 0; // 큰 인자는 bytes에 들지 않는다
    };

    NetRpcHold() noexcept;

    // 쥔 것이 없으면 null이다.
    Line* Find(ObjectHandle root) const noexcept;
    // 줄의 끝에 넣는다. 오류: OutOfMemory(call은 없어진다).
    Result<void> TryAdd(ObjectHandle root, UniquePtr<NetHeldRpc> call) noexcept;

    // 부른 순서로 본다. visit(NetHeldRpc&)가 참을 내면 뺀다.
    template <class Visit>
    void Sift(Line& line, Visit&& visit) noexcept {
        usize kept = 0;
        for (usize at = 0; at < line.calls.Size(); ++at) {
            usize& total = line.calls[at]->large ? line.largeBytes : line.bytes;
            const usize bytes = line.calls[at]->bytes;
            if (visit(*line.calls[at])) {
                total -= bytes;
                --count_;
                line.calls[at].Reset();
            } else {
                if (kept != at) {
                    line.calls[kept] = Move(line.calls[at]);
                }

                ++kept;
            }
        }

        (void)line.calls.TryResize(kept); // 줄이기는 실패하지 않는다
    }

    // 빈 줄을 놓는다.
    void Trim() noexcept;

    usize Lines() const noexcept {
        return lines_.Size();
    }

    // 처음 쥔 순서다. Trim이나 TryAdd 뒤에는 자리가 바뀐다.
    Line& At(usize index) noexcept {
        return *lines_[index];
    }

    usize Count() const noexcept {
        return count_;
    }

private:
    Array<UniquePtr<Line>> lines_;
    HashMap<ObjectHandle, Line*> byRoot_;
    usize count_ = 0;
};

} // namespace rocks::net
