#pragma once

// navmesh 시험 형상 도우미다(Docs/Design/Navigation 4.5절 — World 없이 삼각형을 직접 만든다).
#include <Core/Math/Shapes.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAreaDefinition.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavMeshBuilder.h>
#include <TestSupport/Test.h>
#include <string.h>

namespace rocks::test::nav_test_geometry {

// 엔진 기본과 같은 이름의 충돌 profile이다(경계 volume·link 컴포넌트 NoCollision, 상자는 클래스
// 기본 OverlapAllDynamic에서 BlockAll로 바꾼다 — 떨어짐 trace가 상자만 맞는다).
inline constexpr const char* BlockProfileName = "BlockAll";
inline constexpr const char* ProfileLayer = R"({ "Collision": { "profiles": [
    { "name": "NoCollision", "collisionEnabled": "NoCollision", "objectTypeName": "WorldStatic",
      "customResponses": [ { "channel": "Visibility", "response": "Ignore" },
                           { "channel": "Camera", "response": "Ignore" } ] },
    { "name": "BlockAll", "collisionEnabled": "QueryAndPhysics", "objectTypeName": "WorldStatic" },
    { "name": "OverlapAllDynamic", "collisionEnabled": "QueryOnly", "objectTypeName": "WorldDynamic" }
  ] } })";

// 바깥에서 보아 반시계인 사각형 a-b-c-d를 삼각형 둘로 더한다(바깥 = 걸을 면 쪽).
inline bool AddQuad(NavGeometry& geometry, const Vec3d& a, const Vec3d& b, const Vec3d& c,
                    const Vec3d& d) noexcept {
    return static_cast<bool>(geometry.AddTriangle(a, b, c)) &&
           static_cast<bool>(geometry.AddTriangle(a, c, d));
}

// z 높이의 축 정렬 바닥 [x0, x1] × [y0, y1]이다. up이면 위(+Z)를 향하고 아니면 아래를 향한다.
inline bool AddFloor(NavGeometry& geometry, double x0, double y0, double x1, double y1, double z,
                     bool up = true) noexcept {
    const Vec3d a(x0, y0, z);
    const Vec3d b(x1, y0, z);
    const Vec3d c(x1, y1, z);
    const Vec3d d(x0, y1, z);
    return up ? AddQuad(geometry, a, b, c, d) : AddQuad(geometry, a, d, c, b);
}

// 중심 (cx, cy)·반 크기 h·높이 height의 상자(옆 벽 넷과 위 — 모두 바깥을 향한다)다.
inline bool AddBox(NavGeometry& geometry, double cx, double cy, double h, double z0,
                   double height) noexcept {
    const double x0 = cx - h;
    const double x1 = cx + h;
    const double y0 = cy - h;
    const double y1 = cy + h;
    const double z1 = z0 + height;
    return AddQuad(geometry, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}) &&
           AddQuad(geometry, {x0, y1, z0}, {x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}) &&
           AddQuad(geometry, {x1, y1, z0}, {x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}) &&
           AddQuad(geometry, {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}) &&
           AddFloor(geometry, x0, y0, x1, y1, z1);
}

// 상자 경계다.
inline Box<double> Bounds(double x0, double y0, double z0, double x1, double y1,
                          double z1) noexcept {
    return Box<double>(Vec3d(x0, y0, z0), Vec3d(x1, y1, z1));
}

// 경계 상자 하나로 짓는다.
inline Result<NavMesh> BuildIn(const NavGeometry& geometry, const Box<double>& bounds,
                               const NavAgentSettings& agent,
                               const NavMeshGenerationSettings& generation,
                               const NavAreaTable& areas = NavAreaTable()) noexcept {
    return NavMeshBuilder::Build(geometry, Span<const Box<double>>(&bounds, 1), agent, generation,
                                 areas);
}

// 기본 설정으로 짓는다. 실패하면 빈 navmesh다(시험이 IsValid로 확인한다).
inline NavMesh BuildDefault(const NavGeometry& geometry, const Box<double>& bounds,
                            const NavMeshGenerationSettings& generation = {},
                            const NavAgentSettings& agent = {}) noexcept {
    Result<NavMesh> built = BuildIn(geometry, bounds, agent, generation);
    if (!built) {
        return NavMesh();
    }

    return Move(built.Value());
}

// 시험 name pool이다(project area 정의를 만든다 — ready가 거짓이면 pool·intern 실패).
struct AreaNames {
    AreaNames() noexcept : pool(allocator) {
        ready = pool.Initialize().IsOk();
    }

    ~AreaNames() {
        CHECK(pool.Shutdown());
    }

    Name Intern(const char* text) noexcept {
        auto interned = pool.TryIntern(StringView(text, strlen(text)));
        ready = ready && interned.IsOk();
        return interned ? interned.Value() : Name();
    }

    NavAreaDefinition Area(const char* name, float cost, float entering = 0.0f) noexcept {
        NavAreaDefinition area;
        area.name = Intern(name);
        area.defaultCost = cost;
        area.fixedAreaEnteringCost = entering;
        return area;
    }

    SystemAllocator allocator;
    NamePool pool;
    bool ready = false;
};

// 경로 결과 요약이다.
inline bool Succeeded(const NavPathResult& path) noexcept {
    return path.result == NavQueryResult::Success && !path.path.points.IsEmpty();
}

inline NavPathQuery PathQuery(const Vec3d& start, const Vec3d& end) noexcept {
    NavPathQuery query;
    query.start = start;
    query.end = end;
    return query;
}

} // namespace rocks::test::nav_test_geometry
