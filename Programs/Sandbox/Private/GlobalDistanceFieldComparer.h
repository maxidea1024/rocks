#pragma once

#include "DistanceFieldTestMesh.h"
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderIds.h>
#include <Renderer/GlobalDistanceFieldClipmaps.h>
#include <Renderer/GlobalDistanceFieldGpu.h>
#include <Renderer/GlobalDistanceFieldSampling.h>
#include <Renderer/RendererDistanceFields.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace sandbox {

// 전역 거리장의 GPU 자원을 되읽어 CPU로 다시 계산한 값과 견준다(Docs/Design/Renderer 37.5c절 4).
//   - page: 담긴 voxel은 그 층의 객체들까지의 가장 가까운 거리이고, 없는 page는 표면에서 멀다,
//   - coverage: 양면의 얇은 것만 가까운 texel이 0이고, 그런 texel이 있는 page의 표에 bit가 있다,
//   - 표: 읽는 표는 움직이는 층의 page, 없으면 움직이지 않는 층의 page다,
//   - 빈 목록: 쓰는 page와 겹치지 않고, 둘을 더하면 atlas 전체다,
//   - mip: page에서 같은 단계로 퍼뜨린 값이다,
//   - 객체 격자(배치에 있을 때): page의 칸마다 표면이 가까운 객체 넷이 가까운 순서로 있다.
//
// 사용 예:
//   GlobalDistanceFieldComparer comparer(allocator, meshes);
//   if (comparer.Read(device, handles, gpu.GlobalDistanceFields().Handles(scene, view), state) &&
//       comparer.CollectObjects(fields, scene)) {
//       failures += comparer.Compare("full build", state.clipmaps.ClipmapCount());
//   }
class GlobalDistanceFieldComparer {
public:
    // meshes의 i번째가 메시 FieldMeshId(i)다.
    GlobalDistanceFieldComparer(rocks::Allocator& allocator,
                                rocks::Span<const rocks::UniquePtr<FieldMesh>> meshes) noexcept;

    // GPU 자원을 되읽는다. GPU 완료를 기다린다.
    bool Read(rocks::graphics::Device& device, const rocks::render::RenderHandleTable& handles,
              const rocks::render::GlobalDistanceFieldHandles& resources,
              const rocks::render::GlobalDistanceFieldClipmaps& clipmaps) noexcept;

    // 장면의 객체 표에서 기대값의 재료를 만든다.
    bool CollectObjects(const rocks::render::RendererDistanceFields& fields,
                        rocks::render::RenderSceneId scene) noexcept;

    // 앞의 clipmapCount개를 견준다. 틀린 항목마다 이유를 찍고 그 수를 돌려준다.
    rocks::uint32 Compare(const char* step, rocks::uint32 clipmapCount) noexcept;

    // 쓰는 page의 수(모든 층)다.
    rocks::uint32 UsedPages() const noexcept;

    // 되읽은 자원의 CPU 짝이다.
    rocks::render::GlobalDistanceFieldData Data() const noexcept;

private:
    struct Object {
        rocks::uint32 row = 0;
        // GPU Scene의 행이다.
        rocks::uint32 sceneRow = 0;
        rocks::uint32 mesh = 0;
        rocks::uint32 resident = 0;
        rocks::Box<double> bounds;
        double radius = 0.0;
        // 표본의 오차(cm)와, 다른 mip을 골랐을 때의 오차다.
        double tolerance = 0.0;
        double mipTolerance = 0.0;
        bool moving = false;
        bool twoSided = false;
    };

    // 위치 하나의 기대값이다.
    struct Expected {
        double distance = 0.0;
        double tolerance = 0.0;
        double looseTolerance = 0.0;
        bool partlyCovered = false;
        // 영향 반경의 경계에 가까워 coverage가 갈릴 수 있다.
        bool coverageAmbiguous = false;
    };

    // page 하나와 견준 수다.
    struct Counts {
        rocks::uint32 voxels = 0;
        rocks::uint32 loose = 0;
        rocks::uint32 wrong = 0;
        rocks::uint32 missing = 0;
        rocks::uint32 unneeded = 0;
        rocks::uint32 coverageTexels = 0;
        rocks::uint32 wrongCoverage = 0;
        rocks::uint32 wrongCoverageBits = 0;
        rocks::uint32 wrongTable = 0;
        rocks::uint32 objectCells = 0;
        rocks::uint32 listedObjects = 0;
        rocks::uint32 wrongObjectCells = 0;
        double worst = 0.0;
    };

    // 이 층에 드는 객체 가운데 page에 닿는 것을 candidates_에 모은다.
    bool CollectCandidates(rocks::uint32 clipmap, rocks::uint32 layer, const rocks::Vec3d& center,
                           double pageExtent) noexcept;
    Expected Evaluate(rocks::uint32 clipmap, const rocks::Vec3d& position) const noexcept;
    void ComparePage(rocks::uint32 clipmap, rocks::uint32 layer, const rocks::uint32 (&page)[3],
                     rocks::uint32 entry, bool hasResting, Counts& counts) noexcept;
    // candidates_의 객체들로 page의 객체 격자를 견준다. corner는 page의 가장 작은 모서리다.
    void CompareObjectCells(rocks::uint32 clipmap, const rocks::Vec3d& corner, rocks::uint32 number,
                            Counts& counts) noexcept;
    bool ObjectCellMatches(rocks::uint32 clipmap, const rocks::Vec3d& position,
                           const rocks::uint32 (&entries)[4], Counts& counts) const noexcept;
    rocks::uint32 CountWrongMips(rocks::uint32 clipmap) noexcept;
    double MipSource(rocks::uint32 clipmap, const rocks::int64 (&texel)[3]) const noexcept;
    bool FreeListMatches() noexcept;

    rocks::Span<const rocks::UniquePtr<FieldMesh>> meshes_;
    rocks::render::GlobalDistanceFieldLayout layout_;
    rocks::render::GlobalDistanceFieldClipmap
        placed_[rocks::render::MaxGlobalDistanceFieldClipmaps];
    // 층마다의 표가 이어지고 마지막이 읽는 표다.
    rocks::Array<rocks::uint32> pageTable_;
    rocks::Array<rocks::uint32> freePages_;
    // page 번호 × 64칸 × 넷이다. 배치에 격자가 없으면 비었다.
    rocks::Array<rocks::uint32> pageObjects_;
    rocks::Array<rocks::uint8> pageAtlas_;
    rocks::Array<rocks::uint8> coverageAtlas_;
    rocks::Array<rocks::uint8> mip_;
    rocks::Array<rocks::shader::ShaderFloat4> rows_;
    rocks::Array<Object> objects_;
    rocks::Array<rocks::uint32> candidates_;
    rocks::Array<double> mipValues_[2];
};

} // namespace sandbox
