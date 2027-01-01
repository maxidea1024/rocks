#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <World/Materials/SceneMaterialRef.h>
#include <WorldIntegration/Rendering/RenderMaterialHoldStatus.h>

namespace rocks {

class RenderSceneConnection;
class RuntimeMaterialStore;

} // namespace rocks

namespace rocks::detail {

// World 하나가 미리 쥔 머티리얼의 목록이다(Docs/Design/MaterialHold 4장). RenderSceneSubsystem이
// 갖고 핸들(RenderMaterialHold)이 약하게 가리킨다. 연결은 BuildFrame과 Commit 사이에 자원을 놓는
// 것을 금하므로, 핸들은 표시만 남기고 잡기와 놓기는 Prepare가 한다.
//
// 프레임마다 부르는 차례: Acquire(Prepare의 처음) → FinishPrepare(Prepare의 끝) → Judge(변경을
// 만든 뒤).
class RenderMaterialHoldList {
public:
    // runtimeMaterials는 이 객체보다 오래 산다.
    RenderMaterialHoldList(Allocator& allocator, RuntimeMaterialStore& runtimeMaterials) noexcept;

    // material을 쥔다. 런타임 머티리얼이면 저장소의 사용자를 바로 더한다. 오류: 모르는 런타임
    // 머티리얼 NotFound, 할당 실패.
    Result<SlotHandle> Add(const SceneMaterialRef& material) noexcept;
    // 핸들이 놓았다. 연결의 사용자는 다음 FinishPrepare가 놓는다.
    void Release(SlotHandle hold) noexcept;
    // 모르는 hold면 Empty다.
    RenderMaterialHoldStatus StatusOf(SlotHandle hold) const noexcept;

    // 연결이 붙었다. 모두 처음부터 다시 잡는다.
    void Attach() noexcept;
    // 연결을 뗀다. connection의 사용자를 모두 놓는다. World를 연결에서 빼기 전에 부른다.
    void Detach(RenderSceneConnection& connection) noexcept;
    // 그래픽 장치를 잃었다. 다른 연결을 붙일 때까지 Failed다. 여러 번 불러도 된다.
    void LoseDevice() noexcept;
    // World가 끝난다. 런타임 머티리얼 저장소의 사용자를 모두 놓고 비운다. Detach 뒤에 부른다.
    void Close() noexcept;

    // 새로 쥔 것을 연결에서 잡는다.
    void Acquire(RenderSceneConnection& connection) noexcept;
    // Polyte가 대신 쓰는 머티리얼을 맞춘 다음, 핸들이 놓은 것을 연결에서 놓는다. 이 프레임의 새
    // 사용자가 모두 잡은 뒤에 부르므로 자원이 내려갔다 다시 올라오지 않는다.
    void FinishPrepare(RenderSceneConnection& connection, bool usesPolyteOverrides) noexcept;
    // 상태를 다시 판정하고 텍스처의 모든 mip을 요구한다.
    void Judge(RenderSceneConnection& connection) noexcept;

private:
    struct Entry {
        SceneMaterialRef material;
        RenderMaterialHoldStatus status;
        // material에 연결의 사용자를 잡았다. 잡은 것만 놓는다: 연결은 누가 잡았는지 모르므로, 잡지
        // 않은 것을 놓으면 같은 머티리얼을 쓰는 다른 컴포넌트의 몫이 사라진다.
        bool isUsed = false;
        // 핸들이 놓았다. 연결에서 놓을 때까지 남는다.
        bool isReleased = false;
        // Polyte 메시가 대신 쓰는 머티리얼이다. 요청이 거부되면 usesPolyteOverride가 거짓이다.
        SceneMaterialRef polyteOverride;
        bool usesPolyteOverride = false;
    };

    // 저장소의 사용자를 놓고 항목을 지운다. 연결의 사용자는 이미 없다.
    void Drop(SlotHandle hold) noexcept;
    static void UnuseAll(RenderSceneConnection& connection, Entry& entry) noexcept;
    static void SetPolyteOverride(RenderSceneConnection& connection, Entry& entry,
                                  const SceneMaterialRef& next) noexcept;
    static RenderMaterialHoldStatus JudgeEntry(RenderSceneConnection& connection,
                                               const Entry& entry) noexcept;
    // Failed가 되는 순간 Warning을 한 번 남긴다.
    void Fail(Entry& entry, ErrorCode error, StringView reason) noexcept;

    RuntimeMaterialStore& runtimeMaterials_;
    SlotArray<Entry> entries_;
    bool isAttached_ = false;
    bool isDeviceLost_ = false;
};

} // namespace rocks::detail
