#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Hlod/HlodInstancesSettings.h>
#include <Hlod/HlodLayerKind.h>
#include <Hlod/HlodMaterialSettings.h>
#include <Hlod/HlodMergeSettings.h>
#include <Hlod/HlodSimplifySettings.h>
#include <Hlod/HlodWrapSettings.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 먼 셀의 대신을 만드는 방법을 정하는 층 에셋이다(UE UHLODLayer — Docs/Design/Hlod 2.1절). Actor가
// 층 하나를 고르고, 층의 parentLayer가 더 먼 단계를 만든다. 굽기만 읽는 편집 자료라 쿠킹하지
// 않는다. 저장과 굽기는 HlodLayerRules.h의 검사를 지난 층만 받는다.
//
// 예: 가까운 단계는 인스턴스, 먼 단계는 감싼 메시로 만드는 두 층이다.
//   near.kind = HlodLayerKind::Instances;
//   near.parentLayer = far;              // far.kind = HlodLayerKind::Wrap
//
// 스레드: 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(DisplayName = "HLOD Layer")
class ROCKS_HLOD_API HlodLayerAsset final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit HlodLayerAsset(Allocator& allocator) noexcept
        : parentLayer(allocator), material(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "HLOD Layer", DisplayName = "Layer Type",
                   Help = "How the far version of a cell is made.")
    HlodLayerKind kind = HlodLayerKind::Instances;
    // 비면 이 층이 마지막 단계다.
    ROCKS_PROPERTY(Edit, Category = "HLOD Layer",
                   Help = "Layer that makes the next, farther version from the result of this one.")
    SoftObjectRef<HlodLayerAsset> parentLayer;
    ROCKS_PROPERTY(Edit, Category = "HLOD Layer", Help = "Whether the baked objects cast shadows.")
    bool castShadow = true;
    // kind가 Custom일 때 쓸, 등록한 빌더의 이름이다.
    ROCKS_PROPERTY(Edit, Category = "HLOD Layer", ShowIf = "kind == HlodLayerKind::Custom",
                   Help = "Name of the registered builder that makes this layer.")
    Name customBuilder;
    // hlodBatching을 고른 Component는 층의 종류와 상관없이 instances나 merge로 만든다. 그래서 그
    // 둘은 늘 보인다.
    ROCKS_PROPERTY(Edit, Category = "Instances")
    HlodInstancesSettings instances;
    ROCKS_PROPERTY(Edit, Category = "Merge")
    HlodMergeSettings merge;
    ROCKS_PROPERTY(Edit, Category = "Simplify", ShowIf = "kind == HlodLayerKind::Simplify")
    HlodSimplifySettings simplify;
    ROCKS_PROPERTY(Edit, Category = "Wrap", ShowIf = "kind == HlodLayerKind::Wrap")
    HlodWrapSettings wrap;
    // 머티리얼을 굽는 빌더가 함께 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Material")
    HlodMaterialSettings material;
};

} // namespace rocks
