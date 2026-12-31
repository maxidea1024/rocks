#pragma once

#include "FoliageEditorTypeSource.h"
#include "FoliageEditorWorld.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/WorldEditing/EditorWorldServiceToken.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/AssetId.h>

namespace rocks {

namespace editor {

class EditorWorldServices;

} // namespace editor

// 편집 World마다 식생 편집의 상태를 갖는 서비스다(Docs/Design/Foliage 11.4절). 모드가 아니라 여기에
// 두는 까닭은, 모드를 끈 뒤에도 되돌리기가 고른 것을 바꾸기 때문이다. 저장하지 않은 타입의 편집도
// 여기서 화면에 보인다(11.10절).
//
// 사용 예(모듈 Startup과 Shutdown):
//   auto token = service.Register(shell->WorldServices(), context.Lease());
//   ...
//   token.Value().Reset(); // 열린 World를 뗀다. 서비스보다 먼저 놓는다.
//
// 수명: 토큰을 이 객체보다 먼저 놓는다. 스레드: 게임 스레드 전용이다.
class FoliageEditorWorldService {
public:
    // 서비스 목록에 등록하는 이름이다(로그용).
    static constexpr StringView ServiceName = "FoliageEditor";

    FoliageEditorWorldService() noexcept = default;
    FoliageEditorWorldService(const FoliageEditorWorldService&) = delete;
    FoliageEditorWorldService& operator=(const FoliageEditorWorldService&) = delete;

    // services에 등록한다. 한 번만 부른다. 열린 편집 World가 있으면 그 자리에서 붙는다. 오류:
    // EditorWorldServices::Add의 오류, Open의 오류.
    Result<editor::EditorWorldServiceToken> Register(editor::EditorWorldServices& services,
                                                     ModuleLease lease) noexcept;

    // world를 열었다. 서비스 목록이 부른다. 오류: 이미 열림 InvalidArgument, 할당 실패.
    Result<void> Open(World& world, editor::TransactionHistory& history) noexcept;

    // world를 닫는다. 모르는 World면 아무것도 하지 않는다.
    void Close(const World& world) noexcept;

    // world의 상태다. 없으면 null이다. 포인터는 다음 Open이나 Close까지 유효하다.
    const FoliageEditorWorld* Find(const World& world) const noexcept;

private:
    static Result<void> Started(void* context, World& world,
                                editor::TransactionHistory& history) noexcept;
    static void Ended(void* context, World& world) noexcept;
    static void PackagesChanged(void* context, World& world, Span<const AssetId> packages) noexcept;

    // Register가 만든다.
    Optional<FoliageEditorTypeSource> typeSource_;
    Array<FoliageEditorWorld> worlds_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
