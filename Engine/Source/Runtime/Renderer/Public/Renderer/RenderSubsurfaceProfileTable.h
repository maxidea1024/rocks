#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialSchema/SubsurfaceProfileSettings.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderSubsurfaceProfileDesc.h>
#include <Renderer/RenderProfileRows.h>

// subsurface profile 표다(Docs/Design/Renderer 32.6.5절 RS9b1b). 렌더 lane 소유의 렌더러 전역
// 표이고(머티리얼 표와 같다) 행은 profile atlas 행이자 머티리얼 상수·GBuffer D에 쓰는 profile
// 번호(행/255)다. 행 0은 기본 profile(UE 기본 사람 피부 — DefaultSkinSubsurfaceProfile)이고 id가
// 없어 지울 수 없다. 추가는 빈 행(1부터)을 다시 쓰고 없으면 끝에 붙인다(UE
// FSubsurfaceProfileTexture::AddProfile). 행은 MaxSubsurfaceProfiles(8 bit 번호)까지다.
//
// 머티리얼 표가 참조하는 profile마다 사용자 수를 올린다. 사용자가 남은 profile은 지울 수 없다(Busy
// — 행 재사용이 다른 profile을 조용히 가리키지 않게).
//
// 사용 예(렌더러 적용 중):
//   if (auto added = profiles.Add(change.id, change.desc); !added) { ... }
//   const uint32 row = profiles.RowOf(id);   // 살아 있는 id
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
namespace rocks::render {

// 행 수 상한이다(기본 행 포함). 번호는 행/255로 8 bit에 담긴다(UE GetSubsurfaceProfileId —
// SubsurfaceProfile.cpp:827). 254는 화소별 산란, 255는 산란하지 않는 화소의 번호다(Shared
// SubsurfacePerPixelLayout.h). UE AddProfile은 상한 없이 늘어 256행부터 잘못 해독되지만 Rocks는
// CapacityExceeded로 거부한다.
inline constexpr uint32 MaxSubsurfaceProfiles = 254;
// 기본 profile 행이다(머티리얼에 profile이 없을 때 — UE 기본 행 0).
inline constexpr uint32 DefaultSubsurfaceProfileRow = DefaultProfileRow;

class ROCKS_RENDERER_API RenderSubsurfaceProfileTable {
public:
    explicit RenderSubsurfaceProfileTable(Allocator& allocator) noexcept;

    RenderSubsurfaceProfileTable(const RenderSubsurfaceProfileTable&) = delete;
    RenderSubsurfaceProfileTable& operator=(const RenderSubsurfaceProfileTable&) = delete;

    // 기본 행(행 0)이 들어 있는가다(생성 때 할당에 실패했으면 다음 Reserve까지 거짓).
    bool Ready() const noexcept {
        return rows_.Ready();
    }

    // adds를 넣을 id·행·바뀐 행 용량을 확보한다(RenderIdIndexLimit를 넘는 index는 세지 않는다).
    // 기본 행이 없으면 먼저 넣는다(렌더러는 packet마다 부른다). 오류: 할당 실패(표는 그대로).
    Result<void> Reserve(Span<const RenderSubsurfaceProfileAdd> adds) noexcept;

    // profile을 넣고 행을 준다. 오류: InvalidArgument(null id, RenderIdIndexLimit 이상 index,
    // settings null), AlreadyExists(같은 index가 살아 있음), StaleHandle(그 index의 지난 generation
    // 이하), CapacityExceeded(행이 MaxSubsurfaceProfiles만큼 참), 할당 실패(표는 그대로).
    Result<void> Add(RenderSubsurfaceProfileId id,
                     const RenderSubsurfaceProfileDesc& desc) noexcept;

    // 값을 바꾼다(행은 그대로). 오류: StaleHandle(살아 있지 않은 id), InvalidArgument(settings
    // null).
    Result<void> Update(RenderSubsurfaceProfileId id,
                        const RenderSubsurfaceProfileDesc& desc) noexcept;

    // profile을 지우고 행을 비운다(다음 추가가 다시 쓴다). 오류: StaleHandle(살아 있지 않은 id),
    // Busy(머티리얼 사용자가 남음 — 남는다).
    Result<void> Remove(RenderSubsurfaceProfileId id) noexcept;

    bool Contains(RenderSubsurfaceProfileId id) const noexcept {
        return rows_.IsLive(id.slot);
    }

    // 살아 있는 id의 행이다(아니면 Fatal — 머티리얼 표는 Contains를 본 뒤 부른다).
    uint32 RowOf(RenderSubsurfaceProfileId id) const noexcept {
        return rows_.RowOf(id.slot);
    }

    // 머티리얼 사용자 수를 올리고 내린다(살아 있는 id 전제 — 아니면 Fatal).
    void AddUser(RenderSubsurfaceProfileId id) noexcept {
        rows_.AddUser(id.slot);
    }

    void RemoveUser(RenderSubsurfaceProfileId id) noexcept {
        rows_.RemoveUser(id.slot);
    }

    uint32 UserCount(RenderSubsurfaceProfileId id) const noexcept {
        return rows_.UserCount(id.slot);
    }

    // 살아 있는 profile 수다(기본 행 제외).
    uint32 LiveCount() const noexcept {
        return rows_.LiveCount();
    }

    // 행 수다(쓴 행 가운데 마지막 + 1 — 빈 행 포함, 기본 행이 있으면 최소 1).
    uint32 RowCount() const noexcept {
        return rows_.RowCount();
    }

    // 행의 profile 값이다(빈 행은 기본 profile 값). row < RowCount() 전제(아니면 Fatal).
    const material::SubsurfaceProfileSettings& RowSettings(uint32 row) const noexcept;

    // 행을 profile이 쓰는가다(기본 행은 늘 참).
    bool RowUsed(uint32 row) const noexcept {
        return rows_.RowUsed(row);
    }

    // 마지막 ClearChangedRows 뒤 값이 바뀐 행이다(추가·갱신·제거 — 바뀐 순, 같은 행은 한 번.
    // atlas가 그 행만 다시 만든다).
    Span<const uint32> ChangedRows() const noexcept {
        return rows_.Changed();
    }

    void ClearChangedRows() noexcept {
        rows_.ClearChanged();
    }

private:
    // 기본 행이 없으면 넣는다. 오류: 할당 실패.
    Result<void> EnsureDefaultRow() noexcept;

    RenderProfileRows rows_;
    // 행마다의 값이다(수가 행 수와 같다).
    Array<material::SubsurfaceProfileSettings> settings_;
};

} // namespace rocks::render
