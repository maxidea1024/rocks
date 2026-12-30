#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 메시 목록 풀이 경고를 객체마다 한 번만 내려고 본 객체를 모은다(Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.6절). 주인은 PU7e가 실행 데이터마다 게임 스레드에 두는 렌더러
// 상태다. 인스턴스마다 풀어도 같은 자산 경고는 한 번이다.
//
// 사용 예:
//   PlumeMeshWarnedSet warned(allocator);
//   input.warned = &warned;
//
// 수명: 목록은 allocator에서 빌린다. 스레드: 풀이를 부르는 스레드에서만 쓴다.
class ROCKS_PLUME_API PlumeMeshWarnedSet {
public:
    explicit PlumeMeshWarnedSet(Allocator& allocator) noexcept;

    // 찾지 못한 메시 handle을 처음 보면 참이다(기록한다). 오류: OutOfMemory(기록하지 않음).
    Result<bool> FirstMesh(ObjectHandle mesh) noexcept;

    // 머티리얼이 아닌 User 덮어쓰기 객체를 처음 보면 참이다. 오류: OutOfMemory.
    Result<bool> FirstNonMaterial(ObjectHandle object) noexcept;

private:
    static Result<bool> Insert(Array<ObjectHandle>& list, ObjectHandle handle) noexcept;

    Array<ObjectHandle> meshes_;
    Array<ObjectHandle> nonMaterials_;
};

} // namespace rocks
