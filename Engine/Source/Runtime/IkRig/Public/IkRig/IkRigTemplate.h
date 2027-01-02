#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <IkRig/IkRigChain.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/IkRigIssue.h>
#include <IkRig/IkRigIssueReport.h>
#include <IkRig/IkSolver.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// rig의 불변 실행 사본이다(Docs/Design/IkRig 5.1절). 에셋마다 하나를 만들어 여러 메시가 함께
// 쓴다. 에셋이 사라져도 남는다.
//
// 스레드: 불변이라 어느 스레드에서도 읽는다.
class ROCKS_IKRIG_API IkRigTemplate {
public:
    struct Solver {
        // 에셋의 솔버 목록에서의 번호다. 끄거나 뺀 솔버가 있으면 이 목록의 번호와 다르다.
        uint32 index = 0;
        // 메시에 연결하지 않은 솔버다. CloneUnbound로 복사해 쓴다.
        UniquePtr<const IkSolver> solver;
    };

    explicit IkRigTemplate(Allocator& allocator) noexcept
        : assetName_(allocator), goals_(allocator), solvers_(allocator), excludedBones_(allocator),
          chains_(allocator) {
    }

    // 에셋 없이 만든다. 실행 중에 만든 뼈대에 쓴다. 솔버는 연결하지 않은 것이고 비어 있지 않아야
    // 한다. 이름은 비어 있다. 오류: 목표의 이름이나 본이 없거나 이름이 겹치면 InvalidArgument.
    // OutOfMemory.
    //
    //   Array<IkRigTemplate::Solver> solvers(allocator);
    //   (void)solvers.TryPushBack({0, Move(solver)});
    //   auto rig = IkRigTemplate::Make(goals, Move(solvers), allocator);
    static Result<SharedPtr<const IkRigTemplate>>
    Make(Span<const IkRigGoal> goals, Array<Solver> solvers, Allocator& allocator) noexcept;

    IkRigTemplate(const IkRigTemplate&) = delete;
    IkRigTemplate& operator=(const IkRigTemplate&) = delete;

    // 로그에 적을 이름이다. 패키지의 대표 에셋은 이름이 없으므로 에셋 id다.
    StringView AssetName() const noexcept {
        return assetName_.View();
    }

    // 이름과 본이 있고 이름이 서로 다른 목표다.
    Span<const IkRigGoal> Goals() const noexcept {
        return goals_.View();
    }

    // Goals의 번호다. 없거나 빈 이름이면 −1이다.
    int32 FindGoal(Name name) const noexcept;

    Span<const Solver> Solvers() const noexcept {
        return solvers_.View();
    }

    Span<const Name> ExcludedBones() const noexcept {
        return excludedBones_.View();
    }

    // 이름과 두 본이 있고 이름이 서로 다른 사슬이다. 포즈 리타깃이 쓴다. Make로 만들면 비어 있다.
    Span<const IkRigChain> Chains() const noexcept {
        return chains_.View();
    }

    // 적지 않았으면 빈 이름이다.
    Name PelvisBone() const noexcept {
        return pelvisBone_;
    }

    Name RootBone() const noexcept {
        return rootBone_;
    }

private:
    friend class IkRigTemplateBuilder;

    String assetName_;
    Array<IkRigGoal> goals_;
    Array<Solver> solvers_;
    Array<Name> excludedBones_;
    Array<IkRigChain> chains_;
    Name pelvisBone_;
    Name rootBone_;
};

// rig의 잘못을 모두 찾아 out 끝에 더한다. 본이 메시에 있는지는 보지 않는다(BindIkRig가 본다).
// 꺼진 솔버의 칸은 검사하지 않는다. 오류: rig가 IkRig가 아니거나 읽지 못함, OutOfMemory.
//
//   Array<IkRigIssue> issues(allocator);
//   if (auto checked = ValidateIkRig(assets, access, rig, issues); !checked) { ... }
//   for (const IkRigIssue& issue : issues) { Show(DescribeIkRigIssue(issue.kind)); }
ROCKS_IKRIG_API Result<void> ValidateIkRig(ObjectRegistry& assets,
                                           const ObjectAccessContext& access, ObjectHandle rig,
                                           Array<IkRigIssue>& out) noexcept;

// rig의 실행 사본을 만든다. ValidateIkRig가 찾은 잘못은 report대로 알리고, 쓸 수 없는 목표와
// 솔버만 뺀다. 설정이 덜 된 솔버는 남고, 메시에 연결할 때 쉰다. 오류: ValidateIkRig와 같다.
//
//   auto made = BuildIkRigTemplate(assets, access, rig, allocator);
//   if (!made) { return made.Error(); }
//   auto binding = BindIkRig(made.Value(), hierarchy, allocator); // 메시마다
ROCKS_IKRIG_API Result<SharedPtr<const IkRigTemplate>>
BuildIkRigTemplate(ObjectRegistry& assets, const ObjectAccessContext& access, ObjectHandle rig,
                   Allocator& allocator,
                   IkRigIssueReport report = IkRigIssueReport::Log) noexcept;

} // namespace rocks
