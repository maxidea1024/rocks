#pragma once

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AssetCooker/CookProcessor.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>

namespace rocks {

// 처리기의 id와 버전이다. 프로그램의 형식(AnimationProgramFormatVersion)이나 컴파일 규칙을 바꾸면
// 버전의 끝 번호를 올린다. 노드의 버전은 WriteSettingsKey가 따로 적는다.
inline constexpr NuggetProcessorId AnimationGraphCookProcessorId{
    Guid{0x524f434b414e4752ull, 0x0000000000000001ull},
    Guid{0x524f434b414e4756ull, 0x0000000000000005ull}};

// 애니메이션 그래프의 쿠킹 처리기다(Docs/Design/AnimationGraph 13.10절). 문서를 다시 컴파일해 쿠킹
// 패키지에 싣는다. 편집한 에셋은 바뀌지 않는다.
//
// 실패의 까닭(CookContext::failure의 code):
//   AnimationGraphNoSkeleton: 스켈레톤을 고르지 않았다.
//   AnimationGraphReferencesOutOfSync: 참조 배열이 문서와 맞지 않는다. 다시 저장하면 고쳐진다.
//   related에 빠진 에셋이 있다.
//   AnimationGraphCompileFailed: 컴파일하지 못했다. detail은 첫 오류 진단의 코드다.
//
// 사용 예(처리기는 쿠킹하는 동안 산다):
//   AnimationGraphCookProcessor graphCook(allocator);
//   auto registered = RegisterAnimationGraphCookProcessor(&graphCook, table);
class ROCKS_ANIMATIONGRAPHTOOLS_API AnimationGraphCookProcessor final : public CookProcessor {
public:
    // allocator와 nodes는 처리기보다 오래 산다.
    explicit AnimationGraphCookProcessor(
        Allocator& allocator, const AnimationNodeRegistry& nodes = EngineAnimationNodes()) noexcept
        : allocator_(&allocator), nodes_(&nodes) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return AnimationGraphCookProcessorId;
    }

    // 등록된 노드의 키와 버전을 적는다. 게임 모듈의 노드가 바뀌면 그래프를 모두 다시 쿠킹한다.
    void WriteSettingsKey(NuggetKeyWriter& writer,
                          const AssetIndexEntry& entry) const noexcept override;

    Result<void> Cook(CookContext& context) const noexcept override;

private:
    Result<const AnimationDocumentNodeRegistry*> DocumentNodes(NamePool& names) const noexcept;

    Allocator* allocator_;
    const AnimationNodeRegistry* nodes_;
    // 패키지마다 다시 등록하지 않게 남겨 둔다. 쿠킹은 처리기를 한 스레드에서 부른다.
    mutable UniquePtr<AnimationDocumentNodeRegistry> documentNodes_;
};

// 처리기를 table에 등록한다. state는 AnimationGraphCookProcessor를 가리킨다.
// 오류: state가 null이면 InvalidArgument, table의 등록 오류.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
RegisterAnimationGraphCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
