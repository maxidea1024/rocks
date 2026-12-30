#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <GameFeatures/GameFeatureAction.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 게임 기능 하나의 데이터 에셋이다(UE UGameFeatureData — Docs/Design/ModularGameplay 6.2절). 기능
// 플러그인 Fishing의 것은 `/Fishing/Fishing`이다. 쿠킹 설정에 적지 않아도 PrimaryAsset으로 함께
// 쿠킹된다. action은 이 에셋의 하위 객체다.
//
// 사용 예:
//   auto data = registry.NewObject<GameFeatureData>(access, TypeIdOf<GameFeatureData>(), package,
//   "");
//   // 쓰기 Borrow 안에서 action 하위 객체를 만들고 registry.AddReference로 actions에 넣는다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_GAMEFEATURES_API GameFeatureData final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit GameFeatureData(Allocator& allocator) noexcept
        : actions(allocator), preload(allocator), clientPreload(allocator),
          serverPreload(allocator) {
    }

    // 켤 때 하는 일이다. 차례대로 들어가고 역순으로 나온다. 빈 칸은 오류다.
    ROCKS_PROPERTY(Edit, Category = "Actions",
                   Help = "What the feature does while it is on. Runs in order, undone in reverse.")
    ObjectRefArray<GameFeatureAction> actions;
    // 켜기 전에 메모리에 올릴 에셋이다. 클라이언트와 서버가 모두 올린다.
    ROCKS_PROPERTY(Edit, Category = "Preload", AssetBundles = "Client,Server",
                   Help = "Assets loaded before the feature turns on, on clients and servers.")
    Array<SoftObjectRef<Asset>> preload;
    // 클라이언트만 올린다(혼자 하는 게임과 방장도 클라이언트다).
    ROCKS_PROPERTY(Edit, Category = "Preload", AssetBundles = "Client",
                   Help = "Assets loaded before the feature turns on, on clients only.")
    Array<SoftObjectRef<Asset>> clientPreload;
    // 서버만 올린다(혼자 하는 게임과 방장도 서버다).
    ROCKS_PROPERTY(Edit, Category = "Preload", AssetBundles = "Server",
                   Help = "Assets loaded before the feature turns on, on servers only.")
    Array<SoftObjectRef<Asset>> serverPreload;
};

} // namespace rocks
