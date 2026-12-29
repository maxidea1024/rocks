#pragma once

#include "ExchangeImportTestSupport.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <ControlRig/ControlRigData.h>
#include <ControlRigTools/ControlRigDocumentNodeRegistry.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks::exchange_control_rig_test {

// GoldenControlRig.rxbundle을 들인 프로젝트를 다시 열어 rig를 컴파일하고 실행할 자료를 만든다
// (Docs/Design/UnrealExchange 28.14절). 만든 프로그램은 저장하지 않는다.
//
//   ExchangeControlRigGoldenProject project(allocator, scene, tool);
//   REQUIRE(project.Open());
//   REQUIRE(project.Compile("CR_GoldenLimb"));
//   const auto body = project.Load("CR_GoldenBody");
class ExchangeControlRigGoldenProject {
public:
    ExchangeControlRigGoldenProject(Allocator& allocator, const exchange_test::Scene& scene,
                                    exchange_test::Tool& tool) noexcept;

    static constexpr StringView Bundle = "GoldenControlRig.rxbundle";
    // 들인 rig가 놓이는 폴더다.
    static constexpr StringView Folder = "/Game/Unreal/Game/RxGoldenControlRig/";

    bool Open() noexcept;

    NamePool& Names() noexcept {
        return session_.types.Names();
    }

    // Folder의 rig 하나를 컴파일해 그 에셋에 둔다. 조립 rig에 끼운 모듈의 rig를 먼저 컴파일한다.
    // 경고라도 나오면 보이고 거짓이다.
    bool Compile(StringView name) noexcept;

    // Compile하고 실행할 자료를 만든다. 실패하면 비어 있다.
    SharedPtr<const ControlRigData> Load(StringView name) noexcept;

private:
    // 없으면 빈 핸들이다.
    ObjectHandle OpenRig(StringView name) noexcept;

    Allocator& allocator_;
    StringView root_;
    CommandletOutput output_;
    commandlet_host::EditSession session_;
    UniquePtr<ControlRigDocumentNodeRegistry> nodes_;
};

} // namespace rocks::exchange_control_rig_test
