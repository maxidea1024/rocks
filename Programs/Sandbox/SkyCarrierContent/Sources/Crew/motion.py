"""One performance per deck role, solved per frame without Blender's dependency graph.

Channels hold scalars, keyed by Track.move and read through a monotone cubic, so holds stay still and turns of a gesture ease.
Body frame: +x is the left of the crewman, -y ahead, z up. `face` turns the whole body about z.
"""
import bisect, math, random
from mathutils import Vector as V, Matrix, Quaternion

LAP = 110 + 30 + 22 + 2 * 32 * 4 * 60 / 166 / 2 + 40        # SkyCarrierTourLapSeconds
CYCLE = LAP / 4
LAUNCH = 40.0
FINGERS = ('Index', 'Middle', 'Ring', 'Pinky')
RELAX, FLAT, FIST = (24, 30, 18), (0, -7, -4), (80, 92, 58)        # the model's own fingers are bent a little: a straight one takes them back
# seconds each part trails the hips: the eyes lead, the arms follow the chest, the hand follows the arm
LAG = {'n': .08, 'hd': -.10, 'nk': -.05, 'sp1': .02, 'sp2': .035, 'ch': .05, 'c': .06, 'w': .08, 'p': .08, 'f': .12, 'm': .12, 'k': .13, 't': .13}


def rz(a): return Matrix.Rotation(math.radians(a), 3, 'Z')
def rot(yaw=0, pitch=0, roll=0): return rz(yaw) @ Matrix.Rotation(math.radians(pitch), 3, 'X') @ Matrix.Rotation(math.radians(roll), 3, 'Y')
def basis(d, h): d = d.normalized(); h = (h - d * h.dot(d)).normalized(); return Matrix((d, h, d.cross(h))).transposed()


class Curve:
    def __init__(self, v): self.t, self.v, self.s = [0.], [v], None
    def key(self, t, v):
        assert t >= self.t[-1] - 1e-6, (t, self.t[-1])
        if t - self.t[-1] < 1e-4: self.v[-1] = v
        else: self.t.append(t); self.v.append(v)
        self.s = None
    def slopes(self):
        n = len(self.t); d = [(self.v[i + 1] - self.v[i]) / (self.t[i + 1] - self.t[i]) for i in range(n - 1)]; s = [0.] * n
        for i in range(1, n - 1):
            if d[i - 1] * d[i] > 0:
                h0, h1 = self.t[i] - self.t[i - 1], self.t[i + 1] - self.t[i]; a, b = 2 * h1 + h0, h1 + 2 * h0; s[i] = (a + b) / (a / d[i - 1] + b / d[i])
        self.s = s
    def at(self, t):
        if len(self.t) == 1: return self.v[0]
        t = t % CYCLE
        if t >= self.t[-1]: return self.v[-1]
        if self.s is None: self.slopes()
        i = max(0, bisect.bisect_right(self.t, t) - 1); h = self.t[i + 1] - self.t[i]; u = (t - self.t[i]) / h; u2, u3 = u * u, u * u * u
        return (2 * u3 - 3 * u2 + 1) * self.v[i] + (u3 - 2 * u2 + u) * h * self.s[i] + (3 * u2 - 2 * u3) * self.v[i + 1] + (u3 - u2) * h * self.s[i + 1]


class Track:
    def __init__(self, seed, **base):
        self.c = {k: [Curve(float(x)) for x in v] for k, v in base.items()}; self.rng = random.Random(seed); self.seed = seed; self.shake = [(0, 0), (CYCLE, 0)]
    def move(self, t0, t1, **to):
        """The named channels leave their value at t0 and arrive at t1. None keeps a component."""
        for k, v in to.items():
            v = v if isinstance(v, (tuple, list)) else (v,); assert len(v) == len(self.c[k]), k
            for c, x in zip(self.c[k], v):
                if x is not None: c.key(max(t0, c.t[-1]), c.v[-1]); c.key(t1, float(x))
    def step(self, t0, t1, foot, x, y, yaw, heel=0, lift=.07):
        o = self.c['o' + foot]; mid = t0 + (t1 - t0) * .5
        for i, v in ((0, x), (1, y), (3, yaw)): o[i].key(max(t0, o[i].t[-1]), o[i].v[-1]); o[i].key(t1, v)
        for i, m, v in ((2, lift, 0.), (4, 24, heel)): o[i].key(max(t0, o[i].t[-1]), o[i].v[-1]); o[i].key(mid, m); o[i].key(t1, v)
    def get(self, k, t): t -= next((v for n, v in LAG.items() if k == n or (len(k) == 2 and k[1] in 'LR' and k[0] == n)), 0); return [c.at(t) for c in self.c[k]]
    def close(self, t0, t1):
        """Back to the first pose, for the loop."""
        for k, v in self.c.items():
            for c in v:
                if abs(c.v[-1] - c.v[0]) > 1e-6: c.key(max(t0, c.t[-1]), c.v[-1]); c.key(t1, c.v[0])


def noise(seed, lo, hi, n=5):
    """Sum of sines that repeats with the cycle, frequencies between lo and hi hertz, amplitude about one."""
    r = random.Random(seed); w = [(max(1, round(r.uniform(lo, hi) * CYCLE)), r.uniform(0, 2 * math.pi), r.uniform(.5, 1)) for _ in range(n)]; s = sum(a for _, _, a in w) * .62
    return lambda t: sum(a * math.sin(2 * math.pi * k * t / CYCLE + p) for k, p, a in w) / s


