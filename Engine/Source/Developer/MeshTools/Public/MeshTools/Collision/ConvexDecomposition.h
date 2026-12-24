#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <MeshTools/Collision/CollisionFit.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <Task/WorkerScheduler.h>

// 오목한 메시를 convex 여러 개로 나눈다(Docs/Design/MeshEditor 16.3절 — UE Auto Convex Collision,
// V-HACD 4.1.0). 같은 입력이면 결과가 같다.
namespace rocks {

// 화면이 받는 설정 범위다(UE SConvexDecomposition). 밖의 값은 가까운 끝으로 고쳐 쓴다.
inline constexpr uint32 MinConvexHullCount = 1;
inline constexpr uint32 MaxConvexHullCount = 64;
inline constexpr uint32 MinConvexHullVertices = 6;
inline constexpr uint32 MaxConvexHullVertices = 32;
inline constexpr uint32 MinConvexHullPrecision = 10000;
inline constexpr uint32 MaxConvexHullPrecision = 1000000;

struct ConvexDecompositionSettings {
    // 만들 convex 수의 상한이다(UE Hull Count).
    uint32 hullCount = 4;
    // convex 하나의 꼭짓점 상한이다(UE Max Hull Verts).
    uint32 maxHullVertices = 16;
    // 메시를 채우는 voxel의 어림 수다(UE Hull Precision). 크면 가는 모양을 따르지만 느리다.
    uint32 hullPrecision = 100000;

    friend constexpr bool operator==(const ConvexDecompositionSettings&,
                                     const ConvexDecompositionSettings&) noexcept = default;
};

// 도는 동안 부르는 쪽과 잇는 것이다. 모두 비워도 된다.
struct ConvexDecompositionControl {
    CancelToken cancel{};
    // 0에서 1까지이고 뒤로 가지 않는다. DecomposeConvex를 부른 스레드에서 온다.
    void (*progress)(void* context, float fraction) noexcept = nullptr;
    void* context = nullptr;
};

// points의 삼각형을 convex로 나눠 hulls에 채운다(앞 내용은 버린다). 삼각형은 points의 번호 셋씩이고
// 감김은 상관없다. 삼각형이 쓰는 점만 본다. 결과의 점은 메시 공간(배율을 곱한 cm)이고 삼각형은
// 앞면이 바깥이다.
//
// 거짓은 만들 것이 없다는 뜻이고 hulls는 빈다: 넓이가 있는 삼각형이 없거나, 가장 긴 변이 1 cm보다
// 짧거나, 가장 짧은 변이 0.1 cm보다 짧다(뒤의 둘은 UE와 같다).
//
// 큰 메시에 달린 아주 가는 부분(가장 긴 변의 0.1% 안팎)은 빠지지 않지만 voxel 한두 칸만큼 굵게 덮일
// 수 있다.
//
// 오래 걸린다(기본 설정에 몇 초). 화면은 ConvexDecompositionRun을 쓴다.
//
// 오류: 번호가 셋씩이 아니거나 점 밖이거나 점이 유한하지 않으면 InvalidArgument, 취소하면
// Cancelled, 할당 실패 OutOfMemory, 라이브러리가 실패하면 DependencyFailed. 실패하면 hulls는 빈다.
ROCKS_MESHTOOLS_API Result<bool> DecomposeConvex(const CollisionFitPoints& points,
                                                 Span<const uint32> triangles,
                                                 const ConvexDecompositionSettings& settings,
                                                 const ConvexDecompositionControl& control,
                                                 Array<ConvexGeometry>& hulls) noexcept;

namespace detail {
struct ConvexDecompositionJob;
} // namespace detail

// worker에서 도는 나누기 하나다. 화면이 하나를 갖고 tick마다 끝났는지 본다. 다시 시작하거나
// 소멸하면 앞의 것을 취소하고 기다리지 않는다(앞 작업의 자료는 작업이 끝날 때 사라진다). 갖고 있는
// 스레드에서만 부른다.
//
// 수명: allocator와 scheduler는 시작한 작업이 끝날 때까지 산다(scheduler를 Shutdown한 뒤에 놓는다).
// allocator는 worker도 함께 쓰므로 여러 스레드에서 부를 수 있어야 한다. 가져간 결과 배열도 이
// allocator의 것이라 배열이 사라질 때까지 산다.
//
// 사용 예:
//   ConvexDecompositionRun run(allocator);
//   run.Start(scheduler, {.positions = source.Positions(), .scale = scale}, triangles, settings);
//   // tick마다
//   if (run.IsRunning()) {
//       bar.SetFraction(run.Progress());
//   } else if (run.HasResult()) {
//       Array<ConvexGeometry> hulls(allocator);
//       Result<bool> made = run.TakeResult(hulls);   // 거짓이면 만들 것이 없었다
//   }
class ROCKS_MESHTOOLS_API ConvexDecompositionRun {
public:
    explicit ConvexDecompositionRun(Allocator& allocator) noexcept;
    ~ConvexDecompositionRun();

    ConvexDecompositionRun(const ConvexDecompositionRun&) = delete;
    ConvexDecompositionRun& operator=(const ConvexDecompositionRun&) = delete;

    // 입력을 복사하고 worker에 넘긴다. 돌고 있거나 가져가지 않은 앞 결과는 버린다. 오류: 할당 실패,
    // scheduler가 받지 않으면 그 오류. 실패하면 앞의 것도 없다.
    Result<void> Start(WorkerScheduler& scheduler, const CollisionFitPoints& points,
                       Span<const uint32> triangles,
                       const ConvexDecompositionSettings& settings) noexcept;

    // 취소하고 결과를 버린다. 없으면 아무것도 하지 않는다.
    void Cancel() noexcept;

    bool IsRunning() const noexcept;
    // 끝났고 아직 가져가지 않은 결과(실패 포함)가 있는지다.
    bool HasResult() const noexcept;
    // 도는 것의 진행이다(0에서 1). 없으면 0이다.
    float Progress() const noexcept;

    // 결과를 옮기고 비운다. 값과 오류는 DecomposeConvex와 같다. scheduler가 취소하며 닫혔으면
    // Cancelled다(도는 작업도 곧 멈춘다). HasResult가 참일 때만 부른다(아니면 NotReady이고
    // 그대로다).
    Result<bool> TakeResult(Array<ConvexGeometry>& hulls) noexcept;

private:
    Allocator& allocator_;
    SharedPtr<detail::ConvexDecompositionJob> job_;
    WorkerTaskHandle task_;
};

} // namespace rocks
