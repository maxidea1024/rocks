#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// body 물리 재질 에셋 해석 접점이다(Docs/Design/PhysicsModule 7.1.31절 PH7a2). World 모듈은 에셋을
// 읽지 못하므로 PrimitiveComponent는 override 재질(BodySettings::physMaterialOverride)을 이 접점에
// 요청하고, 구현(WorldIntegration BodyMaterialResolverSubsystem — ComponentAssetLoader)이 재질을
// 로드해 값을 PrimitiveComponent::ApplyOverrideBodyMaterial로 넣는다(성공·실패 모두 — 실패면 null).
// World::SetBodyMaterialResolver로 꽂는다.
//
// 규약: 넣기는 Request 안에서 하지 않는다(요청은 컴포넌트 등록·setter 안에서 온다 — 나중 통지에서
// World::With로 연다). 같은 컴포넌트의 새 Request는 옛 요청을 바꾼다(옛 값은 넣지 않는다).
//
// 스레드: World의 게임 스레드 전용이다.
class BodyMaterialResolver {
public:
    virtual ~BodyMaterialResolver() = default;

    // component의 override 재질 asset을 요청한다. 오류: null 인자(InvalidArgument), 구현의 요청
    // 오류(로드 시스템 없음·매니페스트에 없음 등 — 부른 쪽이 Warning 뒤 override 없이 둔다).
    virtual Result<void> Request(ObjectHandle component, AssetId material) noexcept = 0;

    // component의 요청을 놓는다(없으면 무동작 — 통지는 다시 오지 않는다).
    virtual void Release(ObjectHandle component) noexcept = 0;

    // component의 요청이 통지를 기다리는지다(소유 Actor 시작을 미룬다 — 메시 로드와 같다).
    virtual bool IsPending(ObjectHandle component) const noexcept = 0;
};

} // namespace rocks
