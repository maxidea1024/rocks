#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/InstancedStruct.h>
#include <World/Primitives/HlodBatching.h>

namespace rocks {

// 구울 Component 하나를 값으로 옮긴 것이다(Docs/Design/Hlod 3.2·4.1절). 굽기는 이것만 보고 작업
// 스레드에서 돈다. World와 Object를 가리키지 않는다.
//
// 공통 칸은 굽기가 채우고 나머지는 그 종류의 HlodSourceConverter가 채운다. 여기 적은 값은 모두
// 다시 구울지 정하는 key에 든다.
struct HlodSource {
    explicit HlodSource(Allocator& allocator) noexcept
        : component(allocator), builder(allocator), materials(allocator), settings(allocator),
          instances(allocator), customData(allocator) {
    }

    // --- 굽기가 채운다 ---

    // World 안 Actor의 Entity Guid와 Actor 안 Component 경로다(정렬 순서).
    Guid actor;
    String component;
    // Component의 클래스다.
    TypeId type;
    HlodBatching batching = HlodBatching::None;
    // 층과 상관없이 이 소스를 구울 빌더다(HlodSourceConverter::Builder). 비면 층의 빌더다.
    String builder;

    // --- 변환이 채운다 ---

    // 그리는 메시다. 메시가 없는 종류(지형)면 비어 있다.
    AssetId mesh;
    // 머티리얼 슬롯마다 고른 에셋이다. override, 메시 슬롯 순으로 고른다. 비면 엔진 기본
    // 머티리얼이다.
    Array<AssetId> materials;
    // 그리는 설정이다. 값이 같으면 byte가 같아야 한다. 자리, 이름, 인스턴스 값은 담지 않는다.
    Array<uint8> settings;
    // 인스턴스마다의 월드 행렬이다. 그려지지 않는 것(0 scale)은 없다. 비틀린 부모 아래의 물체는
    // shear가 있어 Transform에 담기지 않는다. 인스턴스가 없는 종류는 하나다.
    Array<Mat4d> instances;
    // 인스턴스마다 customFloats개씩 이은 값이다.
    Array<float> customData;
    int32 customFloats = 0;
    // PerInstanceRandom의 실제 씨앗이다. 인스턴스 Component가 아니면 0이다.
    int32 randomSeed = 0;
    // 월드 상자(cm)다. 정점을 옮기는 변형까지 담는다.
    Box<double> bounds;
    // 소스가 인스턴스 Component인지다. 인스턴스가 하나여도 정적 메시로 바꾸지 않는다.
    bool instanced = false;
    // 다른 소스와 함께 인스턴스로 그릴 수 있는지다. shear가 없는 정적 메시와 그 인스턴스만 그렇다.
    bool canInstance = false;
    // 다른 Component와 한 묶음이 되지 않아야 하는지다. Component 거리가 있는 인스턴스 묶음이
    // 그렇다.
    bool standsAlone = false;
    // 주 화면에 보이는지다. 거짓이면 기하를 합치는 빌더가 뺀다.
    bool drawnInMainPass = true;
    // 이 종류가 스스로 정한 층이다(식생 타입). 비면 Actor의 층을 따른다.
    AssetId layerOverride;
    // 자기 빌더만 아는 값이다. 공통 코드는 리플렉션으로 모든 칸을 key에 적는다.
    InstancedStruct<> custom;
};

} // namespace rocks