class Rig:
    def __init__(self, bones):
        """bones: name -> (head, tail, parent, rest 3x3), parents first."""
        self.h = {n: V(b[0]) for n, b in bones.items()}; self.tl = {n: V(b[1]) for n, b in bones.items()}; self.p = {n: b[2] for n, b in bones.items()}; self.rest = {n: b[3] for n, b in bones.items()}; self.d = {n: (self.tl[n] - self.h[n]).normalized() for n in bones}; self.names = list(bones)
        self.near = {}                                                                              # the model spreads its fingers; a hand at work keeps them side by side
        for s in 'LR':
            pn = self.palm(s); flat = lambda f: (lambda d: (d - pn * d.dot(pn)).normalized())(self.d[f'{f}1_{s}'])
            for f in FINGERS: a, b = flat(f), flat('Middle'); self.near[f + s] = .8 * math.atan2(pn.dot(a.cross(b)), a.dot(b))
    def head(self, n):
        q = self.p[n]; return self.at[q] + self.R[q] @ (self.h[n] - self.h[q]) if q else self.h[n].copy()
    def set(self, n, R, at=None): self.at[n] = V(at) if at is not None else self.head(n); self.R[n] = R
    def two(self, up, lo, target, pole, tw=None):
        s = self.head(up); a = (self.h[lo] - self.h[up]).length; b = (self.tl[lo] - self.h[lo]).length; t = V(target) - s; full = t.length; L = max(abs(a - b) + .02, min(full, (a + b) * .997)); t.normalize(); c = (a * a + L * L - b * b) / (2 * a * L); p = V(pole); p = (p - t * p.dot(t)).normalized(); e = s + t * a * c + p * a * math.sqrt(max(0, 1 - c * c)); d1 = (e - s).normalized(); d2 = (s + t * L - e).normalized()
        r1, r2 = self.d[up], self.d[lo]; h0 = r1.cross(r2); h1 = d1.cross(d2)
        if tw: P = self.R[self.p[tw]]; self.set(tw, (P @ r1).rotation_difference(d1).to_matrix() @ P)
        self.set(up, basis(d1, h1) @ basis(r1, h0).transposed()); self.set(lo, basis(d2, h1) @ basis(r2, h0).transposed()); return full - L
    def rest_on(self, w, n, F):
        """n: how much the wrist holds on to a knee, then its place from that knee; a negative weight means the right knee."""
        k = abs(n[0]); return w.lerp(self.head('Calf_L' if n[0] > 0 else 'Calf_R') + F @ V(n[1:]), k) if k > 1e-3 else w
    def aim(self, s, fingers, palm):
        """Twist about the forearm in degrees and bend of the wrist as a rotation vector, for fingers and palm in the world."""
        n = 'Hand_' + s; f = 'Forearm_' + s; d = self.d[f]; R = basis(V(fingers), V(palm)) @ basis(self.d[n], self.palm(s)).transposed(); q = (self.R[f].transposed() @ R).to_quaternion(); a = 2 * math.atan2(V((q.x, q.y, q.z)).dot(d), q.w); a = (a + math.pi) % (2 * math.pi) - math.pi
        b = (Quaternion(d, a).inverted() @ q); x, g = b.to_axis_angle(); g = (g + math.pi) % (2 * math.pi) - math.pi; return (math.degrees(a), *(x * g))
    def palm(self, s): n = 'Hand_' + s; return (self.h['Index1_' + s] - self.h[n]).cross(self.h['Pinky1_' + s] - self.h[n]).normalized() * (1 if s == 'R' else -1)
    def prepare(self, tr):
        tr.aims = {}; g = tr.life; tr.life = Curve(0.); self.report = {}
        for s in 'LR':
            keys = sorted({round(x, 4) for k in 'fm' for c in tr.c[k + s] for x in c.t}); cs = None
            for k in keys:
                self.solve(tr, k + LAG['f'], hands=False); F = rz(tr.get('face', k + LAG['f'])[0]); v = self.aim(s, F @ V([c.at(k) for c in tr.c['f' + s]]), F @ V([c.at(k) for c in tr.c['m' + s]])); b = math.degrees(V(v[1:]).length); self.report.setdefault(s, []).append((round(k, 2), round(v[0]), round(b)))
                if cs is None: cs = [Curve(x) for x in v]
                else: [c.key(k, x) for c, x in zip(cs, v)]
            tr.aims[s] = cs
        tr.life = g
    def hand(self, s, aim, curl, thumb):
        n = 'Hand_' + s; f = 'Forearm_' + s; d = self.d[f]; pn = self.palm(s); a = math.radians(aim[0]); r = V(aim[1:]); R = self.R[f] @ (Quaternion(d, a) @ Quaternion(r.normalized() if r.length > 1e-6 else d, r.length)).to_matrix()
        self.set(n, R); self.set('ForearmTwist_' + s, self.R[f] @ Matrix.Rotation(a * .85, 3, d))
        for j, g in enumerate(FINGERS):
            Q = R @ Matrix.Rotation(self.near[g + s], 3, pn)
            for i in range(3): m = f'{g}{i+1}_{s}'; Q = Q @ Matrix.Rotation(math.radians(curl[j * 3 + i]), 3, self.d[m].cross(pn).normalized()); self.set(m, Q)
        w = (self.h['Pinky1_' + s] - self.h['Index1_' + s]).normalized(); lay = math.radians(24) * max(0., min(1., (thumb[0] + 28) / 52))     # a thumb that is not held up lies along the hand
        Q = R @ Matrix.Rotation(lay * (1 if pn.dot(self.d['Thumb1_' + s].cross(self.d['Index1_' + s])) > 0 else -1), 3, pn)
        for i in range(3): m = f'Thumb{i+1}_{s}'; Q = Q @ Matrix.Rotation(math.radians(thumb[0] if i == 0 else thumb[1]), 3, self.d[m].cross(w if i else (w + pn).normalized()).normalized()); self.set(m, Q)
        return aim[0]
    def solve(self, tr, t, hands=True):
        self.R, self.at = {}, {}; g = lambda k: tr.get(k, t); info = {}; N = tr.noise; q = max(0., tr.life.at(t)); face = g('face')[0]; F = rz(face)
        br = q * math.sin(2 * math.pi * round(CYCLE * .27) * t / CYCLE + tr.seed)                   # breath
        sw = [q * f(t) for f in N]                                                                  # the slow sway of a man on his feet
        self.set('Root', Matrix.Identity(3), (0, 0, 0)); p = g('pos'); y, x, r = g('pel')
        self.set('Pelvis', rot(face + y + sw[2] * .8, x + sw[1] * .4, r + sw[0] * .7), V((p[0] + sw[0] * .007, p[1] + sw[1] * .006, p[2] - abs(sw[0]) * .001)))
        for n, k, a in (('Spine1', 'sp1', .3), ('Spine2', 'sp2', .6), ('Chest', 'ch', 1), ('Neck', 'nk', .7), ('Head', 'hd', .2)):
            y, x, r = g(k); bx = {'sp2': .5, 'ch': -.9, 'nk': .3}.get(k, 0) * br; hx = (sw[3] * 2.2, sw[4] * 1.1) if k == 'hd' else (0, 0)
            self.set(n, rot(face + y + hx[0] - sw[2] * .5 * a, x + bx + hx[1], r - sw[0] * .5 * a))
        info['reach'] = {}
        for s, sx in (('L', 1), ('R', -1)):
            x, y, z, yaw, heel = g('o' + s); Rf = rot(yaw, heel); ball = V((x, y, self.h['Toe_' + s].z + z)); ank = ball + Rf @ (self.h['Foot_' + s] - self.h['Toe_' + s]); info['reach']['leg' + s] = self.two('Thigh_' + s, 'Calf_' + s, ank, rz(yaw) @ V(g('q' + s))); self.set('Foot_' + s, Rf); self.set('Toe_' + s, rot(yaw, heel * .35 if z > .002 else 0))
        for s, sx in (('L', 1), ('R', -1)):
            up, fw = g('c' + s); up += br * .9; shrug = lambda up: self.set('Clavicle_' + s, self.R['Chest'] @ Matrix.Rotation(math.radians(-up * sx), 3, 'Y') @ Matrix.Rotation(math.radians(-fw * sx), 3, 'Z')); shrug(up)
            c = self.head('UpperArm_' + s); w = V(g('w' + s)); over = max(0., math.degrees(math.acos(max(-1., min(1., -w.normalized().z)))) - 70.) / 100.; shrug(up + 15. * over * over * (3. - 2. * min(over, 1.)))   # an arm above the shoulder takes the collar bone along; the hand stays where it was
            i = 0 if s == 'L' else 3; w += V((N[i](t + 7), N[i + 1](t + 7), N[i + 2](t + 7))) * .006 * q
            info['reach']['arm' + s] = self.two('UpperArm_' + s, 'Forearm_' + s, self.rest_on(c + F @ w, g('n' + s), F), F @ V(g('p' + s)), 'UpperArmTwist_' + s); 
            if hands: info['tw' + s] = self.hand(s, [c.at(t - LAG['f']) for c in tr.aims[s]], g('k' + s), g('t' + s))
        return info
    def local(self):
        """Pose of every bone against its rest, in the space of the bone: what Blender keys."""
        out = {}
        for n in self.names:
            q = self.p[n]; r = self.rest[n]; b = r.transposed() @ (self.R[q].transposed() if q else Matrix.Identity(3)) @ self.R[n] @ r
            loc = r.transposed() @ (self.at[n] - self.h[n]) if n == 'Pelvis' else V((0, 0, 0)); out[n] = (b.to_quaternion(), loc)
        return out


