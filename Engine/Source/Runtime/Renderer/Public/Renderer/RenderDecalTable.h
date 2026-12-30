#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderDecalDesc.h>
#include <RenderData/SceneChangeList.h>

namespace rocks::render {

// 장면 decal 표다(Docs/Design/Renderer 30.5절 RS7d — UE FScene::Decals의 등록 목록 몫). 반사
// capture 표(ReflectionCaptureTable)와 같은 slot handle 규칙으로 SceneChangeList의 decal 제거 →
// 추가 → 값 교체를 적용한다. 계약 위반 명령(죽은 id·오래된 generation·잘못된 값)은 Error 로그 뒤
// 무시하고 센다. 머티리얼 영역 검사는 그릴 때 한다(머티리얼 표는 렌더러가 갖는다).
//
// 스레드: 렌더러 lane 전용이다.
//
// 예:
//   RenderDecalTable table(allocator);
//   if (auto reserved = table.Reserve(changes); reserved) {
//       table.Apply(changes);
//   }
//   for (uint32 row = 0; row < table.RowCount(); ++row) {
//       if (table.IsRowAlive(row)) { const RenderDecalDesc& desc = table.Desc(row); }
//   }
class ROCKS_RENDERER_API RenderDecalTable {
public:
    explicit RenderDecalTable(Allocator& allocator) noexcept;

    RenderDecalTable(const RenderDecalTable&) = delete;
    RenderDecalTable& operator=(const RenderDecalTable&) = delete;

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

    const RenderDecalDesc& Desc(uint32 row) const noexcept {
        return descs_[row];
    }

    RenderDecalId IdOf(uint32 row) const noexcept {
        return RenderDecalId{SlotHandle{row, generations_[row]}};
    }

    const RenderDecalDesc* Find(RenderDecalId id) const noexcept;

    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

    uint64 ContractViolations() const noexcept {
        return contractViolations_;
    }

    // desc가 렌더러 계약에 맞는지 본다(맞으면 null, 아니면 이유 문자열 — 영어 상수): 행렬·값이
    // 유한하고, fade 지속 시간이 음수가 아니다(음수 지연은 이미 그만큼 지난 fade다).
    static const char* ValidateDesc(const RenderDecalDesc& desc) noexcept;

private:
    bool IsLive(RenderDecalId id) const noexcept;
    void Violation(const char* command, RenderDecalId id, const char* reason) noexcept;

    Array<uint32> generations_;
    Array<bool> alive_;
    Array<RenderDecalDesc> descs_;
    uint32 liveCount_ = 0;
    uint64 contractViolations_ = 0;
};

} // namespace rocks::render
