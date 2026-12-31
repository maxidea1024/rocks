"""LOD 교체 화면을 견준다: lodswap_check.py <Sandbox.exe> <쿠킹 폴더> <결과 폴더> [경로 0|1] [추가 --set=...]
같은 장면을 LOD를 바꾸지 않은 것과 바꾼 것으로 찍어(고정 프레임) 프레임마다 다른 픽셀 수를 센다.
교체 뒤 몇 프레임만 튀면(물체가 빠짐, 잘못된 motion vector) 실패다. 영상은 끝 K+1 프레임을 맞춘다.
lodswap_check.py --self-test 는 판정만 시험한다."""
import os, subprocess, sys, time
from pathlib import Path
import numpy as np
W, H, K = 640, 360, 100
# 새 LOD를 읽는 동안을 넉넉히 두고, 클립이 되감기는 60프레임에 교체가 걸리지 않게 띄운다.
STEPS = [(20, 'render.force_lod=1'), (32, 'render.skeletal_mesh.lod_radius_scale=0.25'), (44, 'render.force_lod=2'),
         (66, 'render.force_lod=0'), (78, 'render.skeletal_mesh.lod_radius_scale=1')]
HIDDEN = os.environ['HIDDEN_PY']  # 창을 숨긴 데스크톱에서 실행하는 도구: hidden.py <로그> <초> <exe> <인자...>

def judge(counts):
    """교체 자리마다 뒤 12프레임을 안정값(그 구간 끝 3프레임의 가운데값)과 견준다. 안정값의 2배 + 150픽셀을 넘으면 튐이다."""
    bad = []
    edges = sorted({s[0] for s in STEPS}) + [K]
    for a, b in zip(edges, edges[1:]):
        settled = max(np.median(counts[b - 3:b]), counts[a - 1])
        for f in range(a, b):
            if counts[f] > 2 * settled + 150: bad.append((f, int(counts[f]), int(settled)))
    return bad

def changed(mask):
    """설정마다 화면이 정말 바뀌었는지 센다: 바꾸기 직전과 다음 설정 직전 사이에 "다름"이 뒤집힌 픽셀 수(정지 구간의 뒤집힘을 뺀다)."""
    edges = [s[0] for s in STEPS] + [K]
    noise = int((mask[10] ^ mask[19]).sum())
    return {f'{a}:{name}': int((mask[a - 1] ^ mask[b - 1]).sum()) - noise for (a, name), b in zip(STEPS, edges[1:])}

def frames(path):
    n = W * H * 4; size = path.stat().st_size
    assert size % n == 0, f'{path}: {size} bytes is not whole {W}x{H} RGBA8 frames'
    m = np.memmap(path, np.uint8, 'r').reshape(-1, H, W, 4); assert len(m) > K, f'{path}: {len(m)} frames'
    return m[-(K + 1):, :, :, :3].astype(np.int16)

def main():
    exe, cook, out, path = sys.argv[1], sys.argv[2], Path(sys.argv[3]), sys.argv[4]
    out.mkdir(parents=True, exist_ok=True); shot = {}
    for name in ('still', 'swap'):
        video = out / f'{name}{path}.rgba'; video.unlink(missing_ok=True)
        cmd = [sys.executable, '-X', 'utf8', HIDDEN, str(out / f'{name}{path}.log'), os.environ.get('LODSWAP_SECONDS', '240'), exe, '--engine', '--graphics=' + os.environ.get('LODSWAP_GRAPHICS', 'd3d12'), '--window', '--window-size', f'{W}x{H}',
               '--level=/Game/Maps/LodSwap', f'--set=asset.cooked_root={cook}', f'--set=render.path={path}', '--fixed-frame-delta', '--ignore-input',
               '--no-splash', '--capture-video', str(video), '--capture-after-scene-ready', str(K), '--frames', '1500', *sys.argv[5:]]
        if name == 'swap':
            for at, setting in STEPS: cmd += ['--set-after-scene-ready', f'{at}:{setting}']
        t = time.time(); r = subprocess.run(cmd).returncode; print(name, 'exit', r, f'{time.time() - t:.0f}s', flush=True)
        if r: sys.exit(1)
        shot[name] = frames(video)
    diff = np.abs(shot['still'] - shot['swap']).max(-1); counts = (diff > 40).sum((1, 2))
    print('counts', ' '.join(map(str, counts)))
    if counts[1:20].max() > 200: print('the runs differ before the first swap; the result is not usable'); sys.exit(1)
    # 설정이 화면을 실제로 바꿨는지 하나씩 본다(바뀌지 않으면 교체를 시험한 것이 아니다).
    steps = changed(diff > 12); print('changed', steps)
    if min(steps.values()) < 60: print('a setting did not change the picture'); sys.exit(1)
    if counts[K - 5:].max() > 200: print('the picture did not return after LOD 0'); sys.exit(1)
    bad = judge(counts); print('FLASH' if bad else 'OK', bad)
    from PIL import Image
    for f in sorted({19, 28, 42, 56, 74, 95, *[b[0] for b in bad[:6]]}):
        Image.fromarray(np.concatenate([shot['still'][f], shot['swap'][f]], 1).astype(np.uint8)).save(out / f'path{path}_{f:02}.png')
    sys.exit(1 if bad else 0)

if sys.argv[1:] == ['--self-test']:
    c = np.zeros(K + 1); c[20:44] = 300; c[44:66] = 900
    assert not judge(c)
    for f, v in ((22, 4000), (47, 6000), (68, 5000), (80, 1500)):
        d = c.copy(); d[f] = v; assert [b[0] for b in judge(d)] == [f], (f, judge(d))
    m = np.zeros((K + 1, 40, 40), bool); m[20:66, :10] = True; m[32:78, 10:20] = True; m[44:66, 20:30] = True
    assert list(changed(m).values()) == [400, 400, 400, 800, 400], changed(m)
    m[32:78, 10:20] = False; assert min(changed(m).values()) == 0
    print('self-test OK')
else: main()