def k4(c, **e): return sum((list(e.get(f, c)) for f in FINGERS), [])


def arms(**o):
    """Both arms hanging, slightly bent and turned in."""
    d = {}
    for s, x in (('L', 1), ('R', -1)): d.update({'c' + s: (0, 0), 'w' + s: (.080 * x, -.070, -.500), 'p' + s: (.30 * x, 1, 0), 'n' + s: (0, 0, 0, 0), 'f' + s: (.02 * x, -.16, -1), 'm' + s: (-1 * x, .25, 0), 'k' + s: k4(RELAX), 't' + s: (14, 16)})
    d.update(o); return d


def body(seed, face, at, **o):
    F = rz(face); d = dict(face=(face,), pos=(at[0], at[1], .915), pel=(0, 2, 0), sp1=(0, 4, 0), sp2=(0, 3, 0), ch=(0, 0, 0), nk=(0, 6, 0), hd=(0, 2, 0), qL=(.25, -1, 0), qR=(-.25, -1, 0))
    for s, x, y, a in (('L', .175, -.150, 14), ('R', -.195, .050, -26)): p = F @ V((x, y, 0)); d['o' + s] = (at[0] + p.x, at[1] + p.y, 0, face + a, 0)
    d.update(arms()); d.update(o); return d


def make(seed, base, life):
    t = Track(seed, **base); t.noise = [noise(seed * 31 + i, .07, .32) for i in range(6)]; t.life = Curve(1.)
    for at, v in life: t.life.key(at, v)
    return t


