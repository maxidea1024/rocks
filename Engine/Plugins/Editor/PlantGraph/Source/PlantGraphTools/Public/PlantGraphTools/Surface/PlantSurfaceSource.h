#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/PlantProfile.h>
#include <PlantGraphTools/Surface/PlantHeightMap.h>
#include <PlantGraphTools/Surface/PlantImageSize.h>
#include <PlantGraphTools/Surface/PlantProfileShape.h>
#include <Texture/Texture.h>

namespace rocks::plant {

// 식물 그래프의 계획에 줄기의 단면과 높이 그림을 주는 곳이다(Docs/Design/Foliage 20.4절). 제품은
// 편집 패키지에서 읽고 시험은 손으로 만든 것을 준다. 기다리지 않는다.
//
// 오류: 없는 에셋 NotFound, 다른 형식 TypeMismatch, 읽을 수 없는 원본의 오류, 할당 실패
// OutOfMemory.
//
// 스레드: 계획을 만드는 스레드에서만 부른다.
class PlantSurfaceSource {
public:
    virtual ~PlantSurfaceSource() noexcept = default;

    // texture는 null이 아니다.
    virtual Result<SharedPtr<const PlantHeightMap>>
    FindHeights(const SoftObjectRef<Texture2D>& texture) noexcept = 0;

    // texture의 원본의 크기다. 둘 다 1 이상이다. texture는 null이 아니다.
    virtual Result<PlantImageSize> FindSize(const SoftObjectRef<Texture2D>& texture) noexcept = 0;

    // profile은 null이 아니다.
    virtual Result<SharedPtr<const PlantProfileShape>>
    FindProfile(const SoftObjectRef<PlantProfile>& profile) noexcept = 0;
};

} // namespace rocks::plant
