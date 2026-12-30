#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Meta/TypeSchema.h>
#include <Object/Object.h>

namespace rocks {

// 맵 하나의 World 상태 한 조각이다(Docs/Design/SaveGame.ko.md 7.1절 SV-D31). 내용의 형식은
// WorldSave 모듈이 안다. 리플렉션 배열의 길이에 상한이 있어 큰 상태는 레벨이 같은 조각 여러 개가
// 된다.
ROCKS_STRUCT()
struct SavedWorldState {
    ROCKS_GENERATED_BODY()

    explicit SavedWorldState(Allocator& allocator) noexcept : bytes(allocator) {
    }

    // 주 레벨의 에셋 ID다.
    ROCKS_PROPERTY() Guid level;
    ROCKS_PROPERTY(MaxElements = 1048576) Array<uint8> bytes;
};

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
//       using SaveData::SaveData;
//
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
    explicit SaveData(Allocator& allocator) noexcept : worldStates_(allocator) {
    }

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

    // --- World 상태(Docs/Design/SaveGame.ko.md 7절) ---
    //
    // 맵마다 하나씩, 주 레벨의 에셋 ID로 찾는다. 게임은 WorldSave 모듈의
    // WorldSaveSubsystem::Capture로 담고 WorldSaveEngineSubsystem::Restore로 되돌린다. 아래 넷
    // 가운데 게임이 직접 부를 것은 RemoveWorldState뿐이다.

    // 상태가 있는 레벨을 담긴 순서로 out 뒤에 붙인다. 오류: 할당 실패.
    Result<void> ListWorldStates(Array<Guid>& out) const noexcept;

    // level의 상태를 out에 쓴다(전에 있던 내용은 지운다). 오류: 상태가 없으면 NotFound, 할당 실패.
    Result<void> ReadWorldState(const Guid& level, Array<uint8>& out) const noexcept;

    // level의 상태를 bytes로 바꾼다. 없었으면 더한다. 오류: bytes가 비면 InvalidArgument, 할당
    // 실패. 실패하면 그대로다.
    Result<void> SetWorldState(const Guid& level, Span<const uint8> bytes) noexcept;

    // level의 상태를 지운다. 지운 것이 있으면 참이다. 처음부터 다시 할 맵이나 더는 없는 맵의 상태를
    // 버릴 때 쓴다.
    //
    // 사용 예(던전을 처음 상태로 되돌린다):
    //   hero.RemoveWorldState(dungeonMap.Asset().value);
    bool RemoveWorldState(const Guid& level) noexcept;

private:
    // 스크립트와 편집기에는 보이지 않는다.
    ROCKS_PROPERTY(Name = "worldStates") Array<SavedWorldState> worldStates_;
};

} // namespace rocks