POINT = dict(k=k4((66, 82, 50), Index=(-4, -12, -8)), t=(28, 22))
TWO = dict(k=k4((74, 88, 54), Index=(-6, -14, -9), Middle=(-6, -14, -9)), t=(28, 22))
THUMB = dict(k=k4((72, 88, 55)), t=(-28, -6))
OPEN = dict(k=k4(FLAT), t=(6, 6))
HANG = lambda s: {k: v for k, v in arms().items() if k[1] == s}
def lower(m, t0, t1, s, **o):
    """A raised arm comes down in front of the body, the elbow leading."""
    x = 1 if s == 'L' else -1; a = t0 + (t1 - t0) * .5; m(t0, a, **side(s, dict(w=(.15 * x, -.33, -.06), p=(.75 * x, .45, -.6)))); m(a, t1, **{**HANG(s), **o})
def side(s, d): return {k + s: v for k, v in d.items()}
# how much of the sway and the breath is left: a man who holds a signal, or braces on a knee, is as good as still. The blast of the launch moves
# his clothes only (the Flutter of the cloth material); a body that shivers looks broken
LIFE = ((36.6, 1.), (38.6, .12), (42.2, .12), (44.2, 1.), (CYCLE, 1.))


def shooter():
    """Launch officer. Home: feet as in the launch lunge, bow ahead (-y), the aircraft behind the right shoulder."""
    at = (-.10, .47); f = -84; t = make(3, body(3, f, at), LIFE); m = t.move
    # watches the aircraft roll up, shifts the weight, presses the ear cup
    m(0, 1.6, hd=(-24, 4, 0), nk=(-12, 6, 0), ch=(-6, 0, 0)); m(3.2, 5, pos=(at[0] + .010, at[1] + .040, .902), pel=(4, 2, -5), ch=(-4, 1, 4)); m(6.2, 7.2, hd=(28, 5, 0), nk=(14, 6, 0)); m(8.6, 9.5, hd=(-20, 3, 0), nk=(-10, 6, 0))
    m(10.4, 11.5, cL=(8, 6), wL=(-.015, -.215, .125), pL=(.5, -.45, -.8), fL=(-.35, .35, 1), mL=(-.9, .3, -.3), kL=k4((24, 30, 20)), tL=(8, 10)); m(11.4, 12, hd=(-16, 11, -5), nk=(-8, 9, -3)); lower(m, 15.4, 16.8, 'L'); m(15.2, 16.4, hd=(-10, 2, 0), nk=(-6, 6, 0), pos=(at[0], at[1] - .015, .912), pel=(-3, 2, 2), ch=(-6, 0, -1))
    # takes the aircraft from the director: points back at the director, then at the pilot
    m(21.6, 22.5, hd=(46, 1, 0), nk=(24, 5, 0), ch=(16, 0, 0), sp2=(8, 3, 0)); m(22.3, 23.1, cL=(6, 12), wL=(.30, -.42, .03), pL=(.7, .4, -.6), fL=(.62, -.78, .05), mL=(-.3, -.2, -1), kL=POINT['k'], tL=POINT['t']); m(24, 25.1, **HANG('L'))
    m(24.0, 24.9, hd=(-14, -2, 0), nk=(-8, 3, 0), ch=(-10, 0, 0), sp2=(-5, 3, 0)); m(25.0, 25.9, cR=(8, 14), wR=(-.10, -.50, .10), pR=(-.8, .3, -.55), fR=(-.12, -1, .18), mR=(.35, -.1, -1), kR=POINT['k'], tR=POINT['t']); m(26.6, 27.4, wR=(-.13, -.34, .02), fR=(-.1, -1, .30)); m(27.4, 28.0, wR=(-.10, -.49, .10), fR=(-.12, -1, .16)); m(28.6, 29.5, **HANG('R'))
    # full power: a long step at the aircraft, the weight on it, the shoulder behind the arm; two fingers high ahead, waved from the elbow
    P = lambda x, y: (lambda q: (at[0] + q.x, at[1] + q.y))(rz(f) @ V((x, y, 0))); q = P(.18, -.40); t.step(29.0, 29.65, 'L', q[0], q[1], f + 6); q = P(-.21, .20); t.step(29.55, 30.15, 'R', q[0], q[1], f - 48, lift=.05)
    q = P(.02, -.13); m(29.1, 30.2, pos=(q[0], q[1], .836), pel=(14, 5, -2), sp1=(12, 8, 0), sp2=(12, 9, 2), qL=(.22, -1, 0), qR=(-.45, -1, 0)); m(29.4, 30.3, ch=(12, 8, 8), nk=(-6, 2, 0), hd=(-16, -9, 0))
    m(29.4, 30.3, cR=(16, 10), wR=(-.24, -.27, .355), pR=(-.9, .25, -.35), fR=(-.30, -.42, 1), mR=(.2, -1, -.35), kR=TWO['k'], tR=TWO['t']); m(29.5, 30.5, cL=(0, -4), wL=(.21, .06, -.44), pL=(.6, 1, 0), fL=(.10, .05, -1), kL=k4((40, 48, 30)))
    a = 30.3; n = 0; r = t.rng
    while a < 34.5:
        b = a + (.165 if n > 5 else .20) * r.uniform(.94, 1.07); s = 1 if n % 2 else -1; k = r.uniform(.9, 1.08); m(a, b, wR=(-.24 + .085 * s * k, -.27 - .01 * r.random(), .350 - .015 * k), fR=(-.30 + .55 * s * k, -.42, 1), mR=(.2, -1, -.35)); a = b; n += 1
    m(a, a + .16, wR=(-.21, -.20, .30), fR=(-.15, -.30, 1), mR=(.1, -1, -.3), kR=k4((24, 30, 20)), tR=(6, 8)); m(a + .16, a + .42, wR=(-.25, -.31, .345), fR=(-.38, -.62, 1), mR=(.1, -1, -.55), kR=k4((2, 3, 2)), tR=(-6, 2), ch=(14, 11, 9))      # open hand thrown at the pilot: burner
    # returns the salute, upright, then clears the bow and the stern
    q = P(-.01, -.07); m(35.55, 36.1, cR=(8, 8), wR=(-.115, -.095, .175), pR=(-1, -.10, -.12), fR=(.90, -.10, .42), mR=(.36, -.42, -.83), kR=k4((0, -9, -6)), tR=(24, 4), pos=(q[0], q[1], .872), pel=(6, 1, 0), sp1=(4, 1, 0), sp2=(2, 0, 0), ch=(-2, -4, 2), hd=(-12, 0, 0), nk=(-6, 2, 0)); m(35.6, 36.3, **HANG('L'))
    m(36.75, 37.05, cR=(5, 7), wR=(-.27, -.24, -.08), pR=(-1, .5, 0), fR=(-.05, -.75, -.7), mR=(.7, .3, -.6)); m(37.05, 37.55, **{**HANG('R'), 'wR': (-.11, -.13, -.47)})
    m(36.95, 37.35, hd=(66, -1, 0), nk=(34, 4, 0), ch=(14, 0, 0), sp2=(8, 2, 0)); m(37.75, 38.1, hd=(-40, 0, 0), nk=(-22, 4, 0), ch=(-14, 1, 0), sp2=(-6, 3, 0))
    # launch: gathers, the arm goes up and back, the step to the bow, the hand brushes the deck and drives ahead
    m(37.95, 38.35, pos=(at[0] - .01, at[1] + .025, .855), pel=(6, 10, 0), sp1=(6, 14, 0)); m(38.05, 38.55, cR=(20, -4), wR=(-.27, .02, .38), pR=(-.6, .8, -.2), fR=(-.35, .1, 1), mR=(.5, -.8, .1), kR=k4((14, 18, 12)), tR=(12, 12)); m(38.1, 38.6, hd=(30, 4, 0), nk=(20, 8, 0))
    t.step(38.25, 38.95, 'L', .150, -.475, 12); m(38.25, 39.0, face=0); t.step(38.35, 39.05, 'R', -.150, .640, -10, heel=38, lift=.012)
    m(38.35, 39.12, pos=(0, -.02, .545), pel=(8, 42, 0), sp1=(4, 54, 0), sp2=(0, 63, 0), ch=(-8, 69, -4), nk=(4, 40, 0), hd=(8, 20, 4), qL=(.35, -1, .35), qR=(-.10, -.7, -.45))
    m(38.55, 38.88, cR=(16, 14), wR=(-.10, -.47, .20), pR=(-.9, .2, -.4), fR=(0, -1, .1), mR=(.2, -.2, -1)); m(38.88, 39.18, cR=(-4, 20), wR=(-.03, -.17, -.505), pR=(-.9, .35, -.1), fR=(.02, -.62, -.8), mR=(.15, .8, -.6), kR=k4((10, 14, 10)))
    m(38.4, 39.1, cL=(0, -6), wL=(.17, .22, -.42), pL=(.7, .7, .1), fL=(.08, .30, -1), mL=(-1, -.2, 0))
    m(39.24, 39.62, cR=(8, 18), wR=(-.08, -.515, .09), pR=(-.9, .05, -.43), fR=(-.05, -1, .12), mR=(.25, -.1, -1), kR=k4((6, 8, 6)), tR=(10, 10)); m(39.2, 39.75, pos=(0, .0, .615), pel=(8, 34, 0), sp1=(4, 40, 0), sp2=(0, 46, 0), ch=(-4, 50, 0), nk=(4, 24, 0), hd=(6, 6, 4))
    # holds it, dead still, until the aircraft is off the bow
    # rises, watches it climb away, turns back
    m(42.5, 43.4, cR=(4, 8), wR=(-.14, -.33, -.30), pR=(-.8, .6, 0), fR=(-.02, -.6, -.8), mR=(.9, -.1, -.4), kR=k4(RELAX), tR=(14, 16)); m(42.4, 43.8, pos=(-.03, .22, .845), pel=(-4, 12, 0), sp1=(-2, 14, 0), sp2=(0, 12, 0), ch=(0, 10, 0), nk=(0, 2, 0), hd=(0, -10, 0)); m(42.5, 43.6, **HANG('L')); t.step(42.8, 43.65, 'L', .07, .16, 6); t.step(43.5, 44.25, 'R', -.24, .44, -24)
    m(43.4, 44.4, **HANG('R')); m(43.8, 45.1, pos=(-.08, .32, .905), pel=(-8, 0, 0), sp1=(-4, -1, 0), sp2=(0, -4, 0), ch=(4, -8, 0), nk=(4, -8, 0), hd=(4, -20, 0), qL=(.25, -1, 0), qR=(-.25, -1, 0)); m(46.4, 47.6, hd=(10, -12, 3), nk=(6, -2, 0), ch=(6, -5, 0))
    b = t.c; c = [x.v[0] for x in b['oR']]; d = [x.v[0] for x in b['oL']]; m(49.6, 51.0, hd=(-46, 0, 0), nk=(-24, 5, 0), ch=(-16, 0, 0)); m(50.2, 51.9, face=f, pos=(at[0], at[1], .912)); t.step(50.2, 51.0, 'R', c[0], c[1], c[3]); t.step(50.9, 51.75, 'L', d[0], d[1], d[3]); m(51.0, 52.2, hd=(-6, 3, 0), nk=(-4, 6, 0), ch=(-2, 0, 0), pel=(0, 2, 0), sp1=(0, 4, 0), sp2=(0, 3, 0))
    m(54, 55.2, hd=(22, 2, 0), nk=(12, 6, 0)); m(57, 58.2, hd=(-18, 4, 0), nk=(-9, 6, 0), pos=(at[0] + .004, at[1] - .035, .904), pel=(-4, 2, 5), ch=(-2, 0, -4)); t.close(60.0, CYCLE - .15); return t


