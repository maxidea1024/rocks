#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <MaterialRuntime/DynamicMaterialInstance.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <Object/AssetId.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderMaterialDesc.h>
#include <WorldIntegration/Materials/DynamicMaterialValues.h>

namespace rocks {

// 렌더러에 자기 id로 올라가는 동적 머티리얼 인스턴스 하나다(Docs/Design/MaterialSystem 9.6절 "월드
// 메시 컴포넌트의 동적 인스턴스"). RenderSceneConnection이 만들고 놓는다.
//
// 렌더러는 파라미터 표를 빌리므로 보낸 표를 제자리에서 고치지 않는다. 표를 돌려 쓴다: BeginSend가
// 빈 표에 지금 값을 옮겨 주고, 그 packet이 받아들여지면(EndSend) 앞서 쓰던 표에 lane 마커를 달고,
// 마커가 도달하면(Recycle) 다시 쓴다.
//
// 스레드: 게임 lane 전용이다.
class ROCKS_WORLDINTEGRATION_API DynamicRenderMaterial {
public:
    DynamicRenderMaterial(Allocator& allocator, AssetId parent) noexcept;

    DynamicRenderMaterial(const DynamicRenderMaterial&) = delete;
    DynamicRenderMaterial& operator=(const DynamicRenderMaterial&) = delete;

    AssetId Parent() const noexcept {
        return parent_;
    }

    // values를 부모 표에 이름으로 적용한다(처음이면 parent — 부모의 준비된 기술 — 로 값 표를
    // 만든다). 부모에 없거나 종류가 다른 이름은 이름마다 Warning을 한 번 남기고 건너뛴다. 오류:
    // 값 표 만들기 실패.
    Result<void> Apply(const render::RenderMaterialDesc& parent,
                       const DynamicMaterialValues& values) noexcept;

    // 부모가 새 판으로 바뀌었다. 값 표를 버린다: 다음 Apply가 새 부모로 다시 만든다. 보낸 표는
    // 렌더러가 놓을 때까지 그대로다.
    void Rebind() noexcept;

    // 값 표가 있는가다(Apply가 한 번 성공했다 — 렌더러에 추가할 수 있다).
    bool IsReady() const noexcept {
        return instance_.HasValue();
    }

    // 보낸 뒤 값이 바뀌었는가다.
    bool NeedsUpdate() const noexcept {
        return instance_.HasValue() && instance_.Value().Version() != sentVersion_;
    }

    // 지금 값을 담은 표다(packet에 싣는다 — EndSend까지 이 packet의 것이다). 오류: 할당 실패.
    Result<Span<const material::MaterialParameterInfo>> BeginSend() noexcept;
    // BeginSend의 표를 실은 packet이 받아들여졌는가다. 받아들여졌으면 앞서 쓰던 표는 marker가
    // 도달한 뒤 다시 쓴다(marker가 없으면 lane이 멈춘 것이라 바로 다시 쓴다).
    void EndSend(bool accepted, const render::LaneMarker* marker) noexcept;
    bool IsSending() const noexcept {
        return sending_ != NoTable;
    }

    // marker가 도달한 표를 다시 쓰게 한다.
    void Recycle(const render::RenderLane& lane) noexcept;

    // 표 수다(시험이 돌려 쓰는지 본다).
    uint32 TableCount() const noexcept {
        return static_cast<uint32>(tables_.Size());
    }

private:
    static constexpr usize NoTable = NumericLimits<usize>::Max();

    struct Table {
        explicit Table(Allocator& allocator) noexcept : parameters(allocator) {
        }

        Array<material::MaterialParameterInfo> parameters;
        // 이 표를 만든 부모의 판이다(layout_과 다르면 모양이 다를 수 있다).
        uint32 layout = 0;
        // 렌더러가 읽을 수 있다(보내는 중이거나, 지금 표이거나, 마커를 기다린다).
        bool busy = false;
        bool waits = false;
        render::LaneMarker marker;
    };

    Allocator& allocator_;
    AssetId parent_;
    Optional<material::DynamicMaterialInstance> instance_;
    Array<Table> tables_;
    // 경고를 남긴 이름이다.
    Array<Name> reported_;
    usize sending_ = NoTable;
    usize current_ = NoTable;
    uint32 layout_ = 0;
    uint64 sendingVersion_ = 0;
    uint64 sentVersion_ = 0;
};

} // namespace rocks
