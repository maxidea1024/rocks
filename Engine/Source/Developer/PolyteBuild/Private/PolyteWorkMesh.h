#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <PolyteBuild/PolyteVertexFormat.h>

// 줄이거나 나누기 전에 삼각형을 한 배열로 모은 것이다(Docs/Design/Polyte 2.2·2.4절).
namespace rocks::polyte_build {

// 정점의 갈래다: 아래 16 bit는 섹션 번호, 그 위는 UV 채널마다의 거울 표시다. 갈래가 다른 정점은
// 합치지 않으므로 축소가 그 경계를 접지 않는다.
inline constexpr uint32 WorkSectionMask = 0xffffu;
inline constexpr uint32 WorkMirrorShift = 16;

struct WorkMesh {
    explicit WorkMesh(Allocator& allocator) noexcept
        : positions(allocator), attributes(allocator), flags(allocator), uvSeamFlags(allocator),
          kinds(allocator), indices(allocator) {
    }

    uint32 VertexCount() const noexcept {
        return static_cast<uint32>(positions.Size());
    }

    uint32 TriangleCount() const noexcept {
        return static_cast<uint32>(indices.Size() / 3);
    }

    uint32 Section(uint32 vertex) const noexcept {
        return kinds[vertex] & WorkSectionMask;
    }

    PolyteVertexFormat format;
    Array<Vec3> positions;
    Array<float> attributes;
    // MeshSimplifyVertex* 표시다: 잠금은 입력에서, 섹션 경계는 여기서 정한다.
    Array<uint8> flags;
    // flags에 UV 이음매(같은 자리에 UV나 거울 표시가 다른 정점이 있는 곳)의 KeepSeam을 더한
    // 것이다.
    Array<uint8> uvSeamFlags;
    Array<uint32> kinds;
    Array<uint32> indices;
    // UV 이음매인 정점이 있다. 거짓이면 uvSeamFlags는 flags와 같다.
    bool hasUvSeams = false;
};

// 모을 삼각형이다.
struct WorkSource {
    PolyteVertexFormat format;
    Span<const Vec3> positions;
    Span<const float> attributes;
    // 정점마다 0이 아니면 잠근다. 비어 있으면 잠근 정점이 없다.
    Span<const uint8> locked;
    Span<const uint32> indices;
    Span<const uint16> triangleSections;
    // UV가 거울처럼 뒤집히는 경계를 나눈다. 줄일 메시에만 필요하다.
    bool splitMirroredUvs = false;
};

// 위치와 속성이 bit까지 같고 갈래가 같은 정점을 하나로 합쳐 work를 채운다. 꼭짓점 둘이 같은 자리인
// 삼각형은 뺀다. 오류: 할당 실패.
ROCKS_POLYTEBUILD_API Result<void> BuildWorkMesh(const WorkSource& source, WorkMesh& work) noexcept;

// 삼각형의 섹션이다. 꼭짓점의 섹션이 다르면(경계를 넘은 축소) 셋 가운데 많은 쪽이다.
ROCKS_POLYTEBUILD_API uint32 TriangleSection(const WorkMesh& work, const uint32* corners) noexcept;

// 삼각형의 넓이(cm²)다.
float TriangleArea(const Vec3& a, const Vec3& b, const Vec3& c) noexcept;

// array를 값이 value인 원소 count개로 바꾼다.
template <class T>
Result<void> FillArray(Array<T>& array, usize count, const T& value) noexcept {
    array.Clear();
    auto items = array.TryAppendUninitialized(count);
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    for (T& item : items.Value()) {
        item = value;
    }

    return Result<void>::Success();
}

} // namespace rocks::polyte_build
