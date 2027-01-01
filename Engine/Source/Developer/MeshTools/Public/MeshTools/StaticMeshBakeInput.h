#pragma once

#include <AssetRuntime/BulkData.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks {

class NamePool;
class StaticMesh;
class StaticMeshBakeDisplacement;
struct StaticMeshLodAdjustment;

namespace mesh_cook {

struct StaticMeshBakeInputData;

} // namespace mesh_cook

// 정적 메시의 굽기 LOD를 빌드할 때 메시에서 읽는 값의 사본이다(Docs/Design/Ignis 14.20.9절). 메시와
// 패키지를 가리키지 않으므로, 메시를 닫은 뒤에 다른 스레드에서 빌드할 수 있다. 원본의 byte는 넣지
// 않는다. 빌드가 ListBulks의 bulk를 PackageBulkSource로 읽는다.
//
// 예:
//   StaticMeshBakeInput input(allocator);
//   auto read = ReadStaticMeshBakeInput(mesh, names, adjustment, input);   // 메시를 연 스레드
//   ...
//   auto built = BuildStaticMeshBakeLods(input, bulk, names, lods);        // 아무 스레드
class ROCKS_MESHTOOLS_API StaticMeshBakeInput final {
public:
    explicit StaticMeshBakeInput(Allocator& allocator) noexcept;
    ~StaticMeshBakeInput();
    StaticMeshBakeInput(StaticMeshBakeInput&& other) noexcept;
    StaticMeshBakeInput& operator=(StaticMeshBakeInput&& other) noexcept;
    StaticMeshBakeInput(const StaticMeshBakeInput&) = delete;
    StaticMeshBakeInput& operator=(const StaticMeshBakeInput&) = delete;

    // 빌드가 메시의 패키지에서 읽을 원본 bulk를 out 뒤에 더한다. 높이 그림의 원본은
    // StaticMeshBakeDisplacement::ListBulks가 준다. 읽은 적이 없으면 아무것도 더하지 않는다. 오류:
    // 할당 실패.
    Result<void> ListBulks(Array<BulkDataRef>& out) const noexcept;

    // 빌드가 쓴다. 읽은 적이 없으면 null이다.
    const mesh_cook::StaticMeshBakeInputData* Data() const noexcept {
        return data_.Get();
    }

private:
    friend ROCKS_MESHTOOLS_API Result<void>
    ReadStaticMeshBakeInput(const StaticMesh& mesh, NamePool& names,
                            const StaticMeshLodAdjustment& adjustment, StaticMeshBakeInput& out,
                            const StaticMeshBakeDisplacement* displacement) noexcept;

    Allocator* allocator_ = nullptr;
    UniquePtr<mesh_cook::StaticMeshBakeInputData> data_;
};

// 메시에서 굽기 LOD의 입력을 읽는다. LOD의 선택은 쿠킹과 같다(BuildStaticMeshBakeLods).
//
// 인자: names는 mesh를 담은 Registry의 Name pool이다. adjustment는 이 에디터의 대상 프로파일에서
// 찾은 mesh의 LOD 그룹 보정이다(FindStaticMeshLodAdjustment). out은 성공하면 통째로 바뀌고,
// 실패하면 그대로다. displacement는 mesh에서 읽은 높이 그림이다(ReadStaticMeshBakeDisplacement).
// 밀지 않는 메시면 없어도 된다. 오류: 쿠킹 LOD가 없음(원본 LOD가 모두 비었다), 미는 메시인데
// displacement가 없거나 빔 InvalidArgument, 슬롯 이름을 읽지 못함, 할당 실패. 스레드: mesh를 읽기만
// 한다. 그 Registry 소유 스레드에서 부른다.
ROCKS_MESHTOOLS_API Result<void>
ReadStaticMeshBakeInput(const StaticMesh& mesh, NamePool& names,
                        const StaticMeshLodAdjustment& adjustment, StaticMeshBakeInput& out,
                        const StaticMeshBakeDisplacement* displacement = nullptr) noexcept;

} // namespace rocks
