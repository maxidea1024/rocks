"""Windows에서 Breakwater의 D3D12 출력 12초를 캡처해 GIF로 저장한다."""

import argparse
import shutil
import subprocess
import tempfile
from pathlib import Path

PROGRAM = Path(__file__).resolve().parents[1]
BINARY = PROGRAM.parents[1] / "out/dotnet-windows-breakwater-development/bin/Breakwater.exe"
REVIEW = PROGRAM / "Station/Saved/Review"
WIDTH, HEIGHT = 960, 540
FPS, SECONDS = 12, 12


def encode(ffmpeg, source, output):
    frame_bytes = WIDTH * HEIGHT * 4
    expected = frame_bytes * FPS * SECONDS
    size = source.stat().st_size
    if size != expected:
        raise ValueError(f"Incomplete capture ({size} bytes, expected {expected})")
    # 전 프레임에서 팔레트를 한 번만 만들어 시간에 따른 색상 변화를 보존한다.
    filters = (
        "scale=640:360:flags=lanczos,format=rgb24,split[a][b];"
        "[a]palettegen=reserve_transparent=0[p];[b][p]paletteuse=dither=bayer:bayer_scale=4"
    )
    subprocess.run(
        [
            ffmpeg,
            "-nostdin",
            "-n",
            "-loglevel",
            "error",
            "-f",
            "rawvideo",
            "-pixel_format",
            "rgba",
            "-video_size",
            f"{WIDTH}x{HEIGHT}",
            "-framerate",
            str(FPS),
            "-i",
            str(source),
            "-filter_complex",
            filters,
            "-loop",
            "0",
            str(output),
        ],
        check=True,
    )


def capture(executable, output):
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        raise FileNotFoundError("ffmpeg")
    if output.exists():
        raise FileExistsError(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    # 실행마다 빈 디렉터리를 써서 이전 촬영의 데이터를 부분 성공으로 오인하지 않는다.
    with tempfile.TemporaryDirectory(dir=output.parent) as folder:
        subprocess.run([str(executable), "--capture-shutter"], cwd=folder, check=True)
        result = Path(folder) / "Breakwater.gif"
        encode(ffmpeg, Path(folder) / "Breakwater.rgba", result)
        result.rename(output)
    print(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", type=Path, default=BINARY)
    parser.add_argument("--output", type=Path, default=REVIEW / "Breakwater_Shutter.gif")
    args = parser.parse_args()
    capture(args.exe.resolve(strict=True), args.output.resolve())
