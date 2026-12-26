#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <LevelMeshBatching/MeshBatchReport.h>
#include <Object/AssetId.h>
#include <PrefabEditor/EditorLevelWorld.h>

namespace rocks {

class ConstructionContext;
class LevelMeshBatchContents;

namespace mesh_batch {

struct MeshBatchSet;

} // namespace mesh_batch

// 내용을 읽을 원본이다. 포인터는 호출 동안 살아 있어야 한다.
struct LevelMeshBatchSource {
    AssetId sourceLevel;
    // 묶음 Actor가 놓인 레벨이다. 원본이 이 레벨을 담으면 고리로 실패한다. 아직 저장하지 않은
    // 레벨이면 null id다(검사하지 않는다).
    AssetId containingLevel;
    // 패키지 집합이 쓰는 타입 표와 이름 표다.
    TypeRegistry* types = nullptr;
    NamePool* names = nullptr;
    // 설정 문맥이다(null이어도 된다).
    config::ConfigContext* settings = nullptr;
    // 읽기에 쓸 임시 World의 실행 문맥이다. 살아 있는 다른 World와 겹치지 않아야 한다.
    ContextId context;
};

// 원본을 읽어 같은 것끼리 나눈 내용이다. 원하는 World에 묶음 컴포넌트를 만들 때 쓴다(편집기의
// 제자리 다시 묶기). prefab으로 저장할 때는 SaveLevelMeshBatch를 부른다.
//
// 사용 예:
//   LevelMeshBatchContents contents(allocator);
//   if (auto read = ReadLevelMeshBatch(allocator, set, source, contents, report, &failure); read) {
//       for (usize index = 0; index < contents.Count(); ++index) {
//           // contents.Name(index)로 InstancedStaticMeshComponent를 만들며 Stage를 부르고,
//           // root에 붙인 뒤 Fill을 부른다.
//       }
//   }
class ROCKS_LEVELMESHBATCHING_API LevelMeshBatchContents final {
public:
    explicit LevelMeshBatchContents(Allocator& allocator) noexcept;
    ~LevelMeshBatchContents() noexcept;
    LevelMeshBatchContents(const LevelMeshBatchContents&) = delete;
    LevelMeshBatchContents& operator=(const LevelMeshBatchContents&) = delete;

    // 묶음 컴포넌트의 수다(읽기 전에는 0).
    usize Count() const noexcept;
    // 내용에서 나온 값이다(LevelMeshBatchActor::batchKey). 읽기 전에는 영 Guid다.
    Guid Key() const noexcept;
    // index번째 컴포넌트의 이름이다. index는 Count()보다 작아야 한다(Stage와 Fill도 같다).
    StringView Name(usize index) const noexcept;

    // 공개 전 InstancedStaticMeshComponent에 메시, 재질, 충돌 같은 값을 쓴다. 자리와 인스턴스는
    // 쓰지 않는다. 오류: 값 쓰기 오류.
    Result<void> Stage(ConstructionContext& context, ObjectHandle staged,
                       usize index) const noexcept;
    // World에 들어간 컴포넌트에 인스턴스를 넣는다. 인스턴스가 없는 컴포넌트여야 한다. 변환은 묶음
    // Actor의 root 기준이다. 오류: 인스턴스 넣기 오류.
    Result<void> Fill(World& world, ObjectHandle component, usize index) const noexcept;

private:
    friend ROCKS_LEVELMESHBATCHING_API Result<void>
    ReadLevelMeshBatch(Allocator& allocator, EditorPackageSet& packages,
                       const LevelMeshBatchSource& source, LevelMeshBatchContents& out,
                       MeshBatchReport& report, AssetDiagnostic* failure) noexcept;

    Allocator& allocator_;
    UniquePtr<mesh_batch::MeshBatchSet> batches_;
};

// 원본 레벨을 임시 World에 열어 out을 채운다. 어떤 World도 바꾸지 않지만 이 일을 하며 연 패키지는
// 열린 채 남는다. 묶지 못한 컴포넌트가 있어도 성공하고, 목록은 report와 Warning 로그에 남는다.
//
// 스레드: 편집기 게임 스레드(EditorPackageSet 소유 스레드) 전용이다.
//
// 오류(Error 로그, out은 빈다): 빈 원본 id나 null 인자 InvalidArgument, 온전히 열리지 않은
// 레벨이나 원본을 잃은 묶음 DependencyFailed, 자기나 containingLevel을 담은 레벨 InvalidArgument,
// 너무 깊은 레벨 CapacityExceeded, 묶을 메시가 없음 InvalidArgument, 레벨 열기 오류, 할당 실패.
ROCKS_LEVELMESHBATCHING_API Result<void>
ReadLevelMeshBatch(Allocator& allocator, EditorPackageSet& packages,
                   const LevelMeshBatchSource& source, LevelMeshBatchContents& out,
                   MeshBatchReport& report, AssetDiagnostic* failure) noexcept;

// 이 도구가 구운 컴포넌트인지다(형이 InstancedStaticMeshComponent이고 이름이 묶음의 것). 다시
// 묶을 때 이것만 지운다. 오류: 이 World의 객체가 아님, 할당 실패.
ROCKS_LEVELMESHBATCHING_API Result<bool>
IsBakedMeshBatchComponent(Allocator& allocator, World& world, ObjectHandle component) noexcept;

} // namespace rocks
