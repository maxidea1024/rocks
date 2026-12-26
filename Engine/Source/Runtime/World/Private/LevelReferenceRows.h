#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <World/LevelExpandedReference.h>
#include <World/SoftEntityId.h>

// weak 참조 자리를 행(LevelExpandedReference·LevelEntityLink)으로 담는 데 쓰는 공용 부분이다:
// 자리가 로드 때 되쓸 수 있는지, 경로 단계의 저장 꼴, 대상의 Entity ID와 이름 사슬.
namespace rocks::level_reference_rows {

// 행이 가리킬 대상의 설명이다.
struct Target {
    explicit Target(Allocator& allocator) noexcept : id(allocator) {
    }

    // 대상을 담은 Actor다.
    ObjectHandle actor;
    // Actor의 저장된 entityGuid와 Actor 아래 이름 사슬이다(World::MakeEntityRef(대상, 같은 Level)과
    // 같은 값).
    SoftEntityId id;
    // 대상에서 Actor까지 EditorOnly 클래스가 있다(쿠킹에 없다).
    bool editorOnly = false;
};

// owner의 path 자리를 읽어 target(weak)이 나오고 로드 때 그 자리에 되쓸 수 있는지다. Map·Set 항목
// 경로(인코더가 삽입 순번 Index로 적는다)는 경로 읽기가 거부하므로 거짓이다. 읽기와 쓰기의 가능
// 조건이 다른 자리도 있으므로 로드 복원 쓰기 검사(PathCheckRestoreWeakReference)도 지나야 한다.
// 할당 실패만 오류다.
Result<bool> ReadsBackWeak(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle owner, Span<const PathStep> path, ObjectHandle target,
                           Allocator& allocator) noexcept;

// target에서 Outer를 올라가 첫 Actor까지 이름을 모은다(Registry만 본다). Actor 없이 끝나거나 Actor
// 아래 경로가 World::MaxEntityRefDepth보다 깊으면 행으로 담을 수 없어 거짓이다. 오류: 객체 접근
// 오류, 할당 실패.
Result<bool> DescribeTarget(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle target, Target& out) noexcept;

// path를 행의 저장 꼴로 out에 더한다(out은 비어 있어야 한다).
Result<void> SavePath(Span<const PathStep> path, Array<LevelExpandedReferenceStep>& out) noexcept;

// 행의 저장 경로를 steps에 풀고 쓴 부분을 돌려준다. 단계가 없거나 너무 많으면 빈 Span이다.
Span<const PathStep> LoadPath(Span<const LevelExpandedReferenceStep> saved,
                              PathStep (&steps)[MaxPropertyPathSteps]) noexcept;

// path의 배열 단계마다 owner의 지금 원소 수를 counts에 더한다(Index 단계 순서). 오류: 그 단계를
// 읽을 수 없음(경로 오류 그대로), 할당 실패.
Result<void> ReadCounts(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle owner, Span<const PathStep> path,
                        Array<uint32>& counts) noexcept;

// owner의 path 자리가 느슨한 참조(FieldFlags::LooseReference)인지다. 자리를 풀지 못하면 거짓이다.
bool IsLoosePath(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle owner,
                 Span<const PathStep> path) noexcept;

} // namespace rocks::level_reference_rows
