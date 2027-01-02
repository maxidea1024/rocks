#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

class DynamicMesh;

} // namespace rocks

namespace rocks::editor {

// 도구와 미리보기 사이에서 바뀐 정점을 나르는 자리다(Docs/Design/MeshModeling 6.6절). 도구가 바꾼
// 가중치와 색의 정점은 미리보기가 그릴 때까지 모이고, 미리보기가 그린 정점의 자리는 도구가 읽어 갈
// 때까지 남는다. 셸 UI 스레드 전용이다.
class ShownVertices {
public:
    explicit ShownVertices(Allocator& allocator) noexcept;

    // --- 도구가 바꾼 것 ---

    // 모은다. 같은 정점이 두 번 들어도 된다. 오류: 할당 실패.
    Result<void> AddWeights(Span<const uint32> vertices) noexcept {
        return weights_.TryAppend(vertices);
    }
    Result<void> AddColors(Span<const uint32> vertices) noexcept {
        return colors_.TryAppend(vertices);
    }
    Span<const uint32> Weights() const noexcept {
        return weights_.View();
    }
    Span<const uint32> Colors() const noexcept {
        return colors_.View();
    }
    void ClearChanges() noexcept;

    // --- 미리보기가 그린 것 ---

    // 보이는 메시가 바뀌었다. 다시 그릴 때까지 자리가 없고, 모은 것도 뜻이 없다.
    void Reset() noexcept;
    // posed(자세를 입힌 메시)의 모든 자리를 그렸다. 오류: 할당 실패(자리가 없어진다).
    Result<void> SetPositions(const DynamicMesh& posed) noexcept;
    // SetPositions 뒤에 vertices의 자리만 바뀌었다.
    void UpdatePositions(const DynamicMesh& posed, Span<const uint32> vertices) noexcept;
    // MeshToolHost::ReadShownPositions의 결과다.
    Result<uint64> Read(uint64 revision, Array<Vec3d>& positions,
                        Array<uint32>& moved) const noexcept;

private:
    Array<uint32> weights_;
    Array<uint32> colors_;
    // 정점 번호로 찾는다.
    Array<Vec3d> positions_;
    // 정점의 자리가 마지막으로 바뀐 revision이다.
    Array<uint64> movedAt_;
    // 늘 커진다.
    uint64 revision_ = 0;
    // 지금 메시를 처음 그린 revision이다. 이보다 앞의 것을 읽은 쪽은 모두 다시 읽는다.
    uint64 firstRevision_ = 0;
    bool hasPositions_ = false;
};

} // namespace rocks::editor
