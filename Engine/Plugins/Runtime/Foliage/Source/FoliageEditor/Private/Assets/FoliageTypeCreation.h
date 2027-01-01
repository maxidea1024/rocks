#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/AssetNameChoice.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks {

namespace editor {

class EditorAssetSession;

} // namespace editor

enum class FoliageTypeKind : uint8 {
    StaticMesh,
    Actor
};

// 에셋 클래스다.
TypeId FoliageTypeClassOf(FoliageTypeKind kind) noexcept;

// 이름을 지을 때 처음 보이는 이름이다.
StringView NewFoliageTypeName(FoliageTypeKind kind) noexcept;

// 메시에서 만든 타입은 메시의 이름 뒤에 이것을 붙인다.
inline constexpr StringView FoliageTypeNameSuffix = "_FoliageType";

struct FoliageTypeCreateArgs {
    // 만들 에셋의 논리 경로다("/Game/Trees/Oak_FoliageType").
    StringView path{};
    FoliageTypeKind kind = FoliageTypeKind::StaticMesh;
    // 정적 메시 타입에 넣을 메시다. 0이면 빈 타입이다.
    AssetId mesh{};
    editor::AssetNameChoice choice = editor::AssetNameChoice::FirstFree;
};

// 식생 타입의 에셋을 만들어 저장한다(Docs/Design/Foliage 11.12절). 팔레트와 Asset Browser가 함께
// 쓴다. 실패하면 Error를 남긴다. 사용자에게 알리는 것은 부르는 쪽의 일이다.
//
// 오류: 메시를 열지 못함, EditorAssetSession::CreateAsset의 오류.
//
// 사용 예:
//   auto made = CreateFoliageType(session, {.path = "/Game/Trees/Oak_FoliageType", .mesh = oak});
Result<AssetId> CreateFoliageType(editor::EditorAssetSession& session,
                                  const FoliageTypeCreateArgs& args) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
