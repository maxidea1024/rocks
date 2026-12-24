#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Text/String.h>
#include <Object/ClassRef.h>
#include <Object/ObjectRefs.h>
#include <SaveGame/SaveData.h>
#include <SaveGameTestFixtures/SaveMode.h>
#include <SaveGameTestFixtures/SaveStats.h>

namespace rocks::save_game_fixture {

// 게임이 쓰는 모양의 저장 객체다. 필드 종류마다 하나씩 둔다.
ROCKS_CLASS()
class HeroSave : public SaveData {
    ROCKS_GENERATED_BODY()

public:
    explicit HeroSave(Allocator& allocator) noexcept
        : SaveData(allocator), title(allocator), chests(allocator), unlocked(allocator) {
    }

    // OnLoaded를 부르지 않았음을 뜻한다.
    static constexpr uint32 NotLoaded = NumericLimits<uint32>::Max();

    uint32 DataVersion() const noexcept override {
        return version;
    }

    void OnLoaded(uint32 storedVersion) noexcept override {
        ++loads;
        loadedVersion = storedVersion;
        // 읽은 값이 모두 들어온 뒤에 불려야 한다.
        coinsWhenLoaded = coins;
    }

    ROCKS_PROPERTY() uint32 coins = 5;
    ROCKS_PROPERTY() String title;
    ROCKS_PROPERTY() Array<uint32> chests;
    ROCKS_PROPERTY() SaveMode mode = SaveMode::Easy;
    ROCKS_PROPERTY(Transient) uint32 scratch = 7;
    ROCKS_PROPERTY() ObjectRef<Object> friendObject;
    ROCKS_PROPERTY() WeakObjectRef<Object> target;
    ROCKS_PROPERTY() SaveStats stats;
    // 키 자리의 클래스 참조다. 등록되지 않은 클래스를 null로 바꿀 수 없는 자리다.
    ROCKS_PROPERTY() OrderedSet<ClassRef<SaveData>> unlocked;

    // 리플렉션이 모르는 시험용 값이다.
    ROCKS_NATIVE() uint32 version = 3;
    ROCKS_NATIVE() uint32 loads = 0;
    ROCKS_NATIVE() uint32 loadedVersion = NotLoaded;
    ROCKS_NATIVE() uint32 coinsWhenLoaded = 0;
};

} // namespace rocks::save_game_fixture
