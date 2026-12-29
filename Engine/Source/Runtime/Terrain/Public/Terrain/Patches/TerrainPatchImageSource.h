#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Patches/TerrainPatchImage.h>
#include <Terrain/Patches/TerrainPatchImageChannel.h>

namespace rocks {

// 텍스처 패치에 텍스처의 값을 주는 곳이다(Docs/Design/Terrain 15.5절). 에디터가 에셋에서 읽는 것을
// 만들어 TerrainWorldSubsystem::SetPatchImages로 등록한다. 지형 도구는 에셋을 직접 읽지 않는다.
//
// 스레드: 게임 스레드에서만 부른다. Find가 준 값은 어느 스레드에서나 읽는다.
class TerrainPatchImageSource {
public:
    // 풀지 않고 아는 것이다.
    struct Description {
        // 풀린 값이 달라지면 달라지는 해시다(소스 byte, 형식, 감마).
        ContentHash state;
        IntVec2 size;
    };

    TerrainPatchImageSource() noexcept = default;
    TerrainPatchImageSource(const TerrainPatchImageSource&) = delete;
    TerrainPatchImageSource& operator=(const TerrainPatchImageSource&) = delete;
    virtual ~TerrainPatchImageSource() = default;

    // texture(Texture2D나 RenderTargetTexture2D)의 크기와 해시다. render target이면 마지막으로 읽어
    // 온 내용의 것이다(17.10절). 오류: 에셋을 열지 못한 오류, 다른 종류면 InvalidArgument, 원본이
    // 없거나 아무도 그리지 않은 render target이면 NotFound, render target의 내용을 읽는 중이면
    // NotReady(오면 Serial이 오른다), 읽을 수 없는 자리(화면 없는 명령줄)면 Unsupported.
    virtual Result<Description> Describe(const AssetId& texture) noexcept = 0;

    // texture의 channel 하나를 푼 값이다. 크기는 Describe와 같다. 오류: Describe의 오류, channel을
    // 읽을 수 없는 형식이면 Unsupported, 풀기의 오류, 할당 실패.
    virtual Result<SharedPtr<const TerrainPatchImage>>
    Find(const AssetId& texture, TerrainPatchImageChannel channel) noexcept = 0;

    // texture(패치의 내부 데이터면 그 id)를 읽지 못했다고 알릴지다. 같은 실패를 이미 알렸으면
    // 거짓이다. 병합마다 패치를 다시 모으므로 여기서 기억한다. 기억하지 않는 소스는 늘 참이다.
    virtual bool ShouldReport(const AssetId& texture) noexcept {
        (void)texture;
        return true;
    }

    // 모든 지형의 패치를 다시 모으기 앞뒤에 부른다. 그 사이에 Describe로 묻지 않은 render target을
    // 놓는다. 하나라도 모으지 못했으면 EndReview를 부르지 않는다.
    virtual void BeginReview() noexcept {
    }

    virtual void EndReview() noexcept {
    }

    // 에셋이 바뀌었을 수 있을 때마다 오르는 번호다. 같으면 Describe를 다시 물을 필요가 없다.
    virtual uint64 Serial() const noexcept = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
