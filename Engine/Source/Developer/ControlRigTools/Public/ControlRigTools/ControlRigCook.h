#pragma once

#include <AssetCooker/CookProcessor.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigDocumentNodeRegistry.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>

namespace rocks {

// 처리기의 id와 버전이다. 컴파일 규칙을 바꾸면 버전의 끝 번호를 올린다. 프로그램의 형식과 노드의
// 버전은 WriteSettingsKey가 따로 적는다.
inline constexpr NuggetProcessorId ControlRigCookProcessorId{
    Guid{0x524f434b43524947ull, 0x0000000000000001ull},
    Guid{0x524f434b43524956ull, 0x0000000000000004ull}};

// 컨트롤 rig의 쿠킹 처리기다(Docs/Design/ControlRig 8.9절). 문서를 다시 컴파일해 쿠킹 패키지에
// 싣는다. 다른 rig의 함수는 CookContext::dependencies로 열어 함께 컴파일한다. 조립 rig면 모듈의
// 목록도 다시 검사한다. 편집한 에셋은 바뀌지 않는다.
//
// 실패의 까닭(CookContext::failure의 code):
//   ControlRigCompileFailed: 계층이나 그래프에 잘못이 있다. detail은 첫 오류 진단의 코드다.
//
// 진단은 모두 로그로 남긴다. 경고만 있으면 쿠킹은 성공한다.
//
// 사용 예(처리기는 쿠킹하는 동안 산다):
//   ControlRigCookProcessor rigCook(allocator);
//   auto registered = RegisterControlRigCookProcessor(&rigCook, table);
class ROCKS_CONTROLRIGTOOLS_API ControlRigCookProcessor final : public CookProcessor {
public:
    // allocator와 nodes는 처리기보다 오래 산다.
    explicit ControlRigCookProcessor(Allocator& allocator,
                                     const RigNodeRegistry& nodes = EngineRigNodes()) noexcept
        : allocator_(&allocator), nodes_(&nodes) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return ControlRigCookProcessorId;
    }

    // 프로그램의 형식, 등록된 노드의 키와 버전과 디버그 노드인지, 노드의 핀이 쓰는 열거형을 적는다.
    // 게임 모듈의 노드가 바뀌면 rig를 모두 다시 쿠킹한다.
    void WriteSettingsKey(NuggetKeyWriter& writer,
                          const AssetIndexEntry& entry) const noexcept override;

    Result<void> Cook(CookContext& context) const noexcept override;

private:
    Result<const ControlRigDocumentNodeRegistry*> DocumentNodes(NamePool& names) const noexcept;

    Allocator* allocator_;
    const RigNodeRegistry* nodes_;
    // 패키지마다 다시 등록하지 않게 남겨 둔다. 쿠킹은 처리기를 한 스레드에서 부른다.
    mutable UniquePtr<ControlRigDocumentNodeRegistry> documentNodes_;
};

// 처리기를 table에 등록한다. state는 ControlRigCookProcessor를 가리킨다.
// 오류: state가 null이면 InvalidArgument, table의 등록 오류.
ROCKS_CONTROLRIGTOOLS_API Result<void>
RegisterControlRigCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
