#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <GameFeatures/GameFeatureActionInit.h>
#include <GameFeatures/GameFeatureActionRun.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

class StringBuilderBase;

// 게임 기능이 켜질 때 하는 일 하나의 편집 데이터다(UE UGameFeatureAction —
// Docs/Design/ModularGameplay 6.2절). GameFeatureData의 하위 객체로 저장한다. 실행 중에 바뀌는 값은
// 두지 않는다. 실행은 CreateRun이 만드는 GameFeatureActionRun이 한다.
//
// 켜기 전에 메모리에 있어야 하는 에셋은 소프트 참조 필드에 bundle을 적는다. 양쪽이 쓰면
// "Client,Server"다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class FishingWeatherAction final : public GameFeatureAction {
//       ROCKS_GENERATED_BODY()
//   public:
//       ROCKS_PROPERTY(Edit, Category = "Weather", AssetBundles = "Client")
//       SoftObjectRef<Asset> rainSound;
//       Result<UniquePtr<GameFeatureActionRun>>
//       CreateRun(const GameFeatureActionInit& init) const noexcept override;
//   };
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_GAMEFEATURES_API GameFeatureAction : public Object {
    ROCKS_GENERATED_BODY()

public:
    // 실행 객체를 만든다. 기능이 Registered로 들어갈 때 한 번 부른다. 이 객체는 호출 동안만
    // 빌리므로 필요한 값은 복사한다. 오류는 기능의 등록을 실패시킨다.
    virtual Result<UniquePtr<GameFeatureActionRun>>
    CreateRun(const GameFeatureActionInit& init) const noexcept = 0;

    // 편집 데이터가 맞는지 본다. 틀리면 problem에 이유를 영어로 쓰고 InvalidArgument를 돌려준다.
    // 등록과 쿠킹이 부른다(ValidateGameFeatureData). registry는 이 객체가 든 Registry다. 클래스와
    // 이름을 찾아볼 때 쓴다. 기본은 늘 맞다.
    virtual Result<void> Validate(ObjectRegistry& registry,
                                  StringBuilderBase& problem) const noexcept;
};

} // namespace rocks
