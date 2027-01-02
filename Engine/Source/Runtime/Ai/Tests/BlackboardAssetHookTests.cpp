// blackboard 타입 hook 시험이다(Docs/Design/RocksStrata 33.12절 16): 새로 만든 blackboard에는 자기
// Actor key가 들고, 열기와 고치기는 저장된 key를 그대로 둔다.
#include <Ai/AiModule.h>
#include <Ai/Blackboard/BlackboardAssetHooks.h>
#include <Ai/Blackboard/BlackboardData.generated.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

#include "../../AssetRuntime/Tests/AssetTestSupport.h"

namespace rocks::test::blackboard_asset_hook_tests_file {

namespace {

constexpr uint64 BoardPackageId = 0x61;

// 쓰기 알림을 세고 막을 수 있는 sink다. bulk는 쓰지 않는다.
class BoardRebuildSink final : public AssetSourceRebuildSink {
public:
    explicit BoardRebuildSink(AssetSourceRebuildCause cause) noexcept : cause_(cause) {
    }

    Result<Span<const uint8>> ReadBulk(ObjectHandle, const BulkDataRef&) noexcept override {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    Result<BulkDataRef> AddBulk(Array<uint8>&&) noexcept override {
        return Result<BulkDataRef>::Failure(ErrorCode::Unsupported);
    }

    bool HasImportRecord() const noexcept override {
        return false;
    }

    AssetSourceRebuildCause Cause() const noexcept override {
        return cause_;
    }

    ObjectHandle ChangedSource() const noexcept override {
        return ObjectHandle{};
    }

    Result<void> Fail(AssetDiagnosticCode, ErrorCode error, uint64) noexcept override {
        return Result<void>::Failure(error);
    }

    Result<void> Warn(AssetDiagnosticCode, uint64) noexcept override {
        return Result<void>::Success();
    }

    Result<void> BeforeWrite() noexcept override {
        ++beforeWrites;
        return writeError == ErrorCode::None ? Result<void>::Success()
                                             : Result<void>::Failure(writeError);
    }

    void MarkRebuilt() noexcept override {
    }

    uint32 beforeWrites = 0;
    ErrorCode writeError = ErrorCode::None;

private:
    AssetSourceRebuildCause cause_;
};

struct BoardHookScene {
    BoardHookScene() noexcept : hooks(env.allocator, env.types), tokens(env.allocator) {
        if (!env.Ready() || !RegisterAiTypes(env.modules) ||
            !RegisterBlackboardAssetHooks(hooks, tokens)) {
            return;
        }

        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(BoardPackageId), PackageKind::Editor);
        if (!made) {
            return;
        }

        package = Move(made.Value());
        board = asset_test::Make<BlackboardData>(registry, GeneratedType<BlackboardData>::Id(),
                                                 package.Handle(), "");
        ready = !board.IsNull();
    }

    Result<void> Rebuild(BoardRebuildSink& sink) noexcept {
        return hooks.RebuildSource(*env.source, env.source->OwnerAccess(), board,
                                   GeneratedType<BlackboardData>::Id(),
                                   asset_test::FixedId(BoardPackageId), {}, sink);
    }

    // 이름이 SelfKeyName인 key의 수다. 읽지 못하거나 다른 key가 있으면 -1이다.
    int32 SelfKeys() noexcept {
        auto borrowed = env.source->Resolve<BlackboardData>(env.source->OwnerAccess(), board);
        auto expected = env.names.TryIntern(BlackboardData::SelfKeyName);
        if (!borrowed || !expected) {
            return -1;
        }

        auto data = borrowed.Value().Get();
        if (!data) {
            return -1;
        }

        int32 count = 0;
        for (const BlackboardEntry& entry : data.Value()->keys) {
            if (!(entry.entryName == expected.Value())) {
                return -1;
            }

            ++count;
        }

        return count;
    }

    asset_test::AssetEnv env;
    AssetTypeHookTable hooks;
    Array<AssetTypeHookRegistration> tokens;
    RootRef<Package> package;
    ObjectHandle board{};
    bool ready = false;
};

} // namespace

// 열기와 고치기는 쓰지 않는다. 쓰기가 막히면 그 오류이고 key가 없다. 새로 만들면 key 하나가 들고,
// 다시 불러도 하나다.
TEST(BlackboardAssetHooks_NewBoardGetsSelfKey) {
    BoardHookScene scene;
    REQUIRE(scene.ready);
    for (const AssetSourceRebuildCause cause :
         {AssetSourceRebuildCause::Open, AssetSourceRebuildCause::Edit}) {
        BoardRebuildSink sink(cause);
        REQUIRE(scene.Rebuild(sink));
        CHECK(sink.beforeWrites == 0 && scene.SelfKeys() == 0);
    }

    {
        BoardRebuildSink sink(AssetSourceRebuildCause::New);
        sink.writeError = ErrorCode::PermissionDenied;
        CHECK(scene.Rebuild(sink).Error() == ErrorCode::PermissionDenied);
        CHECK(scene.SelfKeys() == 0);
    }

    for (int32 call = 0; call < 2; ++call) {
        BoardRebuildSink sink(AssetSourceRebuildCause::New);
        REQUIRE(scene.Rebuild(sink));
        CHECK(sink.beforeWrites == 1 && scene.SelfKeys() == 1);
    }
}

} // namespace rocks::test::blackboard_asset_hook_tests_file
