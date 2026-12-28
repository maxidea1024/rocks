#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderStaticLightingDesc.h>

// 라이트맵 atlas 테이블이다(Docs/Design/Renderer 30.6.3절 RS7e1). 렌더 lane 소유의 렌더러 전역
// 테이블이고 행은 id의 slot index다. 인스턴스가 쓰는 동안(사용자 수 > 0)은 지울 수 없다.
//
// 사용 예(렌더러 적용 중):
//   if (auto added = atlases.Add(change.id, change.desc); !added) { ... }
//   if (const RenderLightmapAtlasDesc* atlas = atlases.Find(id)) { ... atlas->coefficients ... }
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
namespace rocks::render {

class ROCKS_RENDERER_API RenderLightmapAtlasTable {
public:
    explicit RenderLightmapAtlasTable(Allocator& allocator) noexcept;

    RenderLightmapAtlasTable(const RenderLightmapAtlasTable&) = delete;
    RenderLightmapAtlasTable& operator=(const RenderLightmapAtlasTable&) = delete;

    // adds를 넣을 행 용량을 확보한다(RenderIdIndexLimit 이상 index는 세지 않는다). 오류: 할당
    // 실패(살아 있는 행은 그대로).
    Result<void> Reserve(Span<const RenderLightmapAtlasAdd> adds) noexcept;

    // atlas를 넣는다. 오류: InvalidArgument(null id, RenderIdIndexLimit 이상 index, 계수 텍스처
    // 없음), AlreadyExists(같은 index가 살아 있음), StaleHandle(그 index의 지난 generation 이하),
    // 할당 실패.
    Result<void> Add(RenderLightmapAtlasId id, const RenderLightmapAtlasDesc& desc) noexcept;

    // 살아 있는 atlas의 텍스처를 바꾼다(id와 사용자 수는 그대로). 크기가 달라지면 이미 올린
    // 인스턴스의 밀도 보기 값은 인스턴스를 다시 만들 때 따라온다(배치가 달라진 atlas는 조명 자료도
    // 바뀐다). 오류: StaleHandle(살아 있지 않은 id), InvalidArgument(계수 텍스처나 크기 없음,
    // 품질이 다름 — 행이 그대로다).
    Result<void> Replace(RenderLightmapAtlasId id, const RenderLightmapAtlasDesc& desc) noexcept;

    // atlas를 지운다. 오류: StaleHandle(살아 있지 않은 id), Busy(쓰는 인스턴스가 있음 — 남는다).
    Result<void> Remove(RenderLightmapAtlasId id) noexcept;

    // 살아 있는 atlas다(없으면 nullptr). 포인터는 다음 Reserve·Add·Remove까지 유효하다.
    const RenderLightmapAtlasDesc* Find(RenderLightmapAtlasId id) const noexcept;

    // 쓰는 인스턴스 수를 올리고 내린다(살아 있는 id 전제 — 아니면 Fatal).
    void AddUser(RenderLightmapAtlasId id) noexcept;
    void RemoveUser(RenderLightmapAtlasId id) noexcept;

    uint32 UserCount(RenderLightmapAtlasId id) const noexcept;

    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

private:
    struct Row {
        RenderLightmapAtlasDesc desc;
        uint32 generation = 0;
        uint32 users = 0;
        bool alive = false;
    };

    bool IsLive(RenderLightmapAtlasId id) const noexcept;
    Result<void> EnsureRows(usize count) noexcept;

    Array<Row> rows_;
    uint32 liveCount_ = 0;
};

} // namespace rocks::render
