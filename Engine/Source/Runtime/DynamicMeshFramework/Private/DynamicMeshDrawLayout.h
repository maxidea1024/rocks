#pragma once

#include <DynamicMeshFramework/DynamicMeshDrawOptions.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::detail {

// 머티리얼 하나로 그리는 삼각형들이다.
struct DynamicMeshDrawSection {
    // 머티리얼 슬롯이다.
    uint32 material = 0;
    bool isSecondary = false;
    // DynamicMeshDrawLayout::Triangles 안의 범위다.
    uint32 firstTriangle = 0;
    uint32 triangleCount = 0;

    bool operator==(const DynamicMeshDrawSection&) const noexcept = default;
};

// 삼각형마다 정점 셋을 둔 메시가 SceneMesh의 버퍼에 들어가는가다.
ROCKS_DYNAMICMESHFRAMEWORK_API bool FitsDrawBuffer(usize triangles, uint32 uvChannels) noexcept;

// 삼각형을 그리는 차례다. 삼각형마다 정점 셋을 차례로 놓으므로, 배치가 같으면 정점 값만 바꿔 다시
// 그릴 수 있다. 삼각형의 정점이 바뀐 것(모서리 뒤집기)도 정점 값만 바뀐 것이다.
class ROCKS_DYNAMICMESHFRAMEWORK_API DynamicMeshDrawLayout {
public:
    explicit DynamicMeshDrawLayout(Allocator& allocator) noexcept
        : triangles_(allocator), sections_(allocator) {
    }

    // 구간은 (보조인가, 머티리얼)의 차례이고, 구간 안은 삼각형 번호의 차례다. 삼각형이 없는 구간은
    // 두지 않는다. 오류: 그릴 버퍼(FitsDrawBuffer)를 넘으면 CapacityExceeded, 그 밖은 allocator
    // 오류다. 실패하면 비운다.
    Result<void> Build(const DynamicMesh& mesh, const DynamicMeshDrawOptions& options) noexcept;

    Span<const uint32> Triangles() const noexcept {
        return triangles_.View();
    }

    Span<const DynamicMeshDrawSection> Sections() const noexcept {
        return sections_.View();
    }

    // 그릴 UV 채널의 수다(1–4). 채널이 달라지면 버퍼의 배치가 달라진다.
    uint32 UvChannels() const noexcept {
        return uvChannels_;
    }

    bool IsSame(const DynamicMeshDrawLayout& other) const noexcept;

    void Clear() noexcept;

private:
    Result<void> Collect(const DynamicMesh& mesh, const DynamicMeshDrawOptions& options) noexcept;

    Array<uint32> triangles_;
    Array<DynamicMeshDrawSection> sections_;
    uint32 uvChannels_ = 1;
};

} // namespace rocks::detail
