#pragma once

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Ignis/BakedLightmapAtlas.h>
#include <Ignis/BakedLightmapBuildDesc.h>
#include <Ignis/BakedLightmapEntry.h>
#include <Ignis/BakedLightmapImages.h>
#include <IgnisCore/Atlas/LightmapAtlasBuilder.h>
#include <IgnisCore/Atlas/LightmapAtlasLayout.h>
#include <IgnisCore/Atlas/LightmapAtlasRequest.h>
#include <IgnisCore/Worker/BakeRunDiagnostic.h>

namespace rocks {

// 구운 할당 파일을 게시할 atlas 텍스처로 모은다(Docs/Design/Ignis 14.15.9절). 한 번에 atlas 몇
// 개씩 만들므로, 받은 그림을 저장하고 놓으면 굽는 레벨이 커도 메모리가 늘지 않는다.
//
// 스레드: 한 스레드가 쓴다. 게임 스레드가 아니어도 된다.
//
// 예:
//   BakedLightmapBuilder builder;
//   Result<void> built = builder.Prepare({&extracted, &run, outDirectory, &engine.Workers()});
//   Array<BakedLightmapImages> images;
//   while (built && !builder.IsDone()) {
//       built = builder.BuildNext(images);
//       // images를 텍스처 에셋으로 저장한다
//   }
//   // builder.Entries()로 LevelLightingData의 항목을 만든다
class ROCKS_IGNIS_API BakedLightmapBuilder {
public:
    // BuildNext 한 번이 만드는 atlas 수의 상한이다.
    static constexpr uint32 MaxAtlasesPerStep = 8;

    BakedLightmapBuilder() noexcept;
    BakedLightmapBuilder(const BakedLightmapBuilder&) = delete;
    BakedLightmapBuilder& operator=(const BakedLightmapBuilder&) = delete;

    // 할당마다 atlas와 자리를 정한다. 할당 파일은 아직 읽지 않는다. 한 번 부른다.
    //
    // 실패: InvalidArgument(결과가 온전하지 않거나 추출 결과의 장면과 다름), OutOfMemory.
    Result<void> Prepare(const BakedLightmapBuildDesc& desc) noexcept;

    bool IsDone() const noexcept {
        return nextGroup_ + 1 >= groupStarts_.Size();
    }

    // 다음 atlas들을 만들어 out에 번호 순서로 담는다(out을 먼저 비운다). 라이트맵이 없는 할당은
    // 마지막 차례에 읽는다. 그 차례에 만들 atlas가 없으면 out이 빈다.
    //
    // 실패: CorruptData(할당 파일이 없거나 결과와 맞지 않음 — Diagnostics에 IGN018을 남긴다),
    // Cancelled, OutOfMemory. 실패하면 다시 부르지 않는다.
    Result<void> BuildNext(Array<BakedLightmapImages>& out) noexcept;

    Span<const BakedLightmapAtlas> Atlases() const noexcept {
        return atlases_.View();
    }

    // BakeScene::allocations마다 하나다. 양자화 배율과 광원 목록은 IsDone이 참이 된 뒤에 모두 찬다.
    Span<const BakedLightmapEntry> Entries() const noexcept {
        return entries_.View();
    }

    // MergeBakeRunDiagnostics로 추출 진단에 합친다.
    Span<const ignis::BakeRunDiagnostic> Diagnostics() const noexcept {
        return diagnostics_.View();
    }

private:
    // atlas 하나를 만드는 동안의 상태다.
    struct AtlasTask;

    ErrorCode ListRequests(Array<ignis::LightmapAtlasRequest>& requests) noexcept;
    ErrorCode FillAtlases(const ignis::LightmapAtlasLayout& layout) noexcept;
    // 할당을 (atlas, 번호) 순으로 나눈다. atlas에 없는 할당은 마지막 묶음이다.
    ErrorCode GroupAllocations() noexcept;
    // 다음 차례의 묶음 수다. 하나 이상이다.
    uint32 NextGroupCount() const noexcept;
    ErrorCode BuildGroup(uint32 group, AtlasTask& task) noexcept;
    ErrorCode ReadAllocation(uint32 allocation, Array<uint8>& bytes, AtlasTask& task) noexcept;
    // 할당의 texel 상태를 task의 상태로 옮긴다. 파일이 없거나 이 할당의 것이 아니면 모름으로
    // 채운다. hash는 할당 파일의 해시다.
    ErrorCode ReadTexelMarks(uint32 allocation, const ContentHash& hash, Array<uint8>& bytes,
                             AtlasTask& task) noexcept;
    ErrorCode AddDiagnostics(Span<const AtlasTask> tasks) noexcept;

    BakedLightmapBuildDesc desc_;
    Array<BakedLightmapAtlas> atlases_;
    Array<ignis::LightmapAtlasPlacement> placements_;
    Array<BakedLightmapEntry> entries_;
    // 묶음마다의 할당이다. 묶음 i는 groupStarts_[i]부터 groupStarts_[i + 1] 앞까지다.
    Array<uint32> grouped_;
    Array<uint32> groupStarts_;
    uint32 nextGroup_ = 0;
    // texel 상태를 읽지 못한 할당 수다.
    uint32 unknownMarkCount_ = 0;
    Array<ignis::BakeRunDiagnostic> diagnostics_;
};

} // namespace rocks
