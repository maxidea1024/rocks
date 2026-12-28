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
#include <MeshTools/Clothing/ClothColorChannel.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class NamePool;
struct SkeletalMeshBakePoses;
struct ClothEditContext;
class TextLiteral;
struct MeshDiagnostic;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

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
//   editing.Set(*document, *commands, mesh, window, &packages);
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
        // 마스크를 앞 천 LOD에서 옮겨 온다. LOD 0을 바꿀 때는 바꾸기 전 LOD 0이다.
        bool remapMasks = false;
        bool removeFromMesh = false;
    };

    // 문서·편집 명령·창·패키지·설정은 Reset까지 빌린다. window가 null이면 알림을 띄우지 않는다.
    // packages는 섹션에서 천을 만들 때 LOD의 굽는 pose 클립을 여는 곳이다. null이면 pose를 굽는
    // LOD에서는 만들지 못한다. settings는 정점 예산(ClothEditSettings)을 읽는 곳이고, null이면
    // 예산을 보지 않는다.
    void Set(EditDocument& document, EditCommands& commands, ObjectHandle mesh,
             AssetEditorWindow* window, EditorPackageSet* packages = nullptr,
             const config::ConfigContext* settings = nullptr) noexcept;
    void Reset() noexcept;

    // 문서를 고칠 수 있는지다(Set 전이거나 읽기 전용이면 거짓).
    bool CanEdit() const noexcept;
    // 고치는 에셋이다(Set 전이면 빈 id).
    AssetId Asset() const noexcept;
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

    // 섹션에서 천·천 LOD를 만들고 그 번호를 준다(MeshTools CreateClothFromSection·
    // CreateClothLodFromSection). 섹션을 묶지는 않는다. 실패면 빈 값이다. 정점 수가 프로젝트
    // 예산을 넘으면 만들고 나서 알린다.
    Optional<uint32> CreateCloth(const NewCloth& settings) noexcept;
    Optional<uint32> CreateClothLod(const NewClothLod& settings) noexcept;
    // 다른 스킨 메시의 천을 모두 끝에 더하고 그 수를 준다(MeshTools CopyClothFrom — 15.4절).
    // source는 문서와 같은 Registry의 객체다. 원본에 천이 없으면 기록하지 않고 알린 뒤 0을 준다.
    // 실패(source가 이 메시이거나 스킨 메시가 아님 포함)면 빈 값이다.
    Optional<uint32> CopyClothFrom(ObjectHandle source) noexcept;

    // 아래는 모두 성공했는지를 준다(값이 그대로여서 기록하지 않은 것도 성공).
    bool DeleteCloth(uint32 cloth) noexcept;
    // 앞뒤 공백을 자르고 다른 천과 겹치면 번호를 붙인다(실제 이름은 다시 읽는다).
    bool RenameCloth(uint32 cloth, StringView name) noexcept;
    bool DeleteLastLod(uint32 cloth) noexcept;
    // LOD 0의 마스크를 아래 LOD에 차례로 옮긴다(15.2절 4). 아래 LOD의 마스크는 모두 바뀐다. LOD가
    // 하나뿐이면 실패다.
    bool RebuildMasks(uint32 cloth) noexcept;
    // 새 마스크의 번호다. 실패면 빈 값이다.
    Optional<uint32> AddMask(uint32 cloth, uint32 lod) noexcept;
    bool DeleteMask(uint32 cloth, uint32 lod, uint32 mask) noexcept;
    bool RenameMask(uint32 cloth, uint32 lod, uint32 mask, StringView name) noexcept;
    // None이면 마스크도 꺼진다.
    bool SetMaskTarget(uint32 cloth, uint32 lod, uint32 mask, ClothWeightTarget target) noexcept;
    // 켜면 같은 천 LOD에서 대상이 같은 다른 마스크가 꺼진다.
    bool SetMaskEnabled(uint32 cloth, uint32 lod, uint32 mask, bool enabled) noexcept;
    bool CopyMask(uint32 cloth, uint32 lod, uint32 from, uint32 to) noexcept;
    // 시뮬레이션 정점 색의 channel에 scale을 곱해 마스크 값으로 쓴다(15.3절). 색이 없으면 실패다.
    bool CopyMaskFromVertexColor(uint32 cloth, uint32 lod, uint32 mask, ClothColorChannel channel,
                                 float scale) noexcept;
    // 마스크의 모든 정점을 이웃 평균 쪽으로 strength(0–1)만큼 한 번 옮긴다(14.6절 6).
    bool SmoothMask(uint32 cloth, uint32 lod, uint32 mask, float strength) noexcept;
    // 마스크 값을 통째로 바꾼다(칠하기 한 획과 Gradient — 14.8절). title은 실행 취소의 이름이고
    // 돌아올 때까지만 읽는다. values 길이가 시뮬레이션 정점 수와 다르면 실패다.
    bool SetMaskValues(uint32 cloth, uint32 lod, uint32 mask, StringView title,
                       Span<const float> values) noexcept;
    // 문서에 쓰기 전에 그만둔 편집(할당 실패로 버린 획)을 같은 글로 알린다. 로그는 부른 쪽이
    // 남긴다.
    void NotifyFailed() noexcept;
    // 다른 메시를 열지 못해 천 복사를 그만두었음을 알린다. 로그는 부른 쪽이 남긴다.
    void NotifyCopyFailed() noexcept;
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
    // 원본 LOD lod와 그것이 줄이는 앞 LOD들이 굽는 pose를 읽었는지다. 읽으려고 연 클립 패키지는
    // 다시 닫는다. 읽지 못한 까닭은 로그에 남긴다.
    bool ReadBakePoses(uint32 lod, SkeletalMeshBakePoses& out) noexcept;
    // 원본을 읽을 패키지를 빌린 채 make를 부르고 그 번호를 준다. 실패 까닭은 로그에 남긴다.
    Optional<uint32> CreateFromSection(StringView title, uint32 lod, uint32 section,
                                       const ClothMake& make) noexcept;

    // 프로젝트의 천 LOD 정점 예산이다(0이면 끔).
    int32 VertexBudget() const noexcept;
    // 예산을 넘었다는 경고를 로그와 알림으로 옮긴다.
    void ReportBudget(Span<const MeshDiagnostic> warnings) noexcept;

    Allocator& allocator_;
    MeshEditTarget target_;
    EditDocument* document_ = nullptr;
    AssetEditorWindow* window_ = nullptr;
    EditorPackageSet* packages_ = nullptr;
    const config::ConfigContext* settings_ = nullptr;
};

} // namespace rocks::editor
