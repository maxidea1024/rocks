#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <LevelAssets/WorldLayerType.h>
#include <Meta/Annotations.h>

namespace rocks {

// 월드 층 에셋이다(UE UDataLayerAsset — Docs/Design/WorldStreaming 2.4.1절). Actor의
// WorldLayers()와 맵 설정 WorldStreamingSettings::layers가 이 에셋을 가리켜 층을 고른다. 실행 중
// 상태는 에셋이 아니라 World가 맵마다 가진다(4.4절). InputAction처럼 에셋이 곧 클래스다.
//
// 사용 예(객체 만들기):
//   auto night = registry.NewObject<WorldLayerAsset>(access, ObjectTypeIdOf<WorldLayerAsset>());
//
// 스레드: 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_LEVELASSETS_API WorldLayerAsset final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit WorldLayerAsset(Allocator&) noexcept {
    }

    // 실행 중 상태가 있는 층인지, 편집 정리용인지다.
    ROCKS_PROPERTY(Edit, Category = "World Layer",
                   Help = "Runtime layers can be turned on and off by the game. Editor layers "
                          "only organize actors.")
    WorldLayerType layerType = WorldLayerType::Runtime;
#if ROCKS_WITH_EDITOR_DATA
    // 편집기와 디버그 그리기가 쓰는 색이다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "World Layer",
                   Help = "Color of the layer in the editor and in debug drawing.")
    LinearColor debugColor = LinearColor(0.5f, 0.5f, 0.5f, 1.0f);
#endif
};

} // namespace rocks
