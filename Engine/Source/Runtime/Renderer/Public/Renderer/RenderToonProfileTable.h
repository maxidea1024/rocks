#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderToonProfileDesc.h>
#include <Renderer/RenderProfileRows.h>

// toon profile 표다(Docs/Design/ToonShading 5절). 렌더러 전역 표이고 행 번호가 atlas slice이자
// 머티리얼 상수·GBuffer D에 쓰는 profile 번호(행/255)다. 행 0은 UE 기본 ramp를 담은 기본
// profile이다. 행 배정·사용자 수·지우기 규칙은 RenderProfileRows와 같다.
//
// 사용 예(렌더러 적용 중):
//   if (auto added = toonProfiles.Add(change.id, change.desc); !added) { ... }
//   const uint32 slice = toonProfiles.RowOf(id);
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
namespace rocks::render {

// 행 수 상한이다(기본 행 포함 — 번호가 8 bit에 담긴다).
inline constexpr uint32 MaxToonProfiles = 256;
inline constexpr uint32 DefaultToonProfileRow = DefaultProfileRow;

// 행 하나의 값이다.
struct RenderToonProfileRow {
    explicit RenderToonProfileRow(Allocator& allocator) noexcept : ramp(allocator) {
    }

    // RenderToonRampSamples개다.
    Array<RenderToonRampSample> ramp;
    RenderToonProfileSettings settings;
    RenderToonProfileTexture diffuseOffset;
    RenderToonProfileTexture specularOffset;
    RenderToonProfileTexture hatching;
};

class ROCKS_RENDERER_API RenderToonProfileTable {
public:
    explicit RenderToonProfileTable(Allocator& allocator) noexcept;

    RenderToonProfileTable(const RenderToonProfileTable&) = delete;
    RenderToonProfileTable& operator=(const RenderToonProfileTable&) = delete;

    // 기본 행이 들어 있는가다(생성 때 할당에 실패했으면 다음 Reserve까지 거짓).
    bool Ready() const noexcept {
        return rows_.Ready();
    }

    // adds를 넣을 용량을 확보하고, 기본 행이 없으면 먼저 넣는다(렌더러는 packet마다 부른다). 오류:
    // 할당 실패(표는 그대로).
    Result<void> Reserve(Span<const RenderToonProfileAdd> adds) noexcept;

    // profile을 넣고 행을 준다. 오류: InvalidArgument(null id, RenderIdIndexLimit 이상 index, 표본
    // 수가 RenderToonRampSamples가 아님), AlreadyExists, StaleHandle, CapacityExceeded, 할당
    // 실패(표는 그대로).
    Result<void> Add(RenderToonProfileId id, const RenderToonProfileDesc& desc) noexcept;

    // 값을 바꾼다(행은 그대로). 오류: StaleHandle(살아 있지 않은 id), InvalidArgument(표본 수).
    Result<void> Update(RenderToonProfileId id, const RenderToonProfileDesc& desc) noexcept;

    // profile을 지우고 행을 기본 profile 값으로 비운다. 오류: StaleHandle, Busy(머티리얼 사용자가
    // 남음 — 남는다).
    Result<void> Remove(RenderToonProfileId id) noexcept;

    bool Contains(RenderToonProfileId id) const noexcept {
        return rows_.IsLive(id.slot);
    }

    // 살아 있는 id의 행이다(아니면 Fatal).
    uint32 RowOf(RenderToonProfileId id) const noexcept {
        return rows_.RowOf(id.slot);
    }

    // 머티리얼 사용자 수를 올리고 내린다(살아 있는 id 전제 — 아니면 Fatal).
    void AddUser(RenderToonProfileId id) noexcept {
        rows_.AddUser(id.slot);
    }

    void RemoveUser(RenderToonProfileId id) noexcept {
        rows_.RemoveUser(id.slot);
    }

    uint32 UserCount(RenderToonProfileId id) const noexcept {
        return rows_.UserCount(id.slot);
    }

    // 살아 있는 profile 수다(기본 행 제외).
    uint32 LiveCount() const noexcept {
        return rows_.LiveCount();
    }

    // 행 수다(빈 행 포함, 기본 행이 있으면 최소 1).
    uint32 RowCount() const noexcept {
        return rows_.RowCount();
    }

    // 행의 값이다(빈 행은 기본 profile 값). row < RowCount() 전제(아니면 Fatal).
    const RenderToonProfileRow& Row(uint32 row) const noexcept;

    // 행이나 값이 바뀔 때마다 오른다(atlas가 이 값으로 다시 만들지 정한다).
    uint64 Revision() const noexcept {
        return revision_;
    }

private:
    // 기본 행이 없으면 넣는다. 오류: 할당 실패.
    Result<void> EnsureDefaultRow() noexcept;
    // desc를 담은 행을 만든다. 오류: 할당 실패.
    Result<void> FillRow(const RenderToonProfileDesc& desc, RenderToonProfileRow& out) noexcept;

    Allocator* allocator_;
    RenderProfileRows rows_;
    // 행마다의 값이다(수가 행 수와 같다).
    Array<RenderToonProfileRow> values_;
    uint64 revision_ = 0;
};

} // namespace rocks::render
