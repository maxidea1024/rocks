#pragma once

#include "../MeshEditTarget.h"
#include "ClothSnapshot.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NamePool;
struct ClothEditContext;
class TextLiteral;
struct MeshDiagnostic;

} // namespace rocks

namespace rocks::editor {

class AssetEditorWindow;
class EditCommands;
class EditDocument;

// Clothing 탭의 천 편집 명령이다(Docs/Design/MeshEditor 12.2절 MXD27, 3장 MXC3 — UE
// SClothAssetSelector의 동작). 명령마다 EditFields 한 번이라 실행 취소도 하나다. 데이터 함수
// (MeshTools ClothingEditing)는 그 쓰기 안에서 부른다. 값이 그대로면 기록하지 않는다. 실패하면
// 메시는 그대로이고 Warning 로그와 알림을 낸다. 소유 스레드 전용이다.
//
// 번호는 지금 메시의 것이다. 범위를 벗어난 번호는 실패다.
//
// 사용 예:
//   ClothEditing editing(allocator);
//   editing.Set(*document, *commands, mesh, window);
//   if (const Optional<uint32> mask = editing.AddMask(cloth, lod)) { state.SelectMask(*mask); }
class ClothEditing final {
public:
    explicit ClothEditing(Allocator& allocator) noexcept;

    ClothEditing(const ClothEditing&) = delete;
    ClothEditing& operator=(const ClothEditing&) = delete;

    // 섹션에서 만들 새 천이다(UE FSkeletalMeshClothBuildParams의 새 천 칸). lod는 메시의 원본 LOD
    // 번호다. name은 부르는 동안 살아 있어야 한다.
    struct NewCloth {
        uint32 lod = 0;
        uint32 section = 0;
        StringView name{};
        bool removeFromMesh = false;
        ObjectHandle physicsAsset{};
    };

    // 섹션에서 만들 천 LOD다. clothLod가 천의 LOD 수와 같으면 끝에 더하고, 작으면 그 LOD를 바꾼다.
    struct NewClothLod {
        uint32 lod = 0;
        uint32 section = 0;
        uint32 cloth = 0;
        uint32 clothLod = 0;
        bool removeFromMesh = false;
    };

    // 문서·편집 명령·창은 Reset까지 빌린다. window가 null이면 알림을 띄우지 않는다.
    void Set(EditDocument& document, EditCommands& commands, ObjectHandle mesh,
             AssetEditorWindow* window) noexcept;
    void Reset() noexcept;

    // 문서를 고칠 수 있는지다(Set 전이거나 읽기 전용이면 거짓).
    bool CanEdit() const noexcept;
    // 메시 이름의 pool이다(Set 전이면 null).
    NamePool* Names() const noexcept;
    // 메시의 천을 out에 옮긴다. 오류: Set 전 NotReady, 메시 빌리기·할당의 오류.
    Result<void> Read(ClothSnapshot& out) const noexcept;

    // 섹션에서 천·천 LOD를 만들고 그 번호를 준다(MeshTools CreateClothFromSection·
    // CreateClothLodFromSection). 섹션을 묶지는 않는다. 실패면 빈 값이다.
    Optional<uint32> CreateCloth(const NewCloth& settings) noexcept;
    Optional<uint32> CreateClothLod(const NewClothLod& settings) noexcept;

    // 아래는 모두 성공했는지를 준다(값이 그대로여서 기록하지 않은 것도 성공).
    bool DeleteCloth(uint32 cloth) noexcept;
    // 앞뒤 공백을 자르고 다른 천과 겹치면 번호를 붙인다(실제 이름은 다시 읽는다).
    bool RenameCloth(uint32 cloth, StringView name) noexcept;
    bool DeleteLastLod(uint32 cloth) noexcept;
    // 새 마스크의 번호다. 실패면 빈 값이다.
    Optional<uint32> AddMask(uint32 cloth, uint32 lod) noexcept;
    bool DeleteMask(uint32 cloth, uint32 lod, uint32 mask) noexcept;
    bool RenameMask(uint32 cloth, uint32 lod, uint32 mask, StringView name) noexcept;
    // None이면 마스크도 꺼진다.
    bool SetMaskTarget(uint32 cloth, uint32 lod, uint32 mask, ClothWeightTarget target) noexcept;
    // 켜면 같은 천 LOD에서 대상이 같은 다른 마스크가 꺼진다.
    bool SetMaskEnabled(uint32 cloth, uint32 lod, uint32 mask, bool enabled) noexcept;
    bool CopyMask(uint32 cloth, uint32 lod, uint32 from, uint32 to) noexcept;
    bool SetDeformer(uint32 cloth, uint32 lod, const ClothSnapshot::Deformer& deformer) noexcept;

private:
    using ClothChange = Delegate<Result<bool>(SkeletalMesh&, const ClothEditContext&)>;
    using ClothMake =
        Delegate<Result<uint32>(SkeletalMesh&, const ClothEditContext&, MeshDiagnostic*)>;

    // change를 EditFields 한 번으로 부르고 실패를 알린다. bindings면 LOD의 천 묶음도 고친다.
    bool Edit(StringView title, bool bindings, const ClothChange& change) noexcept;
    // 고치는 필드가 fields이고 실패하면 failed를 알리는 Edit다.
    bool EditWith(StringView title, Span<const StringView> fields, const TextLiteral& failed,
                  const ClothChange& change) noexcept;
    // 원본을 읽을 패키지를 빌린 채 make를 부르고 그 번호를 준다. 실패 까닭은 로그에 남긴다.
    Optional<uint32> CreateFromSection(StringView title, uint32 lod, uint32 section,
                                       const ClothMake& make) noexcept;

    Allocator& allocator_;
    MeshEditTarget target_;
    EditDocument* document_ = nullptr;
    AssetEditorWindow* window_ = nullptr;
};

} // namespace rocks::editor
