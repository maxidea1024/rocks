#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/SubsurfaceProfileAtlas.h>

// subsurface profile atlas의 CPU 값이다(Docs/Design/Renderer 32.6.5절 RS9b1b2b). profile 표의 바뀐
// 행만 다시 계산하고, 표본 채널·인코딩이 바뀌거나 행 수가 높이를 넘으면 모든 행을 다시 계산한다.
// 높이는 max(행 수, SubsurfaceAtlasMinRowCount)이고 표 행 수 밖의 행은 0이다. 값이 바뀔 때마다
// Revision이 오른다 — GPU 쪽(RendererGpu)은 장면 텍스처가 올린 revision과 비교해 텍스처를 다시
// 만든다(UE도 profile이 바뀌면 텍스처 전체를 다시 만든다 — 렌더 그래프가 import 자원의 부분
// 업로드를 두지 않는다).
//
// 사용 예(렌더 lane, 프레임마다):
//   if (auto updated = cache.Update(renderer.SubsurfaceProfiles(), channel, encoding); !updated) {
//       ...   // OutOfMemory — 값·revision·표의 바뀐 행이 그대로라 다음 프레임에 다시 한다
//   }
//   if (cache.Revision() != uploadedRevision) { ...   // cache.Values()를 텍스처로 올린다
//
// 스레드: 렌더 lane 전용이다.
namespace rocks::render {

class RenderSubsurfaceProfileTable;

class ROCKS_RENDERER_API SubsurfaceProfileAtlasCache {
public:
    explicit SubsurfaceProfileAtlasCache(Allocator& allocator) noexcept;

    SubsurfaceProfileAtlasCache(const SubsurfaceProfileAtlasCache&) = delete;
    SubsurfaceProfileAtlasCache& operator=(const SubsurfaceProfileAtlasCache&) = delete;

    // table을 값에 반영하고 table의 바뀐 행을 비운다. 표가 준비되지 않았으면(기본 행 할당 실패)
    // NotReady, 할당 실패는 OutOfMemory이고 둘 다 아무것도 바꾸지 않는다.
    Result<void> Update(RenderSubsurfaceProfileTable& table, SubsurfaceSamplingChannel channel,
                        SubsurfaceAtlasEncoding encoding) noexcept;

    // 지금 값이다(Height() × SubsurfaceAtlasRowValues, 행 순 — 첫 행이 위). Update 전이면 비었다.
    Span<const uint16> Values() const noexcept {
        return values_.View();
    }

    // 텍스처 행 수다(Update 전이면 0).
    uint32 Height() const noexcept {
        return height_;
    }

    // 값이 바뀐 횟수다(Update 전이면 0).
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 지금까지 계산한 행 수다(바뀐 행만 다시 계산하는지 보는 진단·시험 값).
    uint64 RowsBuilt() const noexcept {
        return rowsBuilt_;
    }

    SubsurfaceAtlasEncoding Encoding() const noexcept {
        return encoding_;
    }

private:
    Allocator* allocator_;
    Array<uint16> values_;
    uint32 height_ = 0;
    uint64 revision_ = 0;
    uint64 rowsBuilt_ = 0;
    SubsurfaceSamplingChannel channel_ = SubsurfaceSamplingChannel::MaxMeanFreePath;
    SubsurfaceAtlasEncoding encoding_ = SubsurfaceAtlasEncoding::Unorm16;
};

} // namespace rocks::render
