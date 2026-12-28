#pragma once

#include "IkTestBody.h"

#include <AssetRuntime/Tests/AssetTestSupport.h>

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRig.h>
#include <IkRig/IkRigBinding.h>
#include <IkRig/IkRigTemplate.h>
#include <IkRig/IkSolverDefinition.h>
#include <Object/ObjectRegistry.h>

// rig 에셋의 시험이 함께 쓰는 환경이다(Docs/Design/IkRig 5.5절).
namespace rocks::ik_test {

// 사람 모양 뼈대와, 비어 있는 rig 에셋 하나다. 목표와 솔버를 하나씩 더해 만든다.
//
//   RigScene scene;
//   REQUIRE(scene.ready);
//   scene.AddGoal("hand", "LeftHand");
//   auto* limb = scene.AddSolver<LimbIkSolverDefinition>();
//   auto rig = scene.Build();
//   auto binding = scene.BindTo(rig, scene.body);
struct RigScene {
    static constexpr uint64 RigNumber = 0x494b00;
    static constexpr usize SubObjectNameBytes = 16;

    explicit RigScene(PackageKind kind = PackageKind::Editor) noexcept;

    Name Intern(StringView text) noexcept {
        return body.Intern(text);
    }

    IkRig& Rig() noexcept {
        return *asset_test::Pointer<IkRig>(registry, rig);
    }

    void AddGoal(StringView name, StringView bone) noexcept;

    // 솔버를 만들어 목록 끝에 넣는다. 실패하면 ready가 거짓이 된다.
    template <class T>
    T* AddSolver() noexcept {
        StringBuilder<SubObjectNameBytes> name(env.allocator);
        name.AppendFormat("S_{}", ++solverCount);
        const ObjectHandle made =
            asset_test::Make<T>(registry, GeneratedType<T>::Id(), rig, name.View());
        AddSolverHandle(made);
        return asset_test::Pointer<T>(registry, made);
    }

    // 빈 칸도 넣을 수 있다.
    void AddSolverHandle(ObjectHandle handle) noexcept;

    // 오른손과 왼발의 목표, 팔을 푸는 솔버, 다리를 푸는 솔버다.
    void FillTwoLimbs() noexcept;

    // ValidateIkRig가 찾은 것이다.
    Array<IkRigIssue> Issues() noexcept;

    // 실패하면 비어 있다.
    SharedPtr<const IkRigTemplate> Build() noexcept;

    static IkHierarchyInput InputOf(const TestRig& source) noexcept;

    SharedPtr<const IkRigBinding> BindTo(const SharedPtr<const IkRigTemplate>& made,
                                         const TestRig& source) noexcept;

    RandomStream random;
    BodyRig body;
    asset_test::AssetEnv env;
    ObjectRegistry& registry;
    ObjectAccessContext access;
    RootRef<Object> package;
    ObjectHandle rig;
    uint32 solverCount = 0;
    bool ready = false;
};

// 시험하는 동안 나온 경고를 모은다.
class RigWarnings {
public:
    RigWarnings() noexcept;

    uint32 Count() noexcept;
    // text가 든 경고의 수다.
    uint32 CountWith(StringView text) noexcept;

    bool ready = false;

private:
    class Sink final : public RuntimeLogSink {
    public:
        static constexpr uint32 MaxRecords = 32;
        static constexpr usize TextBytes = 256;

        Result<void> Write(const LogEvent& event) noexcept override;

        char messages[MaxRecords][TextBytes]{};
        uint32 count = 0;
    };

    static LogSystemConfig Config() noexcept;
    LogSystem& Started() noexcept;

    Sink sink_;
    SystemAllocator allocator_;
    LogSystem logs_;
    LogInstallScope installed_;
};

} // namespace rocks::ik_test
