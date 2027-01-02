#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks {

// 메시의 두 상태가 다른 자리만 담은 값이다. 되돌리기 기록 하나가 이 값 하나를 갖는다(UE
// FDynamicMeshChange — Docs/Design/DynamicMesh 5.7절). 요소의 번호와 이웃, 속성 층, 켜고 끈 층까지
// 담으므로 어떤 연산으로 고쳤든 그대로 되돌린다.
//
// 사용 예(붓질 한 번을 되돌리기에 담는다):
//   DynamicMesh before(allocator);
//   if (auto copied = before.CopyFrom(mesh); !copied) { return copied; }
//   Brush(mesh);
//   MeshChange change(allocator);
//   if (auto captured = change.Capture(before, mesh); !captured) { return captured; }
//   ...
//   if (auto undone = change.Revert(mesh); !undone) { return undone; }
//
// 수명: 기록은 두 메시를 붙들지 않는다. allocator는 기록보다 오래 산다.
// 스레드: 동기화하지 않는다. Capture가 두 메시를 읽는 동안 아무도 고치지 않아야 한다.
class ROCKS_DYNAMICMESH_API MeshChange {
public:
    explicit MeshChange(Allocator& allocator) noexcept;
    MeshChange(MeshChange&& other) noexcept;
    MeshChange& operator=(MeshChange&& other) noexcept;
    ~MeshChange() noexcept;

    // before에서 after로 가는 기록을 만든다. 전에 담은 것은 버린다. 걸리는 시간은 메시의 크기에
    // 비례한다. 오류: allocator 오류(전에 담은 것이 그대로 남는다).
    Result<void> Capture(const DynamicMesh& before, const DynamicMesh& after) noexcept;

    // before 상태의 메시를 after로 바꾼다. 기록하지 않은 자리는 고치지 않으므로, 켜 둔 층이 같으면
    // 떨어진 곳을 고친 다른 기록과는 차례를 바꿔도 된다. 없앤 층의 포인터는 무효가 된다.
    // 오류: allocator 오류나, 아래의 경우에 InvalidArgument다. 실패하면 메시는 그대로다(잡아 둔
    // 용량만 늘 수 있다).
    // - 기록한 자리의 지금 값이 before와 다르다.
    // - 켜 둔 층이나 층의 이름이 before와 다르다. 위치만 바꾼 기록도 마찬가지다.
    // - 기록하지 않은 자리와 어긋난다. 이미 이어진 두 정점을 또 잇거나, 코너의 원소가 삼각형과 다른
    //   정점에 있거나, 없앨 층에 기록하지 않은 값이 있거나, 켤 층의 값을 둘 요소가 없는 경우다.
    Result<void> Apply(DynamicMesh& mesh) const noexcept;

    // after 상태의 메시를 before로 바꾼다. 나머지는 Apply와 같다.
    Result<void> Revert(DynamicMesh& mesh) const noexcept;

    // 두 상태가 같았는지다. 한 번도 담지 않았을 때도 참이다.
    bool IsEmpty() const noexcept {
        return state_ == nullptr;
    }

    // 정점의 위치와 속성 말고도 바뀌는지다. 거짓이면 적용해도 TopologyVersion이 그대로다.
    bool ChangesTopology() const noexcept;

    // 이 기록이 쥔 byte다. 비었으면 0이다. 되돌리기 목록이 메모리의 상한을 셀 때 쓴다.
    usize ByteSize() const noexcept;

private:
    // 아래는 모두 MeshChange.cpp에 있다.
    struct State;
    struct Side;
    struct Views;

    static Result<void> Replace(DynamicMesh& mesh, const Side& from, const Side& to,
                                bool changesTopology) noexcept;

    Allocator* allocator_;
    UniquePtr<State> state_;
};

} // namespace rocks
