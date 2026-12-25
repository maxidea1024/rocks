#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Task/WorkerScheduler.h>

// 메시 거리장을 만든다(Docs/Design/Renderer 37.5a절, 단계 RD1).
namespace rocks {

// 빌드 규칙의 버전이다. 같은 입력의 결과 byte가 바뀌면 올린다(쿠킹 너겟 키).
inline constexpr uint32 MeshDistanceFieldBuildVersion = 1;

// index 구간 하나와 그 머티리얼의 성질이다.
struct MeshDistanceFieldSection {
    uint32 firstIndex = 0;
    uint32 triangleCount = 0;
    // 거리장에 넣을지다(불투명·Masked이고 섹션이 거리장 조명에 참여할 때).
    bool included = true;
    // 뒷면을 맞아도 안쪽으로 세지 않는다.
    bool twoSided = false;
};

struct MeshDistanceFieldInput {
    // LOD 하나의 정점 위치(메시 공간 cm)와 삼각형 index다. 앞면은 Cross(c − a, b − a) 쪽이다.
    Span<const Vec3> positions;
    Span<const uint32> indices;
    Span<const MeshDistanceFieldSection> sections;
    // 메시 상자다. 축마다 반 크기가 1 cm보다 작으면 1 cm로 키운다.
    Box<double> bounds;
    // 메시의 해상도 배율이다(0보다 커야 한다). 1보다 크면 축마다의 상한이 두 배가 된다.
    float resolutionScale = 1.0f;
    // 모든 삼각형을 양면으로 본다(메시 설정).
    bool asIfTwoSided = false;
    // 축마다의 voxel 상한과 cm마다의 voxel 수다(프로파일 설정).
    uint32 maxMeshResolution = 256;
    float voxelDensity = 0.2f;
    // brick을 worker와 나눌 scheduler와 그 임시 메모리다. scheduler가 없으면 호출 스레드가 다 한다.
    // 결과 byte는 어느 쪽이든 같다.
    WorkerScheduler* scheduler = nullptr;
    Allocator* scratch = nullptr;
};

// mip 하나다. bytes는 칸마다의 brick 번호(uint32 little endian) 뒤에 brick byte를 이은 것이다.
struct MeshDistanceFieldMipData {
    explicit MeshDistanceFieldMipData(Allocator& allocator) noexcept : bytes(allocator) {
    }

    uint32 brickCountX = 0;
    uint32 brickCountY = 0;
    uint32 brickCountZ = 0;
    uint32 brickCount = 0;
    Array<uint8> bytes;
};

struct MeshDistanceFieldResult {
    explicit MeshDistanceFieldResult(Allocator& allocator) noexcept : mips(allocator) {
    }

    // 거리장이 있는지다. 넣을 삼각형이 없으면 mip이 없다.
    bool IsPresent() const noexcept {
        return !mips.IsEmpty();
    }

    // 배치 식(MeshDistanceFieldMipLayoutOf)에 넣을 상자다(float로 정확한 값).
    Box<double> bounds;
    bool mostlyTwoSided = false;
    Array<MeshDistanceFieldMipData> mips;
};

// 거리장을 만든다. 넣을 삼각형이 하나도 없으면 성공하고 mips가 비어 있다. 같은 입력이면 스레드
// 수와 기계에 무관하게 같은 byte다. 오류: 구간·index가 범위 밖이거나 상자·배율·상한·밀도가 유효하지
// 않으면 InvalidArgument(result는 비어 있다), 할당 실패.
//
// 사용 예:
//   MeshDistanceFieldInput input;
//   input.positions = positions.View();
//   input.indices = indices.View();
//   input.sections = sections.View();
//   input.bounds = box;
//   MeshDistanceFieldResult field(allocator);
//   if (auto built = BuildMeshDistanceField(input, field); !built) { return built; }
ROCKS_MESHREPRESENTATION_API Result<void>
BuildMeshDistanceField(const MeshDistanceFieldInput& input,
                       MeshDistanceFieldResult& result) noexcept;

} // namespace rocks
