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

} // namespace rocks

namespace rocks::editor {

class AssetEditorWindow;
class ClothPaintMesh;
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
    // 천 LOD의 시뮬레이션 메시와 마스크 값을 out에 옮긴다(칠하기 — 14.8절). 오류: Set 전 NotReady,
    // 번호 밖이거나 값 수가 정점 수와 다름 InvalidArgument, 메시 빌리기·할당의 오류. 실패하면 out은
    // 그대로다.
    Result<void> ReadPaintMesh(uint32 cloth, uint32 lod, uint32 mask,
                               ClothPaintMesh& out) const noexcept;
    // 메시 LOD에서 천에 묶인 섹션 번호를 out 뒤에 더한다(칠하는 동안 숨길 섹션 — 14.7절 7). 오류:
    // Set 전 NotReady, 메시 빌리기·할당의 오류. LOD가 없거나 묶인 섹션이 없으면 더하지 않는다.
    Result<void> AppendBoundSections(uint32 cloth, uint32 meshLod,
                                     Array<uint32>& out) const noexcept;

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
    // 마스크의 모든 정점을 이웃 평균 쪽으로 strength(0–1)만큼 한 번 옮긴다(14.6절 6).
    bool SmoothMask(uint32 cloth, uint32 lod, uint32 mask, float strength) noexcept;
    // 마스크 값을 통째로 바꾼다(칠하기 한 획과 Gradient — 14.8절). title은 실행 취소의 이름이고
    // 돌아올 때까지만 읽는다. values 길이가 시뮬레이션 정점 수와 다르면 실패다.
    bool SetMaskValues(uint32 cloth, uint32 lod, uint32 mask, StringView title,
                       Span<const float> values) noexcept;
    // 문서에 쓰기 전에 그만둔 편집(할당 실패로 버린 획)을 같은 글로 알린다. 로그는 부른 쪽이
    // 남긴다.
    void NotifyFailed() noexcept;
    bool SetDeformer(uint32 cloth, uint32 lod, const ClothSnapshot::Deformer& deformer) noexcept;

private:
    using ClothChange = Delegate<Result<bool>(SkeletalMesh&, const ClothEditContext&)>;

    // change를 EditFields 한 번으로 부르고 실패를 알린다. bindings면 LOD의 천 묶음도 고친다.
    bool Edit(StringView title, bool bindings, const ClothChange& change) noexcept;

    Allocator& allocator_;
    MeshEditTarget target_;
    EditDocument* document_ = nullptr;
    AssetEditorWindow* window_ = nullptr;
};

} // namespace rocks::editor
