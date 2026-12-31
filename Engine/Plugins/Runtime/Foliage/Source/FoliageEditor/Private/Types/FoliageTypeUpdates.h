#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <EditorBackend/WorldEditing/PackagesChangeCause.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;
class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// 사용자가 고친 액터 식생 타입을 모아 두었다가, 다음 프레임에 에셋의 메시를 다시 뽑고 놓인 액터를
// 새 값에 맞춘다(Docs/Design/Foliage 11.10절). 되돌리기와 다시 실행으로 바뀐 타입은 고치지 않는다.
// 고치면 되돌리기가 다른 쪽의 기록을 지운다. 그때 어긋난 것은 팔레트가 보인다
// (FoliageToolType::staleActors).
//
// 사용 예(EditorWorldService):
//   updates.Note(packages, services.ChangeCause()); // packagesChanged
//   updates.Run(editors);                           // tick
//
// 스레드: World의 게임 스레드 전용이다.
class FoliageTypeUpdates {
public:
    struct Editors {
        World& world;
        editor::TransactionHistory& levelHistory;
        // 거짓이면 놓인 액터는 두고 에셋만 고친다.
        bool isLevelEditable = false;
        // null이면 아무것도 하지 않고 다음을 기다린다.
        EditorPackageSet* packages = nullptr;
        editor::TransactionHistory* assetHistory = nullptr;
    };

    // 에셋 패키지가 바뀌었다. 식생 타입이 아닌 것도 받는다.
    void Note(Span<const AssetId> packages, editor::PackagesChangeCause cause) noexcept;

    // 모아 둔 것을 처리한다. 누가 Transaction을 열고 있으면 다음에 다시 한다. 하지 못한 것은
    // Warning을 남기고 버린다.
    void Run(const Editors& editors) noexcept;

    bool HasWork() const noexcept {
        return !edited_.IsEmpty();
    }

private:
    void Update(const Editors& editors, const AssetId& type) noexcept;

    Array<AssetId> edited_{FoliageAllocator()};
    // Run이 메시를 적은 에셋이다. 그 변경의 알림은 사용자가 고친 것이 아니다.
    Array<AssetId> settled_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
