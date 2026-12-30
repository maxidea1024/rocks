#pragma once

#include <PolyteBuild/PolyteDag.h>
#include <PolyteBuild/PolyteFallback.h>
#include <PolyteBuild/PolyteHeightMap.h>

// 높이 그림으로 메시를 나누고 민다(Docs/Design/Polyte 9.8.3절, UE TessellateAndDisplace). 표면이
// 휘는 곳만 잘게 나눈다.
namespace rocks {

// 이보다 많은 삼각형을 만들지 않는다(UE MaxTriangles).
inline constexpr uint32 PolyteDisplaceMaxTriangles = 10'000'000;

struct PolyteDisplaceInput {
    // tangent가 있으면(비어 있지 않으면) 함께 보간한다. 본의 영향은 없어야 한다.
    PolyteSourceVertices vertices;
    Span<const uint32> indices;
    // 삼각형마다의 섹션 번호다.
    Span<const uint16> triangleSections;
    // 섹션마다의 높이 그림이다. null이거나 배열 밖의 섹션은 밀지 않는다.
    Span<const PolyteHeightMap* const> maps;
    // 높이를 읽을 UV 채널이다.
    uint32 texCoordChannel = 0;
    // 계층을 자를 상대 오차다(VirtualGeometrySettings::trimRelativeError). 나누기의 목표 오차는
    // 이것의 1.5배다. 0보다 커야 한다.
    float relativeError = 0.0f;
    uint32 maxTriangles = PolyteDisplaceMaxTriangles;
    // 자리를 찾는 일을 나눌 worker다. null이면 호출 스레드 혼자 한다. 결과는 같다.
    WorkerScheduler* scheduler = nullptr;
    // 임시 배열의 할당기다. null이면 결과의 할당기다. scheduler를 주면 여러 스레드가 함께
    // 할당·해제할 수 있어야 한다.
    Allocator* scratch = nullptr;
};

struct PolyteDisplaceStats {
    // 목표 오차(cm)다.
    float targetError = 0.0f;
    // 삼각형이 너무 많아 목표에 이르기 전에 멈췄다.
    bool truncated = false;
};

// 나누고 민 메시를 out에 쓴다. 섹션마다 삼각형을 모으고, 꼭짓점 둘이 같은 자리인 삼각형은 뺀다.
// 같은 입력이면 결과가 bit까지 같다. 법선은 보간만 하고 민 모양에 맞추지 않는다. out의 앞 내용은
// 버린다.
//
// 오류: 배열의 크기나 번호가 맞지 않거나, 유한하지 않은 값이 있거나, 본의 영향이 있거나, UV 채널이
// 없거나, relativeError가 0보다 크지 않으면 InvalidArgument. 할당 실패.
//
// 사용 예:
//   PolyteDisplaceInput input;
//   ...
//   const PolyteHeightMap* const maps[] = {&bricks, nullptr};
//   input.maps = maps;
//   input.relativeError = settings.trimRelativeError;
//   PolyteFallbackMesh displaced(allocator);
//   if (auto done = DisplacePolyteMesh(input, displaced); !done) { return done; }
ROCKS_POLYTEBUILD_API Result<void>
DisplacePolyteMesh(const PolyteDisplaceInput& input, PolyteFallbackMesh& out,
                   PolyteDisplaceStats* stats = nullptr) noexcept;

} // namespace rocks
