#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/SceneChangeList.h>

namespace rocks::render {

// 장면 이종 볼륨 표다(Docs/Design/Renderer 47.5a절 HV1 — UE View.HeterogeneousVolumesMeshBatches의
// 근원인 HV 프록시들). 지역 안개 볼륨 표(RenderLocalFogVolumeTable)와 같은 slot handle 규칙으로
// SceneChangeList의 제거 → 추가 → 값 교체를 적용한다. 계약 위반 명령(죽은 id·오래된 generation·
// 잘못된 값)은 Error 로그 뒤 무시하고 센다. 머티리얼 영역은 보지 않는다(그리는 단계 HV2가 렌더러
// 머티리얼 표로 본다).
//
// 스레드: 렌더러 lane 전용이다.
//
// 예:
//   RenderHeterogeneousVolumeTable table(allocator);
//   if (auto reserved = table.Reserve(changes); reserved) {
//       table.Apply(changes);
//   }
class ROCKS_RENDERER_API RenderHeterogeneousVolumeTable {
public:
    explicit RenderHeterogeneousVolumeTable(Allocator& allocator) noexcept;

    RenderHeterogeneousVolumeTable(const RenderHeterogeneousVolumeTable&) = delete;
    RenderHeterogeneousVolumeTable& operator=(const RenderHeterogeneousVolumeTable&) = delete;

    // 추가 id의 행까지 열 용량을 확보한다(Apply 전에 부른다 — 실패는 OutOfMemory, 표는 그대로).
    Result<void> Reserve(const SceneChangeList& changes) noexcept;

    // 제거 → 추가 → 값 교체 순으로 적용한다(Reserve가 성공한 뒤에만 부른다).
    void Apply(const SceneChangeList& changes) noexcept;

    uint32 RowCount() const noexcept {
        return static_cast<uint32>(alive_.Size());
    }

    bool IsRowAlive(uint32 row) const noexcept {
        return row < alive_.Size() && alive_[row];
    }

    const RenderHeterogeneousVolumeDesc& Desc(uint32 row) const noexcept {
        return descs_[row];
    }

    const RenderHeterogeneousVolumeDesc* Find(RenderHeterogeneousVolumeId id) const noexcept;

    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

    uint64 ContractViolations() const noexcept {
        return contractViolations_;
    }

    // desc가 렌더러 계약에 맞는지 본다(맞으면 null, 아니면 이유 문자열 — 영어 상수): 행렬·값이
    // 유한하고, 해상도 각 축 ≥ 1, 반 크기 성분 > 0, 최소 voxel > 0, step·그림자 step·그림자 bias·
    // 조명 다운샘플 계수 > 0이다.
    static const char* ValidateDesc(const RenderHeterogeneousVolumeDesc& desc) noexcept;

private:
    bool IsLive(RenderHeterogeneousVolumeId id) const noexcept;
    void Violation(const char* command, RenderHeterogeneousVolumeId id,
                   const char* reason) noexcept;

    Array<uint32> generations_;
    Array<bool> alive_;
    Array<RenderHeterogeneousVolumeDesc> descs_;
    uint32 liveCount_ = 0;
    uint64 contractViolations_ = 0;
};

} // namespace rocks::render
