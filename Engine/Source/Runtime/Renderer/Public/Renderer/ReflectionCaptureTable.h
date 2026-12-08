#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderReflectionCaptureDesc.h>
#include <RenderData/SceneChangeList.h>

namespace rocks::render {

// 장면 반사 capture 표다(Docs/Design/Renderer 30.3절 RS7b — UE FReflectionEnvironmentSceneData의
// 등록 목록 몫). 광원 표(RenderLightTable)와 같은 slot handle 규칙으로 SceneChangeList의 capture
// 제거 → 추가 → 값 교체를 적용한다. 계약 위반 명령(죽은 id·오래된 generation·잘못된 값)은 Error
// 로그 뒤 무시하고 센다.
//
// 행마다 등록 순서(추가 때 늘어나는 번호 — UE RegisteredReflectionCaptures 순서)와 내용 판(추가·값
// 교체 때마다 늘어남 — 다시 찍을지 판정)을 둔다. 셰이딩 순서는 BuildSortedRows가 정한다.
//
// 스레드: 렌더러 lane 전용이다.
//
// 예:
//   ReflectionCaptureTable table(allocator);
//   if (auto reserved = table.Reserve(changes); reserved) {
//       table.Apply(changes);
//   }
//   Array<uint32> rows(allocator);
//   (void)table.BuildSortedRows(DefaultMaxReflectionCaptures, rows);
class ROCKS_RENDERER_API ReflectionCaptureTable {
public:
    explicit ReflectionCaptureTable(Allocator& allocator) noexcept;

    ReflectionCaptureTable(const ReflectionCaptureTable&) = delete;
    ReflectionCaptureTable& operator=(const ReflectionCaptureTable&) = delete;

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

    const RenderReflectionCaptureDesc& Desc(uint32 row) const noexcept {
        return descs_[row];
    }

    RenderReflectionCaptureId IdOf(uint32 row) const noexcept {
        return RenderReflectionCaptureId{SlotHandle{row, generations_[row]}};
    }

    // 행의 등록 순서(작을수록 먼저)와 내용 판이다(살아 있는 행만 의미 있다).
    uint64 RegistrationOrder(uint32 row) const noexcept {
        return orders_[row];
    }

    uint64 ContentVersion(uint32 row) const noexcept {
        return versions_[row];
    }

    const RenderReflectionCaptureDesc* Find(RenderReflectionCaptureId id) const noexcept;

    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

    uint64 ContractViolations() const noexcept {
        return contractViolations_;
    }

    // 셰이딩 순서 행 목록이다(30.3절 정렬·한도 — UE UpdateReflectionSceneData): 등록 순서로
    // limit개까지 담은 뒤 영향 반경 오름차순(같으면 id 행 번호 오름차순)으로 정렬한다. 작은
    // capture가 먼저(위)다. 반환은 한도 때문에 뺀 수다. 실패는 out의 OutOfMemory뿐이다.
    Result<uint32> BuildSortedRows(uint32 limit, Array<uint32>& out) const noexcept;

    // desc가 렌더러 계약에 맞는지 본다(맞으면 null, 아니면 이유 문자열 — 영어 상수).
    static const char* ValidateDesc(const RenderReflectionCaptureDesc& desc) noexcept;

private:
    bool IsLive(RenderReflectionCaptureId id) const noexcept;
    void Violation(const char* command, RenderReflectionCaptureId id, const char* reason) noexcept;

    Array<uint32> generations_;
    Array<bool> alive_;
    Array<RenderReflectionCaptureDesc> descs_;
    Array<uint64> orders_;
    Array<uint64> versions_;
    uint64 nextOrder_ = 0;
    uint64 nextVersion_ = 0;
    uint32 liveCount_ = 0;
    uint64 contractViolations_ = 0;
};

} // namespace rocks::render
