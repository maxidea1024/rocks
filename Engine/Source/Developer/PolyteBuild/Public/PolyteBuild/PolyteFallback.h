#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <PolyteBuild/PolyteDag.h>

// Polyte를 쓰지 않는 경로가 그릴 거친 메시를 계층에서 만든다(Docs/Design/Polyte 3.5절, UE
// BuildCoarseRepresentation).
namespace rocks {

// 대체 메시를 이보다 적게 줄이지 않는다(UE).
inline constexpr uint32 PolyteFallbackMinTriangles = 64;

struct PolyteFallbackSettings {
    // 삼각형이 이 수 이하가 될 때까지 줄인다. PolyteFallbackMinTriangles보다 작으면 그 값이다.
    uint32 targetTriangles = NumericLimits<uint32>::Max();
    // 0보다 크면 원본과의 차이가 이 값(cm)에 이를 때까지 줄인다. 두 목표가 모두 있으면 둘 다
    // 채운다.
    float targetError = 0.0f;
    // 계층을 만들 때의 값과 같게 둔다(PolyteDagInput).
    bool lerpUvs = true;
    bool preserveArea = false;
    // 임시 배열의 할당기다. null이면 결과의 할당기다.
    Allocator* scratch = nullptr;
};

// 섹션 하나의 삼각형이다.
struct PolyteFallbackSection {
    uint32 section = 0;
    uint32 firstIndex = 0;
    uint32 triangleCount = 0;
};

struct PolyteFallbackMesh {
    explicit PolyteFallbackMesh(Allocator& allocator) noexcept
        : positions(allocator), attributes(allocator), indices(allocator), sections(allocator) {
    }

    // attributes는 정점마다 format.AttributeCount()개다. 두 섹션이 정점을 함께 쓰지 않는다.
    PolyteVertexFormat format;
    Array<Vec3> positions;
    Array<float> attributes;
    Array<uint32> indices;
    // 삼각형이 남은 섹션이다(작은 번호부터).
    Array<PolyteFallbackSection> sections;
    // 원본과의 차이(cm)다.
    float error = 0.0f;
};

// 목표보다 조금 자세한 절단면을 모아 한 번 더 줄인다. 묶음 경계를 잠그지 않으므로 절단면을 그대로
// 쓰는 것보다 고르다. out의 앞 내용은 버린다. 빈 계층이면 빈 메시다. 같은 입력이면 결과가 bit까지
// 같다. 오류: 할당 실패.
//
// 사용 예:
//   PolyteFallbackSettings settings;
//   settings.targetError = PolyteRelativeErrorUnit(dag);
//   PolyteFallbackMesh fallback(allocator);
//   if (auto built = BuildPolyteFallback(dag, settings, fallback); !built) { return built; }
ROCKS_POLYTEBUILD_API Result<void> BuildPolyteFallback(const PolyteDag& dag,
                                                       const PolyteFallbackSettings& settings,
                                                       PolyteFallbackMesh& out) noexcept;

} // namespace rocks
