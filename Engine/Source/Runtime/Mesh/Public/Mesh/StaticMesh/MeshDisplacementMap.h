#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Texture/Texture.h>

// 빌드할 때 메시를 미는 높이 그림이다(Docs/Design/Polyte 9.8절, UE FMeshDisplacementMap).
namespace rocks {

// 머티리얼 슬롯 하나의 높이 그림이다. 표면을 법선 쪽으로 (높이 − center) × magnitude cm만큼 민다.
//
// 사용 예:
//   // 0–1의 높이에서 0.5를 그대로 두고 위아래로 2 cm까지 민다.
//   map.magnitude = 4.0f;
//   map.center = 0.5f;
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다(참조 필드 쓰기는 Registry가 한다).
ROCKS_STRUCT()
struct MeshDisplacementMap {
    ROCKS_GENERATED_BODY()

    // 원본의 첫 채널이 높이다. 비면 이 슬롯은 밀지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Polyte Settings") ObjectRef<Texture2D> texture;
    ROCKS_PROPERTY(Edit, Category = "Polyte Settings") float magnitude = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Polyte Settings") float center = 0.0f;
};

} // namespace rocks
