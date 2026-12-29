#include <Base/Compiler.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortIssue.h>
#include <Plume/PlumePortIssueContext.h>
#include <Plume/PlumePortIssueKindDesc.h>
#include <Plume/PlumePortRuntime.h>
#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>
#include <PlumeTestFixtures/PlumeFixtureIssuePort.generated.h>
#include <PlumeTestFixtures/PlumeFixtureIssuePort.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>

// 포트 문제 수집 시험 포트다(Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md
// 9.23.7절).
namespace rocks {

namespace {

// 같은 모듈의 다른 파일과 unity 빌드에서 이름이 겹치지 않게 묶는다.
namespace plume_fixture_issue_port {

// 결합할 함수가 없는 실행 객체다.
class IssueRuntime final : public PlumePortRuntime {
public:
    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override {
        (void)info;
        (void)data;
        return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
    }
};

#if ROCKS_WITH_EDITOR_DATA

Result<void> Add(Array<PlumePortIssue>& out, uint32 kind, StringView detail) noexcept {
    auto added = out.TryEmplaceBack(out.GetAllocator());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    added.Value()->kind = kind;
    return added.Value()->detail.TryAssign(detail);
}

Result<void> Collect(const PlumePortIssueContext& context, Array<PlumePortIssue>& out) noexcept {
    int32 kind = -1;
    bool unknown = false;
    bool fail = false;
    {
        auto borrowed =
            context.registry.Resolve<PlumeFixtureIssuePort>(context.access, context.port);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto read = borrowed.Value().Get();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        kind = read.Value()->reportKind;
        unknown = read.Value()->reportUnknown;
        fail = read.Value()->failCollect;
    }

    const StringView detail = context.source == PlumePortIssueNoSource ? "none" : "source";
    if (kind >= 0) {
        if (auto added = Add(out, static_cast<uint32>(kind), detail); !added) {
            return added;
        }
    }

    if (unknown) {
        if (auto added = Add(out, PlumeFixtureIssueUnknownKind, detail); !added) {
            return added;
        }
    }

    return fail ? Result<void>::Failure(ErrorCode::Busy) : Result<void>::Success();
}

Result<void> Fix(const PlumePortIssueContext& context, const PlumePortIssue&) noexcept {
    auto borrowed =
        context.registry.ResolveForWrite<PlumeFixtureIssuePort>(context.access, context.port);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto write = borrowed.Value().Get();
    if (!write) {
        return Result<void>::Failure(write.Error());
    }

    ++write.Value()->fixCount;
    return Result<void>::Success();
}

constexpr PlumePortIssueFixFunction FixFunction = &Fix;
constexpr PlumePortIssueFunction CollectFunction = &Collect;

#else

constexpr PlumePortIssueFixFunction FixFunction = nullptr;
constexpr PlumePortIssueFunction CollectFunction = nullptr;

#endif

constexpr PlumePortIssueKindDesc Kinds[] = {
    {0,
     PlumePortIssueSeverity::Error,
     {"Plume.FixtureIssuePort.ErrorSummary", "Fixture error {0}"},
     {"Plume.FixtureIssuePort.Error", "Fixture error message {0}"},
     FixFunction},
    {1,
     PlumePortIssueSeverity::Warning,
     {"Plume.FixtureIssuePort.WarningSummary", "Fixture warning"},
     {"Plume.FixtureIssuePort.Warning", "Fixture warning message"},
     nullptr},
    {2,
     PlumePortIssueSeverity::Info,
     {"Plume.FixtureIssuePort.InfoSummary", "Fixture info"},
     {"Plume.FixtureIssuePort.Info", "Fixture info message"},
     nullptr},
};

} // namespace plume_fixture_issue_port

} // namespace

bool PlumeFixtureIssuePort::Equals(const PlumeDataPort& other) const noexcept {
    const auto& issue = static_cast<const PlumeFixtureIssuePort&>(other);
    return issue.reportKind == reportKind && issue.reportUnknown == reportUnknown &&
           issue.failCollect == failCollect && issue.fixCount == fixCount;
}

Result<void> PlumeFixtureIssuePort::CopyToInternal(const PlumePortCopyTarget& target,
                                                   PlumeDataPort& destination) const noexcept {
    (void)target;
    auto& issue = static_cast<PlumeFixtureIssuePort&>(destination);
    issue.reportKind = reportKind;
    issue.reportUnknown = reportUnknown;
    issue.failCollect = failCollect;
    issue.fixCount = fixCount;
    return Result<void>::Success();
}

Result<UniquePtr<PlumePortRuntime>>
PlumeFixtureIssuePort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    auto made = UniquePtr<plume_fixture_issue_port::IssueRuntime>::TryMake(
        plume_compiler_test::TestAllocator());
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

const PlumePortClassDesc& PlumeFixtureIssuePortDesc() noexcept {
#if ROCKS_WITH_EDITOR_DATA
    static const PlumePortClassDesc desc{.objectType = TypeIdOf<PlumeFixtureIssuePort>(),
                                         .memberPinName = "Issue",
                                         .functions = Span<const PlumePortFunction>(),
                                         .targets = PlumePortTargets::Cpu,
                                         .upgrade = nullptr,
                                         .instanceDataSize = 0,
                                         .runtime = PlumePortRuntimeFlags::None,
                                         .classFlags = PlumePortClassFlags::None,
                                         .issueKinds = plume_fixture_issue_port::Kinds,
                                         .collectIssues =
                                             plume_fixture_issue_port::CollectFunction};
#else
    static const PlumePortClassDesc desc{.objectType = TypeIdOf<PlumeFixtureIssuePort>(),
                                         .memberPinName = "Issue",
                                         .functions = Span<const PlumePortFunction>(),
                                         .targets = PlumePortTargets::Cpu,
                                         .upgrade = nullptr,
                                         .instanceDataSize = 0,
                                         .runtime = PlumePortRuntimeFlags::None,
                                         .classFlags = PlumePortClassFlags::None,
                                         .issueKinds = {},
                                         .collectIssues = nullptr};
#endif
    return desc;
}

} // namespace rocks
