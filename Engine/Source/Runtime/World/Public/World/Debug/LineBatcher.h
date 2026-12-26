#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

class GameClock;

// 디버그 그리기 깊이 그룹이다(UE ESceneDepthPriorityGroup SDPG_World·SDPG_Foreground). World는 장면
// 깊이로 가려지고 Foreground는 늘 위다(Docs/Design/Renderer 39.2절).
enum class DebugDepthGroup : uint8 {
    World,
    Foreground
};

// batch id 없음이다(UE INVALID_ID — ClearBatch로 지울 수 없는 항목).
inline constexpr uint32 LineBatcherNoBatchId = 0xFFFF'FFFFu;
// 기본 수명(초)이다(UE ULineBatchComponent::DefaultLifeTime).
inline constexpr float LineBatcherDefaultLifeTime = 1.0f;
// 영구 수명이다(UE DrawDebug*의 지속 선 — FlushPersistentDebugLines까지 남는다).
inline constexpr float LineBatcherPersistentLifeTime = -1.0f;
// batcher 하나의 항목 상한이다(넘으면 그 항목을 넣지 않고 Warning 한 번 — 39.5d절).
inline constexpr uint32 LineBatcherMaxLines = 1u << 20;
inline constexpr uint32 LineBatcherMaxPoints = 1u << 18;
inline constexpr uint32 LineBatcherMaxTriangles = 1u << 18;

// 선 하나다(UE FBatchedLine). 수명이 0보다 크면 Tick이 줄여 0 이하에서 뺀다. 0 이하는 시간으로
// 빼지 않는다(일시 batcher는 그린 프레임이 지나면, 지속 batcher의 −1은 Flush까지 남는다). 색은
// sRGB 8비트다(UE는 FLinearColor로 받아 그릴 때 FColor로 바꾼다).
struct BatchedLine {
    Vec3d start;
    Vec3d end;
    Color color;
    float thickness = 0.0f;
    float remainingLifeTime = 0.0f;
    DebugDepthGroup depthGroup = DebugDepthGroup::World;
    uint32 batchId = LineBatcherNoBatchId;
    // 그린 World 프레임(GameClock::FrameIndex)이다(일시 batcher가 지난 프레임 항목을 뺀다).
    uint64 frame = 0;
};

// 점 하나다(UE FBatchedPoint — 크기는 화면 픽셀).
struct BatchedPoint {
    Vec3d position;
    Color color;
    float size = 1.0f;
    float remainingLifeTime = 0.0f;
    DebugDepthGroup depthGroup = DebugDepthGroup::World;
    uint32 batchId = LineBatcherNoBatchId;
    uint64 frame = 0;
};

// 디버그 메시 삼각형 하나다(UE FBatchedMesh를 삼각형으로 펼친 것 — 한 메시의 삼각형은 같은 수명·
// batch id를 갖는다).
struct BatchedTriangle {
    Vec3d a;
    Vec3d b;
    Vec3d c;
    Color color;
    float remainingLifeTime = 0.0f;
    DebugDepthGroup depthGroup = DebugDepthGroup::World;
    uint32 batchId = LineBatcherNoBatchId;
    uint64 frame = 0;
};

// World의 디버그 선·점·메시 묶음이다(Docs/Design/Renderer 39.5d절 RS13d1 — UE ULineBatchComponent).
// LineBatchSubsystem이 넷(일시·지속 × World·Foreground)을 갖고, 렌더 장면이 프레임마다 단순 요소
// 집합으로 렌더러에 싣는다. 도형 함수의 선 배치·식은 UE와 같다(LineBatchComponent.cpp).
//
// 사용 예(게임 코드 — 보통은 DebugDraw.h의 DrawDebug* 함수를 쓴다):
//   auto* lines = world.GetSubsystem<LineBatchSubsystem>();
//   LineBatcher& persistent = lines->Batcher(LineBatcherType::WorldPersistent);
//   persistent.DrawLine(start, end, Color::Red(), DebugDepthGroup::World, 0.0f, 5.0f, myBatch);
//   persistent.ClearBatch(myBatch);                        // 그 batch 항목만 지운다
//
// 상한(LineBatcherMax*)을 넘으면 그 항목을 넣지 않고 batcher마다 Warning 한 번이다. 스레드: World의
// 게임 스레드 전용이다. 수명: clock은 이 객체보다 오래 산다.
class ROCKS_WORLD_API LineBatcher {
public:
    explicit LineBatcher(Allocator& allocator) noexcept;

