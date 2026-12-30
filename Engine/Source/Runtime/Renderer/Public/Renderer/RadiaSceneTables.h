#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/DirtyElementList.h>
#include <Renderer/ElementRangeAllocator.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

class GpuScene;
class RadiaScene;

// 셰이더가 읽는 Radia 장면 표의 CPU 쪽이다(Docs/Design/Renderer 37.5f절 4.1 — 배치는
// Shared/RadiaSceneLayout.h). RadiaScene의 바뀐 구간만 다시 적는다. 장면마다 하나다.
//
// 사용 예(렌더 lane — 장면과 GPU Scene 적용 뒤):
//   (void)tables.Update(radia, gpuScene);
//   ... Cards()와 DirtyCards(), …를 올린다. UploadsAll()이면 모두 올린다 ...
//   tables.MarkUploaded();
//   radia.MarkUploaded();
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RadiaSceneTables {
public:
    explicit RadiaSceneTables(Allocator& allocator) noexcept;
    RadiaSceneTables(const RadiaSceneTables&) = delete;
    RadiaSceneTables& operator=(const RadiaSceneTables&) = delete;

    // 장면을 따라잡는다. 장면이 카드를 모두 놓았으면 처음부터 다시 적는다. 오류: 할당 실패(다음
    // 갱신이 처음부터 다시 적는다).
    Result<void> Update(const RadiaScene& radia, const GpuScene& gpuScene) noexcept;

    // 표 다섯이다. 빈 번호의 칸은 0이다.
    Span<const shader::ShaderUint4> Cards() const noexcept {
        return cards_.View();
    }

    Span<const shader::ShaderUint4> MeshCards() const noexcept {
        return meshCards_.View();
    }

    Span<const shader::ShaderUint2> Pages() const noexcept {
        return pages_.View();
    }

    Span<const shader::ShaderUint4> CardPages() const noexcept {
        return cardPages_.View();
    }

    // GPU Scene 행 → 메시 카드 번호다(없으면 RadiaNoMeshCards).
    Span<const uint32> Instances() const noexcept {
        return instances_.View();
    }

    // 카드를 둔 지형마다 uint 둘(RadiaHeightfield*)이다. 갱신마다 모두 다시 적는다.
    Span<const uint32> Heightfields() const noexcept {
        return heightfields_.View();
    }

    // MarkUploaded 뒤에 바뀐 인스턴스 표의 구간이다. 나머지 표의 구간은 RadiaScene의 것이다.
    Span<const ElementRange> DirtyInstances() const noexcept {
        return dirtyInstances_.Ranges();
    }

    // 표를 모두 올려야 하는가다.
    bool UploadsAll() const noexcept {
        return all_;
    }

    void MarkUploaded() noexcept {
        all_ = false;
        dirtyInstances_.Clear();
    }

private:
    Result<void> Refresh(const RadiaScene& radia, const GpuScene& gpuScene) noexcept;
    Result<void> UpdateInstances(const RadiaScene& radia, const GpuScene& gpuScene) noexcept;
    Result<void> UpdateHeightfields(const RadiaScene& radia) noexcept;

    Array<shader::ShaderUint4> cards_;
    Array<shader::ShaderUint4> meshCards_;
    Array<shader::ShaderUint2> pages_;
    Array<shader::ShaderUint4> cardPages_;
    Array<uint32> instances_;
    // 메시 카드 번호 → 인스턴스 표에 적어 둔 GPU 행이다.
    Array<uint32> gpuRows_;
    Array<uint32> heightfields_;
    DirtyElementList dirtyInstances_;
    uint64 resetCount_ = 0;
    bool synced_ = false;
    bool all_ = true;
};

} // namespace rocks::render
