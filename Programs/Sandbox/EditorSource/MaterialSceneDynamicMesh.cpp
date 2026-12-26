#include "MaterialSceneDynamicMesh.h"

#include "ProceduralMeshScenePictures.h"
#include "ProceduralMeshSceneWorld.h"
#include "TerrainWorldSceneRenderer.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshAttributes.h>
#include <DynamicMesh/MeshNormals.h>
#include <DynamicMesh/MeshPrimitives.h>
#include <DynamicMeshFramework/DynamicMeshComponent.generated.h>
#include <DynamicMeshFramework/DynamicMeshComponent.h>

#include <stdio.h>

// 장면 PM의 편집 메시 부분이다(Docs/Design/DynamicMesh 6.6절).
namespace sandbox {

using namespace rocks;

namespace {

// 설정을 바꾼 프레임에 새 머티리얼을 요청하고 다음 프레임에 그린다.
constexpr uint32 DynamicSceneFramesPerStep = 2;
// 법선을 나누는 각이다. 판은 평평해서 무엇이든 같다.
constexpr double DynamicSceneNormalAngle = 30.0;

constexpr uint32 PanelCount = 3;
constexpr uint32 PanelCorners = 4;
constexpr uint32 PanelTriangles = 2;
constexpr uint32 PanelIndices[PanelTriangles][3] = {{0, 1, 2}, {0, 3, 1}};
constexpr uint32 LeftGroup = 1;
constexpr uint32 MiddleGroup = 2;
constexpr uint32 RightGroup = 3;

// 카메라를 보는 사각형이다(앞면 −X). facesAway면 앞면이 +X라 카메라에는 뒷면만 보인다.
struct ScenePanel {
    double left = 0.0;
    double right = 0.0;
    double bottom = 0.0;
    double top = 0.0;
    uint32 slot = 0;
    uint32 group = 0;
    Vec4 color;
    bool facesAway = false;
};

// 가운데 판만 빛을 받는 머티리얼이다.
const ScenePanel FrontPanels[PanelCount] = {
    {-300.0, -100.0, -100.0, 100.0, FlatSlot, LeftGroup, Vec4(1.0f, 0.0f, 0.0f, 1.0f)},
    {-80.0, 80.0, -100.0, 100.0, LitSlot, MiddleGroup, Vec4(0.0f, 1.0f, 0.0f, 1.0f)},
    {100.0, 300.0, -100.0, 100.0, FlatSlot, RightGroup, Vec4(0.0f, 0.0f, 1.0f, 1.0f)}};
const ScenePanel AwayPanel{
    -50.0, 50.0, 200.0, 300.0, FlatSlot, LeftGroup, Vec4(1.0f, 1.0f, 1.0f, 1.0f), true};

enum class DynamicSceneStep : uint8 {
    Materials,
    Secondary,
    HiddenSecondary,
    VertexColors,
    ConstantColor,
    GroupColors,
    Cut,
    TwoSided,
    Count
};

constexpr usize DynamicSceneStepCount = static_cast<usize>(DynamicSceneStep::Count);

struct DynamicSceneMeshes {
    ObjectHandle front;
    ObjectHandle away;
};

Result<void> ToResult(MeshEditStatus status) noexcept {
    return status == MeshEditStatus::Ok ? Result<void>::Success()
                                        : Result<void>::Failure(ToErrorCode(status));
}

Result<void> AddPanel(DynamicMesh& mesh, const ScenePanel& panel) noexcept {
    MeshAttributes& attributes = mesh.Attributes();
    const double x = static_cast<double>(ProceduralSceneFar);
    const Vec3d corners[PanelCorners] = {
        Vec3d(x, panel.left, panel.bottom), Vec3d(x, panel.right, panel.top),
        Vec3d(x, panel.left, panel.top), Vec3d(x, panel.right, panel.bottom)};
    uint32 vertices[PanelCorners];
    uint32 colors[PanelCorners];
    for (uint32 corner = 0; corner < PanelCorners; ++corner) {
        const auto vertex = mesh.AddVertex(corners[corner]);
        if (!vertex) {
            return Result<void>::Failure(vertex.Error());
        }

        const auto color = attributes.Colors()->AddElement(panel.color);
        if (!color) {
            return Result<void>::Failure(color.Error());
        }

        vertices[corner] = vertex.Value();
        colors[corner] = color.Value();
    }

    for (const auto& face : PanelIndices) {
        const uint32 first = face[0];
        const uint32 second = panel.facesAway ? face[2] : face[1];
        const uint32 third = panel.facesAway ? face[1] : face[2];
        uint32 triangle = InvalidMeshId;
        const MeshEditStatus statuses[] = {
            mesh.AddTriangle({vertices[first], vertices[second], vertices[third]}, triangle),
            attributes.Colors()->SetTriangle(triangle,
                                             {colors[first], colors[second], colors[third]}),
            attributes.MaterialIds()->Set(triangle, panel.slot),
            attributes.GroupLayer(0)->Set(triangle, panel.group)};
        for (const MeshEditStatus status : statuses) {
            if (auto edited = ToResult(status); !edited) {
                return edited;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> BuildPanels(DynamicMesh& mesh, Span<const ScenePanel> panels) noexcept {
    if (auto enabled = EnableStandardLayers(mesh); !enabled) {
        return enabled;
    }

    if (auto enabled = mesh.Attributes().EnableColors(); !enabled) {
        return enabled;
    }

    for (const ScenePanel& panel : panels) {
        if (auto added = AddPanel(mesh, panel); !added) {
            return added;
        }
    }

    return ComputeNormalsByAngle(mesh, DynamicSceneNormalAngle);
}

// group의 삼각형을 모두 지운다.
Result<void> RemoveGroup(DynamicMesh& mesh, uint32 group) noexcept {
    for (uint32 triangle = 0; triangle < mesh.TriangleIdLimit(); ++triangle) {
        if (mesh.IsTriangle(triangle) && mesh.Attributes().GroupLayer(0)->Get(triangle) == group) {
            if (auto removed = ToResult(mesh.RemoveTriangle(triangle)); !removed) {
                return removed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> FillMesh(ProceduralMeshSceneWorld& world, ObjectHandle mesh,
                      Span<const ScenePanel> panels) noexcept {
    return world.GetWorld().With<DynamicMeshComponent>(
        mesh, [&](DynamicMeshComponent& component) noexcept {
            return component.EditMesh(
                [&](DynamicMesh& value) noexcept { return BuildPanels(value, panels); });
        });
}

Result<void> CreateMeshes(ProceduralMeshSceneWorld& world, DynamicSceneMeshes& out) noexcept {
    auto front = world.AddDynamicMesh();
    if (!front) {
        return Result<void>::Failure(front.Error());
    }

    auto away = world.AddDynamicMesh();
    if (!away) {
        return Result<void>::Failure(away.Error());
    }

    out = {front.Value(), away.Value()};
    if (auto filled = FillMesh(world, out.front, Span<const ScenePanel>(FrontPanels)); !filled) {
        return filled;
    }

    return FillMesh(world, out.away, Span<const ScenePanel>(&AwayPanel, 1));
}

// 앞 단계의 상태에서 step의 설정으로 바꾼다.
Result<void> EnterStep(DynamicMeshComponent& front, DynamicMeshComponent& away,
                       DynamicSceneStep step) noexcept {
    switch (step) {
    case DynamicSceneStep::Secondary:
        front.SetSecondaryRenderMaterial(ProceduralMeshSceneWorld::MaterialOf(LitSlot));
        front.SetSecondaryTriangles(DynamicMeshComponent::TriangleFilter::CreateLambda(
            [](const DynamicMesh& mesh, uint32 triangle) noexcept {
                return mesh.Attributes().GroupLayer(0)->Get(triangle) == RightGroup;
            }));
        break;
    case DynamicSceneStep::HiddenSecondary:
        front.SetSecondaryVisible(false);
        break;
    case DynamicSceneStep::VertexColors:
        front.SetSecondaryTriangles({});
        front.SetColorOverride(DynamicMeshColorMode::VertexColors);
        break;
    case DynamicSceneStep::ConstantColor:
        front.SetConstantColor(Color(0, 255, 0, 255));
        front.SetColorOverride(DynamicMeshColorMode::Constant);
        break;
    case DynamicSceneStep::GroupColors:
        front.SetColorOverride(DynamicMeshColorMode::Groups);
        break;
    case DynamicSceneStep::Cut:
        front.SetColorOverride(DynamicMeshColorMode::None);
        return front.EditMesh(
            [](DynamicMesh& mesh) noexcept { return RemoveGroup(mesh, MiddleGroup); });
    case DynamicSceneStep::TwoSided:
        away.SetTwoSided(true);
        break;
    case DynamicSceneStep::Materials:
    case DynamicSceneStep::Count:
        break;
    }

    return Result<void>::Success();
}

Result<void> EnterStep(ProceduralMeshSceneWorld& world, const DynamicSceneMeshes& meshes,
                       DynamicSceneStep step) noexcept {
    return world.GetWorld().With<DynamicMeshComponent>(
        meshes.front, [&](DynamicMeshComponent& front) noexcept {
            return world.GetWorld().With<DynamicMeshComponent>(
                meshes.away,
                [&](DynamicMeshComponent& away) noexcept { return EnterStep(front, away, step); });
        });
}

// 단계마다의 readback이다.
class DynamicSceneRun {
public:
    explicit DynamicSceneRun(Allocator& allocator) noexcept
        : allocator_(allocator), frames_(allocator) {
    }

    const TerrainWorldSceneFrame& operator[](DynamicSceneStep step) const noexcept {
        return frames_[static_cast<usize>(step)];
    }

    bool Draw(const ProceduralMeshSceneInput& input) noexcept {
        ProceduralMeshSceneWorld world(input);
        TerrainWorldSceneRenderer renderer(input.host);
        DynamicSceneMeshes meshes;
        auto ready = world.Open();
        if (ready) {
            ready = CreateMeshes(world, meshes);
        }

        if (!ready) {
            printf("    scene PM could not build its editable meshes: %s\n",
                   ErrorCodeName(ready.Error()));
        }

        bool ok = ready.IsOk() && renderer.Open();
        for (usize step = 0; ok && step < DynamicSceneStepCount; ++step) {
            auto frame = frames_.TryEmplaceBack(allocator_);
            ok = frame.IsOk() &&
                 EnterStep(world, meshes, static_cast<DynamicSceneStep>(step)).IsOk() &&
                 DrawSceneFrames(world, renderer, DynamicSceneFramesPerStep, *frame.Value());
        }

        renderer.Close();
        return world.Close().IsOk() && ok;
    }

    bool WritePicture(const TerrainWorldSceneInput& host) const noexcept {
        const TerrainWorldSceneFrame* frames[DynamicSceneStepCount];
        for (usize step = 0; step < DynamicSceneStepCount; ++step) {
            frames[step] = &frames_[step];
        }

        return WriteScenePicture(host, "DynamicMesh",
                                 Span<const TerrainWorldSceneFrame* const>(frames));
    }

private:
    Allocator& allocator_;
    Array<TerrainWorldSceneFrame> frames_;
};

} // namespace

void RunDynamicMeshScene(const ProceduralMeshSceneInput& input,
                         TerrainWorldSceneCheck check) noexcept {
    DynamicSceneRun run(*input.host.allocator);
    const bool drawn = run.Draw(input);
    check(drawn, "scene PM draws the steps of its editable meshes");
    if (!drawn) {
        return;
    }

    const double distance = static_cast<double>(ProceduralSceneFar);
    const auto left = ProceduralScenePixel::Of(distance, -200.0, 0.0);
    const auto middle = ProceduralScenePixel::Of(distance, 0.0, 0.0);
    const auto right = ProceduralScenePixel::Of(distance, 200.0, 0.0);
    const auto away = ProceduralScenePixel::Of(distance, 0.0, 250.0);

    const TerrainWorldSceneFrame& base = run[DynamicSceneStep::Materials];
    const uint32 depth = DepthAt(base, left);
    check(depth != 0 && DepthAt(base, middle) == depth && DepthAt(base, right) == depth,
          "every panel of the editable mesh is drawn on its plane");
    check(SameColor(base, left, base, right) && !SameColor(base, left, base, middle),
          "editable mesh triangles use the material of their slot");
    check(DepthAt(base, away) == 0, "the back of an editable mesh is not drawn");

    const TerrainWorldSceneFrame& secondary = run[DynamicSceneStep::Secondary];
    check(DepthAt(secondary, right) == depth && !SameColor(secondary, right, base, right) &&
              SameColor(secondary, left, base, left) && SameColor(secondary, middle, base, middle),
          "only the secondary triangles use the secondary material");

    const TerrainWorldSceneFrame& hidden = run[DynamicSceneStep::HiddenSecondary];
    check(DepthAt(hidden, right) == 0 && DepthAt(hidden, left) == depth &&
              DepthAt(hidden, middle) == depth,
          "hidden secondary triangles are not drawn");

    const TerrainWorldSceneFrame& vertexColors = run[DynamicSceneStep::VertexColors];
    check(IsMostly(vertexColors, left, 0) && IsMostly(vertexColors, middle, 1) &&
              IsMostly(vertexColors, right, 2),
          "vertex colors of the editable mesh are drawn");

    const TerrainWorldSceneFrame& constant = run[DynamicSceneStep::ConstantColor];
    check(IsMostly(constant, left, 1) && SameColor(constant, left, constant, middle) &&
              SameColor(constant, left, constant, right),
          "a constant color covers the whole editable mesh");

    const TerrainWorldSceneFrame& groups = run[DynamicSceneStep::GroupColors];
    check(!SameColor(groups, left, groups, middle) && !SameColor(groups, middle, groups, right) &&
              !SameColor(groups, left, groups, right),
          "every triangle group has its own color");

    const TerrainWorldSceneFrame& cut = run[DynamicSceneStep::Cut];
    check(DepthAt(cut, middle) == 0, "removed triangles are not drawn");
    check(DepthAt(cut, left) == depth && DepthAt(cut, right) == depth &&
              SameColor(cut, left, base, left) && SameColor(cut, right, base, right),
          "the rest of the edited mesh stays in place with its material");

    // 깊이만 보면 depth prepass만 뒷면을 그려도 통과한다.
    const TerrainWorldSceneFrame& twoSided = run[DynamicSceneStep::TwoSided];
    check(DepthAt(cut, away) == 0 && DepthAt(twoSided, away) == depth &&
              !SameColor(twoSided, away, cut, away),
          "a two-sided editable mesh draws its back");
    check(run.WritePicture(input.host), "the editable mesh picture is written");
}

} // namespace sandbox
