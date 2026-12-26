#pragma once

#include <AssetDatabase/AssetCopyUse.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

struct PackageFingerprint;

} // namespace rocks

namespace rocks::editor {

// ShellUnsavedEdits가 셸에 묻고 시키는 것이다(Docs/Design/RocksStrata 50.3절). 실제 구현은
// ShellUnsavedEditsView이고, 시험은 가짜 구현으로 순서와 실패를 본다. 스레드: UI 스레드 전용이다.
class ShellUnsavedEditsHost {
public:
    virtual ~ShellUnsavedEditsHost() = default;

    // 에셋을 고치는 도중인가다(열린 거래, 끝나지 않은 끌기). 참이면 편집본을 쓰지 않는다.
    virtual bool IsEditing() const noexcept = 0;
    // 앞서 알린 바뀜이 아직 화면에 다 나오지 않았는가다(쿠킹·로드·셰이더 대기).
    virtual bool IsUpdating() const noexcept = 0;
    // 저장된 파일이 fingerprint인 asset을 viewport에 이미 알렸는가다. 저장한 직후와 알리기에 실패한
    // 동안은 거짓이다.
    virtual bool HasShownSaved(AssetId asset,
                               const PackageFingerprint& fingerprint) const noexcept = 0;
    // asset을 쓰기 전에 맞춘다(저장 전 hook — 머티리얼의 텍스처 참조 목록처럼 저장할 때 맞추는 값).
    // 의존 패키지를 열 수 있으므로 앞서 얻은 패키지 정보 참조는 무효가 된다.
    virtual Result<void> PrepareCopy(AssetId asset) noexcept = 0;
    // asset을 absolutePath의 편집본으로 읽게 한다. 실패하면 앞의 상태다.
    virtual Result<void> UseCopy(AssetId asset, StringView absolutePath) noexcept = 0;
    // 색인에 없는 미리보기 에셋 preview를 absolutePath의 사본으로 읽게 한다. 타입은 original의
    // 것이다. use는 preview를 어떻게 보이는가다(EditorAssetSource::SetPreviewCopy). 실패하면 앞의
    // 상태다.
    virtual Result<void> UsePreviewCopy(AssetId preview, AssetId original, StringView absolutePath,
                                        const AssetCopyUse& use) noexcept = 0;
    // asset을 저장된 파일로 읽게 한다. 미리보기 에셋이면 거둔다. 실패하면 앞의 상태다.
    virtual Result<void> UseSaved(AssetId asset) noexcept = 0;
    // absolutePath를 아직 읽을 수 있는가다. 거짓이면 파일을 지워도 된다.
    virtual bool IsReading(StringView absolutePath) const noexcept = 0;
    // 바뀐 에셋을 viewport에 다시 보인다.
    virtual Result<void> Refresh(Span<const AssetId> assets) noexcept = 0;
};

} // namespace rocks::editor
