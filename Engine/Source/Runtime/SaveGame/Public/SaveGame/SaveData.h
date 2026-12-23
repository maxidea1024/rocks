#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

// 게임이 파생해 저장할 값을 담는 객체다(UE USaveGame — Docs/Design/SaveGame.ko.md 6절). Transient가
// 아닌 리플렉션 필드가 모두 저장된다. 다른 객체를 가리키는 강한 참조는 담을 수 없다. 에셋은
// SoftObjectRef로, World 안의 객체는 식별자로 담는다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class HeroSave : public SaveData {
//       ROCKS_GENERATED_BODY()
//
//   public:
//       uint32 DataVersion() const noexcept override { return 2; }
//
//       void OnLoaded(uint32 storedVersion) noexcept override {
//           if (storedVersion < 2) {
//               coins *= 100;   // 2부터 단위가 1/100이다
//           }
//       }
//
//       ROCKS_PROPERTY() uint32 coins = 0;
//   };
//
// 스레드: 객체가 있는 Registry의 소유 스레드에서만 접근한다.
ROCKS_CLASS(ScriptType, ScriptExtensible, Abstract)
class ROCKS_SAVEGAME_API SaveData : public Object {
    ROCKS_GENERATED_BODY()

public:
    SaveData() noexcept = default;

    // 지금 데이터 버전이다. 필드의 뜻(단위, 의미)을 바꾸면 올린다. 필드를 더하거나 지우는 것은
    // 버전을 올리지 않아도 된다(5절).
    ROCKS_FUNCTION(ScriptOverridable)
    virtual uint32 DataVersion() const noexcept {
        return 0;
    }

    // 읽은 값을 필드에 모두 채운 뒤 한 번 부른다. storedVersion은 저장할 때의 DataVersion이다. 새로
    // 만든 객체에는 부르지 않는다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void OnLoaded(uint32 storedVersion) noexcept {
        (void)storedVersion;
    }
};

} // namespace rocks
