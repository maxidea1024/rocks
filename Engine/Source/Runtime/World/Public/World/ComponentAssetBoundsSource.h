#pragma once

#include <Meta/TypeSchema.h>
#include <Object/AssetBoundsData.h>
#include <Object/AssetId.h>
#include <World/SceneComponent.h>

namespace rocks {

// 에셋의 지역 bounds를 주는 곳이다(Docs/Design/WorldStreaming 2.5.1절). 메시 정보가 아직 오지 않은
// Component의 크기를 SceneComponent::TryBoundsFromAssets가 여기에 묻는다. 부르는 동안만 쓰인다.
//
// 사용 예(어떤 에셋이 필요한지 모은다):
//   class NeededAssets final : public ComponentAssetBoundsSource {
//   public:
//       bool Find(const AssetId& asset, ComponentBounds&) noexcept override {
//           failed_ = failed_ || !ids_.TryPushBack(asset);
//           return false;
//       }
//   };
class ComponentAssetBoundsSource {
public:
    // asset의 지역 bounds(에셋 공간, boundsScale을 곱하기 전)를 local에 쓰고 참이다. 모르면
    // 거짓이고 local은 그대로다. asset은 null이 아니다.
    virtual bool Find(const AssetId& asset, ComponentBounds& local) noexcept = 0;

    // asset의 크기를 셈할 값이다. 상자 하나로 답할 수 없는 에셋(글꼴)에 묻는다. asset은 null이
    // 아니다. 모르거나 에셋의 타입이 type이 아니면 null이다. 그래서 받은 값은 type이 정한 파생으로
    // 바로 읽는다. 다음에 이 객체를 부를 때까지 유효하다.
    virtual const AssetBoundsData* FindData(const AssetId& asset, TypeId type) noexcept {
        (void)asset;
        (void)type;
        return nullptr;
    }

protected:
    ComponentAssetBoundsSource() noexcept = default;
    ~ComponentAssetBoundsSource() = default;
};

} // namespace rocks