    LineBatcher(const LineBatcher&) = delete;
    LineBatcher& operator=(const LineBatcher&) = delete;

    // 항목에 달 프레임 번호의 출처다(null이면 0).
    void SetClock(const GameClock* clock) noexcept {
        clock_ = clock;
    }

    float DefaultLifeTime() const noexcept {
        return defaultLifeTime_;
    }

    void SetDefaultLifeTime(float seconds) noexcept {
        defaultLifeTime_ = seconds;
    }

    // --- 기본 항목 ---
    void DrawLine(const Vec3d& start, const Vec3d& end, Color color, DebugDepthGroup depthGroup,
                  float thickness = 0.0f, float lifeTime = 0.0f,
                  uint32 batchId = LineBatcherNoBatchId) noexcept;
    // 여러 선을 그대로 넣는다(frame은 지금 프레임으로 바꾼다).
    void DrawLines(Span<const BatchedLine> lines) noexcept;
    void DrawPoint(const Vec3d& position, Color color, float size, DebugDepthGroup depthGroup,
                   float lifeTime = 0.0f, uint32 batchId = LineBatcherNoBatchId) noexcept;
    // 삼각형 하나다(양면). 수가 많고 색이 섞인 면을 index 없이 넣을 때 쓴다.
    void DrawTriangle(const Vec3d& a, const Vec3d& b, const Vec3d& c, Color color,
                      DebugDepthGroup depthGroup, float lifeTime, uint32 batchId) noexcept;
    // 삼각형 목록 메시다(indices는 셋씩, vertices 범위 밖 index·셋으로 나누어지지 않는 수는 Error
    // 뒤 넣지 않는다 — UE는 검사하지 않는다).
    void DrawMesh(Span<const Vec3d> vertices, Span<const int32> indices, Color color,
                  DebugDepthGroup depthGroup, float lifeTime = 0.0f,
                  uint32 batchId = LineBatcherNoBatchId) noexcept;

