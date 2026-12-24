#pragma once

#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Meta/TypeSchema.h>

// 실행 중에 고른 클래스가 쓰는 에셋을 먼저 상주시키는 엔진 계약이다(Docs/Design/ScriptRuntime/
// 54-EI11.ko.md 54.8절). 레벨·prefab과 다른 에셋이 고른 클래스는 그 에셋의 의존이 상주를 맡는다.
// 설정이나 맵 열기 인자가 고른 GameDirector는 어느 패키지의 의존도 아니므로, 고르는
// 쪽(GameInstance)이 만들기 전에 이 계약으로 묻는다. 스크립트 클래스를 아는
// EngineSubsystem(ScriptGameSubsystem)이 내놓고, 없으면 상주시킬 것이 없다(네이티브 클래스는 자기
// 에셋을 스스로 부른다).
namespace rocks {

// EngineSubsystem이 OuterObjectKeys로 내놓는 계약이다. 게임 스레드에서 부른다.
//
// 사용 예:
//   auto* holder = static_cast<ClassAssetHolder*>(
//       engine.FindOuterObject(SubsystemKeyOf<ClassAssetHolder>()));
//   if (holder != nullptr) {
//       if (auto held = holder->HoldDirectorAssets(type); !held) { return held; }
//   }
class ROCKS_ENGINE_API ClassAssetHolder {
public:
    // director(GameDirector 파생 클래스)가 함수에서 쓰는 하드 에셋을 올려 쥔다. 앞서 쥔 director의
    // 것과 바꾸고, 다음 호출이나 엔진 종료까지 쥔다. 스크립트 클래스가 아니면 아무것도 쥐지 않고
    // 성공이다. 기다려 올리므로 World Tick 안에서는 부르지 않는다. 오류: 올리지 못한 에셋의 첫
    // 오류(에셋마다 Error 로그), 할당 실패.
    virtual Result<void> HoldDirectorAssets(TypeId director) noexcept = 0;

protected:
    ClassAssetHolder() noexcept = default;
    ~ClassAssetHolder() = default;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ClassAssetHolder, ROCKS_ENGINE_API)
