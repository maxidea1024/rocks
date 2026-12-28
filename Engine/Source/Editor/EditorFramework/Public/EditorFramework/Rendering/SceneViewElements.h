#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderSimpleElements.h>

namespace rocks::editor {

// view 하나의 편집 단순 요소 목록이다(Docs/Design/RocksStrata 37.14절 2 STD222 — UE
// FEditorViewportClient::Draw의 PDI 몫). 공급자가 SceneViewProvider::DrawSceneViewElements에서 선,
// 점(51.4절 — 모드의 손잡이)과 삼각형(42.8절 — gizmo 면, 렌더러 RS13d1 RenderSimpleTriangle: unlit
// 양면)을 더하고, 셸 장면 서비스가 프레임 arena에 옮겨 그 view의 Editor 수집 집합으로 싣는다.
// 서비스가 view마다 비우고 다시 쓴다(배열 용량은 남는다 — 할당은 처음 몇 프레임만).
//
// 사용 예(공급자):
//   Result<void> DrawSceneViewElements(const render::ViewDesc& view,
//                                      SceneViewElements& out) noexcept override {
//       return out.AddLine(render::RenderDepthGroup::World,
//                          {Vec3d(0, 0, 0), Vec3d(100, 0, 0), render::RenderSimpleColor(255, 0,
//                          0)});
//   }
//
// 셸 UI 스레드 전용이다.
class SceneViewElements {
public:
    explicit SceneViewElements(Allocator& allocator) noexcept
        : worldLines_(allocator), foregroundLines_(allocator), worldTriangles_(allocator),
          foregroundTriangles_(allocator), occluderTriangles_(allocator), worldPoints_(allocator),
          foregroundPoints_(allocator) {
    }

    SceneViewElements(const SceneViewElements&) = delete;
    SceneViewElements& operator=(const SceneViewElements&) = delete;

    // 선 하나를 group 목록 끝에 더한다. 오류: 할당 실패(목록은 그대로).
    Result<void> AddLine(render::RenderDepthGroup group,
                         const render::RenderSimpleLine& line) noexcept {
        return LinesOf(group).TryPushBack(line);
    }

    // 삼각형 하나를 group 목록 끝에 더한다. 오류: 할당 실패(목록은 그대로).
    Result<void> AddTriangle(render::RenderDepthGroup group,
                             const render::RenderSimpleTriangle& triangle) noexcept {
        return TrianglesOf(group).TryPushBack(triangle);
    }

    // Foreground의 겹친 요소를 가리는 삼각형 하나를 더한다(렌더러 39.5f절
    // RenderSimpleElementSet::occludesGroup — 메시처럼 겹친 삼각형의 앞이 그린 순서와 무관하게
    // 남는다). 같은 view의 Foreground 선·점·다른 삼각형도 이 뒤면 가려진다. 오류: 할당
    // 실패(목록은 그대로).
    Result<void> AddOccluderTriangle(const render::RenderSimpleTriangle& triangle) noexcept {
        return occluderTriangles_.TryPushBack(triangle);
    }

    // 점 하나를 group 목록 끝에 더한다. 오류: 할당 실패(목록은 그대로).
    Result<void> AddPoint(render::RenderDepthGroup group,
                          const render::RenderSimplePoint& point) noexcept {
        return PointsOf(group).TryPushBack(point);
    }

    // group 선 목록에 count칸을 더 쓸 자리를 미리 잡는다. 오류: 할당 실패.
    Result<void> Reserve(render::RenderDepthGroup group, usize count) noexcept {
        Array<render::RenderSimpleLine>& list = LinesOf(group);
        return list.TryReserve(list.Size() + count);
    }

    // group 삼각형 목록에 count칸을 더 쓸 자리를 미리 잡는다. 오류: 할당 실패.
    Result<void> ReserveTriangles(render::RenderDepthGroup group, usize count) noexcept {
        Array<render::RenderSimpleTriangle>& list = TrianglesOf(group);
        return list.TryReserve(list.Size() + count);
    }

    // 가리는 삼각형 목록에 count칸을 더 쓸 자리를 미리 잡는다. 오류: 할당 실패.
    Result<void> ReserveOccluderTriangles(usize count) noexcept {
        return occluderTriangles_.TryReserve(occluderTriangles_.Size() + count);
    }

    // group 점 목록에 count칸을 더 쓸 자리를 미리 잡는다. 오류: 할당 실패.
    Result<void> ReservePoints(render::RenderDepthGroup group, usize count) noexcept {
        Array<render::RenderSimplePoint>& list = PointsOf(group);
        return list.TryReserve(list.Size() + count);
    }

