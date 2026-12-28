#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks::detail {

// 입력을 움직이는 것이 먼저, rig가 그다음, 출력이 뒤에 Tick하게 하는
// 간선이다(Docs/Design/ControlRig 12.2절).
//
// 수명: 없애기 전에 Clear를 부른다. 스레드: World의 게임 스레드 전용이다.
class ControlRigTickOrder {
public:
    explicit ControlRigTickOrder(Allocator& allocator) noexcept
        : edges_(allocator), wanted_(allocator), before_(allocator), read_(allocator) {
    }

    // rig의 간선을 inputs와 outputs에 맞춘다. posed는 outputs 가운데 rig가 자세를 주는 메시다.
    // rig가 그 메시에 붙어 있어도 메시가 뒤에 돌게 한다: 부모가 먼저 도는 부착의 간선을 떼었다가
    // Clear에서 되돌린다. 부착, 이동 컴포넌트, 다른 rig의 출력이 바뀌었을 때만
    // 일하므로 프레임마다 불러도 된다. 순환이 되는 간선은 World가 경고하고 걸지 않는다. 오류:
    // OutOfMemory. 그때는 걸려 있던 것이 남고, 다음에 부를 때 다시 한다.
    Result<void> Update(World& world, ObjectHandle rig, Span<const ObjectHandle> inputs,
                        Span<const ObjectHandle> outputs, Span<const ObjectHandle> posed) noexcept;
    // 다음 Update가 처음부터 다시 정하게 한다.
    void Invalidate() noexcept {
        isCurrent_ = false;
    }
    void Clear(World& world) noexcept;

private:
    struct Edge {
        ObjectHandle after;
        ObjectHandle before;
        TickEdgeSource source = TickEdgeSource::Target;

        friend bool operator==(const Edge&, const Edge&) noexcept = default;
    };

    static bool Contains(const Array<Edge>& edges, const Edge& edge) noexcept;
    // 간선을 정하는 데 쓰는 것들을 섞은 값이다.
    static uint64 SignatureOf(World& world, ObjectHandle rig, Span<const ObjectHandle> inputs,
                              Span<const ObjectHandle> outputs,
                              Span<const ObjectHandle> posed) noexcept;
    // scene과 그 부착 조상을 움직이는 것을 before_에 더한다.
    Result<void> CollectMovers(World& world, ObjectHandle scene) noexcept;
    Result<void> CollectWanted(World& world, ObjectHandle rig, Span<const ObjectHandle> inputs,
                               Span<const ObjectHandle> outputs,
                               Span<const ObjectHandle> posed) noexcept;
    // 부모의 Tick을 기다리지 않게 하거나(parent가 있을 때) 다시 기다리게 한다.
    // 오류: OutOfMemory. 그때는 앞의 부모를 잊지 않는다.
    Result<void> WaitForParent(World& world, ObjectHandle rig, ObjectHandle posedParent) noexcept;

    Array<Edge> edges_;
    // 부착의 간선을 떼어 둔 부모와 그 자식인 rig다.
    ObjectHandle ignoredParent_;
    ObjectHandle rig_;
    uint64 signature_ = 0;
    bool isCurrent_ = false;
    // 아래는 작업 버퍼다.
    Array<Edge> wanted_;
    Array<ObjectHandle> before_;
    // 움직이는 것을 찾으며 지난 컴포넌트다.
    Array<ObjectHandle> read_;
};

} // namespace rocks::detail
