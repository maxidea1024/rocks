#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 메시 머티리얼 슬롯의 UV 채널 밀도다(Docs/Design/MeshAnimationAssets 4.3절·5.5.1절 4, UE
// FMeshUVChannelInfo — MeshUVChannelInfo.h).
namespace rocks {

// 텍스처 스트리밍 UV 밀도 채널 수다(UE MAX_TEXCOORDS = 4 — MeshUVChannelInfo.h, 그 위 UV 채널은
// 스트리밍 계산에 쓰지 않는다).
ROCKS_CONSTANT inline constexpr uint32 MeshUvDensityChannels = 4;

// 슬롯의 UV 채널 밀도다(UE FMeshUVChannelInfo). UV 1이 메시 공간에서 몇 cm인지이며, 텍스처
// 스트리밍이 필요한 mip을 정할 때 쓴다. 쿠킹이 쿠킹 패키지에만 채운다
// (Docs/Design/TextureStreaming 5.7.1절). 에디터 패키지와 장치 없는 프로파일의 패키지에는 저장한
// 값이 그대로 있다. 기본값은 모두 0과 거짓이다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct MeshUvDensity {
    ROCKS_GENERATED_BODY()

    // 밀도를 계산했는지다(UE bInitialized).
    ROCKS_PROPERTY() bool initialized = false;
    // 사용자가 밀도를 덮어썼는지다(UE bOverrideDensities — 참이면 계산이 바꾸지 않는다).
    ROCKS_PROPERTY(Edit, Category = "Basic", Advanced) bool overrideDensities = false;
    // UV 채널별 밀도다(UE LocalUVDensities).
    ROCKS_PROPERTY(Edit, Category = "Basic", Advanced, DisplayName = "Local UV Densities",
                   EnableIf = "overrideDensities")
    float localUvDensities[MeshUvDensityChannels] = {0.0f, 0.0f, 0.0f, 0.0f};
};

} // namespace rocks