    Span<const render::RenderSimpleLine> Lines(render::RenderDepthGroup group) const noexcept {
        return group == render::RenderDepthGroup::World ? worldLines_.View()
                                                        : foregroundLines_.View();
    }

    Span<const render::RenderSimpleTriangle>
    Triangles(render::RenderDepthGroup group) const noexcept {
        return group == render::RenderDepthGroup::World ? worldTriangles_.View()
                                                        : foregroundTriangles_.View();
    }

    // Foreground를 가리는 삼각형이다.
    Span<const render::RenderSimpleTriangle> OccluderTriangles() const noexcept {
        return occluderTriangles_.View();
    }

    Span<const render::RenderSimplePoint> Points(render::RenderDepthGroup group) const noexcept {
        return group == render::RenderDepthGroup::World ? worldPoints_.View()
                                                        : foregroundPoints_.View();
    }

    bool IsEmpty() const noexcept {
        return worldLines_.IsEmpty() && foregroundLines_.IsEmpty() && worldTriangles_.IsEmpty() &&
               foregroundTriangles_.IsEmpty() && occluderTriangles_.IsEmpty() &&
               worldPoints_.IsEmpty() && foregroundPoints_.IsEmpty();
    }

    // 프레임에 실을 집합의 최대 수다: World, 가리는 삼각형, Foreground.
    static constexpr usize MaxSets = 3;

    // view에 그릴 Editor 수집 집합을 sets에 쓰고 그 수를 준다(빈 집합은 뺀다). 가리는 삼각형은
    // occludesGroup을 켠 자기 집합이다 — 보통 삼각형(gizmo)은 가리지 않는다. 집합은 이 목록을
    // 가리킨다(목록을 바꾸거나 비울 때까지 유효하다).
    usize FillSets(render::ViewId view, Span<render::RenderSimpleElementSet> sets) const noexcept {
        struct Source {
            render::RenderDepthGroup group = render::RenderDepthGroup::World;
            bool occluders = false;
        };
        constexpr Source Sources[MaxSets] = {{render::RenderDepthGroup::World, false},
                                             {render::RenderDepthGroup::Foreground, true},
                                             {render::RenderDepthGroup::Foreground, false}};
        usize count = 0;
        for (const Source& source : Sources) {
            render::RenderSimpleElementSet set;
            set.collection = render::RenderSimpleElementCollection::Editor;
            set.group = source.group;
            set.view = view;
            set.occludesGroup = source.occluders;
            // 화면이 직접 그린 앞쪽 요소는 메시 안에 있어도 보이는 대로 골라진다.
            set.hitProxyOnTop = source.group == render::RenderDepthGroup::Foreground;
            set.triangles = source.occluders ? OccluderTriangles() : Triangles(source.group);
            if (!source.occluders) {
                set.lines = Lines(source.group);
                set.points = Points(source.group);
            }

            if (!set.lines.IsEmpty() || !set.points.IsEmpty() || !set.triangles.IsEmpty()) {
                sets[count++] = set;
            }
        }

        return count;
    }

    // 목록을 모두 비운다(용량은 남긴다).
    void Clear() noexcept {
        worldLines_.Clear();
        foregroundLines_.Clear();
        worldTriangles_.Clear();
        foregroundTriangles_.Clear();
        occluderTriangles_.Clear();
        worldPoints_.Clear();
        foregroundPoints_.Clear();
    }

private:
    Array<render::RenderSimpleLine>& LinesOf(render::RenderDepthGroup group) noexcept {
        return group == render::RenderDepthGroup::World ? worldLines_ : foregroundLines_;
    }

    Array<render::RenderSimpleTriangle>& TrianglesOf(render::RenderDepthGroup group) noexcept {
        return group == render::RenderDepthGroup::World ? worldTriangles_ : foregroundTriangles_;
    }

    Array<render::RenderSimplePoint>& PointsOf(render::RenderDepthGroup group) noexcept {
        return group == render::RenderDepthGroup::World ? worldPoints_ : foregroundPoints_;
    }

    Array<render::RenderSimpleLine> worldLines_;
    Array<render::RenderSimpleLine> foregroundLines_;
    Array<render::RenderSimpleTriangle> worldTriangles_;
    Array<render::RenderSimpleTriangle> foregroundTriangles_;
    Array<render::RenderSimpleTriangle> occluderTriangles_;
    Array<render::RenderSimplePoint> worldPoints_;
    Array<render::RenderSimplePoint> foregroundPoints_;
};

} // namespace rocks::editor
