#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;
class World;

} // namespace rocks

namespace sandbox {

// 지형 쇼케이스들(Docs/Design/Terrain 14.7.4절과 14.7.5절)이 함께 쓰는 도우미다. 모두 게임 스레드
// 전용이고, 지형은 terrainGuid로 찾는다.

// 해의 그림자 설정이다. 먼 산까지 그림자를 지우지 않으면서 발밑의 작은 물체도 그림자가 지게, 가까운
// cascade를 좁히고(cascadeExponent) 물체가 땅에 닿는 곳은 contact shadow로 채운다.
struct ShowcaseSunShadow {
    // 그림자가 지는 거리다(cm).
    float distance = 0.0f;

    // cascade 범위가 다음 단에서 커지는 배수다([0.1, 10]).
    float cascadeExponent = 3.0f;

    // contact shadow의 길이다(cm, 0 = 끔).
    float contactLength = 0.0f;
};

// 해 directional 하나를 둔다. rotation은 햇빛이 나아가는 방향이고, shadow가 없으면 그림자 설정은
// 컴포넌트의 기본값이다. 오류: 스폰과 설정의 오류.
rocks::Result<void> SpawnShowcaseSun(rocks::World& world, const rocks::Rotator<double>& rotation,
                                     rocks::Optional<ShowcaseSunShadow> shadow = {}) noexcept;

// 범위 없는 후처리 볼륨으로 노출을 ev100에 고정한다. 화면끼리 견줄 수 있다. vignette가 있으면
// vignette 세기도 그 값으로 덮는다(0이면 가장자리가 어두워지지 않는다 — 화면 전체를 재는 판정).
// 오류: 스폰과 설정의 오류.
rocks::Result<void> SpawnShowcaseExposure(rocks::World& world, float ev100,
                                          rocks::Optional<float> vignette = {}) noexcept;

// 예약한 병합을 처리하고 렌더 자료를 만든다. 칠 layer와 물리 재질은 packages에서 읽는다. 오류:
// 병합과 렌더 자료의 오류(까닭은 그쪽이 Error로 남긴다).
rocks::Result<void> ProcessShowcaseTerrain(rocks::World& world, const rocks::Guid& terrainGuid,
                                           rocks::EditorPackageSet& packages) noexcept;

// 지형의 모든 component가 그리는 조합 머티리얼을 out 뒤에 더한다(겹칠 수 있다). 셰이더 공급이
// 가라앉기를 기다리는 데 쓴다. 오류: 지형이 색인에 없으면 NotFound, 조합과 할당의 오류.
rocks::Result<void> CollectTerrainMaterials(rocks::World& world, const rocks::Guid& terrainGuid,
                                            rocks::Allocator& allocator,
                                            rocks::Array<rocks::AssetId>& out) noexcept;

} // namespace sandbox