def kneel(m, t, t0, dur, at, yaw, lean, hd):
    """Right knee on the deck, the left foot ahead, the left forearm on the thigh."""
    F = rz(yaw); g = lambda x, y: (F @ V((x, y, 0)))[:2]; l = g(.17, -.43); r = g(-.13, .23); t.step(t0 + .1, t0 + dur * .62, 'L', at[0] + l[0], at[1] + l[1], yaw + 10); t.step(t0 + dur * .3, t0 + dur * .9, 'R', at[0] + r[0], at[1] + r[1], yaw - 6, heel=62, lift=.02)
    m(t0, t0 + dur, pos=(at[0], at[1], .565), pel=(0, 8, 0), sp1=(0, lean * .7, 0), sp2=(0, lean, 0), ch=(0, lean * 1.1, 0), nk=(0, lean * .7, 0), hd=hd, qL=(.18, -1, .5), qR=(-.12, -1, -.5))


def director():
    """Taxi director. Home: the aircraft ahead (-y), the launch officer 37 degrees to the right."""
    ready = {**side('L', dict(c=(2, 4), w=(.15, -.21, -.42), p=(.6, 1, 0), f=(-.05, -.55, -1), m=(-1, .1, 0), k=k4(RELAX), t=(12, 14))), **side('R', dict(c=(2, 4), w=(-.15, -.21, -.42), p=(-.6, 1, 0), f=(.05, -.55, -1), m=(1, .1, 0), k=k4(RELAX), t=(12, 14)))}
    t = make(8, body(8, 0, (0, 0)), LIFE); m = t.move; r = t.rng
    m(.4, 1.6, hd=(-14, 0, 0), nk=(-7, 4, 0)); m(1.6, 2.6, **ready)
    # come ahead: upper arms level, the forearms beckon over the shoulders, slower as the aircraft closes
    up = lambda s, x, k, j: side(s, dict(c=(10, 6), w=((.245 + j - .045 * k) * x, -.300 + .205 * k, .115 + .135 * k), p=(1. * x, .1, -.45), f=(-.10 * x, -.85 + 1.05 * k, .75 + .25 * k), m=(-.85 * x, .42, .45 - .45 * k), k=k4((6 + 8 * k, 8 + 10 * k, 5 + 6 * k)), t=(6, 8)))
    m(2.7, 3.6, pos=(0, -.01, .905), ch=(0, -3, 0), **up('L', 1, 0, 0), **up('R', -1, 0, 0)); a = 3.6; n = 0
    while a < 16.2:
        slow = 1 + .55 * max(0, (a - 11.5) / 4.5); b = a + (.40 if n % 2 == 0 else .50) * slow * r.uniform(.93, 1.08); k = (r.uniform(.86, 1.05) if n % 2 == 0 else r.uniform(-.05, .08)) * (1 if a < 13 else .85); j = r.uniform(-.012, .012)
        m(a, b, **up('L', 1, k, j)); m(a + .02, b + .02, **up('R', -1, k * r.uniform(.94, 1.04), j)); a = b + .02; n += 1
    m(6, 7.4, hd=(-9, 2, 0), nk=(-5, 5, 0), pos=(.012, -.012, .905), pel=(0, 2, -2)); m(10.5, 12, hd=(4, 4, 0), nk=(2, 7, 0), pos=(-.014, -.01, .905), pel=(0, 2, 2)); m(14.2, 15.4, hd=(10, 12, 0), nk=(4, 10, 0), pos=(0, 0, .900), pel=(0, 3, 0))
    # slow down, then stop: the forearms cross overhead, fists closed
    low = lambda z: {**side('L', dict(c=(2, 2), w=(.32, -.27, z), p=(.5, .8, -.5), f=(.36, -.93, .30 + z), m=(0, -.05, -1), k=k4(FLAT), t=(6, 8))), **side('R', dict(c=(2, 2), w=(-.32, -.27, z), p=(-.5, .8, -.5), f=(-.36, -.93, .30 + z), m=(0, -.05, -1), k=k4(FLAT), t=(6, 8)))}
    m(a, a + .55, **low(-.16)); a += .55
    for z in (-.31, -.16, -.31): m(a, a + .42, **low(z)); a += .42
    m(19.0, 19.7, **side('L', dict(c=(22, 6), w=(-.255, -.13, .425), p=(1, .1, .1), f=(-.62, -.12, .9), m=(-.1, -1, -.1), k=k4(FIST), t=(34, 30))), **side('R', dict(c=(22, 6), w=(.255, -.205, .405), p=(-1, .1, .1), f=(.62, -.12, .9), m=(.1, -1, -.1), k=k4(FIST), t=(34, 30))), ch=(0, -6, 0), hd=(4, 6, 0), nk=(2, 5, 0), pos=(0, .015, .908)); m(20.9, 21.2, wL=(.27, -.20, .24), wR=(-.27, -.24, .23), fL=(.1, -.5, .8), fR=(-.1, -.5, .8)); m(21.2, 21.75, **ready, ch=(0, 0, 0))
    # hands the aircraft to the launch officer: both arms sweep to the right and point
    m(21.7, 22.4, hd=(-50, 0, 0), nk=(-28, 4, 0), ch=(-30, 2, 0), sp2=(-20, 4, 0), sp1=(-10, 4, 0), pel=(-6, 2, 0)); m(21.8, 22.5, **side('R', dict(c=(8, 10), w=(-.36, -.375, .06), p=(-.4, .6, -.8), f=(-.68, -.70, .24), m=(.35, -.35, -1), k=k4(FLAT), t=(6, 6))), **HANG('L')); m(23.0, 23.3, wR=(-.30, -.33, .07)); m(23.3, 23.6, wR=(-.365, -.38, .055))
    m(24.2, 25.2, **HANG('R'), **HANG('L'), ch=(-8, 0, 0), sp2=(-4, 3, 0), sp1=(-2, 4, 0), pel=(0, 2, 0), hd=(-26, 3, 0), nk=(-12, 6, 0)); m(27.5, 28.6, hd=(14, 3, 0), nk=(6, 6, 0), ch=(2, 0, 0)); m(30.2, 31.2, hd=(-30, 1, 0), nk=(-15, 5, 0), ch=(-10, 0, 0))
    # turns the face from the blast and kneels
    m(35.4, 36.2, hd=(8, 5, 0), nk=(4, 8, 0), ch=(0, 4, 0)); kneel(m, t, 36.7, 1.5, (0, .06), 0, 33, (-6, 22, 3)); m(37.2, 38.3, **side('L', dict(c=(4, 8), w=(.10, -.36, -.235), p=(1, .3, -.1), f=(-.62, -.55, -.55), m=(-.2, .5, -.8), k=k4((30, 38, 26)), t=(12, 14), n=(1, .04, .02, .125))), **side('R', dict(c=(0, 4), w=(-.05, -.34, -.20), p=(-1, .4, -.1), f=(.72, -.55, -.25), m=(.1, .2, -1), k=k4((24, 32, 22)), t=(12, 14), n=(1, -.125, .085, .165))))
    m(40.7, 42.5, hd=(78, -4, 0), nk=(42, 6, 0), ch=(20, 28, 0), sp2=(8, 28, 0))
    # up again, looks after it, ready for the next one
    b = t.c; c = [x.v[0] for x in b['oR']]; d = [x.v[0] for x in b['oL']]; m(43.0, 44.5, pos=(0, 0, .905), pel=(6, 4, 0), sp1=(8, 5, 0), sp2=(12, 2, 0), ch=(24, -3, 0), nk=(42, -2, 0), hd=(76, -14, 0), qL=(.25, -1, 0), qR=(-.25, -1, 0)); t.step(43.1, 43.9, 'R', c[0], c[1], c[3]); t.step(43.7, 44.5, 'L', d[0], d[1], d[3]); m(42.75, 43.75, **HANG('R')); m(42.95, 44.0, **HANG('L'))
    m(47.6, 49, hd=(-4, 2, 0), nk=(-2, 6, 0), ch=(0, 0, 0), sp2=(0, 3, 0), sp1=(0, 4, 0), pel=(0, 2, 0)); m(51.0, 52.4, pos=(-.034, .004, .902), pel=(0, 2, 5), ch=(0, 0, -3), hd=(12, 1, 0), nk=(6, 5, 0)); m(56, 57.2, hd=(-30, 1, 0), nk=(-16, 5, 0), ch=(-8, 0, 3), pos=(.034, 0, .902), pel=(0, 2, -5)); t.close(59.8, CYCLE - .1); return t


