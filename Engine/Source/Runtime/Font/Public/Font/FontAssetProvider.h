#pragma once

#include <AssetRuntime/BulkData.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Font/ResolvedFontSpec.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <TextLayout/FontFaceData.h>

namespace rocks {

class AssetLease;
class AssetManager;
class FontFace;
class Package;

// Font 에셋을 TextLayout이 쓰는 값으로 바꾸고 글꼴 원본을 읽어 준다(Docs/Design/Font 13.6절).
// AssetManager 하나에 하나를 둔다.
//
// FontFace 에셋 하나는 FontFaceData 하나다. 여러 Font가 같은 face를 쓰면 원본도 함께 쓴다. 읽는
// 때는 패키지와 loadingPolicy가 정한다: 패키지 안의 원본은 Resolve에서 복사하고, sidecar의 원본은
// 글자를 처음 그릴 때(LazyLoad) 또는 필요한 부분만(Stream) 읽는다. sidecar를 읽는 동안 부른
// 스레드가 기다린다.
//
// 사용 예:
//   FontAssetProvider fonts(allocator, assets);
//   auto spec = fonts.Resolve(fontLease);
//   ...
//   fonts.Shutdown();      // 열린 글꼴 파일을 닫는다
//   (void)assets.Shutdown();
//
// 수명: assets보다 먼저 Shutdown하거나 부순다. 스레드: assets의 소유 스레드(게임 스레드) 전용이다.
class ROCKS_FONT_API FontAssetProvider {
public:
    FontAssetProvider(Allocator& allocator, AssetManager& assets) noexcept
        : allocator_(allocator), assets_(assets), faces_(allocator) {
    }

    // Shutdown을 부른다.
    ~FontAssetProvider() noexcept;

    FontAssetProvider(const FontAssetProvider&) = delete;
    FontAssetProvider& operator=(const FontAssetProvider&) = delete;

    // font가 쥔 Font의 조합 기술이다. 언어별 판은 Font를 로드할 때 이어진 그대로다. 글꼴
    // 라이브러리가 없는 서버에서도 된다. 결과는 에셋을 붙잡지 않으므로 font를 놓아도 된다. 에셋이
    // 바뀐 것을 알려면 쓰는 쪽이 font를 쥐고 AssetVersionWatch로 본다.
    //
    // 잘못된 에셋(ValidateFont·ValidateFontFace)은 Error 로그에 까닭을 남기고 InvalidArgument다.
    // 그 밖의 오류: Shutdown 뒤 ShuttingDown, 회수·무효 lease StaleHandle, Font가 아님
    // TypeMismatch, 미리 구운 글꼴·범위 IO가 없는 호스트의 sidecar 원본 Unsupported, 원본 읽기
    // 오류, 할당 실패.
    Result<UniquePtr<ResolvedFontSpec>> Resolve(const AssetLease& font) noexcept;

    // 열린 글꼴 파일을 모두 닫는다. 이미 메모리에 있는 원본은 그대로 쓸 수 있고, 아직 읽지 않은
    // 원본과 Stream은 이 뒤로 ShuttingDown으로 실패한다. 뒤의 Resolve도 ShuttingDown이다. 여러 번
    // 불러도 된다.
    void Shutdown() noexcept;

    // 누군가 쓰고 있는 글꼴 원본의 수다(진단·시험).
    usize LiveFaceCount() const noexcept;

private:
    friend class FontSpecBuilder;

    // 자료 하나와 그것을 다시 쓸 조건이다. 자료를 붙잡지 않는다.
    struct FaceRecord {
        AssetId asset{};
        // 소스가 있는 자료는 같은 패키지 객체에서만 다시 쓴다(새 판이 옛 실패를 물려받지 않게).
        ObjectHandle package{};
        BulkDataRef source{};
        text::FontFaceDataKind kind = text::FontFaceDataKind::Memory;
        WeakPtr<const text::FontFaceData> data;
        // 닫을 소스가 있는 자료(Deferred·Stream)면 data와 같은 객체다.
        WeakPtr<text::FontFaceData> closable;
    };

    // lease의 패키지에 든 face의 자료다. 있으면 함께 쓰고 없으면 만든다.
    Result<SharedPtr<const text::FontFaceData>>
    AcquireFace(const AssetLease& lease, const Package& package, const FontFace& face) noexcept;
    Result<void> MakeFaceData(const AssetLease& lease, const Package& package, const FontFace& face,
                              text::FontFaceDataKind kind,
                              SharedPtr<const text::FontFaceData>& data,
                              SharedPtr<text::FontFaceData>& closable) noexcept;
    void ForgetUnusedFaces() noexcept;

    Allocator& allocator_;
    AssetManager& assets_;
    Array<FaceRecord> faces_;
    bool shutDown_ = false;
};

} // namespace rocks