    // --- 도형(UE ULineBatchComponent와 같은 이름·선 배치) ---
    // box를 transform으로 옮긴 모서리 12개(수명은 DefaultLifeTime)다.
    void DrawBox(const Box<double>& box, const Mat4d& transform, Color color,
                 DebugDepthGroup depthGroup, uint32 batchId = LineBatcherNoBatchId) noexcept;
    // center 중심·반 크기 extent 상자 모서리 12개다.
    void DrawBox(const Vec3d& center, const Vec3d& extent, Color color, float lifeTime,
                 DebugDepthGroup depthGroup, float thickness,
                 uint32 batchId = LineBatcherNoBatchId) noexcept;
    // rotation으로 돌린 상자다.
    void DrawBox(const Vec3d& center, const Vec3d& extent, const Quatd& rotation, Color color,
                 float lifeTime, DebugDepthGroup depthGroup, float thickness,
                 uint32 batchId = LineBatcherNoBatchId) noexcept;
    // 꽉 찬 상자(삼각형 12개)다.
    void DrawSolidBox(const Box<double>& box, const Transform& transform, Color color,
                      DebugDepthGroup depthGroup, float lifeTime,
                      uint32 batchId = LineBatcherNoBatchId) noexcept;
    // arrowToWorld의 +X 방향 길이 length 화살표(촉 선 넷, 수명은 DefaultLifeTime)다.
    void DrawDirectionalArrow(const Mat4d& arrowToWorld, Color color, float length, float arrowSize,
                              DebugDepthGroup depthGroup,
                              uint32 batchId = LineBatcherNoBatchId) noexcept;
    // start → end 선과 촉 선 둘(촉 길이 √arrowSize)이다.
    void DrawDirectionalArrow(const Vec3d& start, const Vec3d& end, float arrowSize, Color color,
                              float lifeTime, DebugDepthGroup depthGroup, float thickness,
                              uint32 batchId = LineBatcherNoBatchId) noexcept;
    // base 중심, x·y 축 평면의 원(변 numSides — 2 이상, 수명은 DefaultLifeTime)이다.
    void DrawCircle(const Vec3d& base, const Vec3d& x, const Vec3d& y, Color color, float radius,
                    int32 numSides, DebugDepthGroup depthGroup,
                    uint32 batchId = LineBatcherNoBatchId) noexcept;
    // 위도·경도 격자 구(segments — 4 이상)다.
    void DrawSphere(const Vec3d& center, float radius, int32 segments, Color color, float lifeTime,
                    DebugDepthGroup depthGroup, float thickness,
                    uint32 batchId = LineBatcherNoBatchId) noexcept;
    // 꽉 찬 정이십면체(삼각형 20개)다. 꼭짓점이 반지름에 닿는다. 작은 구를 많이 그릴 때 쓴다.
    void DrawSolidSphere(const Vec3d& center, float radius, Color color, DebugDepthGroup depthGroup,
                         float lifeTime, uint32 batchId = LineBatcherNoBatchId) noexcept;
    void DrawCylinder(const Vec3d& start, const Vec3d& end, float radius, int32 segments,
                      Color color, float lifeTime, DebugDepthGroup depthGroup, float thickness,
                      uint32 batchId = LineBatcherNoBatchId) noexcept;
    // origin에서 direction으로 길이 length, 가로·세로 반각(라디안) 원뿔이다(변 numSides — 4 이상).
    void DrawCone(const Vec3d& origin, const Vec3d& direction, float length, float angleWidth,
                  float angleHeight, int32 numSides, Color color, float lifeTime,
                  DebugDepthGroup depthGroup, float thickness,
                  uint32 batchId = LineBatcherNoBatchId) noexcept;
    // rotation의 +Z 축 capsule(반 높이 halfHeight — 반구 포함)이다.
    void DrawCapsule(const Vec3d& center, float halfHeight, float radius, const Quatd& rotation,
                     Color color, float lifeTime, DebugDepthGroup depthGroup, float thickness,
                     uint32 batchId = LineBatcherNoBatchId) noexcept;

    // --- 지우기 ---
    // 모든 항목을 뺀다(UE Flush).
    void Flush() noexcept;
    // batchId 항목만 뺀다(UE ClearBatch — LineBatcherNoBatchId면 무동작).
    void ClearBatch(uint32 batchId) noexcept;
    // 수명이 0보다 큰 항목의 수명을 seconds 줄이고 0 이하가 된 항목을 뺀다(UE TickComponent).
    void Tick(float seconds) noexcept;
    // frame보다 앞 프레임에 그린 항목을 뺀다(일시 batcher — 39.5d절).
    void RemoveBefore(uint64 frame) noexcept;

    Span<const BatchedLine> Lines() const noexcept {
        return lines_.View();
    }

    Span<const BatchedPoint> Points() const noexcept {
        return points_.View();
    }

    Span<const BatchedTriangle> Triangles() const noexcept {
        return triangles_.View();
    }

    bool IsEmpty() const noexcept {
        return lines_.IsEmpty() && points_.IsEmpty() && triangles_.IsEmpty();
    }

private:
    uint64 CurrentFrame() const noexcept;
    bool PushLine(const BatchedLine& line) noexcept;
    void AddCircle(const Vec3d& base, const Vec3d& x, const Vec3d& y, Color color, float radius,
                   int32 numSides, float lifeTime, DebugDepthGroup depthGroup, float thickness,
                   uint32 batchId) noexcept;
    void AddHalfCircle(const Vec3d& base, const Vec3d& x, const Vec3d& y, Color color, float radius,
                       int32 numSides, float lifeTime, DebugDepthGroup depthGroup, float thickness,
                       uint32 batchId) noexcept;
    void ReportLimit(const char* kind) noexcept;

    Array<BatchedLine> lines_;
    Array<BatchedPoint> points_;
    Array<BatchedTriangle> triangles_;
    const GameClock* clock_ = nullptr;
    float defaultLifeTime_ = LineBatcherDefaultLifeTime;
    bool limitReported_ = false;
};

} // namespace rocks
