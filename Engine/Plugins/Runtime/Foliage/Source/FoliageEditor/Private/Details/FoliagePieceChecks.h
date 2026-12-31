#pragma once

#include "../Types/FoliageScriptProgram.h"
#include "FoliagePieceRow.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;
class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// 세부 정보에 보이는 액터 타입의 메시가 클래스의 지금 메시와 다른지를 적어 둔다(Docs/Design/Foliage
// 11.12절 FL3a7b). 보려면 World에 Actor를 만들어야 하므로 줄을 짓는 도중이 아니라 다음 프레임에
// 본다. 보는 때는 줄이 처음 보일 때, 그 타입을 고쳤을 때, 스크립트를 다시 읽었을 때다. 결과나
// 에셋에 적힌 메시의 수가 달라지면 줄을 다시 짓게 한다.
//
// 사용 예:
//   ROCKS_RETURN_IF_ERROR(checks.Follow(row));   // 줄을 지을 때
//   const bool isStale = checks.IsStale(type);
//   checks.Note(packages);                       // 에셋이 바뀌었을 때
//   checks.Run({.world = world, ...});           // 프레임마다
//
// 스레드: 게임 스레드 전용이다.
class FoliagePieceChecks {
public:
    struct Editors {
        World& world;
        // 하나라도 null이면 다음에 본다.
        EditorPackageSet* packages = nullptr;
        const editor::TransactionHistory* assetHistory = nullptr;
        // 앞의 Run과 다르면 모두 다시 본다.
        FoliageScriptProgram scripts{};
    };

    // row가 살아 있는 동안 그 타입들을 본다. 이미 보고 있던 타입의 결과는 그대로다. 오류: 할당
    // 실패.
    Result<void> Follow(const SharedPtr<FoliagePieceRow>& row) noexcept;
    // 아직 보지 않았거나 볼 수 없었으면 거짓이다.
    bool IsStale(const AssetId& type) const noexcept;

    // 에셋 패키지가 바뀌었다. 비면 무엇이 바뀌었는지 모르는 것이다.
    void Note(Span<const AssetId> packages) noexcept;
    // 레벨을 열었거나 닫았다. 앞의 결과를 버린다.
    void Reset() noexcept;
    void Run(const Editors& editors) noexcept;
    // 줄에서 서비스를 뗀다. 모듈이 내려갈 때 부른다.
    void Release() noexcept;

private:
    struct Check {
        AssetId type;
        bool isStale = false;
        bool needsCheck = true;
        // 마지막으로 보았을 때 에셋에 적힌 메시의 수다. 본 적이 없으면 비어 있다.
        Optional<usize> pieceCount{};
    };

    // 사라진 줄과, 보는 줄이 없는 타입을 뺀다.
    void DropUnused() noexcept;
    // checks_의 index번째를 본다.
    void CheckOne(const Editors& editors, usize index) noexcept;
    // type이 비면 모든 줄이다. 줄이 그 자리에서 다시 지어져 Follow가 불릴 수 있다.
    void RefreshRows(AssetId type = {}) noexcept;

    Array<WeakPtr<FoliagePieceRow>> rows_{FoliageAllocator()};
    Array<Check> checks_{FoliageAllocator()};
    FoliageScriptProgram program_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
