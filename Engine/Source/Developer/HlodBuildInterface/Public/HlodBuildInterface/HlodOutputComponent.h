#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <HlodBuildInterface/HlodOutputShape.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <World/Primitives/HlodBatching.h>

namespace rocks {

// 빌더가 만들라고 한 Component 하나다. 게시가 게임 스레드에서 HlodActor에 만든다(Docs/Design/Hlod
// 3.6절).
struct HlodOutputComponent {
    explicit HlodOutputComponent(Allocator& allocator) noexcept
        : materials(allocator), settings(allocator), instances(allocator), customData(allocator) {
    }

    HlodOutputShape shape = HlodOutputShape::Instances;
    // Copy일 때 소스 Component의 클래스다.
    TypeId type;
    // 이 Component를 만들게 한 소스의 값이다. 다음 단계가 소스로 삼을 때 같은 규칙이 다시 듣는다.
    HlodBatching batching = HlodBatching::None;
    AssetId mesh;
    // 슬롯마다의 머티리얼이다. 비면 엔진 기본 머티리얼이다.
    Array<AssetId> materials;
    // HlodSource::settings와 같은 모양의 그리는 설정이다.
    Array<uint8> settings;
    // 월드 행렬이다. Instances가 아니면 하나다. shear는 Copy에만 있다.
    Array<Mat4d> instances;
    // 인스턴스마다 customFloats개씩 이은 값이다.
    Array<float> customData;
    int32 customFloats = 0;
    // PerInstanceRandom의 씨앗이다.
    int32 randomSeed = 0;
    // StaticMeshComponent::SetForcedLodModel의 값이다(0이면 강제하지 않음, n + 1이면 LOD n).
    int32 forcedLodModel = 0;
    // Polyte 메시도 대체 메시로 그릴지다.
    bool disallowPolyte = false;
};

} // namespace rocks
