#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumePortCopy.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixtureLossyPort.generated.h>
#include <PlumeTestFixtures/PlumeFixtureOtherPort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <TestSupport/Test.h>

// PU8c2 포트 복사 시험이다(Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md 9.9.5·9.9.9절
// Plume_PortCopy): 같은 class 복사(칸 값), 같은 객체 InvalidArgument, class 다름 TypeMismatch,
// 죽은 handle, 칸을 빠뜨리는 포트 Unsupported.
namespace plume_port_copy_tests_file {

using namespace rocks;

namespace {

constexpr uint64 CopyPackageId = 0x9190;
constexpr float SourceScale = 2.5f;
constexpr float DestinationScale = 0.75f;
constexpr StringView CopyFailedText = "Plume port copy failed: {Cause} ({Error})";
// 실패 시험 여섯 번(같은 객체 1·class 다름 2·칸 빠뜨림 1·죽은 handle 2)이 오류 한 줄씩 남긴다.
constexpr uint32 CopyFailureCount = 6;

struct CopyScene {
    CopyScene() noexcept {
        ready = env.Ready() && RegisterPlumeTypes(env.modules).IsOk() &&
                RegisterPlumeTestFixturesTypes(env.modules).IsOk() && MakePackage();
    }

    ObjectRegistry& Registry() noexcept {
        return *env.source;
    }

    bool MakePackage() noexcept {
        ObjectRegistry& registry = Registry();
        auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(CopyPackageId),
                               PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        return true;
    }

    template <class T>
    ObjectHandle New(StringView name) noexcept {
        return asset_test::Make<Object>(Registry(), TypeIdOf<T>(), package, name);
    }

    template <class T>
    T* At(ObjectHandle handle) noexcept {
        return asset_test::Pointer<T>(Registry(), handle);
    }

    Result<void> Copy(ObjectHandle source, ObjectHandle destination) noexcept {
        ObjectRegistry& registry = Registry();
        return PlumeCopyPort(registry, registry.OwnerAccess(), source, destination);
    }

    asset_test::AssetEnv env;
    ObjectHandle package;
    RootRef<Package> packageRoot;
    bool ready = false;
};

} // namespace

TEST(Plume_PortCopy) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CopyScene scene;
    REQUIRE(scene.ready);

    // 같은 class는 칸 값을 옮기고 Equals가 참이 된다.
    const ObjectHandle source = scene.New<PlumeFixturePort>("Source");
    const ObjectHandle destination = scene.New<PlumeFixturePort>("Destination");
    REQUIRE(!source.IsNull() && !destination.IsNull());
    scene.At<PlumeFixturePort>(source)->scale = SourceScale;
    scene.At<PlumeFixturePort>(destination)->scale = DestinationScale;
    CHECK(scene.Copy(source, destination).IsOk());
    CHECK(scene.At<PlumeFixturePort>(destination)->scale == SourceScale);
    CHECK(scene.At<PlumeFixturePort>(source)->scale == SourceScale);

    // 같은 객체는 InvalidArgument다.
    CHECK(scene.Copy(source, source).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.CountWith(
              LogLevel::Error, CopyFailedText,
              "Cause=the source and destination are one object;Error=InvalidArgument;") == 1);

    // class가 다르면 TypeMismatch이고 대상은 그대로다.
    const ObjectHandle other = scene.New<PlumeFixtureOtherPort>("Other");
    REQUIRE(!other.IsNull());
    CHECK(scene.Copy(source, other).Error() == ErrorCode::TypeMismatch);
    CHECK(scene.Copy(other, source).Error() == ErrorCode::TypeMismatch);
    CHECK(scene.At<PlumeFixturePort>(source)->scale == SourceScale);

    // 칸을 빠뜨리는 포트는 복사 뒤 Equals 확인에서 Unsupported다.
    const ObjectHandle lossySource = scene.New<PlumeFixtureLossyPort>("LossySource");
    const ObjectHandle lossyDestination = scene.New<PlumeFixtureLossyPort>("LossyDestination");
    REQUIRE(!lossySource.IsNull() && !lossyDestination.IsNull());
    scene.At<PlumeFixtureLossyPort>(lossySource)->scale = SourceScale;
    CHECK(scene.Copy(lossySource, lossyDestination).Error() == ErrorCode::Unsupported);
    CHECK(logs.CountWith(LogLevel::Error, CopyFailedText,
                         "Cause=the port class did not copy every field;Error=Unsupported;") == 1);
    CHECK(scene.At<PlumeFixtureLossyPort>(lossyDestination)->scale != SourceScale);

    // 값이 이미 같으면 칸을 빠뜨려도 Equals가 참이라 성공이다(확인은 결과 값을 본다).
    scene.At<PlumeFixtureLossyPort>(lossyDestination)->scale = SourceScale;
    CHECK(scene.Copy(lossySource, lossyDestination).IsOk());

    // 죽은(Discard한) handle은 어느 쪽이든 Destroyed다.
    const ObjectHandle dead = scene.New<PlumeFixturePort>("Dead");
    REQUIRE(!dead.IsNull());
    ObjectRegistry& registry = scene.Registry();
    REQUIRE(registry.Discard(registry.OwnerAccess(), dead).IsOk());
    CHECK(scene.Copy(dead, destination).Error() == ErrorCode::Destroyed);
    CHECK(scene.Copy(source, dead).Error() == ErrorCode::Destroyed);
    CHECK(scene.At<PlumeFixturePort>(destination)->scale == SourceScale);
    CHECK(logs.CountWith(LogLevel::Error, CopyFailedText,
                         "Cause=the source port class could not be read;Error=Destroyed;") == 1);
    CHECK(logs.CountWith(LogLevel::Error, CopyFailedText,
                         "Cause=the destination port class could not be read;Error=Destroyed;") ==
          1);
    CHECK(logs.Count(LogLevel::Error, CopyFailedText) == CopyFailureCount);
}

} // namespace plume_port_copy_tests_file
