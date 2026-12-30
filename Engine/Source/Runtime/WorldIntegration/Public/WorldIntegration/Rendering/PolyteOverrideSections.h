#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <World/Materials/SceneMaterialRef.h>

namespace rocks {

// 프리미티브 하나의 section들이 Polyte로 그릴 때 대신 쓰는 머티리얼이다(Docs/Design/Polyte 12.4절).
// 대체는 원래 머티리얼보다 늦게 준비될 수 있으므로, 렌더러가 갖고 있는 목록(sent)과 지금 쓸
// 목록(ids)을 따로 둔다. materials, ids, sent, inFlight의 크기는 늘 section 수로 같다.
//
// materials와 retired의 사용자는 이것을 가진 RenderSceneSubsystem이 잡고 놓는다. retired는 렌더러의
// 행이 아직 가리킬 수 있는 옛 대체라, HasUnsent가 거짓이 된 뒤에 놓는다.
//
// 스레드: 게임 lane 전용이다.
struct PolyteOverrideSections {
    explicit PolyteOverrideSections(Allocator& allocator) noexcept
        : materials(allocator), ids(allocator), sent(allocator), inFlight(allocator),
          retired(allocator) {
    }

    // section 수를 정한다. 처음 만들 때 한 번 부른다. 오류: 할당 실패.
    Result<void> TryResize(usize sections) noexcept;

    // section의 대체를 next로 바꾼다(null이면 대체 없음). 옛 것은 retired로 간다. 오류: 할당
    // 실패(그대로 남는다).
    Result<void> Replace(usize section, const SceneMaterialRef& next) noexcept;

    // 렌더러가 갖고 있는 목록이 ids와 다른가다.
    bool HasUnsent() const noexcept;

    // 이번 packet의 결과다. 거부되면 inFlight를 버리고 다음 packet이 다시 싣는다.
    void Commit(bool accepted) noexcept;

    // section의 대체다. 없으면 null이다.
    Array<SceneMaterialRef> materials;
    // 대체의 렌더 id다. 아직 준비되지 않았거나 쓸 수 없으면 null이고, 그동안 원래 머티리얼을 쓴다.
    Array<render::RenderMaterialId> ids;
    Array<render::RenderMaterialId> sent;
    Array<render::RenderMaterialId> inFlight;
    Array<SceneMaterialRef> retired;
    bool isInFlight = false;
    // 아직 준비되지 않은 대체가 있다.
    bool isWaiting = false;
};

} // namespace rocks
