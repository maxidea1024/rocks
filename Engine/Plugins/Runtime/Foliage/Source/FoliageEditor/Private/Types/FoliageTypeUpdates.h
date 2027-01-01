#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <EditorBackend/WorldEditing/PackagesChangeCause.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Actors/FoliageActorTraits.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;
class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// 사용자가 고친 액터 식생 타입을 모아 두었다가, 다음 프레임에 에셋의 메시를 다시 뽑고 놓인 액터를
// 새 값에 맞춘다(Docs/Design/Foliage 11.10절). 레벨이 달라지는 값(FoliageActorTraits)이 바뀐 것만
// 다룬다. 견줄 앞의 값은 패키지가 열린 뒤의 Run이 적어 둔다.
//
// 되돌리기와 다시 실행으로 바뀐 타입, 레벨을 고칠 수 없을 때 고친 타입의 레벨은 고치지 않는다.
// 고치면 되돌리기가 다른 쪽의 기록을 지운다. 그때 어긋난 것은 팔레트가 보인다
// (FoliageToolType::staleActors).
//
// 사용 예(EditorWorldService):
//   updates.Note(packages, {.cause = services.ChangeCause(),
//                           .packages = services.AssetPackages(),
//                           .isLevelEditable = CanEditLevel()});   // packagesChanged
//   updates.Run(editors);                                          // tick
//
// 스레드: World의 게임 스레드 전용이다.
class FoliageTypeUpdates {
public:
    struct Change {
        editor::PackagesChangeCause cause = editor::PackagesChangeCause::Unknown;
        // 바뀐 에셋을 읽는 곳이다. null이면 받지 않는다.
        EditorPackageSet* packages = nullptr;
        // 거짓이면 이 변경으로는 놓인 액터를 고치지 않는다. 나중에 고칠 수 있게 되어도 그렇다.
        bool isLevelEditable = false;
    };

    struct Editors {
        World& world;
        editor::TransactionHistory& levelHistory;
        // 거짓이면 놓인 액터는 두고 에셋만 고친다.
        bool isLevelEditable = false;
        // null이면 아무것도 하지 않고 다음을 기다린다.
        EditorPackageSet* packages = nullptr;
        editor::TransactionHistory* assetHistory = nullptr;
    };

    // 에셋 패키지가 바뀌었다. 식생 타입이 아닌 것도 받는다. 비면 무엇이 바뀌었는지 모르는 것이다.
    void Note(Span<const AssetId> packages, const Change& change) noexcept;

    // 새로 열린 타입의 값을 적어 두고, 모아 둔 것을 처리한다. 누가 Transaction을 열고 있으면 다음에
    // 다시 한다. 하지 못한 것은 Warning을 남기고 버린다.
    void Run(const Editors& editors) noexcept;

    bool HasWork() const noexcept {
        return !edits_.IsEmpty();
    }

private:
    // 놓인 액터를 마지막으로 맞춘 값이다. 되돌리기로 바뀌면 그 값이 된다.
    struct Baseline {
        AssetId type;
        FoliageActorTraits traits;
    };

    struct Edit {
        AssetId type;
        FoliageActorTraits traits;
        bool isLevelEditable = false;
    };

    static Optional<FoliageActorTraits> Read(EditorPackageSet& packages,
                                             const AssetId& type) noexcept;
    void NoteOne(const AssetId& type, const Change& change) noexcept;
    void SetBaseline(const AssetId& type, const FoliageActorTraits& traits) noexcept;
    // 처음 보는 액터 타입의 값을 적고 닫힌 것을 뺀다.
    void Scan(EditorPackageSet& packages) noexcept;
    void Update(const Editors& editors, const Edit& edit) noexcept;

    Array<Baseline> baselines_{FoliageAllocator()};
    Array<Edit> edits_{FoliageAllocator()};
    // 마지막 Scan 때 열린 패키지의 수다.
    usize scannedCount_ = 0;
    bool needsScan_ = true;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