def checker():
    """Final checker. Home: the aircraft ahead (-y), the bow to the left (+x)."""
    t = make(14, body(14, 0, (0, 0)), LIFE); m = t.move
    m(1.0, 2.4, hd=(-44, 2, 0), nk=(-22, 6, 0), ch=(-12, 0, 0)); m(5, 6.4, pos=(-.036, 0, .902), pel=(0, 2, 5), ch=(-12, 0, -4)); m(9, 10.2, hd=(-24, 3, 0), nk=(-12, 6, 0), ch=(-6, 0, 0)); m(13.5, 15, hd=(-4, 5, 0), nk=(-2, 7, 0), ch=(0, 0, 0), pos=(.034, -.01, .902), pel=(0, 2, -5)); m(17.5, 18.4, hd=(20, 2, 0), nk=(10, 6, 0))
    # bends down to look along the belly, hands on the knees, from the tail to the nose gear
    knee = {**side('L', dict(c=(-2, 10), w=(.075, -.395, -.27), p=(1, .35, .15), f=(-.25, -.55, -.8), m=(-.75, .45, -.4), k=k4((30, 34, 22)), t=(4, 6), n=(1, .035, .075, .115))), **side('R', dict(c=(-2, 10), w=(-.075, -.395, -.27), p=(-1, .35, .15), f=(.25, -.55, -.8), m=(.75, .45, -.4), k=k4((30, 34, 22)), t=(4, 6), n=(-1, -.035, .075, .115)))}
    t.step(20.6, 21.3, 'L', .24, -.17, 20); m(20.8, 22.2, pos=(.03, .085, .600), pel=(0, 34, 0), sp1=(0, 44, 0), sp2=(0, 51, 0), ch=(0, 55, 0), nk=(0, 26, 0), hd=(-6, 0, -4), qL=(.32, -1, .1), qR=(-.32, -1, .1), **knee); m(22.8, 23.8, hd=(-40, 2, -10), nk=(-20, 26, -4), ch=(-10, 56, 0)); m(24.6, 26.0, hd=(38, 0, 8), nk=(18, 26, 4), ch=(8, 55, 0)); m(26.6, 27.3, hd=(4, 0, 0), nk=(2, 24, 0))
    c = [x.v[0] for x in t.c['oL']]; m(27.6, 28.9, pos=(.004, -.005, .912), pel=(0, 2, 0), sp1=(0, 4, 0), sp2=(0, 3, 0), ch=(4, 0, 0), nk=(4, 6, 0), hd=(10, 2, 0), qL=(.25, -1, 0), qR=(-.25, -1, 0)); m(27.5, 28.5, **HANG('L')); m(27.45, 28.4, **HANG('R')); t.step(28.3, 29.0, 'L', c[0], c[1], c[3])
    # all clear: thumb up to the launch officer on the left, then to the pilot
    thumb = dict(c=(14, 6), w=(.325, -.215, .325), p=(.5, .8, -.5), f=(.55, -.80, .30), m=(-.75, -.60, -.15), **THUMB); wide = [x.v[-1] for x in t.c['oL']]
    t.step(29.3, 29.95, 'L', wide[0] + .13, wide[1] - .10, wide[3] + 16); m(29.4, 30.4, pos=(.085, -.06, .880), pel=(10, 3, -4)); m(29.5, 30.4, hd=(44, -6, 0), nk=(26, 1, 0), ch=(26, 1, -9), sp2=(18, 2, -5), sp1=(12, 3, -2))
    m(29.6, 30.35, **side('L', thumb)); m(30.9, 31.12, wL=(.275, -.185, .270)); m(31.12, 31.34, wL=(.330, -.220, .330)); m(32.1, 32.9, hd=(-8, -5, 0), nk=(-4, 2, 0), ch=(10, 2, -7), sp2=(6, 3, -4), sp1=(6, 3, -2)); m(32.1, 32.8, wL=(.215, -.375, .275), fL=(.30, -.95, .30), mL=(-.95, -.30, -.15)); lower(m, 33.7, 34.8, 'L')
    m(34.0, 35.2, pos=(.02, -.02, .902), pel=(2, 2, -2), sp1=(0, 4, 0), sp2=(0, 3, 0)); m(34.6, 35.8, hd=(-30, 2, 0), nk=(-16, 6, 0), ch=(-8, 0, 0))
    kneel(m, t, 36.5, 1.6, (0, .05), 14, 37, (24, 24, 3)); m(37.0, 38.2, **side('L', dict(c=(4, 8), w=(.17, -.34, -.23), p=(1, .3, -.1), f=(-.55, -.6, -.55), m=(-.2, .5, -.8), k=k4((30, 38, 26)), t=(12, 14), n=(1, .035, .03, .125))), **side('R', dict(c=(8, 12), w=(.02, -.235, .115), p=(-.9, -.1, -.45), f=(.45, .10, .9), m=(.55, .75, -.2), k=k4((18, 24, 16)), t=(10, 12))))
    m(40.7, 42.5, hd=(60, 2, 0), nk=(32, 10, 0), ch=(20, 32, 0), sp2=(8, 32, 0)); m(42.3, 43.2, wR=(-.10, -.36, -.18), cR=(0, 6), pR=(-1, .5, -.2), fR=(.5, -.75, -.3), mR=(.2, .2, -1))
    d = [x.v[0] for x in t.c['oR']]; m(43.4, 45.0, pos=(0, 0, .908), pel=(4, 2, 0), sp1=(6, 2, 0), sp2=(12, 0, 0), ch=(22, -4, 0), nk=(34, -3, 0), hd=(62, -14, 0), qL=(.25, -1, 0), qR=(-.25, -1, 0), **HANG('R')); m(43.1, 44.2, **HANG('L')); t.step(43.5, 44.3, 'R', d[0], d[1], d[3]); t.step(44.1, 44.9, 'L', c[0], c[1], c[3])
    m(48.5, 49.9, hd=(6, 3, 0), nk=(4, 6, 0), ch=(2, 0, 0), sp2=(0, 3, 0), sp1=(0, 4, 0), pel=(0, 2, 0)); m(52, 53.2, pos=(.036, -.005, .902), pel=(0, 2, -5), ch=(2, 0, 4), hd=(-16, 6, 0), nk=(-8, 8, 0)); m(56, 57.4, hd=(26, 2, 0), nk=(12, 6, 0), pos=(-.034, .003, .902), pel=(0, 2, 5), ch=(2, 0, -4)); t.close(59.5, CYCLE - .1); return t


ROLES = {'shooter': shooter, 'director': director, 'checker': checker}
