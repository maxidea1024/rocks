#include "PolyteTestSkin.h"

#if SANDBOX_POLYTE_BUILD
#include "PolyteTestShape.h"
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Renderer/SkinRecords.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteLayout.h>

namespace sandbox {

using namespace rocks;
using shader::ShaderFloat4;

namespace {

namespace layout = polyte_layout;

constexpr uint32 Bones = PolyteTestShape::BoneCount;
constexpr usize HeaderCount = static_cast<usize>(PolyteTestPose::Count);
constexpr usize PoseElements = usize{Bones} * render::SkinRecordBoneElements;
// 움직인 메시의 정점이 모두 드는 상자의 반 크기(cm)다. 본마다의 배율, 회전, 이동에서 나온다.
constexpr float SkinnedExtent = 135.0f;

// 본마다 조금씩 더 돌고, 커지고, 멀리 간다. 이전 프레임에는 덜 돌고 다른 자리에 있었다.
Mat4d BoneMatrix(uint32 bone, bool previous) noexcept {
    const double part = static_cast<double>(bone);
    const double angle = part * 0.08 - (previous ? 0.05 : 0.0);
    const Vec3d place(part * 2.0 - (previous ? 6.0 : 0.0), part * -3.0, previous ? 9.0 : 4.0);
    return Mat4d::Scale(Vec3d::Splat(0.95 + part * 0.01)) *
           MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), angle)) *
           Mat4d::Translation(place);
}

} // namespace

bool PolyteTestSkin::Fill() noexcept {
    values_.Clear();
    pages_.Clear();
    pageOf_.Clear();
    if (!values_.TryResize(HeaderCount + PoseElements * 2)) {
        return false;
    }

    // None의 머리는 0이다.
    values_[static_cast<usize>(PolyteTestPose::Moved)] = ShaderFloat4{
        static_cast<float>(HeaderCount), static_cast<float>(HeaderCount + PoseElements),
        static_cast<float>(Bones), render::SkinNoMorph};
    for (uint32 bone = 0; bone < Bones; ++bone) {
        for (const bool previous : {false, true}) {
            const Mat4d matrix = BoneMatrix(bone, previous);
            const usize first = HeaderCount + (previous ? PoseElements : 0) +
                                usize{bone} * render::SkinRecordBoneElements;
            for (int32 column = 0; column < 3; ++column) {
                values_[first + static_cast<usize>(column)] =
                    ShaderFloat4{static_cast<float>(matrix.At(0, column)),
                                 static_cast<float>(matrix.At(1, column)),
                                 static_cast<float>(matrix.At(2, column)),
                                 static_cast<float>(matrix.At(3, column))};
            }
        }
    }

    return true;
}

void PolyteTestSkin::Attach(Array<ShaderFloat4>& scene, PolyteTestPose pose) noexcept {
    ShaderFloat4* const entry = &scene[scene.Size() - render::GpuSceneInstanceFloat4Count];
    entry[render::GpuSceneBoundsPadFloat4].y = static_cast<float>(static_cast<uint32>(pose) + 1);
    ShaderFloat4& extent = entry[render::GpuSceneBoundsExtentFloat4];
    extent.x = extent.y = extent.z = SkinnedExtent;
}

const PolytePageView* PolyteTestSkin::FindPage(Span<const uint32> pages, uint32 unit) noexcept {
    if (const uint32* const known = pageOf_.Find(unit)) {
        return &pages_[*known];
    }

    const usize first = usize{unit} * layout::PolyteRootPageWords;
    if (first >= pages.Size()) {
        return nullptr;
    }

    const usize count = math::Min(usize{layout::PolyteStreamingPageWords}, pages.Size() - first);
    auto page =
        PolytePageView::Open(pages.Slice(first, count), PolyteTestShape::SectionCount, Bones);
    const uint32 index = static_cast<uint32>(pages_.Size());
    if (!page || !pages_.TryPushBack(page.Value()) || !pageOf_.FindOrAdd(unit, index)) {
        return nullptr;
    }

    return &pages_[index];
}

bool PolyteTestSkin::FindPrevious(Span<const uint32> pages, uint32 place, uint32 surface,
                                  Vec3d& local) noexcept {
    const PolytePageView* const page = FindPage(pages, place >> layout::PolytePlaceUnitShift);
    if (page == nullptr || (place & layout::PolytePlaceClusterBits) >= page->ClusterCount()) {
        return false;
    }

    const PolytePageCluster cluster = page->Cluster(place & layout::PolytePlaceClusterBits);
    const bool voxels = cluster.brickCount != 0;
    if (surface >= (voxels ? cluster.brickCount : cluster.triangleCount)) {
        return false;
    }

    uint32 owner = surface;
    if (!voxels) {
        uint32 vertices[3] = {};
        page->Triangle(cluster, surface, vertices);
        owner = vertices[0];
    }

    Mat4d current = Mat4d::Scale(Vec3d());
    Mat4d previous = current;
    current.At(3, 3) = previous.At(3, 3) = 0.0;
    for (uint32 index = 0; index < cluster.influences; ++index) {
        const PolytePageInfluence influence = page->Influence(cluster, owner, index);
        const Mat4d now = BoneMatrix(influence.bone, false);
        const Mat4d before = BoneMatrix(influence.bone, true);
        for (usize element = 0; element < 16; ++element) {
            current.m[element] += now.m[element] * static_cast<double>(influence.weight);
            previous.m[element] += before.m[element] * static_cast<double>(influence.weight);
        }
    }

    auto inverse = current.TryInverse();
    if (!inverse) {
        return false;
    }

    local = previous.TransformPoint(inverse.Value().TransformPoint(local));
    return true;
}

} // namespace sandbox
#endif
